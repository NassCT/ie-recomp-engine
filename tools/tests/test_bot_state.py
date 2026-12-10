"""Bot mode savestates: "state save N" / "state load N" over the bot pipe (drive.py "ss N" /
"sl N") put the game back where it was saved.

On the title screen of Inazuma Eleven 1: save to slot 1, a screenshot, touch "Nouvelle partie"
(the name screen opens), load slot 1, a screenshot: the same image as the first one, and the
slot's file is in NTR_DATA_DIR/savestates.

Integration test: skipped without build/cmake-rel-ie1/game/ie1(.exe) and its ie1.pak. About ten
seconds.
"""

import sys
import tempfile
import unittest
from pathlib import Path

from .test_ie1_boot import EXE, GAME

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "bot"))
import drive  # noqa: E402


@unittest.skipUnless(EXE.exists() and (GAME / "ie1.pak").exists(), f"{EXE} or its ie1.pak missing")
class BotStateTest(unittest.TestCase):
    def test_load_returns_to_the_saved_frame(self):
        with tempfile.TemporaryDirectory() as tmp:
            g = drive.Game(str(EXE), tmp, f"{tmp}/test.sav", {"NTR_RTC": "2026-12-08 01:00:00"})
            try:
                for c in ("w 1000", "t 128 96 4 600", "ss 1", "shot saved", "t 128 98 4 150", "shot moved",
                          "sl 1", "shot loaded"):
                    self.assertNotEqual(g.run(c), "?", c)
            finally:
                g.run("quit")
                g.p.wait(timeout=30)
                g.log.close()
                g.inp.close()
            shots = {n: (Path(tmp) / "shots" / f"{n}.bmp").read_bytes() for n in ("saved", "moved", "loaded")}
            self.assertNotEqual(shots["saved"], shots["moved"], "the touch changed nothing")
            self.assertEqual(shots["saved"], shots["loaded"])
            self.assertTrue(list((Path(tmp) / "savestates").glob("*-slot1.state")))


if __name__ == "__main__":
    unittest.main()
