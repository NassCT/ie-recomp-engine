"""No dark lines along the seams of the ground with anti-aliasing at 2x (roadmap 1.7.c).

IE2 draws its maps with anti-aliasing on (DISP3DCNT bit 4). Anti-aliasing blends a partly
covered edge pixel with what lay under it when it was drawn. Where two ground polygons share an
edge, the pixel centre gave each edge pixel to one polygon only, so the first one's edge pixels
kept the clear color under them: the 2D layers below showed through as thin grey-blue lines
along the triangles of the grass, the path and the pitch (the river pitch, early chapter 1,
"Entraînement aujourd'hui ! Direction la rivière !"), dotted at 1x and continuous at 2x and 4x.
gpu3d.cpp now also draws the pixels just outside an anti-aliased opaque polygon's outline over
another opaque polygon at the same depth, with the rest of the coverage.

The test plays the route of test_ie2_hospital.py down the stairs to the river pitch with the 3D
at 2x and counts the grey-blue pixels on a patch of grass and path without characters: about 55
(in native pixels) before the fix, about 15 after (texture pixels of that colour).

Integration test: skipped without build/cmake-rel-ie2fr/game/ie2(.exe) and its ie2firestorm.pak.
About three minutes: 28 700 frames.
"""
import os
import subprocess
import tempfile
import unittest
from pathlib import Path

from .test_ie2_hospital import a_every
from .test_ie2_newgame import EXE, GAME, read_bmp, route as newgame_route

FRAME = 28700
SCALE = 2
GROUND = (0, 70, 50, 128)  # native pixels of the bottom screen: grass and path, no character
MAX_SEAM_PIXELS = 30


def route() -> str:
    """test_ie2_hospital.py's route, up to the river pitch."""
    steps = [newgame_route()]
    shift = 19000 - 2
    steps += a_every(60, 3500, 50, shift)
    steps += [f"{a + shift}-{b + shift}:{key}" for a, b, key in (
        (3700, 4300, "DOWN"), (4400, 4800, "LEFT"), (5100, 5106, "A"), (5500, 5508, "TOUCH@24,178"),
        (6000, 6006, "A"))]
    shift += 6700 - 2
    steps += [f"{a + shift}-{b + shift}:{key}" for a, b, key in (
        (60, 850, "RIGHT"), (900, 940, "LEFT"), (1000, 1700, "DOWN"), (1750, 2600, "RIGHT"),
        (2650, 2950, "DOWN"))]
    return ";".join(steps)


def seam_pixels(width: int, height: int, rows: list[bytes]) -> float:
    """Grey-blue pixels in GROUND of the bottom screen, in native pixels. The ground there is
    yellow or green (little blue); the seams mixed it with the grey-blue below the 3D."""
    count = 0
    x0, y0, x1, y1 = (v * SCALE for v in GROUND)
    for y in range(y0, y1):
        row = rows[height // 2 + y]
        for x in range(x0, x1):
            b, g, r = row[x * 3: x * 3 + 3]  # BMP order
            if b >= 50 and b > 0.35 * max(r, g) and max(r, g) < 235:
                count += 1
    return count / (SCALE * SCALE)


@unittest.skipUnless(EXE.exists() and (GAME / "ie2firestorm.pak").exists(), f"{EXE} or its ie2firestorm.pak missing")
class GroundSeamsTest(unittest.TestCase):
    def test_no_lines_along_the_ground_seams(self):
        with tempfile.TemporaryDirectory() as tmp:
            shot = Path(tmp) / "shot-%d.bmp"
            env = dict(os.environ, NTR_HEADLESS="1", NTR_FAST="1", NTR_MUTE="1", NTR_MODS="", NTR_DATA_DIR=tmp,
                       NTR_3D_SCALE=str(SCALE), NTR_EXIT_FRAME=str(FRAME + 2), NTR_INPUT=route(),
                       NTR_SCREENSHOT_FRAMES=str(FRAME), NTR_SCREENSHOT=str(shot),
                       NTR_SAVE=str(Path(tmp) / "test.sav"))
            run = subprocess.run([str(EXE)], capture_output=True, text=True, errors="replace", env=env,
                                 timeout=1800, cwd=GAME)
            path = Path(str(shot) % FRAME)
            self.assertTrue(path.exists(), (run.stdout + run.stderr)[-2000:])
            width, height, rows = read_bmp(path)
        self.assertEqual((width, height), (256 * SCALE, 384 * SCALE))
        self.assertLess(seam_pixels(width, height, rows), MAX_SEAM_PIXELS)


if __name__ == "__main__":
    unittest.main()
