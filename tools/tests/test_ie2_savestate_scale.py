"""Savestates at a 3D resolution above 1x (roadmap 1.8).

A state saved at 3D resolution 2 and loaded in a new run at the same resolution crashed the game
(heap damaged, "free(): invalid pointer" a few frames later): the 3D frame's sprite flags are not in
savestates, the frame loaded from the state already had the render size, so the render buffers
were not made again and drawing wrote past the native-size flags of the new run. The game test
saves at the title screen and loads in a new run at resolutions 2 and 4, and checks the game goes
on. Skipped without build/cmake-rel-ie2fr/game/ie2(.exe) and its ie2firestorm.pak.
"""
import os
import subprocess
import tempfile
import unittest
from pathlib import Path

from .test_ie2_newgame import EXE, GAME


@unittest.skipUnless(EXE.exists() and (GAME / "ie2firestorm.pak").exists(), "the IE2 build or ie2firestorm.pak is missing")
class SavestateScaleTest(unittest.TestCase):
    def run_game(self, data: Path, **env) -> subprocess.CompletedProcess:
        e = dict(os.environ, NTR_HEADLESS="1", NTR_FAST="1", NTR_MUTE="1", NTR_MODS="", NTR_DATA_DIR=str(data),
                 NTR_SAVE=str(data / "t.sav"), **{k: str(v) for k, v in env.items()})
        return subprocess.run([str(EXE)], cwd=GAME, env=e, capture_output=True, text=True, errors="replace",
                              timeout=600)

    def test_load_at_the_same_scale(self):
        for scale in (2, 4):
            with self.subTest(scale=scale), tempfile.TemporaryDirectory() as t:
                data = Path(t)
                r = self.run_game(data, NTR_3D_SCALE=scale, NTR_STATE_SAVE=400, NTR_EXIT_FRAME=410)
                self.assertIn("slot 1 saved", r.stdout + r.stderr)
                r = self.run_game(data, NTR_3D_SCALE=scale, NTR_STATE_LOAD=5, NTR_EXIT_FRAME=120,
                                  NTR_SCREENSHOT_FRAMES=110, NTR_SCREENSHOT=str(data / "shot-%d.bmp"))
                out = r.stdout + r.stderr
                self.assertIn("slot 1 loaded", out)
                self.assertNotIn("[fatal]", out)
                self.assertEqual(r.returncode, 0, out[-2000:])
                self.assertTrue((data / "shot-110.bmp").exists())


if __name__ == "__main__":
    unittest.main()
