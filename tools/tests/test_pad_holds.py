"""What a gamepad holds (runtime/src/pad_holds.h, roadmap 2.4): View + Menu open the pause menu without reaching
the game, and the button that closed a menu does not go through to it."""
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
class PadHoldsTest(unittest.TestCase):
    def test_holds(self):
        with tempfile.TemporaryDirectory() as tmp:
            exe = Path(tmp) / ("pad_holds_test.exe" if os.name == "nt" else "pad_holds_test")
            build = subprocess.run(
                [_compiler(), "-std=c++20", "-O2", "-Wall", "-Wextra", "-Werror", "-I", ROOT / "runtime" / "src",
                 ROOT / "tools" / "tests" / "cpp" / "pad_holds_test.cpp", "-o", exe],
                capture_output=True, text=True)
            self.assertEqual(build.returncode, 0, build.stderr)
            run = subprocess.run([exe], capture_output=True, text=True, timeout=120)
            self.assertEqual(run.returncode, 0, run.stdout + run.stderr)
            self.assertIn("ok", run.stdout)


if __name__ == "__main__":
    unittest.main()
