"""The "Formation" page against the cartridge's screen (runtime/src/native_formation.cpp): the same swaps, formations and
key players on both, each in its own way (the arrows and the buttons there, the page's areas here), then the game's
memory compared. IE1 only, the menu's "Match". Needs a game built from your own cartridge and a savestate of the field;
nothing of the game is written to the repository.

    python3 tools/bot/formation_compare.py play EXE WORKDIR SAV STATE FILES OUT [--native] [--seeds 0-19] [--changes 12]
    python3 tools/bot/formation_compare.py diff OUT_DS OUT_PAGE

FILES: the cartridge's extracted files (build/extract-ie1/retail/files).
play: loads the savestate STATE (slot file of this very build, taken on the field with the menu closed), and for each
seed gives the club some of the 16 formations and the players some of the story's bans, makes the changes drawn from the
seed, and keeps after each one the roster, the team's tables and the save's part. diff and the exit status:
inventory_compare.py.
"""
import random
import sys

import inventory_compare as inventory
import team_compare as team
from inventory_compare import BAG, KEPT, ROSTER, TABLES, Hand, Lost, keep, u16

FORMATION, INVENTORY = 0x5A, 0x8D
OPTION, SHAPES, PICK, SET, MENU = 0x40, 0x38, 0x100, 0x200, 0x180  # areas
KIND = 14
UP, DOWN, LEFT, RIGHT = "UP", "DOWN", "LEFT", "RIGHT"


class Pitch(Hand):
    def look(self):
        super().look()
        self.at = [0] * 16
        for i in range(16):
            e = team.u32(self.g, ROSTER + 0x81F0 + 4 * i)
            spot = self.g.read(e + 0xB7, 1)[0] if e else 0
            if 0 < spot <= 16 and self.g.read(e + 0xF0, 1)[0] & 1: self.at[spot - 1] = u16(self.g.read(e + 0x42, 2), 0)
        self.shapes = [i for i in range(1024) if self.bag[i] and self.kind[i] == KIND]

    def open(self):
        self.tap("X", 90)
        self.tap(DOWN, 20)
        self.tap(DOWN, 20)
        self.tap("A", 60)
        self.tap("A", 100)
        self.until(lambda: self.scene() == (FORMATION,) * 2, "the screen did not open")
        for _ in range(60): self.g.step()
        if (team.u32(self.g, team.GAME.scenes + 0x80) == 0) != isinstance(self, Page): raise Lost("the wrong kind of screen is open")


class Cartridge(Pitch):
    def __init__(self, g, files):
        super().__init__(g, files)
        with open(files + "/data_iz/logic/fmtsm.dat", "rb") as f: self.places = f.read()

    def word(self, at): return team.u32(self.g, team.u32(self.g, team.GAME.scenes + 0x80) + at)
    def mode(self, *which): self.until(lambda: self.word(0x28) in which, f"mode {self.word(0x28)}, not {which}", 120)

    def go(self, to):  # by the arrows of the formation's own table: up, down, left, right
        row = 96 * u16(self.g.read(TABLES + 0x17C + 0x22, 2), 0) + 32
        beside = lambda spot: self.places[row + 4 * (spot - 1):row + 4 * spot]
        for _ in range(30):
            now = self.word(0x578)
            if now == to + 1: return
            paths, seen = [(now, [])], {now}
            while paths:
                spot, keys = paths.pop(0)
                if spot == to + 1: break
                for key, other in zip((UP, DOWN, LEFT, RIGHT), beside(spot)):
                    if other and other not in seen: seen.add(other), paths.append((other, keys + [key]))
            else: raise Lost(f"no way from {now} to {to + 1}")
            self.tap(keys[0], 14)
        raise Lost(f"place {to + 1} not reached")

    def swap(self, a, b):
        self.go(a)
        self.tap("A", 30)
        if self.word(0x28) == 2:
            self.go(b)
            self.tap("A", 60)
            if self.word(0x28) == 2: self.tap("B", 40)
        if self.word(0x28) == 3: self.tap("A", 40)  # "cannot"
        for _ in range(3):
            if self.word(0x28) == 0: break
            self.tap("B" if self.word(0x28) != 3 else "A", 40)
        self.mode(0)

    def options(self, line):
        self.tap("Y", 40)
        self.mode(4)
        for _ in range(8):
            if self.word(0xEDC) == line: break
            self.tap(DOWN, 14)
        self.tap("A", 50)

    def shape(self, line):
        self.options(0)
        self.mode(1)
        for _ in range(24):
            now = self.word(0x580)
            if now == line: break
            self.tap(("R" if line > now else "L") if now // 8 != line // 8 else DOWN if line > now else UP, 30)
        else: raise Lost(f"formation {line} not reached, on {now}")
        self.tap("A", 60)
        self.mode(0)

    def star(self, place):
        self.go(place)
        self.options(1)
        self.mode(0)


class Page(Pitch):
    def mode(self): return self.g.read(KEPT + 4, 1)[0]

    def pick(self, place):
        self.click(PICK + place)
        if self.mode() == 0 and self.g.read(KEPT + 5, 1)[0] != place: raise Lost("the place was not chosen")

    def swap(self, a, b):
        if self.g.read(KEPT + 5, 1)[0] != a: self.click(PICK + a)
        self.click(PICK + a)
        if self.mode() == 1: self.click(PICK + b, 10)
        if self.mode() == 1: self.tap("B")  # refused

    def shape(self, line): self.click(SET + line, 10)

    def star(self, place):
        self.click(MENU + place)
        self.click(OPTION + 1, 10)


def prepare(h, seed):
    r = random.Random(~seed)
    poke = lambda at, data: h.g.run(f"poke {at:x} {data.hex()}")
    for i in range(1, 490):  # the 16 formations of the game; the ones after them are leftovers it cannot take
        if h.kind[i] == KIND and not h.g.read(BAG + i, 1)[0]: poke(BAG + i, bytes([r.random() < 0.7]))
    for i in range(16 if seed % 2 else 0):
        e = team.u32(h.g, ROSTER + 0x81F0 + 4 * i)
        if e: poke(e + 0xBA, (u16(h.g.read(e + 0xBA, 2), 0) & ~0x320 | r.choice((0, 0, 0, 0x20, 0x100, 0x200))).to_bytes(2, "little"))


def play(h, seed, count):
    h.g.run("sl 1")
    for _ in range(40): h.g.step()
    prepare(h, seed)
    r = random.Random(seed)
    out = {"seen": [], "error": ""}
    todo = ""
    try:
        h.open()
        for _ in range(count):
            h.look()
            x = r.random()
            people = [i for i in range(16) if h.at[i]]
            if x < 0.65:
                todo = ("swap", r.choice(people), r.choice(people if r.random() < 0.85 else range(16)))
                if todo[1] != todo[2]: h.swap(*todo[1:])
            elif x < 0.88:
                todo = ("formation", r.randrange(len(h.shapes)))
                h.shape(todo[1])
            else:
                todo = ("key player", r.choice(people))
                h.star(todo[1])
            out["seen"].append((todo, keep(h.g)))
        h.leave()
    except Lost as e: out["error"] = f"{todo}: {e}"
    out["seen"].append(("left", keep(h.g)))
    out["sound"] = h.g.read(team.GAME.sound_error, 4).hex()
    return out


if __name__ == "__main__":
    inventory.play, inventory.Page, inventory.Cartridge, inventory.__doc__ = play, Page, Cartridge, __doc__
    sys.exit(inventory.main())
