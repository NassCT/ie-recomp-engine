"""Chapter 1 from the station to a full team (roadmap 1.7.b, 1.9.b).

The route of test_ie2_station.py, then, one segment after the other (measured from savestates loaded at frame 2):
  1. Bobby, next to Erik at the station, joins: "Trouvez d'autres joueurs! Encore un!"
  2. down to the station square's exit (from the savestate a random match came here, fled at 3; from the boot, none)
  3. down the station square to the city map
  4. "Umbrella" touched on the map: the school's ruined grounds
  5-6. up to the football club's students; their scene with Edmonds
  7. Edmonds joins ("J'aimerais bien vous rejoindre, moi..." then "Oui"), Silvia: "l'equipe compte onze joueurs"
Integration test, like test_ie2_newgame.py: skipped without build/cmake-rel-ie2fr/game/ie2(.exe) and its ie2firestorm.pak.
About twenty-five minutes: 288 600 frames.
"""
import os
import re
import subprocess
import tempfile
import unittest
from pathlib import Path

from .test_ie2_newgame import EXE, GAME
from .test_ie2_station import END as STATION, a_every, route as station_route

SEGMENTS = [
    ("20-40:UP;41-42:RIGHT;" + a_every(300, 2000, 60), 2000),
    ("20-1200:DOWN;1250-1256:A", 1500),
    (";".join(f"{f}-{f + 8}:TOUCH@40,175" for f in range(20, 700, 40)) + ";" + a_every(720, 1000, 50), 1500),
    ("20-80:LEFT;81-700:DOWN;750-756:A", 1000),
    ("60-66:TOUCH@80,184;200-206:A;400-406:A", 1500),
    ("20-300:UP;301-306:A;320-600:UP+LEFT;601-606:A;620-900:UP;901-906:A", 1500),
    (a_every(20, 3000, 60), 3000),
    ("20-60:RIGHT;61-90:UP;" + a_every(120, 2500, 60), 2500),
]


def starts() -> list[int]:
    out = [STATION]
    for _, length in SEGMENTS:
        out.append(out[-1] + length - 2)
    return out


def route() -> str:
    steps = [station_route()]
    for (inputs, _), base in zip(SEGMENTS, starts()):
        for step in inputs.split(";"):
            frames, key = step.split(":", 1)
            a, b = map(int, frames.split("-"))
            steps.append(f"{a - 2 + base}-{b - 2 + base}:{key}")
    return ";".join(steps)


END = starts()[-1]
UMBRELLA = starts()[4]  # the map touched: Umbrella's grounds
EDMONDS = starts()[7]  # the last segment: Edmonds joins


@unittest.skipUnless(EXE.exists() and (GAME / "ie2firestorm.pak").exists(), f"{EXE} or its ie2firestorm.pak missing")
class Ie2TeamTest(unittest.TestCase):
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

    def test_bobby_joins(self):
        # Overlay 50 comes with the screen that adds a member: Bobby, at the station.
        self.assertTrue([f for f, ovl in self.overlays if ovl == 50 and STATION < f < starts()[1]], self.overlays[-60:])

    def test_edmonds_joins(self):
        # Overlay 50 comes with the screen that adds a member, after "Oui".
        self.assertTrue([f for f, ovl in self.overlays if ovl == 50 and f > EDMONDS], self.overlays[-30:])


if __name__ == "__main__":
    unittest.main()
