"""IE2 match bot: plays a story match like a player, by touch, without writing game memory.

Usage: ie2_match.py EXE STATE SAV FRAMES WORKDIR
Policy: it only acts on screens it recognises. On the field: pass only along a lane no opponent
can cut (to Axel first, else to a free teammate nearer the goal); otherwise the ball holder runs
the way, among 24, that gains ground towards the goal while staying away from the opponents;
Axel shoots with his technique (Tornade de feu) near the goal. Duels take the left command. On the shot
choice of the friendly matches ("Choisir un tir!", red Tir / Lob) it touches Tir (then OK under the power gauge),
or with a file WORKDIR/tech the first shooting technique of the list that can be used.
After a goal it touches "Retour au match"; at half time and full time "Continuer" / "Quitter" on the statistics,
then A on the result board ("Victoire!").
Penalties (in the match and the shoot-out): a tap in one of the goal's five cells.
Set pieces: the field player nearest the ball is dragged to it ("Placez un joueur près du
ballon") or away from it ("trop près du ballon"), then Continuer. The kick itself ("Toucher l'endroit
où envoyer le ballon !": kick-off, corner, free kick) is read from memory (PLAY): the kicker sends the ball
to a teammate ahead (the star first) along a free lane, else to the teammate nearest the goal.
"Sortez votre stylet !" before a match is read from memory too (STYLUS): a touch in the middle.
A line of text over the field outside play (the names shown before a set piece) gets a touch.
Dialogues get A. Nothing else.
Memory (French cartridges of IE2; use_ie2en() for the English ones): players 0x02269F00 + 0x40*slot (x, y in 1/4096 of a pixel),
Raimon slots 0,3,4,6-13, opponents 16-26, Axel is slot 10 in the Tempête des Gémeaux match;
ball 0x020C4940; camera 0x020C476C (screen = world - camera, bottom screen).
"""
import math, os, struct, sys
from PIL import Image
import harness

# Slots 0-15: our team, 16-31: the opponents; empty slots are at (0, 0). Filled in by snap().
R = []; G = []
AXEL = 10  # the striker the story wants (Tempête des Gémeaux); STAR=None lets the bot pick
STAR = AXEL
IDLE = False  # True (or a file WORKDIR/idle): answer the menus only, never play the ball (a match to lose)
GOAL = (308, 22)
DEFEND = False  # True: when we do not have the ball, drag our nearest player onto it (ie1_match)
SHOT_RANGE = 150  # distance to the goal line from which the striker shoots
KEEPER_PLAYS = False  # True: our keeper (slot 0) with the ball passes like a field player (ie1_match)
FIELD = (40, 576, 40, 700)  # where a run may lead (x0, x1, y0, y1); ie1_match sets its own
# The match's memory on the French cartridges (BEEF, BEBF); use_ie2en() moves it to the European ones'.
PLAYERS, BALL, CAMERA = 0x02269F00, 0x020C4940, 0x020C476C
# The European cartridges (BEEP, BEBP, config/ie2en) load the bss and the heap 0x620 lower.
IE2EN_SHIFT = 0x620
# A pointer to the players (main bss), read at every snap() when set: the heap is not laid out the same
# on every cartridge (the European ones' players are at 0x02269CE0, 0x220 lower than the French ones') nor in a
# match between two players.
PLAYERS_PTR = 0x020E9378


# "Sortez votre stylet !": before some matches (IE2's story, IE1's friendly matches) the game shows this picture
# and waits for a touch. It is match scene 63, the screen of an overlay of its own (IE2: 71, IE1: 66; the match's
# table {scene, 0, flag, overlay} in ov001). Each screen is an object in the heap whose first word is its class
# (a table of methods in its overlay's .data) and whose second word is the scene manager. Many overlays share the
# bottom screen's area, so a class address alone could be another overlay's: the class's first method must also
# lie in the stylus overlay's code, i.e. that overlay is the one loaded. STYLUS = (scene manager, class, start and
# end of the overlay's .text). The object is looked for in the SCENE_SCAN bytes after the manager; it stays there
# (and the bot keeps touching the screen now and then) until the match intro replaces it.
STYLUS = (0x0219B920, 0x0216C3A8, 0x02169240, 0x0216C1C8)  # IE2, French cartridges: ov071
SCENE_SCAN = 0x20000  # (IE1, the first match of a new game: 0x12380 after the manager)
# Set pieces ("Toucher l'endroit où envoyer le ballon !": the kick-off, corners, free kicks): the match's play screen
# is the scene manager's current object (manager + 0x80) and its class is in ov001's .data. Its word +8 is the
# match state (4: the ball is in play or about to be; 0 before the kick-off, 0xb duels, 0x3c the names shown before
# a set piece...), its byte +0x20 is 1 once the play has started. While the game waits for the kick target, the state
# is 4 and nothing moves: no player, not the ball (in open play somebody always moves). The bot counts the frames
# without a move (SET_PIECE_STILL) while the state says play. PLAY = (scene manager, class of the play screen).
PLAY = (0x0219B920, 0x0212A908)  # IE2, French cartridges
SET_PIECE_STILL = 8
# A pointer to the scene manager (main bss), read when set: a match between two players opens it at another place of
# the heap than a story match (0x0219B7C0 instead of 0x0219B920).
MANAGER_PTR = 0x020C44F0


def manager(io, known):
    """The scene manager: where MANAGER_PTR says, else the place `known`."""
    p = struct.unpack('<I', io.read(MANAGER_PTR, 4))[0] if MANAGER_PTR else 0
    return p if 0x02000000 <= p < 0x02400000 - SCENE_SCAN else known


def use_ie2():
    """Back to the French cartridges of IE2: ie1_match.install() and use_ie2en() change this module for good, and a second
    game of the same process (the test suite) would be played on the other game's memory."""
    globals().update(_IE2)


def use_ie2en():
    """Read the European cartridges' memory (drive.py "bot N ie2en")."""
    global PLAYERS, BALL, CAMERA, PLAYERS_PTR, STYLUS, PLAY, MANAGER_PTR
    MANAGER_PTR = 0x020C44F0 - IE2EN_SHIFT
    PLAYERS, BALL, CAMERA = 0x02269CE0, 0x020C4940 - IE2EN_SHIFT, 0x020C476C - IE2EN_SHIFT
    PLAYERS_PTR = 0x020E9378 - IE2EN_SHIFT  # 0x020E9378 on the French cartridges
    STYLUS = tuple(a - IE2EN_SHIFT for a in STYLUS)  # not measured on these cartridges: the shift of the rest
    PLAY = tuple(a - IE2EN_SHIFT for a in PLAY)  # idem


class SceneWatch:
    """Is the stylus screen (STYLUS) up? Read from memory: the heap after the scene manager is scanned at most
    every RESCAN frames; in between, only the object found last is read again."""
    RESCAN = 30

    def __init__(self):
        self.at, self.scanned = None, -10 ** 9

    def loaded(self, io):
        """The stylus overlay is the one in its area: its class's first method is in its code."""
        _, cls, lo, hi = STYLUS
        return lo <= struct.unpack('<I', io.read(cls, 4))[0] < hi

    def stylus(self, io, f):
        if STYLUS is None: return False
        mgr, cls = manager(io, STYLUS[0]), STYLUS[1]
        if self.at is not None:
            if struct.unpack('<2I', io.read(self.at, 8)) == (cls, mgr) and self.loaded(io): return True
            self.at = None
        if f - self.scanned < self.RESCAN: return False
        self.scanned = f
        words = struct.unpack(f'<{SCENE_SCAN // 4}I', io.read(mgr, SCENE_SCAN))
        at = next((i for i in range(len(words) - 1) if words[i] == cls and words[i + 1] == mgr), None)
        if at is None or not self.loaded(io): return False
        self.at = mgr + 4 * at
        return True


def play_state(io):
    """(state, started) of the match's play screen (PLAY), or None when it is not the current screen."""
    if PLAY is None: return None
    mgr, cls = manager(io, PLAY[0]), PLAY[1]
    obj = struct.unpack('<I', io.read(mgr + 0x80, 4))[0]
    if not 0x02000000 <= obj < 0x02400000 - 0x24: return None
    head = io.read(obj, 0x24)
    if struct.unpack_from('<2I', head) != (cls, mgr): return None
    return struct.unpack_from('<I', head, 8)[0], head[0x20]


def players(io):
    if PLAYERS_PTR:
        p = struct.unpack('<I', io.read(PLAYERS_PTR, 4))[0]
        if 0x02000000 <= p < 0x02400000 - 32 * 0x40: return p
    return PLAYERS


# A match between two players (pair.py): the radar above is empty on the guest's console, so the places come from the
# roster (32 entries of 0xFC bytes: +0xE8 the place, +0xF4 the slot), and the guest's own team has the slots 16 to 31:
# they are swapped, so that slots 0 to 15 are always the bot's team. (roster, places, 1 when this console is the guest's)
VERSUS = None  # set by pair.py for the cartridge of the game
CAMERA_YX = False  # IE1 keeps the camera's y first


def versus_places(io):
    roster, places, away = VERSUS
    raw, at = io.read(roster, 32 * 0xFC), io.read(places, 0x60 * 0x20)
    swap = 16 if io.read(away, 1)[0] else 0
    pos = {}
    for i in range(32):
        place, = struct.unpack_from('<I', raw, i * 0xFC + 0xE8)
        slot, = struct.unpack_from('<H', raw, i * 0xFC + 0xF4)
        if slot >= 32 or not 0 <= place - places < len(at): continue
        x, y = struct.unpack_from('<2i', at, place - places)
        if x or y: pos[slot ^ swap] = (x / 4096, y / 4096)
    return pos


def snap(io):
    global GOAL
    pos = {}
    if VERSUS:
        pos = versus_places(io)
    else:
        raw = io.read(players(io), 32 * 0x40)
        for i in range(32):
            x, y = struct.unpack_from('<2i', raw, i * 0x40)
            if x or y: pos[i] = (x / 4096, y / 4096)
    R[:] = [i for i in pos if i < 16]; G[:] = [i for i in pos if i >= 16]
    if R and G:  # attack the side the opponents' keeper (the one deepest in their half) stands on
        up = sum(pos[i][1] for i in G) / len(G) < sum(pos[i][1] for i in R) / len(R)
        GOAL = (308, 22) if up else (308, 698)
    cam = struct.unpack('<2i', io.read(CAMERA, 8))  # noqa
    if CAMERA_YX: cam = cam[::-1]
    b = struct.unpack('<3i', io.read(BALL, 12))
    return pos, cam, (b[0] / 4096, b[1] / 4096, b[2] / 4096)


def holder(pos, ball, r=12):
    best = min(((math.hypot(x - ball[0], y - ball[1]), i) for i, (x, y) in pos.items()), default=None)
    return best[1] if best and best[0] < r else None


def scr(cam, x, y): return int(x - cam[0]), int(y - cam[1])
def clamp(x, y): return max(8, min(247, int(x))), max(20, min(170, int(y)))
def px(im, x, y): return im.getpixel((x, 192 + y))
def white_span(im, y0, y1):
    xs = [x for x in range(0, 256, 2) for y in range(y0, y1) if px(im, x, y) == (255, 255, 255)]
    return (min(xs), max(xs)) if xs else None


RED, LIST_ON = (214, 82, 99), (33, 57, 148)  # red command buttons; a technique of the list that can be used (grey: not)


def is_red(c): return c[0] > 90 and c[1] < 40 and c[2] < 40  # the lightning of the technique button


def short_label(im):
    """The right red button reads "Lob" (the shot choice), not "Coup de poing" (our keeper's duel): its white
    letters end before x 190."""
    xs = [x for x in range(146, 254) for y in range(168, 186) if px(im, x, y) == (255, 255, 255)]
    return bool(xs) and max(xs) < 190


def blue_button(c): return c[2] > 150 and c[2] > c[0] + 60
def red_button(c): return c[0] > 170 and c[1] < 150


def screen_state(path):
    """('duel'|'power'|'defense'|'next'|'stats'|'replay'|'result'|'shot'|'buttons'|'dialogue'|'play'|'kick'|'other', image) from the last capture."""
    if not os.path.exists(path): return None, None
    try: im = Image.open(path).convert('RGB')
    except Exception: return None, None
    if im.width > 256:  # in a wide window: the middle is what a DS shows
        side = (im.width - 256) // 2; im = im.crop((side, 0, side + 256, im.height))
    if px(im, 5, 176) == px(im, 250, 176) == RED and short_label(im): return 'shot', im  # friendly: "Choisir un tir!", Tir / Lob
    if px(im, 5, 176) == px(im, 210, 166) == RED and px(im, 250, 176) != RED: return 'power', im  # after Tir: a gauge, small OK
    if px(im, 5, 176) == px(im, 250, 176) and px(im, 5, 176) in ((74, 107, 214), RED): return 'duel', im  # blue: field duel, red: our keeper
    if px(im, 5, 176) == (74, 74, 74) and px(im, 250, 176) == LIST_ON: return 'right', im  # only the right technique can be used
    m = px(im, 128, 176)  # the button between the techniques: the way back (grey) or another page (red lightning)
    if px(im, 5, 176) == (74, 74, 74) and (px(im, 250, 176) == (74, 74, 74) or m == (66, 66, 66) or (m[0] > 200 and m[1] < 40)):
        return 'greyed', im  # one or two techniques, too few TP for them
    if px(im, 5, 176) == (33, 57, 148) and (px(im, 250, 176) == (33, 57, 148) or px(im, 4, 166) == px(im, 50, 166) == (33, 57, 148)):
        return 'defense', im  # defensive technique choice: two buttons (Le mur...) or one on the left ("Bloquer le tir adverse!")
    zone = [y for y in range(8, 190, 2) if px(im, 128, y) == (41, 66, 181) and px(im, 100, y) in ((41, 66, 181), (33, 49, 156))]
    if len(zone) >= 4 and (min(zone) > 130 or max(zone) < 60): return 'zone', im  # penalty: "Choisir la zone où tirer!" / "à protéger!"
    b = px(im, 180, 128)  # after a goal: "Revoir" (y 63) over "Retour au match" (y 128), two blue boxes whose shade pulses
    # (before "Continuer": a white line of the pitch may cross its two corners)
    if b == px(im, 180, 63) == px(im, 100, 118) == px(im, 100, 54) and b[2] > 100 and b[2] > b[0] + 40 and px(im, 180, 96) != b: return 'replay', im
    e = px(im, 20, 176)
    # (sand has that colour too: with the buttons of a set piece over it, it is not that page)
    placing = blue_button(px(im, 45, 184)) and any(red_button(px(im, x, 184)) for x in (183, 215))
    if e == px(im, 236, 176) and e[0] > 200 and e[1] > 200 and not placing: return 'next', im  # "Continuer" at half time and full time
    if all(px(im, x, 176) == (57, 57, 57) for x in (5, 20, 236, 250)): return 'next', im  # the line-up, its dark "Next" on the English, Spanish and Italian cartridges
    # half time / full time statistics: dark green panel, orange "(B) Continuer" or "(B) Quitter" button
    orange = any(q[0] > 200 and 90 < q[1] < 130 and q[2] < 30 for q in (px(im, x, 170) for x in range(104, 118)))
    if e == px(im, 236, 176) and e[1] > e[0] + 20 and e[1] < 120 and orange: return 'stats', im
    t = lambda x, y: im.getpixel((x, y))  # top screen: "Victoire!" / result board, points (brown) over motivation (blue)
    if t(24, 48) == t(232, 48) and 80 < t(24, 48)[0] < 200 and t(24, 48)[0] > t(24, 48)[1] > t(24, 48)[2] \
            and t(24, 104) == t(232, 104) == t(24, 120) and t(24, 104)[2] > t(24, 104)[0] + 60: return 'result', im
    r, g, _ = px(im, 128, 176)
    if r > 100 and g < 30 and (px(im, 5, 176) == (66, 66, 66) or px(im, 5, 176) == RED and px(im, 250, 176) == (66, 66, 66)):
        return 'shot', im  # technique button blinks (Tir greyed with Lob, or Lob alone)
    if placing:
        return 'buttons', im  # Début / Continuer + Menu, or Fuite + Début + Menu (IE1's random encounters)
    if px(im, 128, 170) == (33, 49, 66) and px(im, 250, 150) == (33, 49, 66): return 'dialogue', im
    if px(im, 241, 12) == (239, 74, 0) or sum(px(im, x, y) == (239, 74, 0) for x in range(230, 256) for y in range(2, 20)) >= 30:
        return 'play', im  # hand icon of open play (its orange outline; it is drawn a few pixels apart in some matches)
    n = sum(px(im, x, y) == (255, 255, 255) for x in range(0, 256, 2) for y in range(0, 14))
    g = px(im, 20, 12)
    w = white_span(im, 0, 14)
    pt_bar = px(im, 60, 19) == (214, 255, 189) or px(im, 100, 20) == (214, 255, 189)  # a technique scene
    floor = min(g) > 115 and max(g) < 240 and max(g) - min(g) < 50  # a grey floor: a mini-match in IE1's computer room, in the hospital's yard
    if 40 < n < 200 and not pt_bar and w and abs(w[0] + w[1] - 256) < 24 and (g[1] > g[0] + 40 or (g[0] > 150 and g[1] > 90 and g[2] < 120) or floor) \
            and px(im, 128, 100) != (255, 255, 255):
        return 'kick', im  # one centred line of text over the field (not a score header, a fade, a technique scene)  # "Toucher l'endroit où envoyer le ballon !"
    return 'other', im


def seg_dist(p, a, b):
    ax, ay = a; bx, by = b; vx, vy = bx - ax, by - ay; L = vx * vx + vy * vy or 1
    t = max(0, min(1, ((p[0] - ax) * vx + (p[1] - ay) * vy) / L))
    return math.hypot(p[0] - ax - t * vx, p[1] - ay - t * vy)


class Bot:
    def __init__(self, log):
        self.plan, self.log, self.last, self.frozen, self.wait = [], log, None, 0, 0
        self.scenes = SceneWatch()

    def say(self, s): self.log.write(s + "\n"); self.log.flush()

    # plan items: ('s', x, y) screen point, ('w', x, y) world point (converted with the live camera),
    # ('k', key) a key, None for nothing
    def tap_s(self, x, y): self.plan += [('s', x, y)] * 3 + [None] * 4
    def tap_w(self, x, y): self.plan += [('w', x, y)] * 3 + [None] * 4

    def visible(self, cam, p):
        x, y = scr(cam, *p); return 6 <= x <= 250 and 18 <= y <= 168

    def lane_clear(self, pos, a, b, margin=26):
        return all(seg_dist(pos[g], a, b) > margin for g in G) and min(math.hypot(pos[g][0] - b[0], pos[g][1] - b[1]) for g in G) > 30

    def run_dir(self, pos, me, goal):
        x, y = pos[me]; best = None
        for k in range(24):
            a = 2 * math.pi * k / 24; tx, ty = x + 55 * math.cos(a), y + 55 * math.sin(a)
            if not (FIELD[0] <= tx <= FIELD[1] and FIELD[2] <= ty <= FIELD[3]): continue
            score = math.hypot(goal[0] - x, goal[1] - y) - math.hypot(goal[0] - tx, goal[1] - ty)
            for g in G:
                d = seg_dist(pos[g], (x, y), (tx, ty))
                if d < 50: score -= (50 - d) * 1.6
            if best is None or score > best[0]: best = (score, tx, ty)
        return best

    def field(self, f, pos, cam, h, kick):
        me = pos[h]; star = STAR if STAR in pos else None
        gd = lambda p: abs(p[1] - GOAL[1])  # distance to the goal line we attack
        pressed = min(math.hypot(pos[g][0] - me[0], pos[g][1] - me[1]) for g in G) < 40
        # 1. a pass along a free lane: the star first, else a teammate nearer the goal
        mates = ([star] if star is not None else []) + sorted((i for i in R if i not in (0, h, star)), key=lambda i: gd(pos[i]))
        if h == star and not kick and not pressed:  # the star keeps the ball unless he is shut in
            b = self.run_dir(pos, h, GOAL)
            if b and b[0] > 0: mates = []
        for m in mates:
            if m == h: continue
            if m != star and gd(pos[m]) > gd(me) - (0 if pressed else 30): continue
            if (self.visible(cam, pos[m]) or m == star) and self.lane_clear(pos, me, pos[m]):
                if self.visible(cam, pos[m]): self.tap_w(pos[m][0], pos[m][1] - 8)
                else: self.tap_s(*clamp(*scr(cam, *pos[m])))  # off screen: the edge on his side
                self.plan += [None] * 25
                self.say(f"{f} pass {h}->{m}"); return
        if kick:  # a kick must go somewhere: the free spot ahead, away from opponents
            b = self.run_dir(pos, h, GOAL)
            if b: self.tap_w(b[1], b[2]); self.plan += [None] * 25; self.say(f"{f} kick"); return
        # 2. near the goal: shoot (the star only, when there is one)
        if (h == star or star is None) and h != 0 and gd(me) < SHOT_RANGE:
            gx, gy = clamp(*scr(cam, *GOAL)); self.tap_s(gx, gy); self.plan += [None] * 25
            self.say(f"{f} shot"); return
        # 3. run: drag a short path from the holder the best way
        tgt = GOAL if star is None or h == star else (pos[star][0], pos[star][1] + (40 if GOAL[1] > 360 else -40))
        b = self.run_dir(pos, h, tgt)
        if not b: return
        _, tx, ty = b
        self.plan += [('h',)] * 3 + [('w', me[0] + (tx - me[0]) * k / 10, me[1] + (ty - me[1]) * k / 10) for k in range(1, 11)] + [None] * 18
        self.say(f"{f} run {h} to {round(tx)},{round(ty)}")

    def __call__(self, io, f):
        pos, cam, ball = snap(io); h = holder(pos, ball)
        cur = f"{io.dir}/cur.bmp"; u, im = screen_state(cur)
        if f % 2 == 0: io.shot(cur)
        if f % 100 == 0 and R: self.say(f"{f} {u} ball={tuple(round(v) for v in ball)} holder={h} goal={GOAL[1]}")
        key = (round(ball[0]), round(ball[1]))
        self.frozen = self.frozen + 1 if key == self.last else 0; self.last = key
        u = self.read_set_piece(io, f, pos, ball, u)
        if self.plan:
            it = self.plan.pop(0)
            if it is None: return "-", -1, -1
            if it[0] == 'k': return it[1], -1, -1
            if it[0] == 'c':  # after a technique: still on the list (too few TP, greyed)? back to the duel's commands
                if im is not None and px(im, 2, 166) == (222, 222, 222) and px(im, 5, 176) != (74, 107, 214):
                    self.notech = f + 400; self.tap_s(128, 176); self.plan += [None] * 30; self.say(f"{f} technique greyed, back")
                return "-", -1, -1
            if it[0] == 'p':  # the shot technique list is open (two a page): the first one that can be used
                if im is not None and px(im, 5, 176) == LIST_ON: self.tap_s(40, 176); self.say(f"{f} technique, left")
                elif im is not None and px(im, 250, 176) == LIST_ON: self.tap_s(200, 176); self.say(f"{f} technique, right")
                elif im is not None and is_red(px(im, 128, 176)) and len(it) < 2:  # a red lightning: the next page
                    self.tap_s(128, 176); self.plan += [None] * 30 + [('p', 2)]; self.say(f"{f} technique, next page")
                    return "-", -1, -1
                else: self.notech = f + 400; self.tap_s(128, 176); self.say(f"{f} no technique usable, back")
                self.plan += [None] * 40 + [('c',)]; return "-", -1, -1
            if it[0] == 'h':
                if self.holder_at_plan not in pos: self.plan = []; return "-", -1, -1  # no longer on the field read
                x, y = scr(cam, *pos[self.holder_at_plan]); return "-", x, y - 6
            x, y = (it[1], it[2]) if it[0] == 's' else scr(cam, it[1], it[2])
            return "-", *clamp(x, y)
        m = 'kick' if u == 'set piece' else u
        if m in ('shot', 'duel', 'defense', 'kick') and os.path.exists(f"{io.dir}/manual") and f > getattr(self, 'nostop', 0) \
                and m in (open(f"{io.dir}/manual").read().split() or [m] if m != 'kick' else open(f"{io.dir}/manual").read().split()):  # a file WORKDIR/manual (its words: the screens; "kick" only when named)
            self.stop, self.nostop = m, f + 200  # hand the choice to the driver (drive.py stops)
            self.say(f"{f} {m}, stopped for a manual choice"); return "-", -1, -1
        if u == 'dialogue':
            self.plan = [('k', 'A')] * 2 + [None] * 10; return "-", -1, -1
        if self.scenes.stylus(io, f):  # "Sortez votre stylet !" (read from memory): a touch in the middle
            if f >= getattr(self, 'next_stylus', 0):
                self.next_stylus = f + 90
                self.tap_s(128, 96); self.say(f"{f} stylus prompt, touch")
            return "-", -1, -1
        if u == 'duel':
            if os.path.exists(f"{io.dir}/tech") and f > getattr(self, 'notech', 0):  # a file WORKDIR/tech: the first technique
                self.tap_s(128, 176); self.plan += [None] * 30; self.tap_s(55, 176); self.plan += [None] * 40 + [('c',)]
                self.say(f"{f} duel, technique"); return "-", -1, -1
            self.tap_s(55, 176); self.plan += [None] * 20; self.say(f"{f} duel"); return "-", -1, -1
        if u == 'defense':  # left idle, the game waits: take the first technique
            self.tap_s(40, 176); self.plan += [None] * 40; self.say(f"{f} defensive technique"); return "-", -1, -1
        if u == 'right':  # the left technique is greyed (too few TP), the right one is not
            self.tap_s(200, 176); self.plan += [None] * 40; self.say(f"{f} technique on the right"); return "-", -1, -1
        if u == 'next':
            self.tap_s(228, 176); self.plan += [None] * 60; self.say(f"{f} continue"); return "-", -1, -1
        if u == 'stats':
            self.tap_s(128, 170); self.plan += [None] * 60; self.say(f"{f} statistics, continue"); return "-", -1, -1
        if u == 'result':  # after full time: A through the points, the experience and the team levels
            self.plan = [('k', 'A')] * 2 + [None] * 60; self.say(f"{f} result"); return "-", -1, -1
        if u == 'zone':  # a penalty, in the match or the shoot-out: one of the 5 cells of the goal (sides: 2 rows; the
            ys = [y for y in range(8, 190, 2) if px(im, 128, y) == (41, 66, 181)]  # line between the rows takes no touch)
            self.pk = getattr(self, 'pk', -1) + 1
            dx, dy = ((0, 0), (-43, -8), (42, 8), (-43, 8), (42, -8))[self.pk % 5]
            self.tap_s(128 + dx, (min(ys) + max(ys)) // 2 + dy); self.plan += [None] * 60
            self.say(f"{f} penalty zone {dx:+d} {dy:+d}"); return "-", -1, -1
        if u == 'replay':
            self.tap_s(128, 128); self.plan += [None] * 60; self.say(f"{f} back to the match"); return "-", -1, -1
        if u == 'shot' and px(im, 5, 176) == RED:  # friendly matches: Tir / technique / Lob, all usable
            if os.path.exists(f"{io.dir}/tech") and f > getattr(self, 'notech', 0):  # with WORKDIR/tech: a technique
                self.tap_s(128, 176); self.plan += [None] * 30 + [('p',)]; self.say(f"{f} shot choice, technique")
            else:
                self.tap_s(55, 176); self.plan += [None] * 20; self.say(f"{f} shot choice, Tir")
            return "-", -1, -1
        if u == 'power':  # "Définir la puissance du tir!" after Tir: the gauge as it is, OK (the game waits for it)
            self.tap_s(224, 176); self.plan += [None] * 40; self.say(f"{f} shot power, OK"); return "-", -1, -1
        if u == 'shot':  # the story's first match: Tir and Lob greyed, the technique button blinks
            self.tap_s(128, 176); self.plan += [None] * 20; self.tap_s(40, 176); self.plan += [None] * 40
            self.say(f"{f} technique shot"); return "-", -1, -1
        if u == 'buttons':
            l1 = white_span(im, 34, 48)
            if l1:  # a field player must move: near the ball, or away when "trop près"
                away = l1[1] - l1[0] > 120
                bs = scr(cam, ball[0], ball[1])
                ys = [(x, y) for x in range(0, 256, 2) for y in range(66, 165, 2) if px(im, x, y) == (214, 181, 16)]
                # (the same ball again: the drag took nobody and moved the view, so the next one of ours)
                self.placed = (ball, self.placed[1] + 1) if getattr(self, 'placed', (None, 0))[0] == ball else (ball, 0)
                a = self.nearest_ours(pos, cam, ball, 0 if away else self.placed[1])
                if a or ys:
                    n0 = a or min(ys, key=lambda q: (q[0] - bs[0]) ** 2 + (q[1] - bs[1]) ** 2)
                    cl = [q for q in ys if abs(q[0] - n0[0]) < 10 and abs(q[1] - n0[1]) < 12]
                    a = a or (sum(q[0] for q in cl) // len(cl), sum(q[1] for q in cl) // len(cl))
                    if away:
                        vx, vy = a[0] - bs[0], a[1] - bs[1]; n = math.hypot(vx, vy) or 1
                        b = clamp(a[0] + vx / n * 50 + (-40 if bs[0] > 200 else 40 if bs[0] < 56 else 0), a[1] + vy / n * 50)
                    else:
                        b = clamp(bs[0], bs[1] - 6)
                    self.plan += [('s', *a)] * 4 + [('s', int(a[0] + (b[0] - a[0]) * k / 15), int(a[1] + (b[1] - a[1]) * k / 15)) for k in range(16)] + [None] * 20
                    self.say(f"{f} place {'away' if away else 'near'} {a}->{b}")
            if blue_button(px(im, 20, 184)) and not blue_button(px(im, 72, 184)) and blue_button(px(im, 128, 184)):  # Fuite, Début, Menu: Début is the middle one
                self.tap_s(128, 178)
            else:
                self.tap_s(72, 178)
            self.plan += [None] * 40; return "-", -1, -1
        if u == 'set piece' and R and G:
            self.set_piece(f, pos, cam, ball); return "-", -1, -1
        if u == 'touch':  # a line of text over the field outside play (the names before the kick-off...): a touch goes on
            if f >= getattr(self, 'next_touch', 0):
                self.next_touch = f + 60; self.tap_s(128, 96); self.say(f"{f} text over the field, touch")
            return "-", -1, -1
        if u in ('play', 'kick') and R and G and h in R and (h != 0 or KEEPER_PLAYS) and not (u == 'play' and (IDLE or os.path.exists(f"{io.dir}/idle"))):  # idle still kicks off  # the slots fill in after Début
            self.holder_at_plan = h
            self.field(f, pos, cam, h, u == 'kick'); return "-", -1, -1
        if (DEFEND or os.path.exists(f"{io.dir}/defend")) and u == 'play' and R and G and h not in R and not (IDLE or os.path.exists(f"{io.dir}/idle")):
            self.defend(f, pos, cam, ball); return "-", -1, -1
        if u == 'kick' and self.frozen > 120:  # nobody seems to have the ball (the hospital's yard, IE1): anywhere, in turn
            self.frozen, self.blind = 0, getattr(self, 'blind', -1) + 1
            x, y = ((128, 90), (210, 60), (50, 60), (128, 40))[self.blind % 4]
            self.tap_s(x, y); self.say(f"{f} kick, blind, to {x},{y}"); return "-", -1, -1
        if u == 'greyed':
            self.notech = f + 400; self.tap_s(128, 176); self.plan += [None] * 30  # the next page, or Tir / Lob back:
            self.say(f"{f} techniques greyed, commands"); return "-", -1, -1        # the middle button brings Tir / Lob back
        if u == 'other' and self.frozen > 120:
            self.frozen = 0; self.plan = [('k', 'A')] * 2 + [None] * 10
        return "-", -1, -1

    def nearest_ours(self, pos, cam, ball, skip=0):
        """Where our field player nearest the ball (or the next ones: skip) stands on the screen, as memory tells it; None when he is not on it
        (then the yellow shirts are looked for: the one meant may be under the text, or another one seen first)."""
        ours = [i for i in R if i != 0 and i in pos]
        if not ours: return None
        ours.sort(key=lambda i: math.hypot(pos[i][0] - ball[0], pos[i][1] - ball[1]))
        x, y = pos[ours[skip % len(ours)]]
        x, y = scr(cam, x, y - 8)
        return (x, y) if 4 <= x <= 251 and 4 <= y <= 168 else None

    def read_set_piece(self, io, f, pos, ball, u):
        """The screen as memory tells it: 'set piece' while the game waits for the kick target (PLAY state 4, play
        started, nothing moved for SET_PIECE_STILL frames); a picture taken for one ('kick') outside play is 'touch'.
        Pictures alone decide until the play screen has been found once (another cartridge, another match screen)."""
        st = play_state(io)
        if st is not None: self.play_seen = True
        if not getattr(self, 'play_seen', False): return u
        key = (tuple(sorted(pos.items())), ball)
        self.still = getattr(self, 'still', 0) + 1 if key == getattr(self, 'still_key', None) else 0
        self.still_key = key
        if st is not None and st[0] == 4 and st[1] == 1 and self.still >= 2:  # (the game moves things every other frame)
            return 'set piece' if self.still >= SET_PIECE_STILL else 'wait'
        if u == 'kick': return 'touch' if st is None or st[0] != 4 else 'play'
        return u

    def set_piece(self, f, pos, cam, ball):
        """The kick of a set piece: to a teammate in front of the goal (the star first), along a free lane if one is."""
        if self.plan: return
        ours = [i for i in R if i != 0]
        if not ours: return
        k = min(R, key=lambda i: math.hypot(pos[i][0] - ball[0], pos[i][1] - ball[1]))  # the kicker
        if math.hypot(pos[k][0] - ball[0], pos[k][1] - ball[1]) > 40: return  # theirs to take
        gd = lambda p: abs(p[1] - GOAL[1])
        mates = [i for i in ours if i != k and math.hypot(pos[i][0] - pos[k][0], pos[i][1] - pos[k][1]) > 40]
        star = STAR if STAR in mates else None
        free = [i for i in mates if self.lane_clear(pos, pos[k], pos[i])]
        order = ([star] if star in free else []) + sorted(free, key=lambda i: gd(pos[i])) + sorted(mates, key=lambda i: gd(pos[i]))
        self.set_tries = getattr(self, 'set_tries', 0) + 1 if getattr(self, 'set_at', None) == ball[:2] else 0
        self.set_at = ball[:2]
        if order:
            m = order[self.set_tries % len(order)]  # the game took no kick from the last touch: the next one
            x, y = scr(cam, pos[m][0], pos[m][1] - 8)
            self.say(f"{f} set piece {k}->{m}")
        else:
            x, y = scr(cam, *GOAL); self.say(f"{f} set piece {k}->goal")
        self.tap_s(*clamp(x, y)); self.plan += [None] * 30

    def defend(self, f, pos, cam, ball):
        """The opponents have the ball (or nobody): drag our field player nearest to it onto it."""
        ours = [i for i in R if i != 0 and self.visible(cam, pos[i])]
        if not ours or not self.visible(cam, ball[:2]): return
        me = min(ours, key=lambda i: math.hypot(pos[i][0] - ball[0], pos[i][1] - ball[1]))
        x, y = pos[me]
        self.plan += [('s', *clamp(*scr(cam, x, y - 6)))] * 3 + \
            [('w', x + (ball[0] - x) * k / 8, y - 6 + (ball[1] - y) * k / 8) for k in range(1, 9)] + [None] * 10
        self.say(f"{f} defend {me} to the ball")

_IE2 = {name: globals()[name] for name in ("snap", "GOAL", "FIELD", "SHOT_RANGE", "DEFEND", "KEEPER_PLAYS", "CAMERA_YX", "PLAYERS",
                                          "BALL", "CAMERA", "PLAYERS_PTR", "STYLUS", "PLAY", "MANAGER_PTR")}


if __name__ == "__main__":
    exe, state, sav, frames, d = sys.argv[1:6]
    if len(sys.argv) > 6: STAR = None if sys.argv[6] == "-" else int(sys.argv[6])
    os.makedirs(d, exist_ok=True)
    with open(f"{d}.botlog", "w") as log:
        harness.run(exe, d, int(frames), Bot(log), state=state, sav=sav)
