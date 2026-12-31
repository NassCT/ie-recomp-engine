"""The 2D put together eight pixels at a time (runtime/src/line_layers.h) gives what one pixel at a time does."""
import os
import shutil
import subprocess
import tempfile
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
# On Windows, clang++ takes Visual Studio's headers, which want a newer one; the game is built with MinGW's.
COMPILERS = [c for c in (("g++",) if os.name == "nt" else ("clang++", "g++")) if shutil.which(c)]


@unittest.skipUnless(COMPILERS, "no C++ compiler")
class LineLayersTest(unittest.TestCase):
    def test_same_as_one_pixel_at_a_time(self):
        for compiler in COMPILERS:
            with self.subTest(compiler), tempfile.TemporaryDirectory() as tmp:
                exe = Path(tmp) / ("line_layers.exe" if os.name == "nt" else "line_layers")
                build = subprocess.run([compiler, "-std=c++20", "-O2", "-Wall", "-Wextra", "-Werror", "-I", ROOT / "runtime" / "src",
                                        ROOT / "tools" / "tests" / "cpp" / "line_layers_test.cpp", "-o", exe], capture_output=True, text=True)
                self.assertEqual(build.returncode, 0, build.stderr)
                run = subprocess.run([exe], capture_output=True, text=True, timeout=120)
                self.assertEqual(run.returncode, 0, run.stdout + run.stderr)


if __name__ == "__main__":
    unittest.main()
