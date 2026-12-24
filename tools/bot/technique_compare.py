"""The "Techniques" page against the cartridge's screen (runtime/src/native_techniques.cpp): the same techniques learnt from
manuals and the same partners chosen on both, each in its own way (the arrows and the buttons there, the page's areas
here), then the game's memory compared. Needs a game built from your own cartridge and a savestate of the field;
nothing of the game is written to the repository.

    python3 tools/bot/technique_compare.py play EXE WORKDIR SAV STATE FILES OUT [--native] [--seeds 0-19] [--changes 12]
    python3 tools/bot/technique_compare.py diff OUT_DS OUT_PAGE

As inventory_compare.py, whose command line this is. Before each seed manuals are put in the bag, and some players are
given techniques done by several, or two of a manual's. A manual is drawn by its line in the list, so two lists that
differ show too, and players who cannot learn it or be a partner are drawn as well: both sides have to refuse.
"""
import os
import random
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import inventory_compare as inventory  # noqa: E402
import team_compare as team  # noqa: E402
from inventory_compare import Lost, tables, u16  # noqa: E402

TECHNIQUES, MANUAL = 0x5C, 15
OPTION, SLOT, PLAYER, PLACE, MATE, LEARN, YES, NO, OPTIONS = 0x40, 0x50, 0x60, 0x70, 0x100, 0x2000, 0x1A, 0x1B, 0x37  # TechArea
COMMANDS = {team.Ie1: 0xBB8, team.Ie2: 0xC1C}  # from the tables: the techniques', 28 bytes each
KEYS = {team.Ie1: ("DOWN", "A", "DOWN", "DOWN"), team.Ie2: ("DOWN",)}  # in the field's menu


class Hand:
    """What is common to the two ways, over inventory_compare's."""

    def setup(self):
        table = team.u32(self.g, tables() + COMMANDS[team.base()])
        rows = self.g.read(table, 28 * 128) + self.g.read(table + 28 * 128, 28 * 128) + self.g.read(table + 28 * 256, 28 * 128) + self.g.read(table + 28 * 384, 28 * 128)
        self.needs = [rows[i * 28 + 10] for i in range(512)]
        self.asks = [rows[i * 28 + 11] for i in range(512)]
        at = team.u32(self.g, tables() + team.GAME.items)
        self.teaches = [u16(self.g.read(at + i * 48 + 0x22, 2), 0) & 0x3FF if k == MANUAL else 0 for i, k in enumerate(self.kind)]

    def look(self):
        super().look()
        for w in self.who:
            r = self.g.read(w["at"] + 0x7C, 0x28)
            w["mates"] = [u16(r, 2 * i) for i in range(12)]
            w["known"] = [u16(r, 0x1C + 2 * i) for i in range(6)]
            w["flags"] = u16(self.g.read(w["at"] + 0xBA, 2), 0)

    def manuals(self): return sum(1 for i in range(1024) if self.bag[i] and self.kind[i] == MANUAL and i in self.sorted)

    def open(self):
        self.tap("X", 90)
        for key in KEYS[team.base()]: self.tap(key, 40)
        self.tap("A", 100)
        self.until(lambda: self.scene() == (TECHNIQUES,) * 2, "the screen did not open")
        for _ in range(40): self.g.step()
        if (team.u32(self.g, team.GAME.scenes + 0x80) == 0) != isinstance(self, Page): raise Lost("the wrong kind of screen is open")

    def leave(self):
        self.tap("B", 40)
        self.until(lambda: self.scene()[1] != TECHNIQUES, "the screen did not close")
        for _ in range(60): self.g.step()


class Cartridge(Hand, inventory.Cartridge):
    """The screen's lists, 0xD4 bytes each: the line, how many, how many shown, the first."""
    def list(self, n): return lambda: self.word(0x174 + 0xD4 * n)

    def to_player(self, who):
        for _ in range(18):
            if self.half(0x1C) == who["uid"]: return
            self.tap("RIGHT", 40)
        raise Lost("the player was not reached")

    def learn(self, who, line, forget, yes):
        self.to_player(who)
        self.tap("Y", 40)
        self.mode(2)
        self.walk(self.list(1), 0)
        self.tap("A", 50)
        self.mode(3)
        for _ in range(40):
            if self.list(2)() // 8 == line // 8: break
            self.tap("R", 20)
        self.walk(self.list(2), line)
        self.tap("A", 50)
        self.mode(3, 4, 8, 9, 10)  # 3: a manual that teaches nothing
        if self.word(0x10) == 4:
            self.walk(self.list(2), forget)
            self.tap("A", 50)
            self.mode(7)
        if self.word(0x10) in (7, 8):
            if yes: self.tap("LEFT", 16)
            self.tap("A", 50)
            self.mode(3, 11)
        self.tap("A" if self.word(0x10) != 3 else "B", 50)  # what it says, then back
        for _ in range(4):
            if self.word(0x10) == 1: break
            self.tap("B", 50)
        self.mode(1)

    def partners(self, who, slot, mates):
        self.to_player(who)
        self.walk(self.list(0), slot)
        self.tap("A", 50)
        self.mode(1, 5)
        if self.word(0x10) == 1: return  # refused
        taken = False
        for place, uid in enumerate(mates):
            self.walk(self.list(2), place)
            self.tap("A", 50)
            self.mode(6)
            lines = [self.half(0x814 + 6 * i) for i in range(self.word(0x2014))]
            if uid not in lines: raise Lost("the partner is not in the list")
            self.walk(self.list(3), lines.index(uid))
            self.tap("A", 50)
            if self.word(0x10) == 6: self.tap("B", 50)  # refused
            else: taken = True
            self.mode(5)
        if taken: self.walk(self.list(2), len(mates))
        self.tap("A" if taken else "B", 50)  # with nothing chosen, "OK" would still drop a partner who has left the club
        self.mode(1)

    def change_form(self, who):
        self.to_player(who)
        self.tap("X", 60)


class Page(Hand, inventory.Page):
    def now(self): return self.g.read(team.GAME.kept + 6, 1)[0]

    def learn(self, who, line, forget, yes):
        self.click(PLAYER + self.who.index(who))
        self.click(OPTIONS)
        self.click(OPTION)
        while line >= u16(self.g.read(team.GAME.kept + 18, 2), 0) + 8: self.click(0x0C)
        self.click(LEARN + line, 10)
        if self.now() == 3: self.click(SLOT + 4 + forget)
        if self.now() == 4: self.click(YES if yes else NO, 60)
        if self.now() == 1: self.tap("B")

    def partners(self, who, slot, mates):
        self.click(PLAYER + self.who.index(who))
        self.click(SLOT + slot)
        if self.now() == 0: return
        for place, uid in enumerate(mates):
            if self.now() == 0: self.click(SLOT + slot)
            if len(mates) > 1: self.click(PLACE + place)
            self.click(MATE + (1 + [w["uid"] for w in self.who].index(uid) if uid else 0), 40)  # a manual is not taken in the half second after a change
        for _ in range(3):
            if self.now(): self.tap("B")

    def change_form(self, who):
        self.click(PLAYER + self.who.index(who))
        self.tap("X", 60)


def prepare(h, seed):
    if not hasattr(h, "needs"): h.setup()
    r = random.Random(~seed)
    poke = lambda at, data: h.g.run(f"poke {at:x} {data.hex()}")
    chance = r.choice((0.03, 0.1, 0.25))
    manuals = [i for i in range(1024) if h.kind[i] == MANUAL and i in h.sorted]
    for i in manuals: poke(team.GAME.bag + i, bytes([r.choice((1, 1, 2, 99)) if h.teaches[i] and r.random() < chance else 0]))  # five "reserved" ones have no name
    h.look()
    several = [i for i in range(512) if h.needs[i] and h.asks[i]]
    for w in h.who:
        put = lambda slot, id: poke(w["at"] + 0x98 + 2 * slot, id.to_bytes(2, "little"))
        if r.random() < 0.7: put(r.randrange(4), r.choice(several))
        taught = r.sample([i for i in manuals if h.teaches[i]], 2)
        for i in range(r.choice((0, 1, 2, 2))): put(4 + i, h.teaches[taught[i]])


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
            who, x = r.choice(h.who), r.random()
            joint = [(w, i) for w in h.who for i in range(6) if w["known"][i] < 512 and h.needs[w["known"][i]]]
            if x < 0.45 and h.manuals():
                todo = ("learn", who["uid"], r.randrange(h.manuals()), r.randrange(2), r.random() < 0.85)
                h.learn(who, *todo[2:])
            elif x < 0.95 and joint:
                who, slot = r.choice(joint)
                others = [w["uid"] for w in h.who if w is not who]
                mates = r.sample(others, h.needs[who["known"][slot]])
                if r.random() < 0.15 and h.asks[who["known"][slot]] != 0x51: mates[r.randrange(len(mates))] = 0
                todo = ("partners", who["uid"], slot, mates)
                h.partners(who, slot, mates)
            else:
                todo = ("form", who["uid"])
                h.change_form(who)
            out["seen"].append((todo, inventory.keep(h.g)))
        h.leave()
    except Lost as e: out["error"] = f"{todo}: {e}"
    out["seen"].append(("left", inventory.keep(h.g)))
    out["sound"] = h.g.read(team.GAME.sound_error, 4).hex()
    return out


if __name__ == "__main__":
    inventory.Cartridge, inventory.Page, inventory.play, inventory.__doc__ = Cartridge, Page, play, __doc__
    sys.exit(inventory.main())
