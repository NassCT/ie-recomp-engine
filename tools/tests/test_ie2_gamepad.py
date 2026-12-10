"""The gamepad in IE2's window (roadmap 1.2.c, 2.4.a).

There is no gamepad on the test machines, so the game makes one with SDL (NTR_VIRTUAL_PAD,
runtime/src/host.cpp): a virtual gamepad plugged in when the window opens. Its buttons go the
way of a real gamepad's: SDL's "gamepad added" event, the bindings of ie2firestorm.ini [gamepad] (by
default A = east, the right button, as on the DS), the same update_actions as the keyboard.
The start of the game is played with it, as test_ie2_keyboard.py does with keys: east on the
title screen (frame 2 400), east on "Choisissez un nom…" (3 100), east on the name's keyboard
writes "1" (3 500), the right of the cross moves to "2" (3 550) and east writes it (3 600). The
name field must show what a run without a window shows with the same buttons sent by NTR_INPUT.
The gamepad says it is a PlayStation 4 one: SDL must see that type (the button icons, 2.4.a).
Changed buttons: with A = south in the settings, the same presses on south write the same name.
Needs Xvfb (Linux), or is skipped. Integration test: skipped without
build/cmake-rel-ie2fr/game/ie2(.exe) and its ie2firestorm.pak. About two minutes and a half.
"""
import shutil
import sys
import tempfile
import unittest
from pathlib import Path

from .test_ie2_mouse import EXE, GAME, headless_field, name_field, play_in_window

# (frame, DS button in NTR_INPUT, gamepad button of ie2firestorm.ini's default [gamepad])
PRESSES = [(2400, "A", "east"), (3100, "A", "east"), (3500, "A", "east"), (3550, "RIGHT", "dpright"),
           (3600, "A", "east")]
XVFB = sys.platform == "linux" and shutil.which("Xvfb")


def pad(kind: str, presses) -> str:
    return kind + "," + ";".join(f"{f}-{f + 9}:{b}" for f, b in presses)


@unittest.skipUnless(EXE.exists() and (GAME / "ie2firestorm.pak").exists(), f"{EXE} or its ie2firestorm.pak missing")
@unittest.skipUnless(XVFB, "needs Linux and Xvfb")
class Ie2GamepadTest(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.tmp = tempfile.TemporaryDirectory()
        tmp = Path(cls.tmp.name)
        cls.reference = headless_field(tmp, "keys", ";".join(f"{f}-{f + 9}:{b}" for f, b, _ in PRESSES))
        cls.log = []
        cls.code, _, cls.window = play_in_window(
            tmp, "", [], extra_env={"NTR_VIRTUAL_PAD": pad("ps4", [(f, b) for f, _, b in PRESSES])}, log=cls.log)
        # Changed buttons: A on south; east is pressed too, between the presses, and does nothing.
        changed = [(f, "south" if b == "east" else b) for f, _, b in PRESSES] + [(3525, "east"), (3575, "east")]
        cls.changed_log = []
        cls.changed_code, _, cls.changed_window = play_in_window(
            tmp, "", [], "[gamepad]\nA = south\n", {"NTR_VIRTUAL_PAD": pad("xboxone", changed)}, cls.changed_log)

    @classmethod
    def tearDownClass(cls):
        cls.tmp.cleanup()

    def test_the_gamepad_is_plugged_in(self):
        self.assertEqual(self.code, 0)
        found = [line for line in self.log if line.startswith("[host] gamepad:")]
        self.assertTrue(found, "".join(self.log[-20:]))
        self.assertIn("(ps4)", found[0])
        self.assertTrue(any("(xboxone)" in line for line in self.changed_log if line.startswith("[host] gamepad:")))

    def test_the_buttons_are_the_ds_buttons(self):
        self.assertIsNotNone(self.window, "no picture of the window")
        self.assertEqual(name_field(self.window[2], 2), self.reference)

    def test_changed_buttons(self):
        self.assertEqual(self.changed_code, 0)
        self.assertIsNotNone(self.changed_window, "no picture of the window")
        self.assertEqual(name_field(self.changed_window[2], 2), self.reference)


if __name__ == "__main__":
    unittest.main()
