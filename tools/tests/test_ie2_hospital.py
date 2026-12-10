"""IE2's anti-piracy passes, so the story goes on past the hospital (bug 1.7.c-1).

At every change of area the anti-piracy (ov015 0x0214F498, checks in ov097) runs four
checks. One of them (ov097 0x0217A19C) drives the card bus itself: command B7h at the chip's
capacity + 1000h, which a real card wraps to 1000h and answers with the data at 8000h. When
a check fails, the game calls 0x0214FA00, which leaks 4 to 7 KiB of the main heap (240 KiB) at
every change of area; in the hospital a 0x1A50-byte allocation fails and the bottom screen
stays black during the dialogue that follows the video.

Route, from a new game (frames shifted like in the scratch notes it was made from):
  0-19000      the new game route of test_ie2_newgame.py, up to the street
  19060-22500  A every 50 frames: the talk with Andy ends
  ...          city map, the river, the field, the scene with Axel, the hospital video
  ...-50300    A every 60 frames: the hospital dialogue
At 50 700 the dialogue still shows on the bottom screen, and the heap has room left.

Integration test, like test_ie2_newgame.py: skipped without build/cmake-rel-ie2fr/game/ie2(.exe)
and its ie2firestorm.pak. About three minutes: 51 000 frames.
"""

import os
import re
import subprocess
import tempfile
import unittest
from pathlib import Path

from .test_ie2_newgame import EXE, GAME, colours, read_bmp, route as newgame_route

DIALOGUE_FRAME, EXIT_FRAME = 50700, 51000
HEAP_SIZE = 245760


def a_every(first: int, last: int, step: int, shift: int) -> list[str]:
    return [f"{f + shift}-{f + shift + 6}:A" for f in range(first, last + 1, step)]


def route() -> str:
    steps = [newgame_route()]
    # The talk with Andy, the city map, the trip to the river.
    shift = 19000 - 2
    steps += a_every(60, 3500, 50, shift)
    steps += [f"{a + shift}-{b + shift}:{key}" for a, b, key in (
        (3700, 4300, "DOWN"), (4400, 4800, "LEFT"), (5100, 5106, "A"), (5500, 5508, "TOUCH@24,178"),
        (6000, 6006, "A"))]
    # Stairs, the field by the river, the scene.
    shift += 6700 - 2
    steps += [f"{a + shift}-{b + shift}:{key}" for a, b, key in (
        (60, 850, "RIGHT"), (900, 940, "LEFT"), (1000, 1700, "DOWN"), (1750, 2600, "RIGHT"),
        (2650, 2950, "DOWN"))]
    steps += a_every(3000, 11900, 60, shift)
    # Axel, the hospital video, the dialogue.
    shift += 12000 - 2
    steps += a_every(60, 12600, 60, shift)
    return ";".join(steps)


@unittest.skipUnless(EXE.exists() and (GAME / "ie2firestorm.pak").exists(), f"{EXE} or its ie2firestorm.pak missing")
class Ie2HospitalTest(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.tmp = tempfile.TemporaryDirectory()
        tmp = Path(cls.tmp.name)
        env = dict(os.environ, NTR_HEADLESS="1", NTR_FAST="1", NTR_MUTE="1",
                   NTR_EXIT_FRAME=str(EXIT_FRAME), NTR_INPUT=route(),
                   NTR_SCREENSHOT_FRAMES=str(DIALOGUE_FRAME), NTR_SCREENSHOT=str(tmp / "shot-%d.bmp"),
                   NTR_SAVE=str(tmp / "test.sav"))
        run = subprocess.run([str(EXE)], capture_output=True, text=True, encoding="utf-8",
                             errors="replace", env=env, timeout=1800, cwd=GAME)
        cls.code, cls.out = run.returncode, run.stdout + run.stderr

    @classmethod
    def tearDownClass(cls):
        cls.tmp.cleanup()

    def test_ends_without_unhandled_code(self):
        self.assertEqual(self.code, 0, self.out[-2000:])
        self.assertNotIn("unhandled at", self.out)
        self.assertIn(f"exit at frame {EXIT_FRAME}", self.out)

    def test_the_heap_keeps_room(self):
        # Measured on 2026-12-05: 152 960 bytes free with the fix, 4 480 without.
        heaps = re.findall(r"main arena heaps .*?#0\*? size (\d+) used \d+ free (\d+)", self.out)
        self.assertTrue(heaps, self.out[-2000:])
        size, free = map(int, heaps[-1])
        self.assertEqual(size, HEAP_SIZE)
        self.assertGreater(free, 100 * 1024)

    def test_the_dialogue_follows_the_video(self):
        path = Path(self.tmp.name) / f"shot-{DIALOGUE_FRAME}.bmp"
        self.assertTrue(path.exists(), self.out[-2000:])
        _, height, rows = read_bmp(path)
        bottom = rows[height // 2:]
        # The room in 3D and the dialogue box: thousands of colours. Black without the fix.
        self.assertGreater(colours(bottom), 500)
        black = sum(row.count(b"\x00\x00\x00") for row in bottom)
        self.assertLess(black, len(bottom) * len(bottom[0]) // 3 // 2)


if __name__ == "__main__":
    unittest.main()
