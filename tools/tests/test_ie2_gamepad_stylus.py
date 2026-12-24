"""The touch screen with a gamepad only (roadmap 2.4.a): the gamepad stylus plays a match.

A player without a mouse (Steam Deck, Big Picture) moves a cursor over the bottom screen with
the right stick and touches with a stick click ([gamepad] cursor_stick, touch, touch_tap;
runtime/src/host.cpp). The first match of test_ie2_match1.py is played with the scripted route
up to the keeper duel ("Tir adverse ! Que faire ?"), which waits for our touch on Arrêt
(bottom screen 55,175). There, the touch comes from a virtual gamepad (NTR_VIRTUAL_PAD) instead:
the right stick pushed left, then down, carries the cursor from the middle of the screen
(128,96) to Arrêt (cursor_speed = 1 without acceleration: one pixel a frame), and a right stick
click (touch_tap) touches there. The duel must take our command (0x021319C8, as in
test_ie2_match1.py), and the window must show the cursor over the bottom screen.
Settings checked without the game: the defaults of [gamepad] (touch, touch_tap, cursor_*).
Needs Xvfb (Linux), or the game part is skipped. Integration test: skipped without
build/cmake-rel-ie2fr/game/ie2(.exe) and its ie2firestorm.pak. About eight minutes: the route to
the duel runs in a window, unthrottled and in fast forward (one picture drawn in ten).
"""
import os
import re
import shutil
import subprocess
import sys
import tempfile
import time
import unittest
from pathlib import Path

from .test_ie2_match1 import DUEL_TOUCH as TOUCH, route as match_route
from .test_ie2_newgame import EXE, GAME, read_bmp

ROOT = Path(__file__).resolve().parents[2]
ARRET = (55, 175)
START = (128, 96)  # where the cursor starts
LEFT = START[0] - ARRET[0]   # frames of right stick left at one pixel a frame
DOWN = ARRET[1] - START[1]   # then frames of right stick down
MOVE = TOUCH - 250           # the cursor starts moving while the duel waits
SHOT = TOUCH + 2             # the window's picture: the cursor down on Arrêt
EXIT = TOUCH + 160
XVFB = sys.platform == "linux" and shutil.which("Xvfb")


def route() -> str:
    """test_ie2_match1's route up to the keeper duel, without the touch that answers it."""
    return ";".join(s for s in match_route().split(";") if int(s.split("-")[0]) < TOUCH)


def pad() -> str:
    left_end = MOVE + LEFT - 1
    down_end = left_end + DOWN
    assert down_end < TOUCH
    return f"xboxone,{MOVE}-{left_end}:rightx-;{left_end + 1}-{down_end}:righty+;{TOUCH}-{TOUCH + 2}:rightstick"


class GamepadStylusDefaultsTest(unittest.TestCase):
    def test_defaults(self):
        text = (ROOT / "runtime" / "src" / "config.cpp").read_text(encoding="utf-8")
        for lang in (text.split("kDefaultConfigFr")[0], text.split("kDefaultConfigFr")[1]):
            pad_section = lang.split("[gamepad]")[1].split("[mod_settings]")[0]
            for line in ("touch = leftstick", "touch_tap = rightstick", "cursor_stick = right",
                         "cursor_speed = 4", "cursor_acceleration = true"):
                self.assertIn("\n" + line + "\n", pad_section)
            keys = lang.split("[keyboard]")[1].split("[gamepad]")[0]
            self.assertIn("\ntouch =\n", keys)
            self.assertIn("\ntouch_tap =\n", keys)

    def test_the_stylus_inputs_are_not_ds_buttons(self):
        # Neither stick click is bound to anything else by default.
        text = (ROOT / "runtime" / "src" / "config.cpp").read_text(encoding="utf-8")
        section = text.split("[gamepad]")[1].split("[mod_settings]")[0]
        for line in section.splitlines():
            if "=" in line and not line.startswith(";") and not line.startswith("touch"):
                self.assertNotIn("stick", line.split("=")[1].replace("lefty", "").replace("leftx", ""), line)


@unittest.skipUnless(EXE.exists() and (GAME / "ie2firestorm.pak").exists(), f"{EXE} or its ie2firestorm.pak missing")
@unittest.skipUnless(XVFB, "needs Linux and Xvfb")
class Ie2GamepadStylusTest(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.tmp = tempfile.TemporaryDirectory()
        tmp = Path(cls.tmp.name)
        ini = tmp / "window.ini"
        ini.write_text("[video]\nlayout = stacked\nwindow_scale = 2\nfilter = nearest\nfullscreen = false\nwidescreen = off\n[game]\nfast_forward_speed = 10\n"
                       "[gamepad]\ncursor_speed = 1\ncursor_acceleration = false\n", encoding="utf-8")
        display = ":%d" % (90 + os.getpid() % 100)
        xvfb = subprocess.Popen(["Xvfb", display, "-screen", "0", "1024x1024x24"],
                                stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
        try:
            time.sleep(1)
            env = dict(os.environ, DISPLAY=display, NTR_FAST="1", NTR_MUTE="1", NTR_3D_SCALE="1",
                       NTR_CONFIG=str(ini), NTR_INTERFACE="original", NTR_DATA_DIR=str(tmp), NTR_SAVE=str(tmp / "test.sav"),
                       NTR_INPUT=route(), NTR_VIRTUAL_PAD=pad(), NTR_PEEK="021319C8:4",
                       NTR_EXIT_FRAME=str(EXIT), NTR_WINDOW_SHOT=f"{SHOT}:{tmp / 'window.bmp'}",
                       NTR_FAST_FORWARD=f"1-{MOVE - 1}")
            for key in ("NTR_HEADLESS", "WAYLAND_DISPLAY"):
                env.pop(key, None)
            run = subprocess.run([str(EXE)], capture_output=True, text=True, encoding="utf-8", errors="replace",
                                 env=env, timeout=5400, cwd=GAME)
        finally:
            xvfb.terminate()
            xvfb.wait(timeout=30)
        cls.code, cls.out = run.returncode, run.stdout + run.stderr
        cls.commands = {int(f): int(a1 + a0, 16) for f, a0, a1 in
                        re.findall(r"\[peek\] frame (\d+) 021319C8: (..) (..)", cls.out)}
        shot = tmp / "window.bmp"
        cls.window = read_bmp(shot) if shot.exists() else None

    @classmethod
    def tearDownClass(cls):
        cls.tmp.cleanup()

    def test_the_cursor_touches_arret(self):
        self.assertEqual(self.code, 0, self.out[-2000:])
        self.assertIn("[host] gamepad: NTR virtual gamepad (xboxone)", self.out)
        touches = re.findall(r"\[host\] gamepad touch at (\d+),(\d+) \(frame (\d+)\)", self.out)
        self.assertEqual([(int(x), int(y)) for x, y, _ in touches], [ARRET], self.out[-2000:])

    def test_the_duel_takes_the_gamepad_touch(self):
        self.assertEqual(self.commands.get(TOUCH - 10), 0, "the duel did not wait for us")
        after = [ours for frame, ours in self.commands.items() if TOUCH <= frame <= TOUCH + 150]
        self.assertTrue(any(after), "our command never set: the gamepad touch did not reach the game")

    def test_the_cursor_is_drawn(self):
        self.assertIsNotNone(self.window, "no picture of the window")
        width, height, rows = self.window
        self.assertEqual((width, height), (512, 768))
        # The cursor's ring is white around Arrêt (2x, under the 384 pixels of the top screen);
        # its middle is yellow while the stylus is down.
        x, y = 2 * ARRET[0] + 1, 384 + 2 * ARRET[1] + 1
        b, g, r = rows[y][3 * x: 3 * x + 3]
        self.assertTrue(r > 200 and g > 150 and b < 140, f"no yellow at the cursor: {(r, g, b)}")


if __name__ == "__main__":
    unittest.main()
