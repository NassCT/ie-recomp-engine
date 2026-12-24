"""The pages where the search for players is set against the cartridge's screens (runtime/src/native_search.cpp): the same
conditions, names and teams chosen on both, each in its own way (the arrows and the buttons there, the page's areas here),
then the game's memory compared, with who was found. Needs a game built from your own cartridge and a savestate of the
field; nothing of the game is written to the repository.

    python3 tools/bot/search_compare.py play EXE WORKDIR SAV STATE FILES OUT [--native] [--seeds 0-19] [--changes 12]
    python3 tools/bot/search_compare.py diff OUT_DS OUT_PAGE

As inventory_compare.py, whose command line this is. The two scenes are opened from the field without their desk, as
scout_compare.py does. Each seed draws the teams met; each change a scene, what is asked for, with the same luck on both. The
name is written in the memory of the two screens: they share the game's own name entry.
"""
import os
import random
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import inventory_compare as inventory  # noqa: E402
import scout_compare as scout  # noqa: E402
import team_compare as team  # noqa: E402
import train_compare as train  # noqa: E402
from inventory_compare import Lost  # noqa: E402
from scout_compare import OURS, coming, fade, ie1, searches, state  # noqa: E402

RECRUITS, TRANSFERS = 0x85, 0x88
YES, NO, BACK, OK, CELL, PLACES = 0x1A, 0x1B, 0x34, 0x36, 0x100, 16  # SearchArea, search_rules.h
CELL_AT, COUNT_AT, ASKING_AT, END_AT, PLACES_AT, NAME_AT = 6, 7, 8, 11, 24, 88  # search::Page


class Hand:
    poke = scout.Hand.poke

    def open(self, scene, seed):
        manager, native = team.GAME.scenes, isinstance(self, Page)
        depth = team.u32(self.g, manager + 0x18)  # as SceneManager_Push, on the first screen alone
        self.poke(manager + 0x20 + (depth + 1) * 0x18 + 8, scene | OURS * native, 4)
        self.poke(manager + 8, 1, 4)
        self.poke(manager + 4, 1, 1)
        self.until(lambda: self.scene()[0] == scene, "the screen did not open")
        for _ in range(140): self.g.step()
        if (team.u32(self.g, manager + 0x80) == 0) != native: raise Lost("the wrong kind of screen is open")

    def closed(self, scene):
        for _ in range(400):
            if self.scene()[0] != scene: break
            self.pass_by()
        self.until(lambda: self.scene()[0] != scene, "the screen did not close")
        for _ in range(100 if ie1() else 400): self.g.step()

    def lucky(self, press, seed, frames=24):
        """The buttons pressed with the same luck on both, whatever the frame they are taken at."""
        for i in range(frames):
            self.poke(train.luck(), seed, 8)
            self.g.step(press if i < 4 and (i == 0 or "PAGE@" not in press) else "")
        self.poke(train.luck(), seed, 8)


class Cartridge(Hand, inventory.Cartridge):
    def start(self, scene):
        self.scene_now = scene
        self.big = 0 if ie1() or scene == RECRUITS else 1

    def state(self): return self.word((0x10, 0x7D0)[self.big] if self.scene_now == TRANSFERS else 0x14)
    def mode(self): return self.word((0x14, 0x7D4)[self.big] if self.scene_now == TRANSFERS else 0x18)
    def ready(self, mode): self.until(lambda: self.state() == 5 and self.mode() == mode, f"state {self.state()}, mode {self.mode()}, not {mode}", 400)

    def pass_by(self):
        """The screen waits for the desk's script to darken it. There is none here: the top screen's fade is said to run."""
        if self.state() in (6, 7): self.poke(fade(), 1, 4)
        self.g.step()

    def places(self): return self.g.read(team.u32(self.g, team.GAME.scenes + 0x80) + 0x9C, 128)[::4]

    def conditions(self, name, chosen, where, seed):
        """The number of the club asked for, None: any."""
        self.ready(0)
        if name:
            for i, c in enumerate(name): self.poke(team.u32(self.g, team.GAME.scenes + 0x80) + 0x120 + i, c, 1)
        self.tap("A", 30)
        club = None
        lines = [0, 4 - chosen[0] if chosen[0] else None, chosen[2] - 1 if chosen[2] else None, chosen[1] - 1 if chosen[1] else None]
        for i, line in enumerate(lines):
            if line is None: continue
            self.ready(2)
            self.walk(lambda: self.word(0x28C), i)
            self.tap("A", 30)
            self.ready(3 + i)
            if i == 0:
                places = [p for p in self.places() if p]
                line = int(where * 2 * len(places))
                if line >= len(places):
                    self.tap("B", 30)
                    continue
                club = places[line]
            self.walk(lambda: self.word(0x334), line)
            self.tap("A", 30)
        self.ready(2)
        self.walk(lambda: self.word(0x28C), 4)
        if self.word(0x3DC): self.tap("LEFT", 14)
        self.lucky("A", seed)
        return club

    def refuse(self):
        self.ready(0)
        self.tap("B", 30)

    def team(self, number, yes, seed):
        self.ready(0)
        if self.big:
            for _ in range(8):
                now = self.word(4) * 6 + self.word(0x79C)
                found = [i for i in range(64) if team.u32(self.g, team.u32(self.g, team.GAME.scenes + 0x80) + 0x7C + 28 * i) == number and self.g.read(team.u32(self.g, team.GAME.scenes + 0x80) + 0x82 + 28 * i, 1)[0]]
                if not found: raise Lost(f"team {number} is not there")
                if now // 6 == found[0] // 6: break
                self.tap("R", 40)
            self.walk(lambda: self.word(0x79C), found[0] % 6)
        else:
            rows = self.g.read(team.u32(self.g, team.GAME.scenes + 0x80) + 0x84, 128)
            self.walk(lambda: self.word(0x108), [rows[i] for i in range(0, 128, 4)].index(number))
        self.lucky("A", seed)
        for _ in range(30): self.g.step()
        if self.mode() == 0: return "refused"
        self.ready(3)
        if not yes: self.tap("RIGHT", 14)
        self.tap("A", 30)
        return "asked" if yes else "no"


class Page(Hand, inventory.Page):
    def kept(self, at, size=1): return self.g.read(team.GAME.kept + at, size)
    def start(self, scene): pass
    def pass_by(self): self.g.step()
    def places(self): return self.kept(PLACES_AT, self.kept(COUNT_AT)[0])

    def conditions(self, name, chosen, where, seed):
        for i, c in enumerate(name): self.poke(team.GAME.kept + NAME_AT + i, c, 1)
        for kind, what in enumerate(chosen):
            if what: self.click(CELL + 4 * (kind + 1) + what - 1 if kind else CELL + 4 + 4 - what, 14)
        places = self.places()
        place = int(where * 2 * len(places))
        if place < len(places): self.click(CELL + PLACES + place, 14)
        self.lucky(f"PAGE@{OK}", seed)
        return places[place] if place < len(places) else None

    def refuse(self): self.click(BACK, 30)

    def team(self, number, yes, seed):
        self.lucky(f"PAGE@{CELL + list(self.places()).index(number)}", seed)
        for _ in range(30): self.g.step()
        if not self.kept(ASKING_AT)[0]: return "refused"
        self.click(YES if yes else NO, 30)
        return "asked" if yes else "no"


TEAMS = (tuple(range(2, 15)), (36, 37, 38, 42, 39, 40, 35, 31, 32, 33, 3, 4, 5, 6, 2, 7, 8, 9, 10, 12, 11, 13))


def met(): return state() + (0x4E0 if ie1() else 0x4E4)


def prepare(h, seed):
    r = random.Random(~seed)
    h.poke(met(), r.getrandbits(64) | (1 << 3), 8)


def keep(h):
    return {**inventory.keep(h.g), "story": h.g.read(train.flags() + 0x5C20, 16), "coming": h.g.read(coming(), 2), "searches": h.g.read(searches(), 0x124)}


def differences(a, b, usual=inventory.differences):
    """But how many lines usearch.dat has, which the game writes each time it reads that file and looks at only then: the page
    reads it as it opens, to show the clubs, the cartridge with its own list of them."""
    lines = inventory.tables() + (0x11842 if ie1() else 0x1190E)
    return [at for at in scout.differences(a, b, usual) if at not in (lines, lines + 1)]


def names(h):
    """The nicknames of the cartridge's players, whole or their first letters."""
    if not hasattr(h, "names"):
        base = h.files + "/data_iz/logic/" + {"es": "sp"}.get(team.LANGUAGE, team.LANGUAGE) + "/unitbase.dat"
        with open(base, "rb") as f: data = f.read()
        h.names = [n for n in (data[i + 0x20:i + 0x30].split(b"\0")[0] for i in range(0x60, len(data) - 0x5F, 0x60)) if n]
    return h.names


def play(h, seed, count):
    h.g.run("sl 1")
    for _ in range(40): h.g.step()
    prepare(h, seed)
    r = random.Random(seed)
    out = {"seen": [], "error": ""}
    todo = ""
    try:
        for _ in range(count):
            scene, what, drawn = r.choice((RECRUITS, RECRUITS, TRANSFERS)), r.random(), r.getrandbits(63)
            name = r.choice(names(h)) if r.random() < 0.3 else b""
            name = name[:r.choice((1, 2, 3, 16))]
            chosen, where = [r.choice((0, 0, 1, 2, 3, 4)) for _ in range(3)], r.random()
            number = r.choice([t for t in TEAMS[not ie1()]])
            h.start(scene)
            if scene == TRANSFERS: h.poke(met() + number // 8, h.g.read(met() + number // 8, 1)[0] | 1 << number % 8, 1)
            if scene == TRANSFERS and ie1() and number >= 10 and h.g.read(state() + 0x4F6, 1)[0] < 11: number = 3
            h.open(scene, drawn)
            todo = (scene, what < 0.1)
            if what < 0.1: h.refuse()
            elif scene == RECRUITS:
                todo += (name, chosen)
                todo += (h.conditions(name, chosen, where, drawn),)
            else:
                todo += (number,)
                todo += (h.team(number, where < 0.8, drawn),)
                if todo[-1] != "asked": h.refuse()
            h.closed(scene)
            out["seen"].append((todo, keep(h)))
    except Lost as e: out["error"] = f"{todo}: {e}"
    out["sound"] = h.g.read(team.GAME.sound_error, 4).hex()
    return out


if __name__ == "__main__":
    init = inventory.Hand.__init__
    def with_files(self, g, files):
        init(self, g, files)
        self.files = files
    inventory.Hand.__init__ = with_files
    inventory.play, inventory.Cartridge, inventory.Page = play, Cartridge, Page
    inventory.differences = differences
    sys.exit(inventory.main())
