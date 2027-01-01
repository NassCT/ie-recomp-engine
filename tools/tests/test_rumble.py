"""The vibrations of the gamepad in a match (runtime/src/rumble.h, roadmap 2.4): what is felt and when,
never for long."""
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
class RumbleTest(unittest.TestCase):
    def test_pulses(self):
        with tempfile.TemporaryDirectory() as tmp:
            exe = Path(tmp) / ("rumble_test.exe" if os.name == "nt" else "rumble_test")
            build = subprocess.run(
                [_compiler(), "-std=c++20", "-O2", "-Wall", "-Wextra", "-Werror", "-I", ROOT / "runtime" / "src", "-I", ROOT / "runtime" / "include",
                 ROOT / "tools" / "tests" / "cpp" / "rumble_test.cpp", "-o", exe],
                capture_output=True, text=True)
            self.assertEqual(build.returncode, 0, build.stderr)
            run = subprocess.run([exe], capture_output=True, text=True, timeout=120)
            self.assertEqual(run.returncode, 0, run.stdout + run.stderr)
            self.assertIn("ok", run.stdout)


if __name__ == "__main__":
    unittest.main()
