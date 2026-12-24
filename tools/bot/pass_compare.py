"""The page where a technique is passed on against the cartridge's screens (runtime/src/native_pass.cpp): the same givers,
receivers, techniques and places chosen on both, each in its own way (the arrows and the buttons there, the page's areas
here), then the game's memory compared. Needs a game built from your own cartridge and a savestate of the field; nothing
of the game is written to the repository.

    python3 tools/bot/pass_compare.py play EXE WORKDIR SAV STATE FILES OUT [--native] [--seeds 0-19] [--changes 12]
    python3 tools/bot/pass_compare.py diff OUT_DS OUT_PAGE

As inventory_compare.py, whose command line this is. The scene is opened from the field without its story. Each seed draws
the points and what everyone has learned; each change who gives, who receives, which technique, where it goes and the
answers, and for IE2 now and then another form of a player.
"""
import os
import random
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import inventory_compare as inventory  # noqa: E402
import shop_compare as shops  # noqa: E402
import team_compare as team  # noqa: E402
import train_compare as train  # noqa: E402
from inventory_compare import Lost, u16  # noqa: E402

WHO, WHICH, OURS = 0x6E, 0x6D, 0x100
SECOND = 0x5D  # what the story asks for on the second screen
YES, NO, BACK, OK, FORM, GIVE, PLACE, PLAYER = 0x1A, 0x1B, 0x34, 0x36, 0x3A, 0x40, 0x48, 0x60  # PassArea
KNOWN = 0x98  # from an entry: six techniques, the two last learned


def ie1(): return shops.shop() is shops.Ie1


class Hand:
    poke = shops.Hand.poke

    def open(self):
        manager, native = team.GAME.scenes, isinstance(self, Page)
        for screen in (0, 1):  # as SceneManager_Push
            depth = team.u32(self.g, manager + 0x18 + 4 * screen)
            self.poke(manager + 0x20 + (depth + 1) * 0x18 + screen * 12 + 8, WHO | OURS if native else SECOND if screen else WHO, 4)
            self.poke(manager + 8 + 4 * screen, 1, 4)
            self.poke(manager + 4 + screen, 1, 1)
        self.until(lambda: self.scene()[0] == WHO, "the screen did not open")
        for _ in range(140): self.g.step()
        if (team.u32(self.g, manager + 0x80) == 0) != native: raise Lost("the wrong kind of screen is open")

    def closed(self):
        self.until(lambda: self.scene()[0] not in (WHO, WHICH), "the screen did not close")
        for _ in range(100): self.g.step()


class Cartridge(Hand, inventory.Cartridge):
    def at(self, field): return self.word(field + (0 if ie1() else 8))  # of the second screen's object
    def ready(self): self.until(lambda: self.scene()[0] == WHO and self.word(0x10) == 7, "the list is not ready")
    def ready_which(self):  # it opens on what to do, said in a window
        self.until(lambda: self.scene()[0] == WHICH and self.word(0x10) == 5 and self.word(0x14) in (1, 3), f"mode {self.word(0x10)} {self.word(0x14)}")
        if self.word(0x14) == 1: self.tap("A", 40)
        self.until(lambda: self.word(0x14) == 3, f"mode {self.word(0x14)}, not 3")

    def player(self, uid):
        self.ready()
        to = [self.word(0x72C + 0x18 * i) & 0xFFFF for i in range(16)].index(uid)
        for _ in range(20):
            at = self.word(0xD0)
            if at == to: return
            self.tap("RIGHT" if at // 8 != to // 8 else "DOWN" if at < to else "UP", 14)
        raise Lost(f"player {to} not reached, on {self.word(0xD0)}")

    def form(self, who):
        self.player(who["uid"])
        self.tap("X", 60)

    def leave(self):
        for _ in range(8):
            if self.scene()[0] == WHICH:
                self.ready_which()
                self.tap("B", 60)
            elif self.scene()[0] == WHO:
                self.ready()
                self.tap("B", 30)
                if self.word(0x10) != 7: break
            else: break
        self.closed()

    def give(self, giver, receiver, which, to, weak, yes):
        self.player(giver["uid"])
        self.tap("A", 40)
        if self.word(0x10) == 8:
            self.tap("A", 40)
            return "nothing"
        self.player(receiver["uid"])
        self.tap("A", 40)
        if giver is receiver: return "the same"
        self.until(lambda: self.scene()[0] == WHICH, "which technique is not asked")
        for _ in range(100): self.g.step()
        self.ready_which()
        if which: self.tap("DOWN", 14)
        if self.at(0x218) != which: return "none"
        self.tap("A", 40)
        if self.word(0x14) == 7:
            self.tap("A", 40)
            return "refused"
        if self.word(0x14) == 5:
            if not weak: self.tap("RIGHT", 14)
            self.tap("A", 40)
            if not weak: return "weak"
        self.ready_which()
        if not self.at(0x220): return "none"
        if to: self.tap("DOWN", 14)
        if self.at(0x21C) != to: return "no place"
        self.tap("A", 40)
        if self.word(0x14) != 4: raise Lost(f"no question, mode {self.word(0x14)}")
        if not yes: self.tap("RIGHT", 14)
        self.tap("A", 30)
        return "given" if yes else "no"


class Page(Hand, inventory.Page):
    def kept(self): return self.g.read(team.GAME.kept, 16)
    def place(self, who): return self.who.index(who)

    def form(self, who):
        for _ in range(16):
            if self.kept()[5] == self.place(who): break
            self.tap("RIGHT", 8)
        self.click(FORM, 60)

    def leave(self):
        for _ in range(6):
            if self.scene()[0] != WHO or self.kept()[13]: break
            self.click(BACK, 24)
        self.closed()

    def give(self, giver, receiver, which, to, weak, yes):
        self.click(PLAYER + self.place(giver), 20)
        if self.kept()[4] != 1: return "nothing"
        self.click(PLAYER + self.place(receiver), 20)
        if giver is receiver: return "the same"
        if self.kept()[4] != 2: raise Lost(f"mode {self.kept()[4]}")
        a, b = (u16(self.g.read(giver["at"] + KNOWN + 8 + 2 * i, 2), 0) for i in (0, 1))
        if not (a, b)[which]: return "none"
        self.click(GIVE + which, 20)
        if self.kept()[4] != 3: return "refused"
        if self.kept()[11] >> which & 1 and not weak: return "weak"
        self.click(PLACE + to, 40)
        self.click(YES if yes else NO, 10)
        return "given" if yes else "no"


def prepare(h, seed):
    r = random.Random(~seed)
    h.poke(shops.shop().money - team.SHIFT, r.choice((0, 700, 3000, 20000, 99999)), 4)
    h.look()
    pool = sorted({u16(h.g.read(p["at"] + KNOWN + 2 * i, 2), 0) for p in h.who for i in range(4)} | {r.randint(5, 270) for _ in range(12)})
    for p in h.who:
        for i in (4, 5): h.poke(p["at"] + KNOWN + 2 * i, r.choice(pool) if r.random() < 0.7 else 0, 2)


def keep(h):
    return {**inventory.keep(h.g), "story": h.g.read(train.flags() + 0x5C20, 16)}


def play(h, seed, count):
    h.g.run("sl 1")
    for _ in range(40): h.g.step()
    prepare(h, seed)
    r = random.Random(seed)
    out = {"seen": [], "error": ""}
    todo = ""
    try:
        for _ in range(count):
            h.look()
            giver = r.choice(h.who)
            receiver = r.choice([p for p in h.who if p is not giver]) if r.random() < 0.95 else giver
            which, to, weak, yes, change = r.randrange(2), r.randrange(2), r.random() < 0.8, r.random() < 0.85, r.random() < 0.15
            todo = (giver["uid"], receiver["uid"], which, to, weak, yes, change)
            h.open()
            if change and not ie1():
                h.form(receiver)
                h.look()
                giver, receiver = ([p for p in h.who if p["place"] == q["place"]][0] for q in (giver, receiver))
            done = h.give(giver, receiver, which, to, weak, yes)
            if done == "given": h.closed()
            else: h.leave()
            out["seen"].append((todo + (done,), keep(h)))
    except Lost as e: out["error"] = f"{todo}: {e}"
    out["sound"] = h.g.read(team.GAME.sound_error, 4).hex()
    return out


if __name__ == "__main__":
    usual = inventory.differences
    inventory.play, inventory.Cartridge, inventory.Page = play, Cartridge, Page
    inventory.differences = lambda a, b: train.differences(a, b, usual)
    sys.exit(inventory.main())
