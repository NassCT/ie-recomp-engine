"""The first match, played to the end: the keeper duel takes the player's touch (bug 1.7.c-2).
At the opponent's first shot the duel ("Tir adverse ! Que faire ?", Arrêt / Coup de poing)
waits until both teams have a command in 0x021319C8 (one 16-bit slot per team). The CPU's
comes by itself; ours comes from the touch screen, through a jump table on the match mode
(ov001 0x021080B4). ntr-recomp used to cut that table at its first entry that only returns,
so mode 0xD (keeper duel) was never translated: our slot stayed 0 and the duel waited forever.
Route, from a new game (each segment was played from a savestate: frame f of it = base + f - 2):
  0-50700      the route of test_ie2_hospital.py, up to the hospital dialogue
  50700-       A every 20 frames: the river, "Allez au collège !"
  53198-       the city map, Raimon (touch at 128,88), the gate
  56646-       A: "Chapitre 1 Raimon en ruines", the walking tutorial, the match briefing
  62144-       the match: start, kick-off, tutorial pages, a tackle, then touches on the
               duel buttons and up the field until the opponent shoots
  63863        the keeper duel: the opponent has its command, ours waits 590 frames for the touch of
               64442 (200,175, Coup de poing). Measured on 2026-12-23, the same with the builds of
               the 22nd and the 23rd and with two console dates; on 2026-12-06 it came at 65742
  65742-       the end of the recorded route, one more touch on Arrêt (55,175) 100 frames later
  65920-       a "bot" touches the duel buttons and the field in turn, every 40 frames, until
               the time is up (about 70 150); the game then loads overlays 67 and 0 and the
               story goes on in the school courtyard (overlay 66 is the match)
The speedrun timer is on (docs/features/SPEEDRUN-STATS.md): it starts when the new game leaves the
title screen, and the match writes its statistics ([stats] lines) from the game's memory.
Integration test, like test_ie2_hospital.py: skipped without build/cmake-rel-ie2fr/game/ie2(.exe)
and its ie2firestorm.pak. About four minutes and a half: 71 000 frames.
"""
import os
import re
import subprocess
import tempfile
import unittest
from pathlib import Path

from .test_ie2_hospital import route as hospital_route
from .test_ie2_newgame import EXE, GAME

HOSPITAL = 50700
KEEPER = 65742
TOUCH = KEEPER + 100
EXIT_FRAME = KEEPER + 5200
DUEL_OPENS = 63863
DUEL_TOUCH = 64442  # the route's touch that answers it
SHOT = 0x14  # the opponent's command: a shot
# The bot: the four places it touches in turn, one every 40 frames (Arrêt / Feinte, Dribble /
# Tacle, up the field, the middle of the field).
BOT = [(128, 20), (128, 60), (55, 175), (200, 175)]


def shift(steps: str, base: int) -> list[str]:
    out = []
    for step in filter(None, steps.split(";")):
        frames, key = step.split(":", 1)
        a, b = map(int, frames.split("-"))
        out.append(f"{a + base - 2}-{b + base - 2}:{key}")
    return out


def a_every(first: int, last: int, step: int = 60) -> str:
    return ";".join(f"{f}-{f + 6}:A" for f in range(first, last, step))


def route() -> str:
    steps = [s for s in hospital_route().split(";") if int(s.split("-")[0]) < HOSPITAL]
    base = HOSPITAL
    steps += shift(a_every(20, 2000), base)  # the river
    base += 2500 - 2
    steps += shift("10-110:UP;200-206:A;900-908:TOUCH@128,88;1300-1306:A;1700-1706:A", base)  # Raimon
    base += 3450 - 2
    steps += shift(a_every(20, 5400), base)  # chapter 1, the walking tutorial, the briefing
    base += 5500 - 2
    match = ("100-108:TOUCH@72,175;700-708:TOUCH@128,60;1300-1306:A;1500-1506:A;1700-1706:A;"
             "1900-1906:A;2300-2308:TOUCH@200,175")
    match += ";" + ";".join(f"{f}-{f + 6}:TOUCH@200,175;{f + 60}-{f + 66}:TOUCH@128,20"
                            for f in range(2900, 3500, 120))
    steps += shift(match, base)
    base += 3600 - 2
    assert base == KEEPER
    steps.append(f"{TOUCH}-{TOUCH + 8}:TOUCH@55,175")  # Arrêt
    for i, f in enumerate(range(KEEPER + 178, EXIT_FRAME - 200, 40)):  # the bot, to the end of the match
        x, y = BOT[(i + 2) % len(BOT)]
        steps.append(f"{f}-{f + 6}:TOUCH@{x},{y}")
    return ";".join(steps)


@unittest.skipUnless(EXE.exists() and (GAME / "ie2firestorm.pak").exists(), f"{EXE} or its ie2firestorm.pak missing")
class Ie2Match1Test(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.tmp = tempfile.TemporaryDirectory()
        tmp = Path(cls.tmp.name)
        (tmp / "test.ini").write_text("[ui]\nspeedrun_timer = true\nmatch_stats = true\n", encoding="utf-8")
        env = dict(os.environ, NTR_HEADLESS="1", NTR_FAST="1", NTR_MUTE="1", NTR_TRIALS="1",
                   NTR_EXIT_FRAME=str(EXIT_FRAME), NTR_INPUT=route(),
                   NTR_PEEK="021319C8:4", NTR_SAVE=str(tmp / "test.sav"), NTR_CONFIG=str(tmp / "test.ini"),
                   NTR_SPEEDRUN_FILE=str(tmp / "splits.json"), NTR_3D_SCALE="1")
        run = subprocess.run([str(EXE)], capture_output=True, text=True, encoding="utf-8",
                             errors="replace", env=env, timeout=2400, cwd=GAME)
        cls.code, cls.out = run.returncode, run.stdout + run.stderr
        # The two commands of the duel (ours, the opponent's) at each frame.
        cls.commands = {int(f): (int(a1 + a0, 16), int(b1 + b0, 16)) for f, a0, a1, b0, b1 in
                        re.findall(r"\[peek\] frame (\d+) 021319C8: (..) (..) (..) (..)", cls.out)}
        # (frame, overlay) each time the game loads an overlay; the frame is the last [peek] line.
        cls.overlays, frame = [], 0
        for line in cls.out.splitlines():
            if m := re.match(r"\[peek\] frame (\d+)", line):
                frame = int(m.group(1))
            elif m := re.match(r"\[ovl\] overlay (\d+) active", line):
                cls.overlays.append((frame, int(m.group(1))))

    @classmethod
    def tearDownClass(cls):
        cls.tmp.cleanup()

    def test_ends_without_unhandled_code(self):
        self.assertEqual(self.code, 0, self.out[-2000:])
        self.assertNotIn("unhandled at", self.out)
        self.assertIn(f"exit at frame {EXIT_FRAME}", self.out)

    def test_the_keeper_duel_waits_for_us(self):
        # The opponent has chosen its shot; ours stays open, frame after frame, until the touch.
        waiting = [self.commands.get(f) for f in range(DUEL_OPENS + 10, DUEL_TOUCH)]
        self.assertEqual(set(waiting), {(0, SHOT)}, self.out[-2000:])

    def test_the_touch_gives_our_command(self):
        # Our command is set 11 frames after the touch, then the duel plays out and clears both slots.
        after = [self.commands.get(f, (0, 0)) for f in range(DUEL_TOUCH, DUEL_TOUCH + 121)]
        self.assertTrue([ours for ours, theirs in after if ours and theirs == SHOT],
                        "our command never set: the keeper duel ignores the touch")

    def test_the_match_ends(self):
        # Measured on 2026-12-06: overlay 66 (the match) at 61 797, overlay 0 at 70 202.
        match = [f for f, ovl in self.overlays if ovl == 66 and f < KEEPER]
        self.assertTrue(match, self.overlays)
        after = [f for f, ovl in self.overlays if ovl == 0 and f > KEEPER]
        self.assertTrue(after, f"the match never ended: {self.overlays[-10:]}")

    def test_the_speedrun_timer_starts_with_the_new_game(self):
        self.assertIn("[speedrun] run started (left the title screen)", self.out)
        self.assertNotIn("run assisted", self.out)  # scripted input only: nothing that helps

    def test_the_match_statistics(self):
        self.assertIn("[stats] match started", self.out)
        over = re.search(r"\[stats\] match over (\d+)-(\d+) .*?possession (\d+)%, shots (\d+)-(\d+), .*?"
                         r"(\d+)-(\d+) players", self.out)
        self.assertTrue(over, self.out[-2000:])
        goals_for, goals_against, possession, _, shots_against, ours, theirs = map(int, over.groups())
        self.assertLessEqual(possession, 100)
        self.assertGreaterEqual(shots_against, goals_against)  # every goal is a shot
        self.assertGreater(min(ours, theirs), 0)  # both teams read from the match roster
        if goals_for > goals_against and min(ours, theirs) >= 8:  # a story match (11 a side) won
            self.assertIn("[speedrun] split win:", self.out)


if __name__ == "__main__":
    unittest.main()
