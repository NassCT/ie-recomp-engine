"""Screen layouts in IE2's window: the picture in picture of the wide layout (roadmap 2.5.b).

The route of test_ie2_mouse.py up to the keyboard of the save file's name, in a window (its own
Xvfb, 1024x1024: the 16:9 window is then 972x546) with layout = wide, the screens swapped (the
top one large) and the small bottom screen in the top-left corner at 40 % of the window's
height. A left click on the "5" key of the small screen must touch it exactly like NTR_INPUT
does without a window. Then the right button drags the small screen to the bottom-right
corner, where it snaps, and the mouse wheel over it makes it bigger: both are written to the
settings file. Another run: a double click (right button) on the small screen puts it back at
its default place and size (bottom-right, 30 %), also written to the settings file. Needs Xvfb
and xdotool (Linux), or is skipped; about two minutes.
"""
import tempfile
import unittest
from pathlib import Path

from .test_ie2_mouse import (CLICK, KEY, ROUTE, SHOT, WINDOW_TOOLS, headless_field, name_field, play_in_window)
from .test_ie2_newgame import EXE, GAME, read_bmp

WINDOW = (972, 546)  # 16:9 at 95 % of the 1024-pixel wide screen
SIZE = 0.4
SMALL_H = round(WINDOW[1] * SIZE)
SMALL_W = round(SMALL_H * 256 / 192)
PAD = round(min(WINDOW) * 0.015)
DRAG, WHEEL = CLICK + 60, CLICK + 120

SETTINGS = f"layout = wide\nswap_screens = true\npip_spot = top-left\npip_size = {int(SIZE * 100)}\n"


def on_small(x: int, y: int) -> tuple:
    """The window pixel of bottom screen point (x, y) in the small screen at the top left."""
    return PAD + (x * SMALL_W + SMALL_W // 2) // 256, PAD + (y * SMALL_H + SMALL_H // 2) // 192


def click_small(x: int, y: int):
    wx, wy = on_small(x, y)
    # Held half a second: on a busy machine a quicker click can fall between two frames.
    return lambda window: ["mousemove", "--window", window, str(wx), str(wy),
                           "mousedown", "1", "sleep", "0.5", "mouseup", "1"]


def drag_to_bottom_right(window):
    """Right button down in the small screen, moved near the bottom-right corner, released."""
    x0, y0 = PAD + 40, PAD + 40
    x1, y1 = WINDOW[0] - SMALL_W - 20 + 40, WINDOW[1] - SMALL_H - 25 + 40
    return ["mousemove", "--window", window, str(x0), str(y0), "mousedown", "3", "sleep", "0.2",
            "mousemove", "--window", window, str((x0 + x1) // 2), str((y0 + y1) // 2), "sleep", "0.2",
            "mousemove", "--window", window, str(x1), str(y1), "sleep", "0.2", "mouseup", "3"]


def wheel_up(window):
    """One notch of the wheel over the small screen, now at the bottom right."""
    return ["mousemove", "--window", window, str(WINDOW[0] - 60), str(WINDOW[1] - 60), "sleep", "0.2", "click", "4"]


@unittest.skipUnless(EXE.exists() and (GAME / "ie2firestorm.pak").exists(), f"{EXE} or its ie2firestorm.pak missing")
@unittest.skipUnless(WINDOW_TOOLS, "needs Linux, Xvfb and xdotool")
class Ie2PictureInPictureTest(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.tmp = tempfile.TemporaryDirectory()
        tmp = Path(cls.tmp.name)
        cls.touched = headless_field(tmp, "touch", f"{ROUTE};{CLICK}-{CLICK + 8}:TOUCH@{KEY[0]},{KEY[1]}")
        actions = [(CLICK, click_small(*KEY)), (DRAG, drag_to_bottom_right), (WHEEL, wheel_up)]
        env = {"NTR_SCREENSHOT_FRAMES": str(SHOT), "NTR_SCREENSHOT": str(tmp / "screens%d.bmp")}
        cls.code, cls.done, cls.window = play_in_window(tmp, ROUTE, actions, SETTINGS, env)
        screens = tmp / f"screens{SHOT}.bmp"
        cls.screens = read_bmp(screens) if screens.exists() else None
        cls.ini = (tmp / "window.ini").read_text(encoding="utf-8")

    @classmethod
    def tearDownClass(cls):
        cls.tmp.cleanup()

    def setting(self, key: str) -> str:
        for line in self.ini.splitlines():
            if line.split("=")[0].strip() == key:
                return line.split("=", 1)[1].strip()
        return ""

    def test_the_window_is_wide(self):
        self.assertEqual(self.code, 0)
        self.assertEqual(len(self.done), 3, "the game never reached the keyboard")
        self.assertIsNotNone(self.window, "no picture of the window")
        self.assertEqual(self.window[:2], WINDOW)

    def test_a_click_on_the_small_screen_is_a_touch(self):
        self.assertIsNotNone(self.screens, "no picture of the screens")
        self.assertEqual(name_field(self.screens[2], 1), self.touched,
                         "the click on the small bottom screen did not write the letter")

    def test_the_drag_snaps_and_is_saved(self):
        self.assertEqual(self.setting("pip_spot"), "bottom-right")

    def test_the_wheel_resizes_and_is_saved(self):
        self.assertEqual(self.setting("pip_size"), str(int(SIZE * 100) + 2))



def double_click_small(window):
    """Two quick right clicks in the small screen, at the top left."""
    return ["mousemove", "--window", window, str(PAD + 40), str(PAD + 40), "sleep", "0.2",
            "click", "--repeat", "2", "--delay", "80", "3"]


@unittest.skipUnless(EXE.exists() and (GAME / "ie2firestorm.pak").exists(), f"{EXE} or its ie2firestorm.pak missing")
@unittest.skipUnless(WINDOW_TOOLS, "needs Linux, Xvfb and xdotool")
class Ie2SmallScreenResetTest(unittest.TestCase):
    def test_a_double_click_puts_it_back(self):
        with tempfile.TemporaryDirectory() as name:
            tmp = Path(name)
            code, done, _ = play_in_window(tmp, ROUTE, [(CLICK, double_click_small)], SETTINGS)
            ini = (tmp / "window.ini").read_text(encoding="utf-8")
        self.assertEqual(code, 0)
        self.assertEqual(len(done), 1, "the game never reached the keyboard")
        values = dict(line.split("=", 1) for line in ini.splitlines() if "=" in line and not line.startswith(";"))
        values = {k.strip(): v.strip() for k, v in values.items()}
        self.assertEqual((values.get("pip_spot"), values.get("pip_size")), ("bottom-right", "30"))


if __name__ == "__main__":
    unittest.main()
