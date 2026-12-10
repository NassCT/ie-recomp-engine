"""IE2's in-game menu: each entry opens its screen, and B goes back (roadmap 1.3.e).

The route of test_ie2_save.py up to the end of the talk with Andy (frame 22 650), then:
  X opens the menu (Joueurs, Techniques, Inventaire, Formation, Infos, Système, Sauvegarde);
  for each of the first six entries: A opens it (and A again the first line of its sub-menu:
  Objets, Match, Records, Aide), its screen is taken, B goes back to the menu, DOWN moves on.
Sauvegarde is test_ie2_save.py. Checked: each screen differs from the menu, the menu comes back
each time with the same top screen (Mark's card) and the cursor one line further down.
Integration test, like test_ie2_newgame.py: skipped without build/cmake-rel-ie2fr/game/ie2(.exe)
and its ie2firestorm.pak. About a minute and a half: 27 500 frames.
"""
import os
import subprocess
import tempfile
import unittest
from pathlib import Path

from .test_ie2_newgame import EXE, GAME, colours, read_bmp, route as newgame_route

BASE = 22650 - 2  # the steps below were measured from a savestate loaded at frame 2
# (steps, frame of the entry's screen, frame of the menu after B) for each entry.
ENTRIES = {
    "Joueurs": ("200-206:A;500-506:B", 400, 650),
    "Techniques": ("700-706:DOWN;800-806:A;1100-1106:B", 1000, 1250),
    "Inventaire": ("1300-1306:DOWN;1400-1406:A;1550-1556:A;1850-1856:B;2000-2006:B", 1750, 2150),
    "Formation": ("2200-2206:DOWN;2300-2306:A;2450-2456:A;2750-2756:B;2900-2906:B", 2650, 3050),
    "Infos": ("3100-3106:DOWN;3200-3206:A;3350-3356:A;3650-3656:B;3800-3806:B", 3550, 3950),
    "Système": ("4000-4006:DOWN;4100-4106:A;4250-4256:A;4550-4556:B;4700-4706:B", 4450, 4850),
}
MENU = 150


def route() -> str:
    steps = [newgame_route()]
    steps += [f"{f}-{f + 6}:A" for f in range(19060, 22501, 50)]
    menu = "50-56:X;" + ";".join(s for s, _, _ in ENTRIES.values())
    for step in menu.split(";"):
        frames, key = step.split(":")
        a, b = map(int, frames.split("-"))
        steps.append(f"{a + BASE}-{b + BASE}:{key}")
    return ";".join(steps)


@unittest.skipUnless(EXE.exists() and (GAME / "ie2firestorm.pak").exists(), f"{EXE} or its ie2firestorm.pak missing")
class Ie2MenuTest(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.tmp = tempfile.TemporaryDirectory()
        tmp = Path(cls.tmp.name)
        frames = [MENU] + [f for _, screen, back in ENTRIES.values() for f in (screen, back)]
        last = max(frames) + BASE
        env = dict(os.environ, NTR_HEADLESS="1", NTR_FAST="1", NTR_MUTE="1", NTR_EXIT_FRAME=str(last + 10),
                   NTR_INPUT=route(), NTR_SCREENSHOT_FRAMES=",".join(str(f + BASE) for f in frames),
                   NTR_SCREENSHOT=str(tmp / "shot%d.bmp"), NTR_SAVE=str(tmp / "test.sav"))
        run = subprocess.run([str(EXE)], capture_output=True, text=True, encoding="utf-8",
                             errors="replace", env=env, timeout=1200, cwd=GAME)
        cls.code, cls.out = run.returncode, run.stdout + run.stderr
        cls.shots = {}
        for f in frames:
            path = tmp / f"shot{f + BASE}.bmp"
            if path.exists():
                rows = read_bmp(path)[2]
                cls.shots[f] = (rows[:192], rows[192:])  # top screen, bottom screen

    @classmethod
    def tearDownClass(cls):
        cls.tmp.cleanup()

    def test_ends_without_unhandled_code(self):
        self.assertEqual(self.code, 0, self.out[-2000:])
        self.assertNotIn("unhandled at", self.out)
        self.assertEqual(len(self.shots), 1 + 2 * len(ENTRIES), self.out[-2000:])

    def test_each_entry_opens_its_screen(self):
        menu_bottom = self.shots[MENU][1]
        for name, (_, screen, _) in ENTRIES.items():
            top, bottom = self.shots[screen]
            with self.subTest(name):
                self.assertNotEqual(bottom, menu_bottom)
                self.assertGreater(colours(top + bottom), 10)  # not a blank screen (Aide: 20 colours)

    def test_b_goes_back_to_the_menu(self):
        menu_top, menu_bottom = self.shots[MENU]
        bottoms = [menu_bottom]
        for name, (_, _, back) in ENTRIES.items():
            top, bottom = self.shots[back]
            with self.subTest(name):
                self.assertEqual(top, menu_top, "the menu's top screen (Mark's card) did not come back")
            bottoms.append(bottom)
        # The cursor moved one line each time: seven different menus.
        self.assertEqual(len(set(map(tuple, bottoms))), len(bottoms))


if __name__ == "__main__":
    unittest.main()
