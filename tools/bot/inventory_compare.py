"""The "Items" and "Equipment" pages against the cartridge's screens (runtime/src/native_items.cpp, native_equipment.cpp):
the same things given, thrown away, put on and taken off on both, each in its own way (the arrows and the buttons there,
the page's areas here), then the game's memory compared. Needs a game built from your own cartridge and a
savestate of the field; nothing of the game is written to the repository.

    python3 tools/bot/inventory_compare.py play EXE WORKDIR SAV STATE FILES OUT [--native] [--seeds 0-19] [--changes 12]
    python3 tools/bot/inventory_compare.py diff OUT_DS OUT_PAGE

FILES: the cartridge's extracted files (build/extract-<game>/retail/files).
play: loads the savestate STATE (slot file of this very build, taken on the field with the menu closed), and for each
seed fills the bag and tires the team, opens the two screens one after the other and makes the changes drawn from the
seed, and keeps after each one the roster, the team's tables and the bag. Things are drawn by their line in the list, so
two lists that differ show too. diff: where the two differ. Exit status 1: a screen did not do what was asked of it, or
the two differ.
"""
import argparse
import os
import pickle
import random
import shutil
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import team_compare as team  # noqa: E402
from drive import Game  # noqa: E402

ITEMS, EQUIPMENT, INVENTORY = 0x5B, 0x5D, 0x8D


def roster(): return team.GAME.memory["roster"][0]
def tables(): return team.GAME.memory["tables"][0]


PLAIN = (0x97, 0xC9)  # what the lists never show
USED, KEPT_THINGS, WORN = (1, 2, 3), (11, 12), (22, 23, 24, 25)  # kinds
OPTION, TAB, SLOT, PLAYER, GIVE, PICK, MENU, YES, OPTIONS = 0x40, 0x50, 0x50, 0x60, 0x100, 0x2000, 0x2200, 0x1A, 0x37  # areas


def u16(b, at): return int.from_bytes(b[at:at + 2], "little")


class Lost(Exception):
    """A screen did not follow."""


class Hand:
    """What is common to the two ways."""

    def __init__(self, g, files):
        self.g = g
        with open(files + "/data_iz/logic/" + {"es": "sp"}.get(team.LANGUAGE, team.LANGUAGE) + "/itemsortlist.dat", "rb") as f: order = f.read()
        self.sorted = {u16(order, i) for i in range(0, len(order), 2)}  # what is not there never shows on "Equipment"
        table = team.u32(g, tables() + team.GAME.items)
        rows = b"".join(g.read(table + i, 0x1000) for i in range(0, 0xC000, 0x1000))
        self.kind = [rows[i * 48 + 0x21] for i in range(1024)]
        self.price = [u16(rows, i * 48 + 0x24) for i in range(1024)]
        self.menu_line = 0

    def look(self):
        self.bag = self.g.read(team.GAME.bag, 0x400)
        self.who = []
        for i in range(16):
            e = team.u32(self.g, roster() + 0x81F0 + 4 * i)
            if not e: continue
            r = self.g.read(e, 0xFC)
            if r[0xF0] & 1:
                self.who.append({"uid": u16(r, 0x42), "at": e, "place": i, "fp": u16(r, 0xD0), "tp": u16(r, 0xD2),
                                 "keeper": bool(r[0xF0] & 0x80), "worn": [u16(r, 0x70 + 2 * k) for k in range(3)]})

    def lines(self, kinds): return sum(1 for i in range(1024) if self.bag[i] and self.kind[i] in kinds and i not in PLAIN)

    def lines_for(self, who, slot):
        if slot in (0, 3): return self.lines((22,) if slot == 0 else (23,))
        other = who["worn"][2 - (slot - 1)]
        return self.lines([k for k in (24, 25) if not other or self.kind[other] != k])

    def scene(self): return tuple(s & 0xFF for s in team.scene(self.g))

    def tap(self, keys, wait=14):
        for _ in range(1 if "PAGE@" in keys else 4): self.g.step(keys)
        for _ in range(wait): self.g.step()

    def click(self, area, wait=6): self.tap(f"PAGE@{area}", wait)

    def until(self, ready, what, frames=400):
        for _ in range(frames):
            if ready(): return
            self.g.step()
        raise Lost(what)

    def open(self, which):  # 0 items, 1 equipment
        if self.scene()[1] != INVENTORY:
            self.tap("X", 90)
            for _ in range(team.GAME.menu_line): self.tap("DOWN", 20)
            self.tap("A", 60)
        for _ in range(abs(which - self.menu_line)): self.tap("DOWN" if which > self.menu_line else "UP", 20)
        self.menu_line = which
        self.tap("A", 100)
        self.until(lambda: self.scene() == ((ITEMS, EQUIPMENT)[which],) * 2, "the screen did not open")
        for _ in range(40): self.g.step()
        if (team.u32(self.g, team.GAME.scenes + 0x80) == 0) != isinstance(self, Page): raise Lost("the wrong kind of screen is open")

    def leave(self):
        self.tap("B", 40)
        self.until(lambda: self.scene()[1] == INVENTORY, "the screen did not close")
        for _ in range(60): self.g.step()


class Cartridge(Hand):
    def word(self, at): return team.u32(self.g, team.u32(self.g, team.GAME.scenes + 0x80) + at)
    def half(self, at): return self.word(at) & 0xFFFF
    def mode(self, *which): self.until(lambda: self.word(0x10) in which, f"mode {self.word(0x10)}, not {which}", 90)

    def walk(self, now, to, before="UP", after="DOWN", most=40):
        for _ in range(most):
            at = now()
            if at == to: return
            self.tap(after if at < to else before, 12)
        raise Lost(f"line {to} not reached, on {now()}")

    def line(self, page, cursor, to):
        self.walk(lambda: self.word(page), to // 8, "L", "R")
        self.walk(lambda: self.word(cursor), to % 8)

    def give(self, line, who):
        self.line(0xB4C, 0xC14, line)
        self.tap("A", 40)
        self.mode(1)
        for _ in range(20):
            if self.half(0x60 + 0x30 * (self.word(0xC38) + self.word(0xCA4))) == who["uid"]: break
            self.tap("DOWN", 14)
        else: raise Lost("the player was not reached")
        self.tap("A", 50)
        for _ in range(4):  # the window that tells the gain, then back to the list
            if self.word(0x10) == 0: break
            self.tap("A" if self.word(0x10) == 5 else "B", 50)
        self.mode(0)

    def throw(self, line, yes):
        self.line(0xB4C, 0xC14, line)
        self.tap("Y", 30)
        self.mode(2)
        self.tap("A", 30)
        if self.word(0x10) == 3:
            if yes: self.tap("LEFT")
            self.tap("A", 40)
        elif self.word(0x10) == 2: self.tap("B", 40)  # refused
        self.mode(0)

    def to_slot(self, who, slot):
        for _ in range(18):
            if self.half(0x44 + 2 * self.word(0x64)) == who["uid"]: break
            self.tap("RIGHT", 40)
        else: raise Lost("the player was not reached")
        to = (0, 2, 3, 5)[slot]
        for _ in range(6):
            if self.word(0x3244) == to: return
            self.tap("DOWN", 16)
        raise Lost("the place was not reached")

    def wear(self, who, slot, line):
        self.to_slot(who, slot)
        self.tap("A", 30)
        self.mode(2 + slot)
        self.line((0x322C, 0x3230, 0x3230, 0x3234)[slot], 0x3244 + 0x24 * (2 + slot), line)
        self.tap("A", 40)
        self.mode(0)

    def take_off(self, who, slot):
        self.to_slot(who, slot)
        self.tap("Y", 30)
        self.mode(1)
        self.tap("A", 40)
        if self.word(0x10) == 1: self.tap("B", 40)  # refused
        self.mode(0)


class Page(Hand):
    def tab(self, line):  # -> its line in its own tab
        first = self.lines(USED)
        self.click(TAB + (line >= first))
        return line - first if line >= first else line

    def give(self, line, who):
        self.tab(line)
        self.click(PICK + line)
        order = list(self.g.read(team.GAME.kept + 32, 16))
        self.click(GIVE + order.index(who["place"]), 10)
        if self.g.read(team.GAME.kept + 4, 1)[0]: self.tap("B")  # the last one given goes back alone

    def throw(self, line, yes):
        self.click(MENU + self.tab(line))
        self.click(OPTION)
        self.click(YES + (not yes), 10)
        if self.g.read(team.GAME.kept + 4, 1)[0]: self.tap("B")  # refused

    def to_slot(self, who, slot):
        self.click(PLAYER + self.who.index(who))
        self.click(SLOT + slot)

    def wear(self, who, slot, line):
        self.to_slot(who, slot)
        self.click(PICK + line, 70)  # the page takes no other thing for half a second

    def take_off(self, who, slot):
        self.to_slot(who, slot)
        self.click(OPTIONS)
        self.click(OPTION, 10)
        if self.g.read(team.GAME.kept + 6, 1)[0]: self.tap("B")  # refused


def prepare(h, seed):
    r = random.Random(~seed)
    poke = lambda at, data: h.g.run(f"poke {at:x} {data.hex()}")
    chance = r.choice((0.1, 0.4, 1.0))
    for i in range(1, 1024):
        if h.price[i] and h.kind[i] in USED + WORN and i in h.sorted: poke(team.GAME.bag + i, bytes([r.choice((1, 1, 2, 99)) if r.random() < chance else 0]))
    h.look()
    for p in h.who:
        for at, most in ((0x94, p["fp"]), (0x96, p["tp"])):
            poke(p["at"] + at, r.choice((most, r.randint(0, most), max(0, most - 3))).to_bytes(2, "little"))


def keep(g):
    read = lambda at, n: b"".join(g.read(at + i, min(0x1000, n - i)) for i in range(0, n, 0x1000))
    return {name: read(*where) for name, where in team.GAME.memory.items() if name != "asked"}


def play(h, seed, count):
    h.g.run("sl 1")
    for _ in range(40): h.g.step()
    h.menu_line = 0
    prepare(h, seed)
    r = random.Random(seed)
    out = {"seen": [], "error": ""}
    todo = ""
    try:
        for which in (0, 1):
            h.open(which)
            for _ in range(count):
                h.look()
                who = r.choice(h.who)
                x = r.random()
                if which == 0:
                    used, all_lines = h.lines(USED), h.lines(USED + KEPT_THINGS)
                    if x < 0.7 and used:
                        todo = ("give", r.randrange(used), who["uid"])
                        h.give(todo[1], who)
                    elif all_lines:
                        todo = ("throw", r.randrange(all_lines), r.random() < 0.8)
                        h.throw(*todo[1:])
                else:
                    slot = r.randrange(4 if who["keeper"] else 3)
                    lines = h.lines_for(who, slot)
                    if x < 0.75 and lines:
                        todo = ("wear", who["uid"], slot, r.randrange(lines))
                        h.wear(who, slot, todo[3])
                    else:
                        todo = ("take off", who["uid"], slot)
                        h.take_off(who, slot)
                out["seen"].append((todo, keep(h.g)))
            h.leave()
    except Lost as e: out["error"] = f"{todo}: {e}"
    out["seen"].append(("left", keep(h.g)))
    out["sound"] = h.g.read(team.GAME.sound_error, 4).hex()
    return out


def differences(a, b):
    """The addresses that differ, but the profile's clock, the frames since the start and the pointers to files that only
    the cartridge's screens open. IE2's Equipment screen also puts one more pair of the plain boots in the bag as it opens,
    which no list shows."""
    clocks = {at + i for at in (team.GAME.play_frames, *(tables() + c for c in team.GAME.clocks)) for i in range(4)}
    if issubclass(team.GAME, team.Ie2): clocks.add(team.GAME.bag + PLAIN[0])
    out = []
    for name, (start, _) in team.GAME.memory.items():
        if name in a and a[name] != b[name]:
            out += [start + i for i, (x, y) in enumerate(zip(a[name], b[name])) if x != y and start + i not in clocks]
    return out


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    sub = ap.add_subparsers(dest="what", required=True)
    p = sub.add_parser("play")
    for a in ("exe", "workdir", "sav", "state", "files", "out"): p.add_argument(a)
    p.add_argument("--native", action="store_true")
    p.add_argument("--seeds", default="0-19")
    p.add_argument("--changes", type=int, default=12)
    d = sub.add_parser("diff")
    d.add_argument("ds"), d.add_argument("page")
    o = ap.parse_args()
    if o.what == "diff":
        a, b = (pickle.load(open(f, "rb")) for f in (o.ds, o.page))
        team.choose_game(a.pop("game")), b.pop("game")
        bad = 0
        for seed in sorted(a):
            for (x, one), (y, two) in zip(a[seed]["seen"], b[seed]["seen"]):
                at = differences(one, two)
                if x != y or at:
                    print(f"seed {seed}: {x} / {y}: {len(at)} bytes, {' '.join(f'{i:08x}' for i in at[:12])}")
                    bad += 1
                    break
        print(f"{len(a)} seeds, {sum(len(s['seen']) for s in a.values())} states compared, {bad} seeds differ")
        return bad != 0
    team.choose_game(o.exe)
    work = os.path.abspath(o.workdir)
    shutil.rmtree(work, ignore_errors=True)
    os.makedirs(work + "/savestates")
    shutil.copy(o.sav, work + "/run.sav")
    shutil.copy(o.state, work + "/savestates/" + os.path.basename(o.state))
    g = Game(o.exe, work, work + "/run.sav", {"NTR_INTERFACE": "new" if o.native else "original", "NTR_LIGHT_FRAMES": "1-99999999"})
    for _ in range(5): g.step()
    g.run("sl 1")
    for _ in range(40): g.step()
    h = (Page if o.native else Cartridge)(g, o.files)
    first, last = (int(x) for x in (o.seeds.split("-") * 2)[:2])
    out = {seed: play(h, seed, o.changes) for seed in range(first, last + 1)}
    g.p.terminate()
    with open(o.out, "wb") as f: pickle.dump({"game": o.exe, **out}, f)
    errors = [f"seed {s}: {r['error']}" for s, r in out.items() if r["error"]]
    sounds = sum(r["sound"] != "00000000" for r in out.values())
    print("\n".join(errors + [f"{len(out)} seeds, {len(errors)} errors, {sounds} with a sound error"]))
    return bool(errors)


if __name__ == "__main__": sys.exit(main())
