"""Chapter 1 after the first match, up to the first challenge match (roadmap 1.7.b, 1.9.b).

The route of test_ie2_match1.py (the first match, played to the end, frame 70 942), then:
  70 942-  A every 50 frames: the courtyard, the Alius Academy video, "Explorez la zone ouest!!"
  87 042-  the walk west to "Club de foot" (the destroyed clubhouse), then A:
           "Trouvez un accès au sous-sol!"
  90 942-  LEFT then UP to the rubble: "vous voyez ce gros trou dans le sol ?"; A:
           "Entrez dans le sous-sol et explorez-le!"
  93 502-  UP into the hole: "Entrée abri"; UP to the end of the corridor, A:
           "Allez dans la salle principale du sous-sol!"
  97 002-  UP: "Abri du directeur", the videos (overlay 95), A: "Allez au collège Umbrella!"
  111 502- DOWN back to the club, RIGHT: Janus's players block the way, a challenge match
           (4 against 4): "Début" is touched, then the bot of test_ie2_match1.py plays it.
           The match overlay (66) is loaded at 113 238; the game goes back to the field
           (overlay 0) at 117 231.
Each step was measured from a savestate of the step before; the frames are absolute here.
Integration test, like test_ie2_newgame.py: skipped without build/cmake-rel-ie2fr/game/ie2(.exe)
and its ie2firestorm.pak. About six minutes and a half: 118 500 frames.
"""
import os
import re
import subprocess
import tempfile
import unittest
from pathlib import Path

from .test_ie2_match1 import BOT, EXIT_FRAME as MATCH_END, route as match_route
from .test_ie2_newgame import EXE, GAME

WEST, CLUB, BASEMENT, HOLE, SHELTER, HALL, DIRECTOR, CHALLENGE = (
    87042, 89442, 90942, 93502, 93902, 97002, 111502, 118502)


def a_every(first: int, last: int) -> list[str]:
    return [f"{f}-{f + 6}:A" for f in range(first, last, 50)]


def at(base: int, steps: str) -> list[str]:
    """Steps measured from a savestate, moved to the frame `base`."""
    out = []
    for step in steps.split(";"):
        frames, key = step.split(":", 1)
        a, b = map(int, frames.split("-"))
        out.append(f"{a + base}-{b + base}:{key}")
    return out


def route() -> str:
    steps = [match_route()]
    steps += a_every(MATCH_END, WEST)
    steps += at(WEST, "10-300:LEFT;300-700:UP;700-1100:LEFT;1100-1500:DOWN;1500-1900:LEFT;1900-2400:UP")
    steps += a_every(CLUB + 20, BASEMENT)
    steps += at(BASEMENT, "10-70:LEFT;70-115:UP") + a_every(BASEMENT + 125, BASEMENT + 2500)
    steps += at(HOLE, "10-70:UP")
    steps += at(SHELTER, "10-320:UP") + a_every(SHELTER + 340, SHELTER + 3000)
    steps += at(HALL, "10-100:UP") + a_every(HALL + 150, DIRECTOR)
    steps += at(DIRECTOR, "10-760:DOWN;760-1000:RIGHT") + a_every(DIRECTOR + 1100, DIRECTOR + 2400)
    steps += at(DIRECTOR, "2500-2508:TOUCH@58,166;2700-2706:A;2800-2806:A;2900-2906:A;3000-3006:A")
    for i, f in enumerate(range(DIRECTOR + 3200, DIRECTOR + 6600, 40)):
        x, y = BOT[(i + 2) % len(BOT)]
        steps.append(f"{f}-{f + 6}:TOUCH@{x},{y}")
    return ";".join(steps)


@unittest.skipUnless(EXE.exists() and (GAME / "ie2firestorm.pak").exists(), f"{EXE} or its ie2firestorm.pak missing")
class Ie2Chapter1Test(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.tmp = tempfile.TemporaryDirectory()
        tmp = Path(cls.tmp.name)
        # NTR_PEEK is only there to put the frame number in the log, next to the overlays.
        env = dict(os.environ, NTR_HEADLESS="1", NTR_FAST="1", NTR_MUTE="1", NTR_EXIT_FRAME=str(CHALLENGE + 10),
                   NTR_INPUT=route(), NTR_PEEK="04000000:1", NTR_SAVE=str(tmp / "test.sav"))
        run = subprocess.run([str(EXE)], capture_output=True, text=True, encoding="utf-8",
                             errors="replace", env=env, timeout=3600, cwd=GAME)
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
        self.assertIn(f"exit at frame {CHALLENGE + 10}", self.out)

    def test_the_shelter_videos(self):
        # Overlay 95 comes with the videos: the Alius Academy one, then two in the director's shelter.
        videos = [f for f, ovl in self.overlays if ovl == 95 and f > MATCH_END]
        self.assertGreaterEqual(len([f for f in videos if HALL < f < DIRECTOR]), 2, self.overlays[-40:])

    def test_the_challenge_match_is_played_to_the_end(self):
        # Measured on 2026-12-06: overlay 66 (a match) at 113 238, overlay 0 (the field) at 117 231.
        match = [f for f, ovl in self.overlays if ovl == 66 and DIRECTOR < f < CHALLENGE]
        self.assertTrue(match, f"no challenge match: {self.overlays[-20:]}")
        back = [f for f, ovl in self.overlays if ovl == 0 and match[0] < f < CHALLENGE]
        self.assertTrue(back, f"the challenge match did not end: {self.overlays[-20:]}")


if __name__ == "__main__":
    unittest.main()
