"""The pause menu (runtime/ui/ui.cpp): every page opens and draws something of its own.

NTR_MENU_SHOT opens the menu over the title screen and saves it as a PNG; NTR_UI_PAGE picks the
page. Checked: each page is written, differs from the others, and the window is not left empty.
Integration test: skipped without build/cmake-rel-ie2fr/game/ie2(.exe), its ie2firestorm.pak or
SDL's offscreen video driver. About ten seconds a page.
"""
import os
import subprocess
import tempfile
import unittest
from pathlib import Path

from .test_ie2_newgame import EXE, GAME

PAGES = ["states", "achievements", "display", "sound", "controls", "controls-gamepad", "general", "mods"]


@unittest.skipUnless(EXE.exists() and (GAME / "ie2firestorm.pak").exists(), f"{EXE} or its ie2firestorm.pak missing")
class PauseMenuTest(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.tmp = tempfile.TemporaryDirectory()
        tmp = Path(cls.tmp.name)
        cls.shots = {}
        for page in PAGES:
            out = tmp / f"{page}.png"
            env = dict(os.environ, SDL_VIDEO_DRIVER="offscreen", NTR_FAST="1", NTR_MUTE="1", NTR_DATA_DIR=str(tmp),
                       NTR_CONFIG=str(tmp / "test.ini"), NTR_UI_PAGE=page, NTR_MENU_SHOT=f"300:{out}")
            subprocess.run([str(EXE)], capture_output=True, env=env, timeout=300, cwd=GAME)
            cls.shots[page] = out.read_bytes() if out.exists() else b""

    @classmethod
    def tearDownClass(cls):
        cls.tmp.cleanup()

    def test_every_page_is_drawn(self):
        for page, data in self.shots.items():
            self.assertTrue(data.startswith(b"\x89PNG"), f"{page}: no picture")
            self.assertGreater(len(data), 20000, f"{page}: nearly empty")

    def test_pages_differ(self):
        seen = {}
        for page, data in self.shots.items():
            self.assertNotIn(data, seen, f"{page} looks like {seen.get(data)}")
            seen[data] = page


if __name__ == "__main__":
    unittest.main()
