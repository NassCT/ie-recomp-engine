"""A press shorter than a frame still reaches the game (runtime/src/quick_press.h, roadmap 1.8): a
touchpad's tap, or a key while the PC is slow. tools/tests/cpp/quick_press_test.cpp checks how long
it stays down, that a normal press ends with the key, opposite directions, and a counter that goes
back. Under a second; needs a C++20 compiler.
"""
import os
import shutil
import subprocess
import tempfile
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]


def _compiler() -> str | None:
    for name in ("c++", "g++", "clang++"):
        if shutil.which(name):
            return name
    return None


@unittest.skipUnless(_compiler(), "no C++ compiler")
class QuickPressTest(unittest.TestCase):
    def test_short_presses(self):
        with tempfile.TemporaryDirectory() as tmp:
            exe = Path(tmp) / ("quick_press_test.exe" if os.name == "nt" else "quick_press_test")
            build = subprocess.run(
                [_compiler(), "-std=c++20", "-O2", "-Wall", "-Wextra", "-Werror", "-I", ROOT / "runtime" / "src",
                 ROOT / "tools" / "tests" / "cpp" / "quick_press_test.cpp", "-o", exe],
                capture_output=True, text=True)
            self.assertEqual(build.returncode, 0, build.stderr)
            run = subprocess.run([exe], capture_output=True, text=True, timeout=120)
            self.assertEqual(run.returncode, 0, run.stdout + run.stderr)
            self.assertIn("ok", run.stdout)


if __name__ == "__main__":
    unittest.main()
