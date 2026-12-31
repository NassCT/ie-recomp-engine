"""The native 3D renderer (docs/graphics/NATIVE-3D.md, roadmap 4.9).

- its embedded compute shaders match their sources (tools/gpu3d_shaders.py --check);
- the 3D engine with a stand-in backend: what the game reads stays the processor's, a refused
  frame brings the processor renderer back, savestates load without the backend
  (tools/tests/cpp/gpu3d_backend_test.cpp);
- the rules by which the graphics card gives the 3D back to the processor (native3d_watch.h);
- with SDL3 and a Vulkan driver (a software one will do), made-up frames through every register,
  polygon mode, depth mode, filter and size are the same, pixel for pixel, as the processor's.
"""
import os
import shutil
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path

from .test_gpu3d_mt import MOCK_SDL3_H, ROOT, _compiler

SRC = ROOT / "runtime" / "src"


class Gpu3dShadersTest(unittest.TestCase):
    def test_header_is_up_to_date(self):
        run = subprocess.run([sys.executable, ROOT / "tools" / "gpu3d_shaders.py", "--check"], capture_output=True, text=True)
        self.assertEqual(run.returncode, 0, run.stdout + run.stderr)


@unittest.skipUnless(_compiler(), "no C++ compiler")
class Gpu3dBackendTest(unittest.TestCase):
    def test_with_a_stand_in_backend(self):
        with tempfile.TemporaryDirectory() as tmp:
            mock = Path(tmp) / "mock"
            (mock / "SDL3").mkdir(parents=True)
            (mock / "SDL3" / "SDL.h").write_text(MOCK_SDL3_H, encoding="utf-8")
            exe = Path(tmp) / "gpu3d_backend_test.exe"
            build = subprocess.run(
                [_compiler(), "-std=c++20", "-O1", "-Wall", "-Wextra", "-Wno-unused-function", "-Werror", "-I", mock,
                 "-I", ROOT / "runtime" / "include", "-I", SRC, SRC / "gpu3d.cpp", SRC / "gpu2d.cpp",
                 ROOT / "tools" / "tests" / "cpp" / "no_control_words.cpp", SRC / "art2d.cpp", SRC / "traced_letter.cpp",
                 SRC / "word_picture.cpp", SRC / "pool.cpp",
                 ROOT / "tools" / "tests" / "cpp" / "gpu3d_backend_test.cpp", "-pthread", "-o", exe],
                capture_output=True, text=True)
            self.assertEqual(build.returncode, 0, build.stderr)
            run = subprocess.run([exe], capture_output=True, text=True, timeout=120)
            self.assertEqual(run.returncode, 0, run.stdout + run.stderr)


@unittest.skipUnless(_compiler(), "no C++ compiler")
class Native3dWatchTest(unittest.TestCase):
    def test_when_the_card_gives_up(self):
        with tempfile.TemporaryDirectory() as tmp:
            exe = Path(tmp) / "native3d_watch_test.exe"
            build = subprocess.run([_compiler(), "-std=c++20", "-Wall", "-Wextra", "-Werror", "-I", SRC,
                                    ROOT / "tools" / "tests" / "cpp" / "native3d_watch_test.cpp", "-o", exe], capture_output=True, text=True)
            self.assertEqual(build.returncode, 0, build.stderr)
            run = subprocess.run([exe], capture_output=True, text=True, timeout=60)
            self.assertEqual(run.returncode, 0, run.stdout + run.stderr)


# Not on Windows: the runner's pkg-config is a script subprocess cannot start, and SDL3 comes from the kit there.
@unittest.skipUnless(os.name == "posix" and _compiler() and shutil.which("pkg-config") and
                     subprocess.run(["pkg-config", "--exists", "sdl3"]).returncode == 0, "no SDL3 to build with")
class Gpu3dPixelsTest(unittest.TestCase):
    def test_made_up_frames_are_identical(self):
        flags = subprocess.run(["pkg-config", "--cflags", "--libs", "sdl3"], capture_output=True, text=True).stdout.split()
        with tempfile.TemporaryDirectory() as tmp:
            exe = Path(tmp) / "gpu3d_compare"
            sources = [SRC / f"{n}.cpp" for n in ("gpu3d", "gpu2d", "art2d", "traced_letter", "word_picture", "gpu3d_native", "frame_dump", "pool")]
            sources.append(ROOT / "tools" / "tests" / "cpp" / "no_control_words.cpp")
            build = subprocess.run(
                [_compiler(), "-std=c++20", "-O2", "-I", ROOT / "runtime" / "include", "-I", SRC, *sources,
                 ROOT / "tools" / "gpu3d_compare" / "gpu3d_compare.cpp", *flags, "-pthread", "-o", exe],
                capture_output=True, text=True)
            self.assertEqual(build.returncode, 0, build.stderr)
            env = dict(os.environ, LD_LIBRARY_PATH=os.pathsep.join(
                [f[2:] for f in flags if f.startswith("-L")] + ["/usr/local/lib", os.environ.get("LD_LIBRARY_PATH", "")]))
            run = subprocess.run([exe, "--random", "30"], capture_output=True, text=True, timeout=600, env=env)
            if "no GPU device" in run.stderr:
                self.skipTest("no Vulkan driver")
            self.assertEqual(run.returncode, 0, run.stdout + run.stderr)
            self.assertIn("30 random frames: worst 0.0000 %", run.stdout)
            # With the soft shadows of scene_light.h, up to a color step (corners.comp.hlsl).
            run = subprocess.run([exe, "--random", "60", "--soft-corners"], capture_output=True, text=True, timeout=600, env=env)
            self.assertEqual(run.returncode, 0, run.stdout + run.stderr)
            self.assertIn("60 random frames: worst 0.0000 %", run.stdout)
            # Android's smaller shadow grid must keep the same CPU/compute contract.
            run = subprocess.run([exe, "--random", "60", "--soft-corners"], capture_output=True, text=True, timeout=600,
                                 env=dict(env, NTR_SOFT_CORNERS_PROFILE="performance"))
            self.assertEqual(run.returncode, 0, run.stdout + run.stderr)
            self.assertIn("60 random frames: worst 0.0000 %", run.stdout)



if __name__ == "__main__":
    unittest.main()
