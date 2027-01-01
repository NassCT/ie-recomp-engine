"""The sides of the map to travel by in a wide window (runtime/src/map_sides.h).

tools/tests/cpp/map_sides_test.cpp checks that the map does not change but for its last columns, that it goes out of focus
little by little, that what the game draws over it is not covered, and how lit the sides are in a fade. Under a second; needs
a C++20 compiler.
"""
import os
import subprocess
import tempfile
import unittest
from pathlib import Path

from .test_perf_warning import _compiler

ROOT = Path(__file__).resolve().parents[2]


@unittest.skipUnless(_compiler(), "no C++ compiler")
class MapSidesTest(unittest.TestCase):
    def test_sides_and_light(self):
        with tempfile.TemporaryDirectory() as tmp:
            exe = Path(tmp) / ("map_sides_test.exe" if os.name == "nt" else "map_sides_test")
            build = subprocess.run(
                [_compiler(), "-std=c++20", "-O2", "-Wall", "-Wextra", "-Werror", "-I", ROOT / "runtime" / "src",
                 ROOT / "tools" / "tests" / "cpp" / "map_sides_test.cpp", "-o", exe],
                capture_output=True, text=True)
            self.assertEqual(build.returncode, 0, build.stderr)
            run = subprocess.run([exe], capture_output=True, text=True, timeout=60)
            self.assertEqual((run.returncode, run.stdout.strip()), (0, "ok"), run.stdout + run.stderr)


if __name__ == "__main__":
    unittest.main()
