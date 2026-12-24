"""Frames in between: IE2's 3D shown at 60 frames a second (roadmap 3.4.b, prototype).

IE2 draws its 3D 30 times a second. With NTR_INTERPOLATE=1 the engine (runtime/src/gpu3d.cpp,
frame_between.h) draws the polygons of each 3D frame halfway from the one before and shows that
picture in between, one frame late, in the high-resolution picture (3D scale 2 here).

The route of test_ie2_newgame.py to the street walk (frames 18 200 to 18 206, the camera scrolls):
without the option the bottom screen changes every other frame; with it, the frames where the
game shows a new 3D frame show the one in between instead: it differs from the game's frames
before and after it, and is closer to each of them than they are to each other. The other
frames are the game's own. The same in a match (test_ie2_match1.py's route, frames 66 600 to
66 607, the players run): there the game moves the players with their vertices as well as with
matrices, and both are taken halfway. In the 2 000 frames before (the way there is played with light
frames, native 3D), fewer than one 3D frame in 20 has no frame in between: objects coming into the
view are matched (test_few_skipped). Skipped without build/cmake-rel-ie2fr/game/ie2(.exe) and its
ie2firestorm.pak.
"""
import os
import subprocess
import tempfile
import unittest
from pathlib import Path

from .test_ie2_match1 import route as match_route
from .test_ie2_newgame import EXE, GAME, read_bmp, route

SCALE = 2


def distance(a, b) -> int:
    """Sum of the channel differences over the bottom screen."""
    (w, h, ra), (_, _, rb) = a, b
    return sum(sum(abs(x - y) for x, y in zip(ra[r], rb[r])) for r in range(h // 2, h))


@unittest.skipUnless(EXE.exists() and (GAME / "ie2firestorm.pak").exists(), "the IE2 build or ie2firestorm.pak is missing")
class InterpolateTest(unittest.TestCase):
    FIRST, COUNT = 18200, 7
    WHOLE = 2000  # the last frames before those, drawn at full size: the way there is played with light frames (native 3D)

    @staticmethod
    def route() -> str:
        return route()

    @classmethod
    def setUpClass(cls):
        FIRST, COUNT = cls.FIRST, cls.COUNT
        cls.tmp = tempfile.TemporaryDirectory()
        t = Path(cls.tmp.name)
        frames = range(FIRST, FIRST + COUNT)
        procs = {}
        for name, on in (("game", "0"), ("between", "1")):
            env = dict(os.environ, NTR_HEADLESS="1", NTR_FAST="1", NTR_MUTE="1", NTR_EXIT_FRAME=str(FIRST + COUNT),
                       NTR_INPUT=cls.route(), NTR_SCREENSHOT_FRAMES=",".join(map(str, frames)),
                       NTR_3D_SCALE=str(SCALE), NTR_INTERPOLATE=on, NTR_MODS="",
                       NTR_LIGHT_FRAMES=f"1-{FIRST - cls.WHOLE}",
                       NTR_SCREENSHOT=str(t / f"{name}-%d.bmp"), NTR_SAVE=str(t / f"{name}.sav"))
            procs[name] = subprocess.Popen([str(EXE)], env=env, cwd=GAME, stdout=subprocess.PIPE,
                                           stderr=subprocess.STDOUT, text=True, errors="replace")
        cls.logs = {name: p.communicate(timeout=900)[0] for name, p in procs.items()}
        cls.shots = {name: [read_bmp(t / f"{name}-{f}.bmp") for f in frames] for name in procs}

    @classmethod
    def tearDownClass(cls):
        cls.tmp.cleanup()

    def test_frames_made(self):
        self.assertIn("[3d] frames in between:", self.logs["between"])
        self.assertNotIn("[3d] frames in between:", self.logs["game"])

    def test_few_skipped(self):
        """Objects that come into the view or leave it (the game leaves out those outside it) do not
        stop the frame in between: the others are matched and mixed. Before, about one frame in
        eight of the new game's route had none."""
        import re
        made, objects, skipped = map(int, re.findall(r"frames in between: (\d+) made \((\d+) with objects that came or went\), (\d+) skipped",
                                                     self.logs["between"])[-1])
        self.assertGreater(objects, 0)
        self.assertLess(skipped * 20, made)

    def test_in_between(self):
        FIRST, COUNT = self.FIRST, self.COUNT
        game, between = self.shots["game"], self.shots["between"]
        new = [i for i in range(1, COUNT) if distance(game[i], game[i - 1]) > 0]
        self.assertGreaterEqual(len(new), 2, "the camera does not move here")
        self.assertEqual([i % 2 for i in new], [new[0] % 2] * len(new), "the game's 3D is not every other frame")
        for i in range(COUNT):
            if i in new:
                before, mid, after = game[i - 1], between[i], game[i]
                with self.subTest(frame=FIRST + i):
                    whole = distance(before, after)
                    self.assertGreater(distance(before, mid), 0)
                    self.assertGreater(distance(mid, after), 0)
                    self.assertLess(distance(before, mid), whole)
                    self.assertLess(distance(mid, after), whole)
            elif i > 0:
                with self.subTest(frame=FIRST + i):
                    self.assertEqual(distance(game[i], between[i]), 0, "a frame of the game itself changed")


class InterpolateMatchTest(InterpolateTest):
    FIRST, COUNT = 66600, 8

    @staticmethod
    def route() -> str:
        return match_route()


if __name__ == "__main__":
    unittest.main()
