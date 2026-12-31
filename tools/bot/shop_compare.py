"""The "Shop" page against the cartridge's screens (runtime/src/native_shop.cpp): the same things bought and sold on both,
each in its own way (the arrows and the buttons there, the page's areas here), then the game's memory compared. Needs a
game built from your own cartridge and a savestate of the field; nothing of the game is written to the repository.

    python3 tools/bot/shop_compare.py play EXE WORKDIR SAV STATE FILES OUT [--native] [--seeds 0-19] [--changes 12]
    python3 tools/bot/shop_compare.py diff OUT_DS OUT_PAGE

As inventory_compare.py, whose command line this is. The shop is opened from the field without its clerk: its number, the
argument of its scene and the scene itself are written where the event's command writes them. Each seed draws a shop, the
points and a bag, buys, then sells. A thing is drawn by its line, so two lists that differ show too, and so are amounts
over what can be paid or kept. On IE2 the screen then offers to put on what can be worn: so does the page, on a click.
"""
import os
import random
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import inventory_compare as inventory  # noqa: E402
import team_compare as team  # noqa: E402
from inventory_compare import Lost, WORN, u16  # noqa: E402

SHOP, OURS = 0x66, 0x100
YES, NO, LESS, MORE, OK, PLAYER, PICK = 0x1A, 0x1B, 0x38, 0x39, 0x36, 0x100, 0x2000  # ShopArea
MANUAL = 15


class Ie1:  # on the French cartridge, then in the scene's object
    number, argument, money = 0x020CBEA8, 0x020D9EA4, 0x020CB100
    lines, count, lists, size = 0x2D8, 0x2DC, 0xD4, 0xAC


class Ie2:
    number, argument, money = 0x020CB798, 0x020D9784, 0x020CA844
    lines, count, lists, size = 0x30C, 0x310, 0xFC, 0xB0


def shop(): return Ie1 if issubclass(team.GAME, team.Ie1) else Ie2


class Hand:
    """What is common to the two ways, over inventory_compare's."""

    def poke(self, at, value, size): self.g.run(f"poke {at:x} {(value & (1 << 8 * size) - 1).to_bytes(size, 'little').hex()}")

    def open(self, number, selling):
        manager, native = team.GAME.scenes, isinstance(self, Page)
        self.poke(shop().number - team.SHIFT, number, 1)
        self.poke(shop().argument - team.SHIFT, number - 256 if selling else number, 4)
        for screen in (0, 1):  # as SceneManager_Push
            depth = team.u32(self.g, manager + 0x18 + 4 * screen)
            self.poke(manager + 0x20 + (depth + 1) * 0x18 + screen * 12 + 8, SHOP | (OURS if native else 0), 4)
            self.poke(manager + 8 + 4 * screen, 1, 4)
            self.poke(manager + 4 + screen, 1, 1)
        for _ in range(60): self.g.step()
        self.until(lambda: self.scene() == (SHOP,) * 2, "the screen did not open")
        for _ in range(80): self.g.step()
        if (team.u32(self.g, manager + 0x80) == 0) != native: raise Lost("the wrong kind of screen is open")

    def leave(self):
        self.tap("B", 40)
        self.until(lambda: self.scene()[1] != SHOP, "the screen did not close")
        for _ in range(100): self.g.step()

    def deal(self, part, steps, yes, wearer):
        """The line at `part` of the list, `steps` times the amount's button, then yes or no; what was chosen."""
        count = self.count()
        if not count: return "nothing"
        self.pick(int(part * count))
        for _ in range(abs(steps)): self.more() if steps > 0 else self.less()
        chosen = self.chosen()
        before = team.u32(self.g, shop().money - team.SHIFT)
        self.confirm(yes)
        bought = team.u32(self.g, shop().money - team.SHIFT) < before
        if bought and shop() is Ie2 and self.kind[chosen[0]] in WORN: self.wear(chosen[0], wearer)
        return chosen


class Cartridge(Hand, inventory.Hand):
    def word(self, at): return team.u32(self.g, team.u32(self.g, team.GAME.scenes + 0x80) + at)
    def mode(self, *which): self.until(lambda: self.word(0x14) in which and self.word(0x10) == 4, f"mode {self.word(0x14)}, not {which}", 200)
    def count(self): return self.word(shop().count)

    def line(self):
        for i in range(2):
            if self.word(shop().lists + i * shop().size + 0x1C) == 1: return self.word(shop().lists + i * shop().size)
        raise Lost("no list")

    def chosen(self):
        r = self.g.read(self.word(shop().lines) + self.line() * 12, 12)
        return u16(r, 0), r[8]

    def pick(self, line):
        count = self.count()
        for _ in range(count + 4):
            at = self.line()
            if at == line: return
            self.tap("DOWN" if (line - at) % count <= count // 2 else "UP", 12)
        raise Lost(f"line {line} not reached, on {self.line()}")

    def more(self): self.tap("RIGHT", 10)
    def less(self): self.tap("LEFT", 10)

    def confirm(self, yes):
        self.tap("A", 30)
        self.mode(2, 3)
        if self.word(0x14) == 3:  # why it cannot be
            self.tap("A", 30)
        else:
            if not yes: self.tap("RIGHT", 14)
            self.tap("A", 40)
        self.mode(1, 4)

    def wear(self, item, who):
        self.mode(4)  # "somebody to put it on?"
        while self.word(0x14) == 4:
            if who is None:
                self.tap("RIGHT", 14)
                self.tap("A", 40)
                self.mode(1)
                return
            self.tap("A", 60)
            self.mode(5)
            now = lambda: self.word(0x6E8) + self.word(0x70C)
            for _ in range(20):
                if self.word(0x380 + 0x2C * now()) & 0xFFFF == who["uid"]: break
                self.tap("DOWN", 24)
            else: raise Lost("the player was not reached")
            if not self.word(0x384 + 0x2C * now()):  # not theirs to wear
                self.tap("B", 40)
                self.mode(1)
                return
            self.tap("A", 60)
            self.mode(6)
            self.tap("A", 60)
            self.mode(1, 4)
            who = None


class Page(Hand, inventory.Page):
    def kept(self, at, size=2): return int.from_bytes(self.g.read(team.GAME.kept + at, size), "little")
    def count(self):
        if not self.kept(5, 1): return self.kept(11, 1)
        self.look()
        shirt = u16(self.g.read(inventory.tables() + 0x1AC, 2), 0)
        return sum(1 for i in range(1, 1024) if self.bag[i] and self.price[i] and i != shirt and (shop() is Ie1 or i in self.sorted))

    def chosen(self): return self.kept(22), self.kept(16)

    def settle(self):
        for _ in range(100):  # the last deal is no longer told, and the lines take clicks again
            if not self.kept(8, 1) and not self.kept(10, 1): return
            self.g.step()

    def pick(self, line):
        self.settle()
        if self.kept(12) != line: self.click(PICK + line)
        for _ in range(9):  # the page keeps the amount after a no, the cartridge goes back to one
            if self.kept(16) == 1: return
            self.more() if self.kept(16) > 50 else self.less()
        raise Lost("the amount does not go back to one")

    def more(self): self.click(MORE)
    def less(self): self.click(LESS)

    def confirm(self, yes):
        self.click(OK, 30)  # the answers take no click at first: kHurried of team_rules.h
        if self.kept(4, 1): self.click(YES if yes else NO, 12)

    def wear(self, item, who):
        if who is None: return
        self.settle()
        self.click(PLAYER + who["place"], 12)


def prepare(h, seed):
    r = random.Random(~seed)
    h.poke(shop().money - team.SHIFT, r.choice((0, 60, 500, 3000, 20000, 999000, 999999)), 4)
    chance = r.choice((0.01, 0.04))
    for i in range(1, 1024):
        if h.price[i] and h.kind[i] in inventory.USED + WORN + (MANUAL, 21) and i in h.sorted:
            h.poke(team.GAME.bag + i, r.choice((1, 1, 2, 98, 99)) if r.random() < chance else 0, 1)


def play(h, seed, count):
    h.g.run("sl 1")
    for _ in range(40): h.g.step()
    prepare(h, seed)
    r = random.Random(seed)
    out = {"seen": [], "error": ""}
    todo = ""
    number = r.choice((1, 1, 2, 3, 5, 8, 11, 14)) if shop() is Ie1 else r.choice((r.randint(1, 35), r.choice((1, 2, 7, 10, 13, 16, 19, 22, 25, 28, 30))))
    try:
        for selling in (False, True):
            h.open(number, selling)
            for _ in range(count):
                h.look()
                todo = (number, selling, r.random(), r.choice((0, 0, 1, 2, 4, 7, -1, -2)), r.random() < 0.85, r.choice(h.who + [None] * 8))
                h.look()
                out["seen"].append(((todo[:5], h.deal(*todo[2:])), inventory.keep(h.g)))
            h.leave()
            out["seen"].append(("left", inventory.keep(h.g)))
    except Lost as e: out["error"] = f"{todo[:5]}: {e}"
    out["sound"] = h.g.read(team.GAME.sound_error, 4).hex()
    return out


if __name__ == "__main__":
    inventory.play, inventory.Cartridge, inventory.Page = play, Cartridge, Page
    sys.exit(inventory.main())
