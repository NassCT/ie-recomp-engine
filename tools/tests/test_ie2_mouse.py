"""The mouse is the stylus in IE2's window (roadmap 1.2.d).

The game runs in a real window (on Linux without a display: its own Xvfb), and xdotool clicks
in it like a player: a left click is a touch of the bottom screen. The route is the start of
test_ie2_newgame.py, up to the keyboard of the save file's name (frame 3 450). There, a click on
the "5" key (bottom screen 98,71) must write "5" in the name field, exactly as a touch sent by
NTR_INPUT does in a run without a window (the reference). The window is opened with the two
screens stacked at 2x (512x768), so the bottom screen point (x, y) is the window pixel
(2x, 384 + 2y). The click waits for the frame number printed by NTR_PEEK, so it falls on the
keyboard whatever the speed of the machine.
Needs Xvfb and xdotool (Linux), or is skipped. Integration test, like test_ie2_newgame.py: skipped
without build/cmake-rel-ie2fr/game/ie2(.exe) and its ie2firestorm.pak. About 70 seconds (the window
runs at the DS speed).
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

from .test_ie2_newgame import EXE, GAME, read_bmp

ROUTE = "2400-2410:A;3100-3106:A"  # the title screen, then "Choisissez un nom…" opens the keyboard
KEY = (98, 71)                      # the "5" key of the keyboard, on the bottom screen
CLICK, SHOT = 3500, 3700            # the frame of the click (or of the touch), the frame compared
FIELD = (80, 32, 96, 46)            # the name field's first letter, on the bottom screen


def name_field(rows, scale: int) -> list:
    """The pixels of the name field's first letter, one in `scale` (the window is at 2x)."""
    x0, y0, x1, y1 = FIELD
    top = 192 * scale  # the bottom screen starts under the top one
    return [rows[top + y * scale][3 * x * scale: 3 * x * scale + 3] for y in range(y0, y1) for x in range(x0, x1)]


WINDOW_TOOLS = sys.platform == "linux" and shutil.which("Xvfb") and shutil.which("xdotool")


def base_env(last: int) -> dict:
    env = dict(os.environ, NTR_MUTE="1", NTR_3D_SCALE="1", NTR_EXIT_FRAME=str(last + 10))
    for key in ("NTR_HEADLESS", "NTR_FAST", "NTR_INPUT", "WAYLAND_DISPLAY"):
        env.pop(key, None)
    return env


def headless_field(tmp: Path, name: str, route: str) -> list:
    """The name field at SHOT in a run without a window, with the input sent by NTR_INPUT."""
    env = dict(base_env(SHOT), NTR_HEADLESS="1", NTR_FAST="1", NTR_INPUT=route, NTR_SCREENSHOT_FRAMES=str(SHOT),
               NTR_SCREENSHOT=str(tmp / f"{name}%d.bmp"), NTR_SAVE=str(tmp / f"{name}.sav"))
    subprocess.run([str(EXE)], capture_output=True, env=env, timeout=600, cwd=GAME)
    return name_field(read_bmp(tmp / f"{name}{SHOT}.bmp")[2], 1)


def play_in_window(tmp: Path, route: str, actions: list, settings: str = "", extra_env: dict | None = None,
                   log: list | None = None) -> tuple:
    """Plays in a window on its own X display (stacked screens at 2x, 512x768). actions:
    (frame, function(window id) -> xdotool arguments), run as soon as NTR_PEEK prints that frame.
    settings: more lines for the window's settings file (ie2firestorm.ini). extra_env: more environment
    variables for the game; log: a list that gets the game's output lines.
    Returns (exit code, the frames the actions were run at, the window's picture at SHOT or None)."""
    ini = tmp / "window.ini"
    ini.write_text("[video]\nwide_layout = false\nwindow_scale = 2\nfilter = nearest\nfullscreen = false\ninterface = original\nwidescreen = off\n"
                   + settings, encoding="utf-8")
    display = ":%d" % (90 + os.getpid() % 100)
    xvfb = subprocess.Popen(["Xvfb", display, "-screen", "0", "1024x1024x24"],
                            stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
    xenv = dict(os.environ, DISPLAY=display)
    done, window = [], None
    try:
        time.sleep(1)
        env = dict(base_env(SHOT), DISPLAY=display, NTR_CONFIG=str(ini), NTR_INPUT=route, NTR_PEEK="04000000:1",
                   NTR_WINDOW_SHOT=f"{SHOT}:{tmp / 'window.bmp'}", NTR_SAVE=str(tmp / "window.sav"), **(extra_env or {}))
        game = subprocess.Popen([str(EXE)], stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True,
                                encoding="utf-8", errors="replace", env=env, cwd=GAME)
        todo = sorted(actions, key=lambda a: a[0])
        for line in game.stdout:
            if log is not None and not line.startswith("[peek]"):
                log.append(line)
            m = re.match(r"\[peek\] frame (\d+)", line)
            if not m or not todo or int(m.group(1)) < todo[0][0]:
                continue
            if window is None:
                window = subprocess.run(["xdotool", "search", "--sync", "--pid", str(game.pid)], env=xenv,
                                        capture_output=True, text=True, timeout=30).stdout.split()[-1]
            subprocess.run(["xdotool", *todo.pop(0)[1](window)], env=xenv, timeout=30)
            done.append(int(m.group(1)))
        code = game.wait(timeout=120)
        game.stdout.close()
    finally:
        xvfb.terminate()
        xvfb.wait(timeout=30)
    shot = tmp / "window.bmp"
    return code, done, read_bmp(shot) if shot.exists() else None


def click(x: int, y: int):
    """A click of the left button on the bottom screen point (x, y): a touch."""
    return lambda window: ["mousemove", "--window", window, str(2 * x), str(384 + 2 * y),
                           "mousedown", "1", "sleep", "0.15", "mouseup", "1"]


@unittest.skipUnless(EXE.exists() and (GAME / "ie2firestorm.pak").exists(), f"{EXE} or its ie2firestorm.pak missing")
@unittest.skipUnless(WINDOW_TOOLS, "needs Linux, Xvfb and xdotool")
class Ie2MouseTest(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.tmp = tempfile.TemporaryDirectory()
        tmp = Path(cls.tmp.name)
        cls.touched = headless_field(tmp, "touch", f"{ROUTE};{CLICK}-{CLICK + 8}:TOUCH@{KEY[0]},{KEY[1]}")
        cls.untouched = headless_field(tmp, "none", ROUTE)
        cls.code, done, cls.window = play_in_window(tmp, ROUTE, [(CLICK, click(*KEY))])
        cls.clicked_at = done[0] if done else None

    @classmethod
    def tearDownClass(cls):
        cls.tmp.cleanup()

    def test_the_reference_touch_writes_a_letter(self):
        self.assertNotEqual(self.touched, self.untouched)

    def test_the_window_opens_and_ends(self):
        self.assertEqual(self.code, 0)
        self.assertIsNotNone(self.clicked_at, "the game never reached the keyboard")
        self.assertIsNotNone(self.window, "no picture of the window")
        self.assertEqual(self.window[:2], (512, 768), "the window is not the stacked 2x layout")

    def test_the_click_is_a_touch(self):
        self.assertEqual(name_field(self.window[2], 2), self.touched,
                         f"clicked at frame {self.clicked_at}: the name field does not show the letter")


if __name__ == "__main__":
    unittest.main()
