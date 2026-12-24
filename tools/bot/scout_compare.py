"""The page of the players found against the cartridge's screens (runtime/src/native_scout.cpp): the same searches, the same
players recruited or not on both, each in its own way (the arrows and the buttons there, the page's areas here), then the
game's memory compared. Needs a game built from your own cartridge and a savestate of the field; nothing of the game is
written to the repository.

    python3 tools/bot/scout_compare.py play EXE WORKDIR SAV STATE FILES OUT [--native] [--seeds 0-19] [--changes 12]
    python3 tools/bot/scout_compare.py diff OUT_DS OUT_PAGE

As inventory_compare.py, whose command line this is. The two scenes are opened from the field without their desk, as
shop_compare.py opens a shop. Each seed draws the points; each change a scene, who is looked for, with the same luck on
both, a line of the list and what is done with it.
"""
import os
import random
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import inventory_compare as inventory  # noqa: E402
import shop_compare as shops  # noqa: E402
import team_compare as team  # noqa: E402
import train_compare as train  # noqa: E402
from inventory_compare import Lost  # noqa: E402

RECRUITS, TRANSFERS, OURS = 0x86, 0x89, 0x100
YES, NO, AGAIN, CHANGE, LOOK, TAKE = 0x1A, 0x1B, 0x38, 0x39, 0x100, 0x110  # ScoutArea


def ie1(): return shops.shop() is shops.Ie1
def state(): return team.GAME.memory["state"][0]
def coming(): return (0x020C4BA2 if ie1() else 0x020C4574) - team.SHIFT
def fade(): return (0x020C4E00 if ie1() else 0x020C47C0) - team.SHIFT
def searches(): return (0x020D9ED8 + 0x8C + 0x2520 if ie1() else 0x020D97B8 + 0x90 + 0x2520) - team.SHIFT


class Hand:
    """What is common to the two ways, over inventory_compare's."""
    poke = shops.Hand.poke

    def open(self, scene, seed):
        manager, native = team.GAME.scenes, isinstance(self, Page)
        for screen in (0, 1):  # as SceneManager_Push
            depth = team.u32(self.g, manager + 0x18 + 4 * screen)
            self.poke(manager + 0x20 + (depth + 1) * 0x18 + screen * 12 + 8, scene | OURS * native, 4)
            self.poke(manager + 8 + 4 * screen, 1, 4)
            self.poke(manager + 4 + screen, 1, 1)
        for _ in range(60):
            if self.scene()[0] != scene: self.poke(train.luck(), seed, 8)  # until the players are drawn
            self.g.step()
        self.until(lambda: self.scene()[0] == scene, "the screen did not open")
        for _ in range(140): self.g.step()
        if (team.u32(self.g, manager + 0x80) == 0) != native: raise Lost("the wrong kind of screen is open")

    def closed(self, scene):
        self.until(lambda: self.scene()[0] != scene, "the screen did not close")
        for _ in range(100 if ie1() else 400): self.g.step()  # IE2's field takes longer to come back


class Cartridge(Hand, inventory.Cartridge):
    def start(self, scene): self.shift = 8 * (not ie1()) + 8 * (scene == TRANSFERS)
    def count(self): return self.word(0xBC + self.shift)
    def ready(self, *modes): self.until(lambda: self.word(0x10) == 7 and self.word(0x14) in modes, f"mode {self.word(0x14)}, not {modes}", 400)

    def pass_by(self):
        """The screen waits for the desk's script to darken it. There is none here: the top screen's fade is said to run."""
        if self.word(0x10) in (8, 10): self.poke(fade(), 1, 4)
        self.g.step()

    def closed(self, scene):
        for _ in range(400):
            if self.scene()[0] != scene: break
            self.pass_by()
        Hand.closed(self, scene)

    def line_of(self, base, to): self.walk(lambda: self.word(base + self.shift), to)

    def take(self, line, yes):
        """True when it was paid for: the screen closes."""
        self.ready(0)
        self.line_of(0x108, line)
        self.tap("A", 40)
        if self.word(0x14) == 0: return False  # already in the team
        self.ready(1)
        self.tap("A", 60)
        self.ready(3)
        if not yes: self.tap("RIGHT", 14)
        points = self.g.read(state() + (0x4C4 if ie1() else 0x4C8), 4)
        self.tap("A", 40)
        if yes and points != self.g.read(state() + (0x4C4 if ie1() else 0x4C8), 4): return True
        if self.word(0x14) == 3: self.tap("B", 40)
        self.ready(1)
        self.tap("B", 40)
        self.ready(0)
        return False

    def others(self, change):
        self.ready(0)
        self.line_of(0x108, self.count())
        self.tap("A", 40)
        self.ready(2)
        self.line_of(0x1C8, int(change))
        self.tap("A", 40)


class Page(Hand, inventory.Page):
    def pass_by(self): self.g.step()
    def start(self, scene): pass
    def count(self): return self.g.read(team.GAME.kept + 5, 1)[0]
    def ready(self):
        for _ in range(40): self.g.step()

    def take(self, line, yes):
        self.ready()
        self.click(TAKE + line, 40)
        if self.g.read(team.GAME.kept + 4, 1)[0] != 1: return False
        self.click(YES if yes else NO, 40)
        return yes

    def others(self, change):
        self.ready()
        self.click(CHANGE if change else AGAIN, 40)
        if not change: self.click(YES, 40)


def prepare(h, seed):
    r = random.Random(~seed)
    h.poke(state() + (0x4C4 if ie1() else 0x4C8), r.choice((0, 60, 500, 20000, 999999)), 4)


def keep(h):
    return {**inventory.keep(h.g), "story": h.g.read(train.flags() + 0x5C20, 16), "coming": h.g.read(coming(), 2), "searches": h.g.read(searches(), 0x124)}


def differences(a, b, usual=inventory.differences):
    """What is left of the FP and TP of those found, once gone from the game's list, is not looked at: the page rests them all as it
    opens, the cartridge each one as they are shown."""
    start = team.GAME.memory["roster"][0]
    gone = {start + e + i for e in range(0, 0x81F0, 0xFC) for i in range(0x94, 0x98) if not (a["roster"][e + 0xF0] | b["roster"][e + 0xF0]) & 1}
    out = [at for at in usual(a, b) if at not in gone]
    for name, at in (("story", train.flags() + 0x5C20), ("coming", coming()), ("searches", searches())):
        out += [at + i for i, (x, y) in enumerate(zip(a[name], b[name])) if x != y]
    return out


def play(h, seed, count):
    h.g.run("sl 1")
    for _ in range(40): h.g.step()
    prepare(h, seed)
    r = random.Random(seed)
    out = {"seen": [], "error": ""}
    todo = ""
    try:
        for _ in range(count):
            scene, where, what, drawn, team_of = r.choice((RECRUITS, TRANSFERS)), r.random(), r.choice(("take", "take", "take", "no", "leave", "again", "change")), r.getrandbits(63), r.randint(1, 40)
            todo = (scene, what)
            if scene == TRANSFERS: h.poke(state() + (0x5E4 if ie1() else 0x5EC), team_of, 1)
            h.start(scene)
            h.open(scene, drawn)
            found = h.count()
            line = int(where * found)
            todo += (found, line)
            done = False
            if what in ("take", "no") and found: done = h.take(line, what == "take")
            elif what in ("again", "change"):
                h.others(what == "change")
                done = ie1() or what == "change"
                if not done:
                    for _ in range(300): h.pass_by()
                    todo += (h.count(),)
            if not done: h.tap("B", 40)
            h.closed(scene)
            out["seen"].append((todo + (done,), keep(h)))
            if ie1() and what == "change":  # the conditions are asked for, on a screen of the cartridge
                h.g.run("sl 1")
                for _ in range(40): h.g.step()
                prepare(h, seed)
    except Lost as e: out["error"] = f"{todo}: {e}"
    out["sound"] = h.g.read(team.GAME.sound_error, 4).hex()
    return out


if __name__ == "__main__":
    inventory.play, inventory.Cartridge, inventory.Page = play, Cartridge, Page
    inventory.differences = differences
    sys.exit(inventory.main())
