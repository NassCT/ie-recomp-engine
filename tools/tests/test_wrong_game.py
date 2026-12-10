"""The IE2 executable refuses a package of another game (here a synthetic BOEJ one).

Integration test: it runs build/cmake-rel-ie2fr/game/ie2.exe and is skipped when that
build does not exist (python tools/build.py --game ie2fr). Synthetic data only.
"""

import os
import subprocess
import tempfile
import unittest
from pathlib import Path

from ntr.pak import write_pak
from ntr.rom import Rom
from tests.test_ntr import make_rom

ROOT = Path(__file__).resolve().parents[2]
EXE = ROOT / "build" / "cmake-rel-ie2fr" / "game" / ("ie2.exe" if os.name == "nt" else "ie2")


@unittest.skipUnless(EXE.exists(), f"{EXE} not built")
class WrongGameTest(unittest.TestCase):
    def test_ie2_exe_refuses_ie3_package(self):
        with tempfile.TemporaryDirectory() as tmp:
            pak = Path(tmp) / "ie3.pak"
            write_pak(Rom(make_rom() + b"\xff" * 0x1000), "00" * 20, pak)  # game code BOEJ
            env = dict(os.environ, NTR_HEADLESS="1", NTR_FAST="1", NTR_MUTE="1", NTR_EXIT_FRAME="5")
            run = subprocess.run([str(EXE), str(pak)], capture_output=True, text=True,
                                 encoding="utf-8", errors="replace", env=env, timeout=60)
        out = run.stdout + run.stderr
        self.assertNotEqual(run.returncode, 0, out)
        self.assertIn("BOEJ", out)
        self.assertIn("Inazuma Eleven 2", out)
        self.assertNotIn("[boot]", out)  # refused before booting


if __name__ == "__main__":
    unittest.main()
