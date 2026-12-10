"""The pause menu (runtime/ui/ui.cpp): every page opens and draws something of its own.

NTR_MENU_SHOT opens the menu over the title screen and saves it as a PNG; NTR_UI_PAGE picks the
page (states-load and states-delete: the Savestates page with the confirmation of loading or
erasing slot 1, saved at frame 250 by NTR_STATE_SAVE); NTR_UI_SCROLL scrolls it (the touch screen
section of the gamepad's controls). Checked: each page is written, differs from the others, and
the window is not left empty.
Then, in a window on Xvfb, with xdotool's keys: Esc opens the menu on the confirmation, Enter
confirms (the default button), and the slot is loaded, or erased with its picture.
Integration test: skipped without build/cmake-rel-ie2fr/game/ie2(.exe), its ie2firestorm.pak or
SDL's offscreen video driver (Xvfb and xdotool for the second part). About ten seconds a page.
"""
import os
import re
import subprocess
import tempfile
import unittest
from pathlib import Path

from .test_ie2_mouse import WINDOW_TOOLS, play_in_window
from .test_ie2_newgame import EXE, GAME

PAGES = ["states", "states-load", "states-delete", "achievements", "display", "sound", "controls",
         "controls-gamepad", "controls-gamepad@50", "general", "mods"]


@unittest.skipUnless(EXE.exists() and (GAME / "ie2firestorm.pak").exists(), f"{EXE} or its ie2firestorm.pak missing")
class PauseMenuTest(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.tmp = tempfile.TemporaryDirectory()
        tmp = Path(cls.tmp.name)
        cls.shots = {}
        for page in PAGES:
            out = tmp / f"{page}.png"
            name, _, scroll = page.partition("@")
            env = dict(os.environ, SDL_VIDEO_DRIVER="offscreen", NTR_FAST="1", NTR_MUTE="1", NTR_DATA_DIR=str(tmp),
                       NTR_CONFIG=str(tmp / "test.ini"), NTR_UI_PAGE=name, NTR_MENU_SHOT=f"300:{out}",
                       NTR_STATE_SAVE="250")
            if scroll:
                env["NTR_UI_SCROLL"] = scroll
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


@unittest.skipUnless(EXE.exists() and (GAME / "ie2firestorm.pak").exists(), f"{EXE} or its ie2firestorm.pak missing")
@unittest.skipUnless(WINDOW_TOOLS, "needs Linux, Xvfb and xdotool")
class PauseMenuConfirmTest(unittest.TestCase):
    """Loading and erasing a savestate from the menu, each after its confirmation."""

    def confirm(self, page: str, close: bool) -> tuple[list, Path]:
        tmp = Path(self.enterContext(tempfile.TemporaryDirectory()))
        log = []
        # Esc at frame 400 opens the menu (on the confirmation, NTR_UI_PAGE); Enter confirms it,
        # then, with `close`, Esc resumes (erasing keeps the menu open; loading closes it).
        def keys(window):
            press = lambda key: ["keydown", key, "sleep", "0.15", "keyup", key, "sleep", "1.5"]
            # Right shows the menu's focus (on the confirmation's own button, the rightmost one).
            return ["windowfocus", "--sync", window, *press("Escape"), *press("Right"), *press("Return"),
                    *(press("Escape") if close else [])]
        code, done, _ = play_in_window(tmp, "", [(400, keys)], extra_env={
            "NTR_STATE_SAVE": "250", "NTR_UI_PAGE": page, "NTR_DATA_DIR": str(tmp), "NTR_EXIT_FRAME": "700"}, log=log)
        self.assertEqual(code, 0, "".join(log[-20:]))
        self.assertTrue(done, "".join(log[-20:]))
        return log, tmp / "savestates"

    def test_load_after_confirmation(self):
        log, states = self.confirm("states-load", False)
        self.assertTrue(any("[state] slot 1 saved" in line for line in log), "".join(log[-20:]))
        self.assertTrue(any("[state] slot 1 loaded" in line for line in log), "".join(log[-20:]))
        self.assertTrue(list(states.glob("*-slot1.state")))

    def test_erase_after_confirmation(self):
        log, states = self.confirm("states-delete", True)
        self.assertTrue(any("[state] slot 1 saved" in line for line in log), "".join(log[-20:]))
        self.assertTrue(any("[state] slot 1 deleted" in line for line in log), "".join(log[-20:]))
        self.assertFalse([p.name for p in states.glob("*slot1*")])
        self.assertFalse(any(re.search(r"slot 1 loaded", line) for line in log))


if __name__ == "__main__":
    unittest.main()
