"""The hour and the weather (docs/graphics/SKY.md).

tools/tests/cpp/sky_test.cpp checks, on made-up pictures, the choice and the hours of the PC's clock, that the match seen
from above gets the snow and the night but its panels nothing, and that footprints come and go.
Needs a C++20 compiler.
"""
import os
import subprocess
import tempfile
import unittest
from pathlib import Path

try:
    from tests.test_frame_pacer import ROOT, _compiler
except ImportError:
    from test_frame_pacer import ROOT, _compiler


@unittest.skipUnless(_compiler(), "no C++ compiler")
class SkyTest(unittest.TestCase):
    def test_sky(self):
        with tempfile.TemporaryDirectory() as tmp:
            exe = Path(tmp) / ("sky_test.exe" if os.name == "nt" else "sky_test")
            build = subprocess.run(
                [_compiler(), "-std=c++20", "-O2", "-Wall", "-Wextra", "-Werror", "-I", ROOT / "runtime" / "src",
                 ROOT / "tools" / "tests" / "cpp" / "sky_test.cpp", "-o", exe],
                capture_output=True, text=True)
            self.assertEqual(build.returncode, 0, build.stderr)
            run = subprocess.run([exe], capture_output=True, text=True, timeout=120)
            self.assertEqual(run.returncode, 0, run.stdout + run.stderr)


if __name__ == "__main__":
    unittest.main()
