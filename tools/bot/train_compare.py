"""The "Training" page against the cartridge's screens (runtime/src/native_train.cpp): the same players trained on both,
each in its own way (the arrows and the buttons there, the page's areas here), then the game's memory compared. Needs a
game built from your own cartridge and a savestate of the field; nothing of the game is written to the repository.

    python3 tools/bot/train_compare.py play EXE WORKDIR SAV STATE FILES OUT [--native] [--seeds 0-19] [--changes 12]
    python3 tools/bot/train_compare.py diff OUT_DS OUT_PAGE

As inventory_compare.py, whose command line this is. The two scenes are opened from the field without their spot, as
shop_compare.py opens a shop. Each seed draws the points and what training gave everyone already; each change a spot,
a player and the answer, then, when it was paid for, what the training gives, with the same luck on both.
"""
import os
import random
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import inventory_compare as inventory  # noqa: E402
import shop_compare as shops  # noqa: E402
import team_compare as team  # noqa: E402
from inventory_compare import Lost, u16  # noqa: E402

CHOICE, GIVEN, OURS = 0x6C, 0x6B, 0x100
SECOND = {CHOICE: 0x5D, GIVEN: 0}
YES, NO, OK, PICK = 0x1A, 0x1B, 0x36, 0x100  # TrainArea
TIMES, STATS = 0xBE, 0xDF  # from an entry: how many times, then the seven stats without what is worn


def flags(): return (0x020D4280 if shops.shop() is shops.Ie1 else 0x020D3B60) - team.SHIFT
def luck(): return (0x020C4DD4 if shops.shop() is shops.Ie1 else 0x020C47D8) - team.SHIFT
def trainee(): return inventory.tables() + (0x1188A if shops.shop() is shops.Ie1 else 0x11956)


class Hand:
    """What is common to the two ways, over inventory_compare's."""
    poke = shops.Hand.poke

    def open(self, scene, spot, seed=None):
        manager, native = team.GAME.scenes, isinstance(self, Page)
        self.poke(flags() + 0x5C24, spot, 4)
        for screen in (0, 1):  # as SceneManager_Push
            depth = team.u32(self.g, manager + 0x18 + 4 * screen)
            asked = scene | OURS if native else SECOND[scene] if screen else scene  # what the event asks for on each screen
            self.poke(manager + 0x20 + (depth + 1) * 0x18 + screen * 12 + 8, asked, 4)
            self.poke(manager + 8 + 4 * screen, 1, 4)
            self.poke(manager + 4 + screen, 1, 1)
        for _ in range(60):
            if seed is not None and self.scene()[0] != scene: self.poke(luck(), seed, 8)  # until it is drawn
            self.g.step()
        self.until(lambda: self.scene()[0] == scene, "the screen did not open")
        for _ in range(100): self.g.step()
        if (team.u32(self.g, manager + 0x80) == 0) != native: raise Lost("the wrong kind of screen is open")

    def closed(self, scene):
        self.until(lambda: self.scene()[0] != scene, "the screen did not close")
        for _ in range(100): self.g.step()

    def given(self, spot, seed):
        self.open(GIVEN, spot, seed)
        self.tap("A", 30)
        self.closed(GIVEN)


class Cartridge(Hand, inventory.Cartridge):
    def ready(self, *modes): self.until(lambda: self.word(0x10) in modes and self.word(0xC) == 6, f"mode {self.word(0x10)}, not {modes}", 200)

    def choose(self, who, yes):
        """True when it was paid for: the screen closes."""
        self.ready(0)
        last = self.word(0x314)
        order = [team.u32(self.g, self.word(0x30C) + 4 * i) for i in range(last)], [team.u32(self.g, self.word(0x310) + 4 * i) for i in range(last)]
        uid = order[0][order[1].index(who["uid"])] if who["uid"] in order[1] else 0
        to = [self.word(0x70 + 0x2C * i) & 0xFFFF for i in range(16)].index(uid or who["uid"])
        for _ in range(20):
            at = self.word(0x434)
            if at == to: break
            self.tap("RIGHT" if at // 8 != to // 8 else "DOWN" if at < to else "UP", 14)
        else: raise Lost(f"player {to} not reached, on {self.word(0x434)}")
        self.tap("A", 40)
        self.ready(1, 2)
        if self.word(0x10) == 1:
            if not yes: self.tap("RIGHT", 14)
            self.tap("A", 40)
            if self.scene()[0] != CHOICE or self.word(0xC) != 6: return True
            self.ready(0, 2)
        if self.word(0x10) == 2: self.tap("A", 40)  # why it cannot be
        self.ready(0)
        return False


class Page(Hand, inventory.Page):
    def choose(self, who, yes):
        for _ in range(40): self.g.step()  # a click right before or after a question is not taken
        self.click(PICK + who["place"], 40)
        if self.g.read(team.GAME.kept + 4, 1)[0] != 1: return False
        self.click(YES if yes else NO, 20)
        page = self.g.read(team.GAME.kept, 16)
        return self.scene()[0] != CHOICE or not any(page[:4]) or any(page[14:])  # closed, or closing


def prepare(h, seed):
    r = random.Random(~seed)
    h.poke(shops.shop().money - team.SHIFT, r.choice((0, 300, 3000, 20000, 999999)), 4)
    h.look()
    for p in h.who:
        h.poke(p["at"] + TIMES, r.choice((0, 0, r.randint(0, 19), 19)), 1)
        most = r.choice((0, 5, 20, 50))
        for i, now in enumerate(h.g.read(p["at"] + STATS, 7)): h.poke(p["at"] + STATS + i, min(now + r.randint(0, most), 127), 1)


def keep(h):
    return {**inventory.keep(h.g), "story": h.g.read(flags() + 0x5C20, 16)}


def differences(a, b, usual=inventory.differences):
    return usual(a, b) + [flags() + 0x5C20 + i for i, (x, y) in enumerate(zip(a["story"], b["story"])) if x != y]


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
            who, spot, yes, drawn = r.choice(h.who), r.randint(1, 14), r.random() < 0.85, r.getrandbits(63)
            todo = (spot, who["uid"], yes)
            h.open(CHOICE, spot)
            paid = h.choose(who, yes)
            if not paid: h.tap("B", 30)
            h.closed(CHOICE)
            out["seen"].append((todo + (paid,), keep(h)))
            if not paid:  # the training is given all the same, so that every kind of player is seen there
                h.poke(trainee(), who["uid"], 2)
            h.given(spot, drawn)
            out["seen"].append((todo + ("given",), keep(h)))
    except Lost as e: out["error"] = f"{todo}: {e}"
    out["sound"] = h.g.read(team.GAME.sound_error, 4).hex()
    return out


if __name__ == "__main__":
    inventory.play, inventory.Cartridge, inventory.Page = play, Cartridge, Page
    inventory.differences = differences
    sys.exit(inventory.main())
