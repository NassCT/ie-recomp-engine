"""The slow fades of the games in smaller steps than the DS's 16 (runtime/src/slow_fade.h).

tools/tests/cpp/slow_fade_test.cpp: the light goes down and up evenly at each pace, to black and to white, and comes back
to the game's picture when a fade stops. Under a second; needs a C++20 compiler.
"""
import os
import subprocess
import tempfile
import unittest
from pathlib import Path

from .test_perf_warning import _compiler

ROOT = Path(__file__).resolve().parents[2]


@unittest.skipUnless(_compiler(), "no C++ compiler")
class SlowFadeTest(unittest.TestCase):
    def test_even_light(self):
        with tempfile.TemporaryDirectory() as tmp:
            exe = Path(tmp) / ("slow_fade_test.exe" if os.name == "nt" else "slow_fade_test")
            build = subprocess.run(
                [_compiler(), "-std=c++20", "-O2", "-Wall", "-Wextra", "-Werror", "-I", ROOT / "runtime" / "src",
                 ROOT / "tools" / "tests" / "cpp" / "slow_fade_test.cpp", "-o", exe],
                capture_output=True, text=True)
            self.assertEqual(build.returncode, 0, build.stderr)
            run = subprocess.run([exe], capture_output=True, text=True, timeout=60)
            self.assertEqual((run.returncode, run.stdout.strip()), (0, "ok"), run.stdout + run.stderr)


if __name__ == "__main__":
    unittest.main()
