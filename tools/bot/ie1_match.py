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
- the goal we attack: the opponents' keeper (the opponent deepest from ours; slot 16 in most matches) stands in
  front of it at the kick-off, once both keepers stand in their goals.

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
             "YEEI": (0x0225E660, 0x020C4C80, 0x020C4B98),
             "YEES": (0x0225E740, 0x020C4D60, 0x020C4C78)}
GAME_CODE = 0x027FFE0C
# Where the game keeps the address of the players (main bss, French cartridge), read at every snap(): the heap is not
# laid out the same on every cartridge, nor in every match. The addresses above are only used when it points nowhere.
PLAYERS_PTR = 0x020E99F4
# "Sortez votre stylet !" (ie2_match.STYLUS) on the French cartridge: the match's scene manager, the class of the
# stylus screen (ov066) and ov066's code. The other cartridges keep the same memory lower, as the players and the
# ball (their delta; not measured there).
STYLUS = (0x02197960, 0x021691C8, 0x021662C0, 0x02169000)
# The play screen of a match (ie2_match.PLAY: the set pieces) on the French cartridge: the scene manager and the class
# (ov001's .data). Moved like STYLUS on the other cartridges.
PLAY = (0x02197960, 0x02129AF4)
# Before "Début" the slots may still hold an earlier match; the kick-off then puts each keeper in his
# goal at once. A keeper that moves farther than this between two frames starts the field again.
KEEPER_JUMP = 40
# ... once both stand in their goals: after a goal the replay and the walk back move them on the way (a keeper
# halfway up the field would give a goal in the middle of it). Mini-match keepers stand 300 apart, 11-a-side ones 680.
KEEPERS_APART = 250
# Positions beyond this around the field are not players' (the field is about 616 by 770).
ON_FIELD = 500


def use_cartridge(io):
    """Point PLAYERS, BALL and CAMERA at the cartridge being played (its header's game code)."""
    global PLAYERS, BALL, CAMERA
    code = io.read(GAME_CODE, 4).decode("ascii", "replace")
    PLAYERS, BALL, CAMERA = ADDRESSES.get(code, ADDRESSES["YEEF"])
    shift = ADDRESSES["YEEF"][1] - BALL
    ie2_match.MANAGER_PTR = None
    ie2_match.STYLUS = tuple(a - shift for a in STYLUS)
    ie2_match.PLAY = tuple(a - shift for a in PLAY)
    return code


def players(io):
    p = struct.unpack("<I", io.read(PLAYERS_PTR - (ADDRESSES["YEEF"][1] - BALL), 4))[0]
    return p if 0x02000000 <= p < 0x02400000 - 32 * 0x40 else PLAYERS


def their_keeper(pos):
    """The opponents' keeper: the opponent farthest up or down the field from ours (slot 16 in most matches, not
    in all: Shuriken's is slot 26)."""
    if 0 not in pos: return None
    return max((i for i in pos if i >= 16), key=lambda i: abs(pos[i][1] - pos[0][1]), default=None)


def small_pitch(pos, ball):
    """The kick-off of a match of four a side: the ball in the middle of the small pitch, a keeper at each end of it."""
    return abs(ball[0] / 4096 - 255) < 2 and abs(ball[1] / 4096 - 224) < 2 and ball[2] == 0 and 0 in pos and 16 in pos \
        and all(abs(pos[i][0] - 256) < 8 for i in (0, 16)) and 200 < abs(pos[0][1] - pos[16][1]) < 400


class Layout:
    def __init__(self):
        self.small = set()  # the slots of a match of four a side
        self.first, self.moved, self.goal, self.code, self.prev = None, set(), None, None, {}

    def snap(self, io):
        if self.code is None:
            self.code = use_cartridge(io)
        raw = io.read(players(io), 32 * 0x40)
        pos = {}
        for i in range(32):
            x, y = struct.unpack_from('<2i', raw, i * 0x40)
            # (a slot the match does not use may hold anything: only what is on the field)
            if (x or y) and all(-ON_FIELD < v / 4096 < 2 * ON_FIELD for v in (x, y)): pos[i] = (x / 4096, y / 4096)
        b = struct.unpack('<3i', io.read(BALL, 12))
        if self.small and 0 in pos and 16 in pos and abs(pos[0][1] - pos[16][1]) > 450:  # it was the match before
            self.small, self.first, self.moved, self.goal = set(), None, set(), None
        if self.small or small_pitch(pos, b):  # four a side: the other slots still hold the match before
            if not self.small:
                self.first, self.moved, self.goal = None, set(), None
                near = sorted(pos, key=lambda i: math.hypot(pos[i][0] - b[0] / 4096, pos[i][1] - b[1] / 4096))
                self.small = {0, 16} | {i for side in (0, 1) for i in [i for i in near if i // 16 == side and i % 16][:3]}
            pos = {i: p for i, p in pos.items() if i in self.small}
        prev, self.prev = self.prev, pos
        if self.first is not None and any(i in pos and i in prev and math.hypot(pos[i][0] - prev[i][0], pos[i][1] - prev[i][1]) > KEEPER_JUMP
                                          for i in (0, 16)):
            self.first, self.moved, self.goal = None, set(), None  # a keeper jumped: the kick-off places the players now
        apart = lambda p: 0 in p and their_keeper(p) is not None and abs(p[0][1] - p[their_keeper(p)][1]) > KEEPERS_APART
        if self.first is None or (self.goal is None and not apart(self.first) and apart(pos)):
            self.first, self.moved = dict(pos), set()  # (the keepers have reached their goals: learn from here)
        for i, p in pos.items():
            q = self.first.get(i)
            if q is None or math.hypot(p[0] - q[0], p[1] - q[1]) > 2: self.moved.add(i)
        if self.goal is None and apart(self.first):  # the two keepers frame the field
            k0, k1 = self.first[0], self.first[their_keeper(self.first)]
            self.top, self.bottom = min(k0[1], k1[1]) - 20, max(k0[1], k1[1]) + 20
            self.cx = (k0[0] + k1[0]) / 2
            self.goal = (k1[0], k1[1] - 14) if k1[1] < k0[1] else (k1[0], k1[1] + 14)
            half = 260 if self.bottom - self.top > 500 else 180  # 11 a side, or a mini-match
            ie2_match.FIELD = (self.cx - half, self.cx + half, self.top + 20, self.bottom - 20)
            ie2_match.SHOT_RANGE = 150 if half == 260 else int(os.environ.get("IE1_SHOT", "100"))  # a mini-match: shoot from inside the box
        if self.moved and len(self.moved) >= 4:
            on_ball = ie2_match.holder({i: p for i, p in pos.items() if i < 16}, [v / 4096 for v in b])  # (who kicks off may not have moved)
            act = {i: p for i, p in pos.items() if i in self.moved or i in (0, 16, on_ball)}
        elif self.goal:
            act = {i: p for i, p in pos.items() if self.top <= p[1] <= self.bottom}
        else:
            act = pos
        R[:] = [i for i in act if i < 16]; G[:] = [i for i in act if i >= 16]
        if self.goal: ie2_match.GOAL = self.goal
        cy, cx = struct.unpack('<2i', io.read(CAMERA, 8))
        return act, (cx, cy), (b[0] / 4096, b[1] / 4096, b[2] / 4096)


LAY = Layout()


def install():
    """Point ie2_match at IE1's memory; returns the Bot class to use. LAY.__init__() before a new match."""
    ie2_match.snap = LAY.snap
    ie2_match.MANAGER_PTR = None
    ie2_match.STYLUS = STYLUS  # the cartridge's own once snap() has read its code
    ie2_match.PLAY = PLAY
    ie2_match.DEFEND = True
    ie2_match.KEEPER_PLAYS = True
    return ie2_match.Bot

