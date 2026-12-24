"""The new member (scene 0x61): the cartridge's screen and our page over it, given the same players and the same answers.

    python3 tools/bot/join_compare.py EXE WORKDIR SAV [--seeds 0-29] [--full]

Each seed makes someone join, then adds them, puts them in a member's place, changes their mind or refuses them on both,
and compares the roster, the team, the save's state (the play clock aside) and what the story reads. --full: the club has
its hundred members first. docs/features/NATIVE-SCREENS.md.
"""
import argparse
import os
import random
import shutil
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import chapters  # noqa: E402
import team_compare as team  # noqa: E402
from drive import Game  # noqa: E402

SCENE = 0x61
STATE, MODE, UIDS, FLAGS, MEMBERS, MUST, PAGE, LINE = 0x0C, 0x10, 0x64, 0x74, 0x3E20, 0x3E2C, 0x3E94, 0x3F58
MOST, STAYS = 100, 0x14A0
COLUMNS = 6
NEW = [*range(41, 57), *range(61, 77), *range(81, 97), *range(101, 117), *range(121, 137), *range(141, 157), *range(161, 177)]


def places():
    """Who joins (their number, their level), who was asked to, the story's variables."""
    if issubclass(team.GAME, team.Ie1):
        return 0x020D4280 + 0x5BF4, 0x020C4BA2, 0x020D9ED8
    return 0x020D3B60 + 0x5BF4, 0x020C4574, 0x020D97B8


class Screen:
    def __init__(self, exe, folder, sav, native):
        shutil.rmtree(folder, ignore_errors=True)
        os.makedirs(folder)
        shutil.copy(sav, folder + "/run.sav")
        self.native = native
        self.g = Game(os.path.abspath(exe), folder, folder + "/run.sav", {"NTR_INTERFACE": "new" if native else "original", "NTR_CONFIG": folder + "/none.ini"})
        for command in chapters.BOOT.split(";"):
            self.g.run(command)

    def poke(self, at, data):
        self.g.run(f"poke {at:x} {data.hex()}")

    def u32(self, at):
        return team.u32(self.g, at)

    def wait(self, frames):
        for _ in range(frames):
            self.g.step()

    def press(self, key, after=24):
        for f in range(4 + after):
            self.g.step(key if f < 4 else "-")

    def shows(self):
        return team.scene(self.g)[0] & 0xFF == SCENE

    def open(self, uid, level):
        at, asked, _ = places()
        self.poke(at, uid.to_bytes(4, "little") + level.to_bytes(4, "little"))
        self.poke(asked, uid.to_bytes(2, "little"))
        scenes = team.GAME.scenes
        depth = self.u32(scenes + 0x18)
        self.poke(scenes + 0x20 + (depth + 1) * 0x18 + 8, SCENE.to_bytes(4, "little"))
        self.poke(scenes + 8, (1).to_bytes(4, "little"))
        self.poke(scenes + 4, b"\1")
        self.wait(130)
        if not self.shows():
            sys.exit(f"the scene did not open for {uid} ({'page' if self.native else 'ds'})")
        self.object = self.u32(scenes + 0x80)
        if not self.native:
            self.press("A", 40)  # its first words: the page says them itself
        if self.u32(self.object + MODE) != 0:
            sys.exit(f"the list is not shown for {uid} ({'page' if self.native else 'ds'})")

    def club(self):
        at, size = team.GAME.memory["roster"]
        read = b"".join(self.g.read(at + i, min(0x1000, size - i)) for i in range(0, size, 0x1000))
        return {int.from_bytes(read[i + 0x42:i + 0x44], "little") for i in range(0, 0x84 * 0xFC, 0xFC) if read[i + 0xF0] & 1}

    def members(self):
        count = self.u32(self.object + MEMBERS)
        return [(int.from_bytes(self.g.read(self.object + UIDS + 0x3C * i, 2), "little"), self.u32(self.object + FLAGS + 0x3C * i)) for i in range(count)]

    def go(self, member):
        """The cursor on a member, on the free place with None."""
        count = self.u32(self.object + MEMBERS)
        if not self.native:  # the page has its own way there: only what follows is compared
            at = count if member is None else member
            self.poke(self.object + PAGE, (at // 8).to_bytes(4, "little"))
            self.poke(self.object + LINE, (at % 8).to_bytes(4, "little"))
            self.wait(2)
            return
        room = count < MOST
        to = 0 if member is None else member + room
        at = self.u32(self.object + PAGE) * 8 + self.u32(self.object + LINE)
        now = (at + 1 if at < count else 0) if room else min(at, count - 1)
        while now != to:
            key, step = ("DOWN", COLUMNS) if to - now >= COLUMNS else ("UP", -COLUMNS) if now - to >= COLUMNS else ("RIGHT", 1) if to > now else ("LEFT", -1)
            self.press(key, 6)
            now += step

    def answer(self, yes):
        if yes:
            self.press("LEFT")
        self.press("A", 90)

    def close(self):
        for _ in range(200):
            self.g.step()
            if not self.shows():
                break
        self.wait(80)
        return not self.shows()


def play(exe, work, sav, native, seeds, full):
    s = Screen(exe, os.path.join(work, "page" if native else "ds"), sav, native)
    out = []
    try:
        for uid in NEW if full else ():  # each with its own screen
            if uid in s.club():
                continue
            s.open(uid, 5)
            count = s.u32(s.object + MEMBERS)
            s.press("A" if count < MOST else "B", 60)
            if count >= MOST:
                s.answer(True)
            s.close()
            s.wait(100)  # the field is back
            if count >= MOST:
                break
        s.g.run("ss 1")
        state, size = team.GAME.memory["state"]
        roster, tables = team.GAME.memory["roster"], team.GAME.memory["tables"]
        clock = team.GAME.play_frames - state
        for seed in seeds:
            r = random.Random(seed)
            s.g.run("sl 1")
            s.wait(5)
            probe = r.choice([n for n in (range(181, 197) if full else NEW) if n not in s.club()])
            level = r.randint(1, 60)
            s.open(probe, level)
            who = s.members()
            free = [i for i, (_, flags) in enumerate(who) if not flags & STAYS]
            kept = [i for i, (_, flags) in enumerate(who) if flags & STAYS]
            room = len(who) < MOST
            acts = ["replace", "no then replace", "refuse", "stay then replace", "locked then refuse"] + ["add", "no then add", "stay then add"] * room
            act = acts[seed % len(acts)]
            one, other = (r.choice(free), r.choice(free)) if free else (None, None)
            if "replace" in act and one is None:
                act = "add" if room else "refuse"
            asked = []
            if act.startswith("no then"):
                s.go(other if other is not None else 0)
                s.press("A", 60)
                asked.append(s.u32(s.object + MODE))
                if asked[-1] == 1:
                    s.answer(False)
            if act.startswith("stay then"):
                s.press("B", 60)
                asked.append(s.u32(s.object + MODE))
                s.answer(False)
            if act.startswith("locked") and kept:
                s.go(r.choice(kept))
                s.press("A", 60)
                asked.append(s.u32(s.object + MODE))
            asked.append(s.u32(s.object + MODE))
            if act.endswith("add"):
                s.go(None)
                s.press("A", 60)
            elif act.endswith("replace"):
                s.go(one)
                s.press("A", 60)
                asked.append(s.u32(s.object + MODE))
                s.answer(True)
            else:
                s.press("B", 60)
                asked.append(s.u32(s.object + MODE))
                s.answer(True)
            closed = s.close()
            saved = bytearray(s.g.read(state, size)[:0x1400])
            saved[clock:clock + 4] = bytes(4)
            at, coming, story = places()
            memory = {"roster": roster, "tables": tables, "coming": (coming, 2), "story": (story, 0x200)}
            read = {n: bytearray(b"".join(s.g.read(a + i, min(0x1000, z - i)) for i in range(0, z, 0x1000))) for n, (a, z) in memory.items()}
            for c in team.GAME.clocks:
                if c < len(read["tables"]):
                    read["tables"][c:c + 4] = bytes(4)
            joined = [i for i in range(0x84) if int.from_bytes(read["roster"][i * 0xFC + 0x42:i * 0xFC + 0x44], "little") == probe]
            out.append(((act, probe, level, len(who), asked, closed, bool(joined)), {n: bytes(b) for n, b in read.items()} | {"state": bytes(saved)}))
    finally:
        s.g.p.kill()
    return out


def main():
    p = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    p.add_argument("exe")
    p.add_argument("work")
    p.add_argument("sav")
    p.add_argument("--seeds", default="0-29")
    p.add_argument("--full", action="store_true")
    a = p.parse_args()
    team.choose_game(a.exe)
    first, _, last = a.seeds.partition("-")
    seeds = range(int(first), int(last or first) + 1)
    ds, page = (play(a.exe, a.work, a.sav, native, seeds, a.full) for native in (False, True))
    wrong = 0
    for seed, x, y in zip(seeds, ds, page):
        parts = [f"{n} {[hex(i) for i in range(len(b)) if b[i] != y[1][n][i]][:8]}" for n, b in x[1].items() if b != y[1][n]]
        print(seed, *x[0])
        if x[0] != y[0] or parts:
            wrong += 1
            print("   differs", *y[0], *parts)
    print(f"{len(ds)} tries, {wrong} differ")
    return wrong > 0


if __name__ == "__main__":
    sys.exit(main())
