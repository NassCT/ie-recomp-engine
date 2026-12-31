"""Left-handed mode uses the real DS config parser, no game or SDL."""
import shutil
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]


@unittest.skipUnless(shutil.which("c++") and sys.platform.startswith("linux"), "Linux C++ compiler required")
class TouchLeftConfigTest(unittest.TestCase):
    def test_default_and_trial_persistence(self):
        with tempfile.TemporaryDirectory() as folder:
            exe = Path(folder) / "touch-config"
            src = ROOT / "runtime/src"
            result = subprocess.run(
                ["c++", "-std=c++20", "-O1", "-Wall", "-Wextra", "-Werror",
                 "-ffunction-sections", "-Wl,--gc-sections",
                 '-DNTR_KNOWN_DUMPS_HEADER="known_dumps_ie2fr.h"', '-DNTR_GAME_HEADER="game_ie2fr.h"',
                 "-I", str(ROOT / "runtime/include"), "-I", str(src),
                 str(ROOT / "tools/tests/cpp/touch_left_config_test.cpp"), str(src / "config.cpp"),
                 str(src / "files.cpp"), "-o", str(exe)], capture_output=True, text=True)
            self.assertEqual(result.returncode, 0, result.stderr)
            result = subprocess.run([exe, folder], capture_output=True, text=True, timeout=30)
            self.assertEqual((result.returncode, result.stdout.strip()), (0,"ok"), result.stderr + result.stdout)


if __name__ == "__main__":
    unittest.main()
