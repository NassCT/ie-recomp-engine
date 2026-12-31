"""The hour and the weather (docs/graphics/SKY.md).

tools/tests/cpp/sky_test.cpp checks, on made-up pictures, the choice and the hours of the PC's clock, that the match seen
from above gets the snow and the night but its panels nothing, and that footprints come and go.
tools/tests/cpp/weather_sound_test.cpp checks the rain, the wind and the thunder that are heard.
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
        self.run_cpp("sky_test")

    def test_sound(self):
        self.run_cpp("weather_sound_test")

    def run_cpp(self, name):
        with tempfile.TemporaryDirectory() as tmp:
            exe = Path(tmp) / (f"{name}.exe" if os.name == "nt" else name)
            build = subprocess.run(
                [_compiler(), "-std=c++20", "-O2", "-Wall", "-Wextra", "-Werror", "-I", ROOT / "runtime" / "src",
                 ROOT / "tools" / "tests" / "cpp" / f"{name}.cpp", "-o", exe],
                capture_output=True, text=True)
            self.assertEqual(build.returncode, 0, build.stderr)
            run = subprocess.run([exe], capture_output=True, text=True, timeout=120)
            self.assertEqual(run.returncode, 0, run.stdout + run.stderr)


if __name__ == "__main__":
    unittest.main()
