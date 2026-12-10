"""Chapter 1 after the challenge match, up to the story match at Umbrella school (roadmap 1.7.b, 1.9.b).

The route of test_ie2_chapter1.py (up to frame 118 502), then, one segment after the other (each was measured from
a savestate loaded at frame 2, so a segment of N frames moves the next one N - 2 frames on):
  1. the school courtyard; a random match ("Arapedes rapides") played to the end by the bot
  2. the courtyard's exit, a random match fled ("Fuite"), the city map
  3. "Umbrella" touched on the map, the closed gate: "Entrez a Umbrella via le passage secret!"
  4. through the hole in the low wall left of the gate
  5-6. the student next to the hole, then up through the school grounds; a random match starts
  7. fled
  8-11. around the students, past the goal posts, onto the field: the scene with Janus's team
  12. its dialogues, then "Sortez votre stylet!" before the story match against "Tempete des Gemeaux"
Integration test, like test_ie2_newgame.py: skipped without build/cmake-rel-ie2fr/game/ie2(.exe) and its ie2firestorm.pak.
About nine minutes: 152 300 frames. The match itself is not played yet: a bot that ends it the way the story
wants (the scripted shot) is still to be written.
"""
import os
import re
import subprocess
import tempfile
import unittest
from pathlib import Path

from .test_ie2_chapter1 import CHALLENGE, route as chapter1_route
from .test_ie2_newgame import EXE, GAME

BOT = [(128, 20), (128, 60), (55, 175), (200, 175)]


def a_every(first: int, last: int, step: int = 50) -> str:
    return ";".join(f"{f}-{f + 6}:A" for f in range(first, last, step))


SEGMENTS = [
    ("10-200:A;300-306:A;400-406:A;500-900:RIGHT;900-1300:DOWN;1300-1500:DOWN+RIGHT;1500-1700:RIGHT;"
     "1700-1900:UP+RIGHT;1900-2300:DOWN+RIGHT;2300-2500:DOWN;2500-2700:DOWN+LEFT;3000-3006:A;3200-3206:A;"
     "3400-3406:A;3700-3708:TOUCH@128,175;3900-3906:A;4000-4006:A;4100-4106:A;4200-4206:A;"
     + ";".join(f"{f}-{f + 6}:TOUCH@{BOT[(i + 2) % 4][0]},{BOT[(i + 2) % 4][1]}"
                for i, f in enumerate(range(4400, 10600, 40)))
     + ";" + a_every(10600, 11400), 11500),
    ("10-150:UP+RIGHT;150-300:RIGHT;300-450:DOWN+RIGHT;900-908:TOUCH@40,175;1000-1006:A;1100-1106:A;1200-1206:A;"
     "1400-1550:DOWN;1550-1700:DOWN+LEFT;1700-1900:DOWN;1950-1956:A", 2300),
    ("60-66:TOUCH@80,184;" + a_every(200, 6000), 6000),
    (";".join(f"{f}-{f + 25}:LEFT;{f + 28}-{f + 31}:UP;{f + 33}-{f + 38}:A" for f in range(10, 600, 40)), 600),
    ("10-80:UP;90-96:RIGHT;100-106:A;250-256:A;400-406:A;550-556:A;700-706:A", 900),
    ("10-300:UP;300-590:UP+RIGHT", 600),
    (";".join(f"{f}-{f + 8}:TOUCH@40,175" for f in range(20, 700, 40)) + ";" + a_every(720, 900), 1000),
    ("10-200:UP;200-390:RIGHT", 400),
    ("10-390:RIGHT", 400),
    ("10-200:UP;200-400:LEFT;400-600:UP+RIGHT;600-800:RIGHT", 800),
    ("10-390:DOWN+RIGHT;400-800:RIGHT", 800),
    ("10-250:UP;250-500:RIGHT;500-900:UP", 900),
    (a_every(50, 7600), 7600),
]


def starts() -> list[int]:
    """The frame each segment starts at (its frame 2), then the end of the route."""
    out = [CHALLENGE]
    for _, length in SEGMENTS:
        out.append(out[-1] + length - 2)
    return out


def route() -> str:
    steps = [chapter1_route()]
    for (inputs, _), base in zip(SEGMENTS, starts()):
        for step in inputs.split(";"):
            frames, key = step.split(":", 1)
            a, b = map(int, frames.split("-"))
            steps.append(f"{a - 2 + base}-{b - 2 + base}:{key}")
    return ";".join(steps)


END = starts()[-1]
FIELD = starts()[-2]  # the last segment: the scene on Umbrella's field, then the story match


@unittest.skipUnless(EXE.exists() and (GAME / "ie2firestorm.pak").exists(), f"{EXE} or its ie2firestorm.pak missing")
class Ie2UmbrellaTest(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.tmp = tempfile.TemporaryDirectory()
        tmp = Path(cls.tmp.name)
        # NTR_PEEK is only there to put the frame number in the log, next to the overlays.
        env = dict(os.environ, NTR_HEADLESS="1", NTR_FAST="1", NTR_MUTE="1", NTR_EXIT_FRAME=str(END),
                   NTR_INPUT=route(), NTR_PEEK="04000000:1", NTR_SAVE=str(tmp / "test.sav"),
                   NTR_SCREENSHOT_FRAMES=str(END - 1), NTR_SCREENSHOT=str(tmp / "end-%d.bmp"))
        run = subprocess.run([str(EXE)], capture_output=True, text=True, encoding="utf-8",
                             errors="replace", env=env, timeout=5400, cwd=GAME)
        cls.code, cls.out = run.returncode, run.stdout + run.stderr
        cls.overlays, frame = [], 0
        for line in cls.out.splitlines():
            if m := re.match(r"\[peek\] frame (\d+)", line):
                frame = int(m.group(1))
            elif m := re.match(r"\[ovl\] overlay (\d+) active", line):
                cls.overlays.append((frame, int(m.group(1))))
        shot = tmp / f"end-{END - 1}.bmp"
        cls.shot = shot.read_bytes() if shot.exists() else b""

    @classmethod
    def tearDownClass(cls):
        cls.tmp.cleanup()

    def tail(self) -> str:
        return "\n".join(line for line in self.out.splitlines()[-3000:] if not line.startswith("[peek]"))[-2000:]

    def test_ends_without_unhandled_code(self):
        self.assertEqual(self.code, 0, self.tail())
        self.assertNotIn("unhandled at", self.out)
        self.assertIn(f"exit at frame {END}", self.out)

    def test_random_matches_on_the_way(self):
        # Overlay 1 comes with every match: the courtyard's random match, the one fled before the city map and
        # the one fled in Umbrella's grounds.
        matches = [f for f, ovl in self.overlays if ovl == 1 and CHALLENGE < f < FIELD]
        self.assertGreaterEqual(len(matches), 3, self.overlays[-40:])

    def test_the_story_match_begins(self):
        # After the scene on the field, the story match against "Tempete des Gemeaux" is loaded.
        self.assertTrue([f for f, ovl in self.overlays if ovl == 1 and f > FIELD], self.overlays[-20:])


if __name__ == "__main__":
    unittest.main()
