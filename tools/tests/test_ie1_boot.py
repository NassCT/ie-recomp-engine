"""Inazuma Eleven 1 (config/ie1) boots: the intro video plays (Mobiclip decoder of overlay 88),
a touch skips it to the title screen, "Nouvelle partie" opens the save file's name keyboard.

  600         the intro video, overlay 88 loaded
  1000        touch: the video stops, the title screen (overlay 3)
  1600        title screen: "Nouvelle partie" on the bottom screen
  1700        touch "Nouvelle partie": "Choisissez un nom pour votre fichier de sauvegarde."
  1850        A: the keyboard ("Saisissez un nom.")

Integration test: skipped without build/cmake-rel-ie1/game/ie1(.exe) and its ie1.pak
(python tools/extract.py --game ie1 <dump>, then python tools/build.py --game ie1). A few
seconds.
"""

import os
import subprocess
import tempfile
import unittest
from pathlib import Path

from .test_ie2_newgame import colours, read_bmp

ROOT = Path(__file__).resolve().parents[2]
GAME = ROOT / "build" / "cmake-rel-ie1" / "game"
EXE = GAME / ("ie1.exe" if os.name == "nt" else "ie1")
VIDEO, TITLE, KEYBOARD, EXIT = 600, 1600, 2000, 2010


@unittest.skipUnless(EXE.exists() and (GAME / "ie1.pak").exists(), f"{EXE} or its ie1.pak missing")
class Ie1BootTest(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.tmp = tempfile.TemporaryDirectory()
        tmp = Path(cls.tmp.name)
        env = dict(os.environ, NTR_HEADLESS="1", NTR_FAST="1", NTR_MUTE="1", NTR_EXIT_FRAME=str(EXIT),
                   NTR_RTC="2026-12-08 01:00:00", NTR_SAVE=str(tmp / "test.sav"), NTR_DATA_DIR=str(tmp),
                   NTR_INPUT="1000-1004:TOUCH@128,96;1700-1704:TOUCH@128,98;1850-1852:A",
                   NTR_SCREENSHOT_FRAMES=f"{VIDEO},{TITLE},{KEYBOARD}",
                   NTR_SCREENSHOT=str(tmp / "shot-%d.bmp"))
        run = subprocess.run([str(EXE)], capture_output=True, text=True, encoding="utf-8",
                             errors="replace", env=env, timeout=300, cwd=GAME)
        cls.code, cls.out = run.returncode, run.stdout + run.stderr

    @classmethod
    def tearDownClass(cls):
        cls.tmp.cleanup()

    def shot(self, frame: int) -> tuple[list[bytes], list[bytes]]:
        """The top and bottom screens of a screenshot (256x192 each, stacked)."""
        width, height, rows = read_bmp(Path(self.tmp.name) / f"shot-{frame}.bmp")
        self.assertEqual((width, height), (256, 384))
        return rows[:192], rows[192:]

    def test_runs_to_the_exit_frame(self):
        self.assertEqual(self.code, 0, self.out[-2000:])
        self.assertNotIn("was not recompiled", self.out)

    def test_intro_video_plays(self):
        # The video is drawn on the bottom screen, the top one stays black.
        dumps = [line for line in self.out.splitlines() if "active overlays:" in line]
        self.assertIn(" 88", dumps[0], self.out[-2000:])
        top, bottom = self.shot(VIDEO)
        self.assertEqual(colours(top), 1)
        self.assertGreater(colours(bottom), 200)

    def test_title_screen(self):
        self.assertIn("[ovl] overlay 3 active", self.out)
        top, bottom = self.shot(TITLE)
        self.assertGreater(colours(top), 100)  # the logo
        self.assertGreater(colours(bottom), 20)

    def test_name_keyboard(self):
        title_bottom = self.shot(TITLE)[1]
        bottom = self.shot(KEYBOARD)[1]
        self.assertNotEqual(bottom, title_bottom)
        self.assertGreater(colours(bottom), 10)  # flat keys: fewer colours than the title


if __name__ == "__main__":
    unittest.main()
