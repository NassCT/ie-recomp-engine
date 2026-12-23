"""3D polygons drawn like 2D sprites keep sharp pixels (roadmap 1.7.c-20, 1.7.c-21).

The characters on the field maps, the portraits and the text boxes are drawn by the game with the
3D engine, as textured quads facing the screen with one texel per native pixel. gpu3d.cpp tells
them apart (looks_like_sprite): texture smoothing (video.smooth_textures) leaves them alone, and
they stay out of the 3D mask the host's edge smoothing (SMAA) reads. Played to the first map (the
route of test_ie2_newgame.py, Andy's first words) with the 3D at 2x, with and without smoothing:
the text box, drawn in 3D, is the same pixel for pixel; the street behind it is smoothed.
Integration test: skipped without build/cmake-rel-ie2fr/game/ie2(.exe) and its ie2firestorm.pak.
Two runs of about a minute each.
"""
import os
import subprocess
import tempfile
import unittest
from pathlib import Path

from .test_ie2_newgame import EXE, GAME, read_bmp, route

FRAME = 18950
TEXT_BOX = (20, 650, 490, 750)  # inside Andy's text box, bottom screen (2x picture, screens stacked)
STREET = (300, 420, 500, 480)   # the street, above the characters


def region(rows: list[bytes], box: tuple) -> list[bytes]:
    x0, y0, x1, y1 = box
    return [row[x0 * 3:x1 * 3] for row in rows[y0:y1]]


@unittest.skipUnless(EXE.exists() and (GAME / "ie2firestorm.pak").exists(), f"{EXE} or its ie2firestorm.pak missing")
class Sprites3dTest(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.tmp = tempfile.TemporaryDirectory()
        cls.shots = {}
        for smooth in ("0", "1"):
            shot = Path(cls.tmp.name) / f"smooth{smooth}-%d.bmp"
            env = dict(os.environ, NTR_HEADLESS="1", NTR_FAST="1", NTR_MUTE="1", NTR_EXIT_FRAME=str(FRAME + 2),
                       NTR_INPUT=route(), NTR_3D_SCALE="2", NTR_SMOOTH_TEXTURES=smooth,
                       NTR_SCREENSHOT_FRAMES=str(FRAME), NTR_SCREENSHOT=str(shot),
                       NTR_SAVE=str(Path(cls.tmp.name) / f"smooth{smooth}.sav"))
            subprocess.run([str(EXE)], capture_output=True, env=env, timeout=900, cwd=GAME)
            path = Path(str(shot) % FRAME)
            cls.shots[smooth] = read_bmp(path) if path.exists() else None

    @classmethod
    def tearDownClass(cls):
        cls.tmp.cleanup()

    def test_sprites_stay_sharp_and_the_rest_is_smoothed(self):
        plain, smooth = self.shots["0"], self.shots["1"]
        self.assertIsNotNone(plain)
        self.assertIsNotNone(smooth)
        self.assertEqual(plain[:2], (512, 768))  # the 3D at 2x
        self.assertEqual(region(plain[2], TEXT_BOX), region(smooth[2], TEXT_BOX))
        self.assertNotEqual(region(plain[2], STREET), region(smooth[2], STREET))


if __name__ == "__main__":
    unittest.main()
