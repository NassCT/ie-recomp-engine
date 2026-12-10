"""Chapter 1 from the story match at Umbrella school to the station, where Erik joins (roadmap 1.7.b, 1.9.b).

The route of test_ie2_umbrella.py, then, one segment after the other (measured from savestates loaded at frame 2,
like that route):
  1-4. the match against "Tempete des Gemeaux": "Debut", a bot for the first half, Axel joins the team
       ("Ajout de membre"), the second half
  5.   the rest of the match with a bot that also touches the buttons of the duels and presses B to leave the
       formation screen a stray touch opens; the scripted end (Janus's shot), then the hospital:
       "Rendez-vous au terrain de foot de Raimon!" (with the time running out instead, the game asks to play
       the match again)
  6-13. out of the hospital to the city map
  14-17. Raimon: the director's scene, the Inazuma caravan video, the new coach
  18-22. the city map, "Gare", Erik and Bobby; Erik joins: "Trouvez d'autres joueurs! Encore deux!"
Integration test, like test_ie2_newgame.py: skipped without build/cmake-rel-ie2fr/game/ie2(.exe) and its ie2firestorm.pak.
About twenty minutes: 274 100 frames.
"""
import os
import re
import subprocess
import tempfile
import unittest
from pathlib import Path

from .test_ie2_newgame import EXE, GAME
from .test_ie2_umbrella import END as UMBRELLA, route as umbrella_route


def a_every(first: int, last: int, step: int) -> str:
    return ";".join(f"{f}-{f + 6}:A" for f in range(first, last, step))


def bot(points: list[tuple[int, int]], first: int, last: int) -> str:
    return ";".join(f"{f}-{f + 6}:TOUCH@{points[i % len(points)][0]},{points[i % len(points)][1]}"
                    for i, f in enumerate(range(first, last, 40)))


PLAY = [(128, 20), (128, 127), (55, 175)]
DUELS = [(128, 20), (215, 170), (128, 20), (30, 170), (128, 175)]


def last_half() -> str:
    steps = (bot(DUELS, 50, 30000) + ";" + ";".join(f"{f}-{f + 4}:B" for f in range(70, 30000, 300))).split(";")
    return ";".join(sorted(steps, key=lambda s: int(s.split("-")[0]))) + ";" + a_every(30000, 32000, 60)


SEGMENTS = [
    ("30-36:TOUCH@128,100;200-206:TOUCH@128,100;" + a_every(300, 3200, 60), 3300),
    ("30-36:TOUCH@226,176;200-206:TOUCH@226,176;400-406:TOUCH@226,176;1150-1158:TOUCH@70,176;"
     + bot(PLAY, 1300, 26000), 26000),
    ("30-36:TOUCH@190,104;200-206:TOUCH@190,104;350-356:TOUCH@128,178;450-456:A;" + a_every(600, 4000, 50), 4000),
    ("30-36:TOUCH@128,100;" + a_every(150, 2000, 60) + ";2100-2108:TOUCH@70,176;2300-2308:TOUCH@70,176;"
     + bot(PLAY, 2450, 16000), 16000),
    (last_half(), 32000),
    ("20-90:LEFT;91-500:UP", 600),
    ("20-500:DOWN", 800),
    ("20-35:UP;36-120:RIGHT;121-600:DOWN", 700),
    ("20-60:LEFT;61-600:DOWN", 800),
    ("20-100:RIGHT;101-700:DOWN", 800),
    ("20-80:RIGHT;81-900:DOWN", 1000),
    ("20-120:DOWN+LEFT;121-500:DOWN", 600),
    ("20-26:A", 400),
    ("20-28:TOUCH@128,88;120-128:TOUCH@128,88", 700),
    ("20-500:UP", 600),
    ("20-60:RIGHT;61-200:UP;" + a_every(300, 9000, 60), 9000),
    (a_every(20, 8000, 60), 8000),
    (a_every(20, 8000, 60), 8000),
    ("20-400:DOWN;401-470:LEFT;471-800:DOWN;850-856:A", 1000),
    ("20-28:TOUCH@80,50;120-128:TOUCH@80,50;" + a_every(700, 1200, 60), 1200),
    ("20-900:UP", 900),
    (a_every(20, 3000, 60), 3000),
    ("20-150:UP;" + a_every(200, 2500, 60), 2500),
]


def starts() -> list[int]:
    out = [UMBRELLA]
    for _, length in SEGMENTS:
        out.append(out[-1] + length - 2)
    return out


def route() -> str:
    steps = [umbrella_route()]
    for (inputs, _), base in zip(SEGMENTS, starts()):
        for step in inputs.split(";"):
            frames, key = step.split(":", 1)
            a, b = map(int, frames.split("-"))
            steps.append(f"{a - 2 + base}-{b - 2 + base}:{key}")
    return ";".join(steps)


END = starts()[-1]
HOSPITAL = starts()[5]  # the match is over
RAIMON = starts()[15]  # back at Raimon, the director's scene


@unittest.skipUnless(EXE.exists() and (GAME / "ie2firestorm.pak").exists(), f"{EXE} or its ie2firestorm.pak missing")
class Ie2StationTest(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.tmp = tempfile.TemporaryDirectory()
        tmp = Path(cls.tmp.name)
        # NTR_PEEK is only there to put the frame number in the log, next to the overlays.
        env = dict(os.environ, NTR_HEADLESS="1", NTR_FAST="1", NTR_MUTE="1", NTR_EXIT_FRAME=str(END),
                   NTR_INPUT=route(), NTR_PEEK="04000000:1", NTR_SAVE=str(tmp / "test.sav"))
        run = subprocess.run([str(EXE)], capture_output=True, text=True, encoding="utf-8",
                             errors="replace", env=env, timeout=7200, cwd=GAME)
        cls.code, cls.out = run.returncode, run.stdout + run.stderr
        cls.overlays, frame = [], 0
        for line in cls.out.splitlines():
            if m := re.match(r"\[peek\] frame (\d+)", line):
                frame = int(m.group(1))
            elif m := re.match(r"\[ovl\] overlay (\d+) active", line):
                cls.overlays.append((frame, int(m.group(1))))

    @classmethod
    def tearDownClass(cls):
        cls.tmp.cleanup()

    def tail(self) -> str:
        return "\n".join(line for line in self.out.splitlines()[-3000:] if not line.startswith("[peek]"))[-2000:]

    def test_ends_without_unhandled_code(self):
        self.assertEqual(self.code, 0, self.tail())
        self.assertNotIn("unhandled at", self.out)
        self.assertIn(f"exit at frame {END}", self.out)

    def test_the_match_ends_with_the_story(self):
        # The scripted end of the match comes with a video (overlay 95: Janus, "Oh, non!"); when the time runs out
        # instead, the game goes back to Umbrella's field without one.
        self.assertTrue([f for f, ovl in self.overlays if ovl == 95 and UMBRELLA < f < HOSPITAL], self.overlays[-80:])

    def test_the_caravan_videos(self):
        # Overlay 95 comes with the videos: the caravan, then the new coach.
        videos = [f for f, ovl in self.overlays if ovl == 95 and f > RAIMON]
        self.assertGreaterEqual(len(videos), 2, self.overlays[-60:])


if __name__ == "__main__":
    unittest.main()
