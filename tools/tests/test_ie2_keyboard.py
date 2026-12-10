"""The keyboard in IE2's window (roadmap 1.2.c).

Like test_ie2_mouse.py, the game runs in a real window on its own Xvfb, and xdotool presses real
keys of the default settings (ie2firestorm.ini [keyboard], keys by their place: the US layout of
Xvfb names them as the settings do): V is the DS's A button, D and Right its right arrow. The
whole start is played with the keyboard: V on the title screen (frame 2 400), V on "Choisissez un
nom…" (3 100), then on the name's keyboard V writes "1" (3 500), D moves to "2" (3 550) and V
writes it (3 600). The name field must show "12", as in a run without a window
where the same buttons are sent by NTR_INPUT (the reference). Each key is held 0.15 s (9 frames).
Changed keys (roadmap 2.4.b) in a file of an older version (no by_position, keys named as the layout
prints them): A = K and RIGHT = D. The game keeps them (by their place) and gives the other keys the
new defaults: pressing K and D must write the same name, and V, no longer A, must do nothing more.
The gamepad: test_ie2_gamepad.py, with a virtual gamepad made by SDL.
Needs Xvfb and xdotool (Linux), or is skipped. Integration test, like test_ie2_newgame.py: skipped
without build/cmake-rel-ie2fr/game/ie2(.exe) and its ie2firestorm.pak. About two minutes and a half.
"""
import tempfile
import unittest
from pathlib import Path

from .test_ie2_mouse import EXE, GAME, SHOT, WINDOW_TOOLS, headless_field, play_in_window

# (frame, DS button in NTR_INPUT, key of ie2firestorm.ini's default [keyboard] for xdotool)
PRESSES = [(2400, "A", "v"), (3100, "A", "v"), (3500, "A", "v"), (3550, "RIGHT", "d"), (3600, "A", "v")]


def press(key: str):
    return lambda window: ["windowfocus", "--sync", window, "keydown", key, "sleep", "0.15", "keyup", key]


@unittest.skipUnless(EXE.exists() and (GAME / "ie2firestorm.pak").exists(), f"{EXE} or its ie2firestorm.pak missing")
@unittest.skipUnless(WINDOW_TOOLS, "needs Linux, Xvfb and xdotool")
class Ie2KeyboardTest(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.tmp = tempfile.TemporaryDirectory()
        tmp = Path(cls.tmp.name)
        cls.reference = headless_field(tmp, "keys", ";".join(f"{f}-{f + 9}:{b}" for f, b, _ in PRESSES))
        cls.nothing = headless_field(tmp, "none", "2400-2409:A;3100-3109:A")
        cls.code, cls.pressed_at, cls.window = play_in_window(tmp, "", [(f, press(k)) for f, _, k in PRESSES])

    @classmethod
    def tearDownClass(cls):
        cls.tmp.cleanup()

    def test_the_reference_writes_a_name(self):
        self.assertNotEqual(self.reference, self.nothing)

    def test_the_window_opens_and_ends(self):
        self.assertEqual(self.code, 0)
        self.assertEqual(len(self.pressed_at), len(PRESSES), f"keys pressed at {self.pressed_at}")
        self.assertIsNotNone(self.window, "no picture of the window")

    def test_the_keys_are_the_buttons(self):
        from .test_ie2_mouse import name_field
        self.assertEqual(name_field(self.window[2], 2), self.reference,
                         f"keys pressed at frames {self.pressed_at}: the name is not the one of the reference")


@unittest.skipUnless(EXE.exists() and (GAME / "ie2firestorm.pak").exists(), f"{EXE} or its ie2firestorm.pak missing")
@unittest.skipUnless(WINDOW_TOOLS, "needs Linux, Xvfb and xdotool")
class Ie2ChangedKeysTest(unittest.TestCase):
    SETTINGS = "[keyboard]\nA = K\nRIGHT = D\n"
    NEW_KEYS = {"v": "k", "d": "d"}

    @classmethod
    def setUpClass(cls):
        cls.tmp = tempfile.TemporaryDirectory()
        tmp = Path(cls.tmp.name)
        cls.reference = headless_field(tmp, "keys", ";".join(f"{f}-{f + 9}:{b}" for f, b, _ in PRESSES))
        # The new keys, plus V between them: V is no longer a button.
        actions = [(f, press(cls.NEW_KEYS[k])) for f, _, k in PRESSES] + [(3525, press("v")), (3575, press("v"))]
        cls.code, cls.pressed_at, cls.window = play_in_window(tmp, "", actions, cls.SETTINGS)

    @classmethod
    def tearDownClass(cls):
        cls.tmp.cleanup()

    def test_the_new_keys_are_the_buttons(self):
        from .test_ie2_mouse import name_field
        self.assertEqual(self.code, 0)
        self.assertIsNotNone(self.window, "no picture of the window")
        self.assertEqual(name_field(self.window[2], 2), self.reference,
                         f"keys pressed at frames {self.pressed_at}: the name is not the one of the reference")


if __name__ == "__main__":
    unittest.main()
