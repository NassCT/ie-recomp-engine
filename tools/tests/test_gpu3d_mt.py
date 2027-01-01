"""Multi-threaded horizontal scanline-band 3D rasterizer tests (roadmap 1.8.b) and DS render fixes.

Compiles and runs tools/tests/cpp/gpu3d_mt_test.cpp directly against runtime/src/gpu3d.cpp,
runtime/src/gpu2d.cpp, and runtime/src/pool.cpp:
- Verifies 100% bit-for-bit identical output (color, alpha, 3D sprite mask, 24-bit depth buffer,
  native copy, and composed 2D+3D ARGB8888 frame) between 1 thread and 3/4 threads across opaque
  triangles, translucent alpha-blending, shadow volumes, wireframes, fog, edge marking,
  anti-aliasing, 3D sprites, 4:3 / 16:10 / 16:9 widescreen, and scales x1 / x2 / x4.
- Verifies NTR_3D_THREADS env var (1, 4, and 0=auto) across independent processes yields the
  exact same pixel+depth hash.
- Verifies R-06 (1x 3D sprite mask), R-15 (stale big_lines cleared on native load), R-22 (Engine B
  1D bitmap sprite ignores bit 22), and R-24 (W-buffer DEPTH_TEST_EQUAL 0xFF tolerance).
- Prints single-thread vs 4-thread rasterization timings at 4x (1024x768).
"""
import os
import platform
import re
import shutil
import subprocess
import tempfile
import unittest
from unittest import mock
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]

MOCK_SDL3_H = """#pragma once
#include <cstddef>
#include <cstdint>
struct SDL_Surface { int w, h, pitch; void* pixels; };
struct SDL_IOStream {};
constexpr uint32_t SDL_PIXELFORMAT_RGBA32 = 1;
inline uint64_t SDL_GetTicksNS() { return 0; }
inline SDL_Surface* SDL_CreateSurface(int, int, uint32_t) { return nullptr; }
inline bool SDL_SavePNG(SDL_Surface*, const char*) { return false; }
inline void SDL_DestroySurface(SDL_Surface*) {}
inline SDL_IOStream* SDL_IOFromConstMem(const void*, size_t) { return nullptr; }
inline SDL_Surface* SDL_LoadPNG_IO(SDL_IOStream*, bool) { return nullptr; }
inline SDL_Surface* SDL_ConvertSurface(SDL_Surface*, uint32_t) { return nullptr; }
inline const char* SDL_GetError() { return ""; }
"""


def _compiler() -> str | None:
    for name in ("c++", "g++", "clang++"):
        if shutil.which(name):
            return name
    return None


@unittest.skipUnless(_compiler(), "no C++ compiler")
class Gpu3dMultiThreadTest(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        # Each picture is to be drawn here, also one that did not change (test_picture_kept asks otherwise).
        cls.enterClassContext(mock.patch.dict(os.environ, NTR_KEEP_3D="0"))
        cls.tmp = tempfile.TemporaryDirectory()
        tmp = Path(cls.tmp.name)
        mock_inc = tmp / "mock"
        (mock_inc / "SDL3").mkdir(parents=True)
        (mock_inc / "SDL3" / "SDL.h").write_text(MOCK_SDL3_H, encoding="utf-8")
        cls.exe = tmp / ("gpu3d_mt_test.exe" if os.name == "nt" else "gpu3d_mt_test")
        cls.build(cls.exe, tmp)

    @classmethod
    def build(cls, exe, tmp, *options):
        mock_inc, src = tmp / "mock", ROOT / "runtime" / "src"
        build = subprocess.run(
            [_compiler(), "-std=c++20", "-O2", "-ffp-contract=off", "-Wall", "-Wextra", "-Werror", *options,
             "-I", mock_inc, "-I", ROOT / "runtime" / "include", "-I", src,
             src / "gpu3d.cpp", src / "gpu2d.cpp",
             ROOT / "tools" / "tests" / "cpp" / "no_control_words.cpp", src / "art2d.cpp", src / "traced_letter.cpp",
                 src / "word_picture.cpp", src / "pool.cpp",
             ROOT / "tools" / "tests" / "cpp" / "gpu3d_mt_test.cpp",
             "-pthread", "-o", exe],
            capture_output=True, text=True)
        if build.returncode != 0:
            raise AssertionError(f"build failed:\n{build.stderr}")

    @classmethod
    def tearDownClass(cls):
        cls.tmp.cleanup()

    def test_bit_identical_and_regressions(self):
        run = subprocess.run([self.exe], capture_output=True, text=True, timeout=120)
        self.assertEqual(run.returncode, 0, run.stdout + run.stderr)
        self.assertIn("ok", run.stdout)
        self.assertIn("bench 4x", run.stdout)

    def test_small_picture_shared_as_on_a_phone(self):
        run = subprocess.run([self.exe], capture_output=True, text=True, timeout=120, env=dict(os.environ, NTR_3D_SHARE_SMALL="1"))
        self.assertEqual(run.returncode, 0, run.stdout + run.stderr)

    def test_small_picture_never_shared(self):
        run = subprocess.run([self.exe], capture_output=True, text=True, timeout=120, env=dict(os.environ, NTR_3D_SHARE_SMALL="0"))
        self.assertEqual(run.returncode, 0, run.stdout + run.stderr)

    def test_env_var_ntr_3d_threads_bit_identical(self):
        outputs = {}
        for val in ("1", "4", "0"):
            env = dict(os.environ, NTR_3D_THREADS=val)
            run = subprocess.run([self.exe, "--hash"], capture_output=True, text=True, env=env, timeout=60)
            self.assertEqual(run.returncode, 0, run.stdout + run.stderr)
            m = re.search(r"hash=([0-9a-f]{16}) bands=(\d+) pool=(\d+)", run.stdout)
            self.assertIsNotNone(m, run.stdout)
            outputs[val] = (m.group(1), int(m.group(2)), int(m.group(3)))
        self.assertEqual(outputs["1"][1], 1)
        self.assertEqual(outputs["1"][2], 1)
        self.assertEqual(outputs["4"][1], 4)
        self.assertEqual(outputs["4"][2], 4)
        self.assertGreaterEqual(outputs["0"][2], 1)
        self.assertLessEqual(outputs["0"][2], 4)
        # All three thread settings must produce the exact same pixel + depth + mask hash.
        self.assertEqual(outputs["1"][0], outputs["4"][0])
        self.assertEqual(outputs["1"][0], outputs["0"][0])

    @unittest.skipUnless(platform.machine().lower() in ("x86_64", "amd64", "aarch64", "arm64"), "no other lanes here")
    def test_four_pixels_at_once_or_not(self):
        """The processor's four lanes (SSE2, NEON) and the plain loop that other processors use draw the same."""
        plain = Path(self.tmp.name) / "gpu3d_plain"
        self.build(plain, Path(self.tmp.name), "-DNTR_PLAIN_FOUR")
        hashes = {re.search(r"hash=([0-9a-f]{16})", subprocess.run([exe, "--hash"], capture_output=True, text=True, timeout=60).stdout)[1]
                  for exe in (self.exe, plain)}
        self.assertEqual(len(hashes), 1)

    def test_picture_kept(self):
        """What is not drawn again because nothing changed is what would have been drawn."""
        checked = subprocess.run([self.exe, "--still"], capture_output=True, text=True, timeout=120, env=dict(os.environ, NTR_KEEP_3D="2"))
        kept = subprocess.run([self.exe, "--still"], capture_output=True, text=True, timeout=120, env=dict(os.environ, NTR_KEEP_3D="1"))
        drawn = subprocess.run([self.exe, "--still"], capture_output=True, text=True, timeout=120)
        for run in (checked, kept, drawn):
            self.assertEqual(run.returncode, 0, run.stdout + run.stderr)
            self.assertNotIn("not what is drawn", run.stdout + run.stderr)
        self.assertEqual(kept.stdout, drawn.stdout)
        self.assertEqual(checked.stdout, drawn.stdout)
        self.assertIn("kept 0", drawn.stderr)
        self.assertEqual(kept.stderr, checked.stderr)
        self.assertIn("kept 12", kept.stderr)  # each "again"


if __name__ == "__main__":
    unittest.main()
