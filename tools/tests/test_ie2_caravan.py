"""The end of chapter 1 and the start of chapter 2: from a full team to Nara (roadmap 1.7.b, 1.9.b).

The route of test_ie2_team.py, then, one segment after the other (measured from savestates loaded at frame 2):
  1. Silvia: "l'equipe compte onze joueurs"; Mark's house: his mother has packed his things
  2-3. out of the house, Silvia: "Axel est surement revenu de l'hopital"; "L'equipe est au complet!
       Retournez a Raimon!"
  4-5. down the residential area
  6-9. two random matches in a row ("Merlans plan-plan", "Barda de combat"), both fled
  10-11. to its exit on the left; "Afficher la carte de la ville?" - "Oui"
  12. "Raimon" touched on the map: Axel and his sister at the hospital, then Raimon's courtyard
  13-16. onto the field, around the caravan, to its right side
  17. left, into the two people by the caravan: Lina, the new coach: "On n'attend plus qu'Axel", the
      club's sign, Axel comes back, Mr Hillman
  18-20. in the caravan; it leaves (video), Nara on TV: "Vous etes sur Deer TV, en direct du parc Deerfield";
       "Parlez a M. Veteran pour prendre la route!"
  21. Mr Veteran: "On peut y aller?" - "Oui", the map of Japan, then Nara's map
  22. "Ville" touched: in the caravan, Mr Hillman on the communication screen
  23. "Bienvenue a Nara!", Nara - Est: "Decouvrez ou le premier ministre a ete enleve!"
  24-25. up the stairs, left along the street to Nara - Ouest, the stairs of the park guarded by agents
  26. Stevens, the agents and Victoria: "Trouvez comment acceder au parc Deerfield!"
Set up from a state saved by a full run (NTR_STATE_SAVE at the end of test_ie2_team.py's route), so the
random matches are those of a run from boot.
Integration test, like test_ie2_newgame.py: skipped without build/cmake-rel-ie2fr/game/ie2(.exe) and its ie2firestorm.pak.
About thirty minutes: 383 010 frames.
"""
import os
import re
import subprocess
import tempfile
import unittest
from pathlib import Path

from .test_ie2_newgame import EXE, GAME
from .test_ie2_station import a_every
from .test_ie2_team import END as TEAM, route as team_route

FLEE = ";".join(f"{f}-{f + 8}:TOUCH@40,175" for f in range(20, 700, 40)) + ";" + a_every(720, 1000, 50)

SEGMENTS = [
    (a_every(20, 3000, 60), 3000),
    ("20-60:LEFT;61-900:DOWN;" + a_every(950, 1500, 60), 1500),
    ("20-500:DOWN+LEFT;501-1000:DOWN", 1000),
    (a_every(20, 4000, 60), 4000),
    ("20-600:DOWN;650-656:A", 1000),
    # Residences: two random matches in a row from the start; both are fled.
    ("20-110:LEFT;111-500:DOWN", 650),
    (FLEE, 1500),
    ("20-700:DOWN;750-756:A", 1000),
    (FLEE, 1500),
    ("20-700:DOWN;750-756:A", 1000),
    ("20-900:LEFT;950-956:A;1050-1056:A", 1200),
    ("20-50:UP;51-240:LEFT;300-306:A", 900),
    ("20-28:TOUCH@128,88;120-128:TOUCH@128,88;" + a_every(400, 3000, 60), 3000),
    ("20-700:UP;" + a_every(750, 4000, 60), 4000),
    ("20-80:LEFT;81-300:UP;301-360:RIGHT;" + a_every(400, 5000, 60), 5000),
    ("20-200:DOWN;" + a_every(220, 4000, 60), 4000),
    ("20-90:RIGHT;91-200:DOWN;201-230:RIGHT;" + a_every(240, 4000, 60), 4000),
    # Raimon's yard: from the right, left up to the two people near the caravan.
    ("20-55:UP;56-200:LEFT;" + a_every(220, 3000, 60), 3000),
    (a_every(20, 10000, 60), 10000),
    (a_every(20, 8000, 60), 8000),
    (a_every(20, 8000, 60), 8000),
    ("20-120:DOWN;140-146:A;200-206:A;260-266:A;340-346:A;"
     + ";".join(f"{f}-{f + 6}:TOUCH@122,170" for f in range(500, 1600, 40)), 2500),
    ("20-28:TOUCH@150,146;120-128:TOUCH@150,146;" + a_every(300, 4000, 60), 4000),
    (a_every(20, 8000, 60), 8000),
    ("20-240:RIGHT;241-1100:UP", 1200),
    ("20-40:DOWN;41-1380:LEFT;1381-1880:UP;" + a_every(1930, 3500, 60), 3500),
    (a_every(20, 8000, 60), 8000),
]


def starts() -> list[int]:
    out = [TEAM]
    for _, length in SEGMENTS:
        out.append(out[-1] + length - 2)
    return out


def route() -> str:
    steps = [team_route()]
    for (inputs, _), base in zip(SEGMENTS, starts()):
        for step in inputs.split(";"):
            frames, key = step.split(":", 1)
            a, b = map(int, frames.split("-"))
            steps.append(f"{a - 2 + base}-{b - 2 + base}:{key}")
    return ";".join(steps)


END = starts()[-1]
MAP = starts()[12]  # the city map, before "Raimon" is touched
COACH = starts()[17]  # the coach's scene
NARA = starts()[22]  # "Ville" touched on Nara's map


@unittest.skipUnless(EXE.exists() and (GAME / "ie2firestorm.pak").exists(), f"{EXE} or its ie2firestorm.pak missing")
class Ie2CaravanTest(unittest.TestCase):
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

    def test_the_city_map(self):
        # Overlay 48 comes with the city map.
        self.assertTrue([f for f, ovl in self.overlays if ovl == 48 and TEAM < f < MAP + 50], self.overlays[-80:])

    def test_the_random_matches_in_the_residential_area(self):
        # Two matches (overlay 1), both fled, before the city map.
        self.assertGreaterEqual(len([f for f, ovl in self.overlays if ovl == 1 and TEAM < f < MAP]), 2, self.overlays[-80:])

    def test_nara(self):
        # Nara's area maps load overlay 0, like Tokyo's.
        self.assertTrue([f for f, ovl in self.overlays if ovl == 0 and f > NARA], self.overlays[-30:])


if __name__ == "__main__":
    unittest.main()
