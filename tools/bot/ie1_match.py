"""IE1 match bot: the IE2 match bot (ie2_match.py) on the memory of Inazuma Eleven 1 (YEEF, YEEP, YEEI).

It plays by touch and reads the game, without writing its memory. The policy is ie2_match's
(passes along free lanes, runs away from the opponents, shots near the goal, duels, set pieces);
only what IE1 keeps elsewhere changes:
- players 0x0225E860 + 0x40*slot (x, y in 1/4096 of a pixel), Raimon slots 0-15, opponents 16-31.
  A slot keeps the position of the last match until a player stands there: the mini-matches
  (4 against 4) leave the other slots of an earlier 11-a-side match where they were. A slot counts
  once it has moved (or, before anyone has moved, when it is on the field of this match). Before
  "Début" every slot may still hold the earlier match: when a keeper jumps to his place at the
  kick-off, the field is learnt again from there.
- ball 0x020C4E80 (x, y, height), camera 0x020C4D98 (y first, then x; screen = world - camera).
- these are the French cartridge's (YEEF) addresses; the English (YEEP) and Italian (YEEI) ones keep
  the same memory 0x560 and 0x200 bytes lower (ADDRESSES; the ball and the camera by
  tools/port_addresses.py, the players measured in the first match of each). The bot reads the
  game code of the cartridge header the game keeps at 0x027FFE0C.
- the goal we attack: the opponents' keeper (slot 16) stands in front of it at the kick-off.

Usage: drive.py "bot N ie1 new star=SLOT" (see drive.py).
Options read from the environment: IE1_SHOT, the distance to the goal line from which a mini-match
striker shoots (100 by default; 150 in an 11-a-side match).
"""
import math, os, struct
import ie2_match
from ie2_match import R, G

PLAYERS, BALL, CAMERA = 0x0225E860, 0x020C4E80, 0x020C4D98
# players, ball, camera of each cartridge, by its game code
ADDRESSES = {"YEEF": (PLAYERS, BALL, CAMERA),
             "YEEP": (0x0225E300, 0x020C4920, 0x020C4838),
             "YEEI": (0x0225E660, 0x020C4C80, 0x020C4B98)}
GAME_CODE = 0x027FFE0C
# Before "Début" the slots may still hold an earlier match; the kick-off then puts each keeper in his
# goal at once. A keeper that moves farther than this between two frames starts the field again.
KEEPER_JUMP = 40


def use_cartridge(io):
    """Point PLAYERS, BALL and CAMERA at the cartridge being played (its header's game code)."""
    global PLAYERS, BALL, CAMERA
    code = io.read(GAME_CODE, 4).decode("ascii", "replace")
    PLAYERS, BALL, CAMERA = ADDRESSES.get(code, ADDRESSES["YEEF"])
    return code


class Layout:
    def __init__(self):
        self.first, self.moved, self.goal, self.code, self.prev = None, set(), None, None, {}

    def snap(self, io):
        if self.code is None:
            self.code = use_cartridge(io)
        raw = io.read(PLAYERS, 32 * 0x40)
        pos = {}
        for i in range(32):
            x, y = struct.unpack_from('<2i', raw, i * 0x40)
            if x or y: pos[i] = (x / 4096, y / 4096)
        prev, self.prev = self.prev, pos
        if self.first is not None and any(i in pos and i in prev and math.hypot(pos[i][0] - prev[i][0], pos[i][1] - prev[i][1]) > KEEPER_JUMP
                                          for i in (0, 16)):
            self.first, self.moved, self.goal = None, set(), None  # a keeper jumped: the kick-off places the players now
        if self.first is None:
            self.first = dict(pos)
        for i, p in pos.items():
            q = self.first.get(i)
            if q is None or math.hypot(p[0] - q[0], p[1] - q[1]) > 2: self.moved.add(i)
        if 0 in self.first and 16 in self.first and self.goal is None:  # the two keepers frame the field
            k0, k1 = self.first[0], self.first[16]
            self.top, self.bottom = min(k0[1], k1[1]) - 20, max(k0[1], k1[1]) + 20
            self.cx = (k0[0] + k1[0]) / 2
            self.goal = (k1[0], k1[1] - 14) if k1[1] < k0[1] else (k1[0], k1[1] + 14)
            half = 260 if self.bottom - self.top > 500 else 180  # 11 a side, or a mini-match
            ie2_match.FIELD = (self.cx - half, self.cx + half, self.top + 20, self.bottom - 20)
            ie2_match.SHOT_RANGE = 150 if half == 260 else int(os.environ.get("IE1_SHOT", "100"))  # a mini-match: shoot from inside the box
        if self.moved and len(self.moved) >= 4:
            act = {i: p for i, p in pos.items() if i in self.moved or i in (0, 16)}
        elif self.goal:
            act = {i: p for i, p in pos.items() if self.top <= p[1] <= self.bottom}
        else:
            act = pos
        R[:] = [i for i in act if i < 16]; G[:] = [i for i in act if i >= 16]
        if self.goal: ie2_match.GOAL = self.goal
        cy, cx = struct.unpack('<2i', io.read(CAMERA, 8))
        b = struct.unpack('<3i', io.read(BALL, 12))
        return act, (cx, cy), (b[0] / 4096, b[1] / 4096, b[2] / 4096)


LAY = Layout()


def install():
    """Point ie2_match at IE1's memory; returns the Bot class to use. LAY.__init__() before a new match."""
    ie2_match.snap = LAY.snap
    ie2_match.DEFEND = True
    ie2_match.KEEPER_PLAYS = True
    ie2_match.GREY_PANEL = True
    return ie2_match.Bot

