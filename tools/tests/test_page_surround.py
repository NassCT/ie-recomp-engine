"""What is around a 4:3 page of the game in a wide window (runtime/src/page_surround.h).

tools/tests/cpp/page_surround_test.cpp checks the places of the bands and the colours they take: the page's edges,
without the buttons that touch one. Under a second; needs a C++20 compiler.
"""
import os
import subprocess
import tempfile
import unittest
from pathlib import Path

from .test_perf_warning import _compiler

ROOT = Path(__file__).resolve().parents[2]


@unittest.skipUnless(_compiler(), "no C++ compiler")
class PageSurroundTest(unittest.TestCase):
    def test_bands_and_edges(self):
        with tempfile.TemporaryDirectory() as tmp:
            exe = Path(tmp) / ("page_surround_test.exe" if os.name == "nt" else "page_surround_test")
            build = subprocess.run(
                [_compiler(), "-std=c++20", "-O2", "-Wall", "-Wextra", "-Werror", "-I", ROOT / "runtime" / "src",
                 ROOT / "tools" / "tests" / "cpp" / "page_surround_test.cpp", "-o", exe],
                capture_output=True, text=True)
            self.assertEqual(build.returncode, 0, build.stderr)
            run = subprocess.run([exe], capture_output=True, text=True, timeout=60)
            self.assertEqual((run.returncode, run.stdout.strip()), (0, "ok"), run.stdout + run.stderr)


if __name__ == "__main__":
    unittest.main()
