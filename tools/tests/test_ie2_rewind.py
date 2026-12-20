"""Rewind in IE2 (roadmap 2.6.a).

Holding the rewind key loads the state before, one step every frame: the game goes back in
time about 3 times as fast as it runs. NTR_REWIND holds it over a range of frames without a
window. The route is the start of test_ie2_newgame.py:
  3450       "Choisissez un nom pour votre fichier de sauvegarde" (the explanation)
  3500-3700  A, "1" on the keyboard, OK: the name is chosen
  3840       "Ce jeu est une œuvre de fiction…"
  3850-3950  rewind held: back to the explanation, the same image to the pixel as at 3450
  4050       A closes the explanation again: the game still takes input after the rewind
Integration test, like test_ie2_newgame.py: skipped without build/cmake-rel-ie2fr/game/ie2(.exe)
and its ie2firestorm.pak. About 15 seconds: 4 200 frames, once at native 3D size and once at x4.
"""
import os
import subprocess
import tempfile
import unittest
from pathlib import Path

from .test_ie2_newgame import EXE, GAME, read_bmp

BEFORE, AFTER_NAME, AFTER_REWIND, AFTER_INPUT = 3450, 3840, 3950, 4150
REWIND = (3850, 3950)
ROUTE = "2400-2410:A;3100-3106:A;3500-3506:A;3600-3606:A;3700-3708:TOUCH@74,166;4050-4056:A"


@unittest.skipUnless(EXE.exists() and (GAME / "ie2firestorm.pak").exists(), f"{EXE} or its ie2firestorm.pak missing")
class Ie2RewindTest(unittest.TestCase):
    SCALE = None  # 3D resolution (NTR_3D_SCALE); headless default: native

    @classmethod
    def setUpClass(cls):
        cls.tmp = tempfile.TemporaryDirectory()
        tmp = Path(cls.tmp.name)
        frames = (BEFORE, AFTER_NAME, AFTER_REWIND, AFTER_INPUT)
        env = dict(os.environ, NTR_HEADLESS="1", NTR_FAST="1", NTR_MUTE="1",
                   NTR_EXIT_FRAME=str(AFTER_INPUT + 50), NTR_INPUT=ROUTE,
                   NTR_REWIND=f"{REWIND[0]}-{REWIND[1]}",
                   NTR_SCREENSHOT_FRAMES=",".join(map(str, frames)),
                   NTR_SCREENSHOT=str(tmp / "shot%d.bmp"), NTR_SAVE=str(tmp / "test.sav"))
        if cls.SCALE:
            env["NTR_3D_SCALE"] = str(cls.SCALE)
        run = subprocess.run([str(EXE)], capture_output=True, text=True, encoding="utf-8",
                             errors="replace", env=env, timeout=600, cwd=GAME)
        cls.code, cls.out = run.returncode, run.stdout + run.stderr
        cls.shots = {f: read_bmp(tmp / f"shot{f}.bmp")[2] for f in frames if (tmp / f"shot{f}.bmp").exists()}

    @classmethod
    def tearDownClass(cls):
        cls.tmp.cleanup()

    def test_ends_without_unhandled_code(self):
        self.assertEqual(self.code, 0, self.out[-2000:])
        self.assertNotIn("unhandled at", self.out)
        self.assertIn(f"[rewind] held at frame {REWIND[0]}", self.out)
        self.assertIn(f"[rewind] released at frame {REWIND[1] + 1}", self.out)

    def test_goes_back_to_the_same_image(self):
        self.assertEqual(len(self.shots), 4, self.out[-2000:])
        self.assertNotEqual(self.shots[AFTER_NAME], self.shots[BEFORE])
        self.assertEqual(self.shots[AFTER_REWIND], self.shots[BEFORE])

    def test_input_after_the_rewind(self):
        self.assertNotEqual(self.shots[AFTER_INPUT], self.shots[BEFORE])


class Ie2RewindScaledTest(Ie2RewindTest):
    """The same at 3D x4: rewind states keep the list the 3D frame was drawn from, not the
    enlarged frame, and draw it again when loaded (gpu3d_state)."""
    SCALE = 4


if __name__ == "__main__":
    unittest.main()
