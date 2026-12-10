"""Fast forward in IE2 (roadmap 2.6.a).

Fast forward only changes the pace of a window (game.fast_forward_speed, 4 by default): the
game must play the same frames, just faster. Two runs of the start of the game (the intro
video, 900 frames) in a window, without sound: one at normal speed (15 seconds), one with fast
forward held all along by NTR_FAST_FORWARD (about 4 seconds). Both must give the same picture
at the end, and the second must take well under the time of the first. The 3D is drawn at 1x in
both (fast forward draws it at 1x anyway), so that the two pictures have the same size.
It needs a window: on Linux without a display it runs under xvfb-run, or is skipped. Integration
test, like test_ie2_newgame.py: skipped without build/cmake-rel-ie2fr/game/ie2(.exe) and its
ie2firestorm.pak. About 20 seconds.
"""
import os
import shutil
import subprocess
import sys
import tempfile
import time
import unittest
from pathlib import Path

from .test_ie2_newgame import EXE, GAME, read_bmp

FRAMES = 900


def window_prefix():
    """The command prefix that gives the game a window, or None."""
    if sys.platform != "linux" or os.environ.get("DISPLAY") or os.environ.get("WAYLAND_DISPLAY"):
        return []
    xvfb = shutil.which("xvfb-run")
    return [xvfb, "-a"] if xvfb else None


@unittest.skipUnless(EXE.exists() and (GAME / "ie2firestorm.pak").exists(), f"{EXE} or its ie2firestorm.pak missing")
class Ie2FastForwardTest(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.prefix = window_prefix()
        if cls.prefix is None:
            raise unittest.SkipTest("no display and no xvfb-run")
        cls.tmp = tempfile.TemporaryDirectory()
        cls.runs = {name: cls.play(name, extra) for name, extra in
                    (("normal", {}), ("fast", {"NTR_FAST_FORWARD": f"1-{FRAMES}"}))}

    @classmethod
    def play(cls, name, extra):
        tmp = Path(cls.tmp.name)
        env = dict(os.environ, NTR_MUTE="1", NTR_3D_SCALE="1", NTR_EXIT_FRAME=str(FRAMES), NTR_SCREENSHOT_FRAMES=str(FRAMES),
                   NTR_SCREENSHOT=str(tmp / f"{name}.bmp"), NTR_SAVE=str(tmp / f"{name}.sav"), **extra)
        for key in ("NTR_HEADLESS", "NTR_FAST"):
            env.pop(key, None)
        start = time.monotonic()
        run = subprocess.run(cls.prefix + [str(EXE)], capture_output=True, text=True, encoding="utf-8",
                             errors="replace", env=env, timeout=300, cwd=GAME)
        seconds = time.monotonic() - start
        shot = tmp / f"{name}.bmp"
        return run.returncode, run.stdout + run.stderr, seconds, read_bmp(shot)[2] if shot.exists() else None

    @classmethod
    def tearDownClass(cls):
        cls.tmp.cleanup()

    def test_both_end(self):
        for name, (code, out, _, _) in self.runs.items():
            self.assertEqual(code, 0, f"{name}: {out[-2000:]}")
            self.assertIn(f"exit at frame {FRAMES}", out, name)

    def test_same_picture(self):
        normal, fast = self.runs["normal"][3], self.runs["fast"][3]
        self.assertIsNotNone(normal)
        self.assertTrue(fast == normal, "fast forward changed what the game does")

    def test_faster(self):
        normal, fast = self.runs["normal"][2], self.runs["fast"][2]
        self.assertGreater(normal, FRAMES / 60 * 0.9, "the normal run was not paced: no window?")
        self.assertLess(fast, normal * 0.5, f"normal {normal:.1f} s, fast forward {fast:.1f} s")


if __name__ == "__main__":
    unittest.main()
