"""Savestates are deterministic (roadmap 2.2): a state loaded and saved again is the same bytes, and the
same state loaded twice and played the same way gives the same state.

Savestates feed rewind (deltas between captures), the goal replays and the tests, which compare states
byte for byte. Two checks, on the route of test_ie2_rewind.py (the name chosen, "Ce jeu est une œuvre
de fiction…") at 3D resolution x4, the enlarged frame being part of the state:
  - roundtrip: NTR_STATE_VERIFY captures the state again right after the load and compares it with
    the file (log "[state] roundtrip identical"). The threads' contexts used to come out in the
    order of a hash map, which a load does not rebuild the same way (section THRD differed).
  - replay: the state is loaded in two fresh processes that play the same input for 300 frames
    and save; the two states hold the same machine (NTR_STATE_VERIFY logs its hash at each save:
    everything but the host stacks of the fibers, whose dead slots keep host addresses that change
    with each process, ASLR). It differs from the state loaded: the game did run.
Integration test, like test_ie2_newgame.py: skipped without build/cmake-rel-ie2fr/game/ie2(.exe) and
its ie2firestorm.pak. About 20 seconds.
"""
import os
import re
import shutil
import subprocess
import tempfile
import unittest
from pathlib import Path

from .test_ie2_newgame import EXE, GAME

ROUTE = "2400-2410:A;3100-3106:A;3500-3506:A;3600-3606:A;3700-3708:TOUCH@74,166"
SAVE_FRAME = 3845


@unittest.skipUnless(EXE.exists() and (GAME / "ie2firestorm.pak").exists(), f"{EXE} or its ie2firestorm.pak missing")
class SavestateRoundtripTest(unittest.TestCase):
    @classmethod
    def run_game(cls, data: Path, **env) -> str:
        e = dict(os.environ, NTR_HEADLESS="1", NTR_FAST="1", NTR_MUTE="1", NTR_3D_SCALE="4",
                 NTR_DATA_DIR=str(data), NTR_SAVE=str(data / "t.sav"), **{k: str(v) for k, v in env.items()})
        e.pop("NTR_MODS", None)
        r = subprocess.run([str(EXE)], cwd=GAME, env=e, capture_output=True, text=True, errors="replace", timeout=600)
        return r.stdout + r.stderr

    @classmethod
    def setUpClass(cls):
        cls.tmp = tempfile.TemporaryDirectory()
        cls.base = Path(cls.tmp.name) / "base"
        cls.base.mkdir()
        cls.out = cls.run_game(cls.base, NTR_INPUT=ROUTE, NTR_STATE_SAVE=SAVE_FRAME, NTR_EXIT_FRAME=SAVE_FRAME + 2)

    @classmethod
    def tearDownClass(cls):
        cls.tmp.cleanup()

    def copy(self, name: str) -> Path:
        data = Path(self.tmp.name) / name
        shutil.copytree(self.base, data)
        return data

    def test_load_then_save_is_the_same_bytes(self):
        self.assertIn("slot 1 saved", self.out, self.out[-2000:])
        out = self.run_game(self.copy("verify"), NTR_STATE_LOAD=10, NTR_STATE_VERIFY=1, NTR_EXIT_FRAME=12)
        self.assertIn("slot 1 loaded", out, out[-2000:])
        self.assertIn("[state] roundtrip identical", out, out[-2000:])
        self.assertNotIn("[state] roundtrip:", out)

    def test_same_state_same_input_same_result(self):
        self.assertIn("slot 1 saved", self.out, self.out[-2000:])
        hashes = []
        for name in ("replay-a", "replay-b"):
            out = self.run_game(self.copy(name), NTR_STATE_LOAD=10, NTR_STATE_SAVE=310, NTR_EXIT_FRAME=312,
                                NTR_STATE_VERIFY=1, NTR_INPUT="100-106:A;200-260:DOWN")
            self.assertIn("slot 1 loaded", out, out[-2000:])
            found = re.findall(r"\[state\] machine hash ([0-9a-f]{16})", out)
            self.assertEqual(len(found), 1, out[-2000:])
            hashes.append(found[0])
        self.assertEqual(hashes[0], hashes[1], "two replays of the same state differ")
        loaded = self.run_game(self.copy("resave"), NTR_STATE_LOAD=10, NTR_STATE_SAVE=11, NTR_EXIT_FRAME=12,
                               NTR_STATE_VERIFY=1)
        self.assertNotIn(hashes[0], loaded, "the game did not run after the load")

if __name__ == "__main__":
    unittest.main()
