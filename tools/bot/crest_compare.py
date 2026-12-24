"""The team's crest (scenes 0x64 and 0x65): the cartridge's screens and ours, given the same names, crests and answers.

    python3 tools/bot/crest_compare.py EXE WORKDIR SAV [--seeds 0-44]

Each seed writes a name and a crest, opens the choice or the question on both, plays the same answers and compares the
flags, the name, the teams and the save's state (the play clock aside). docs/features/NATIVE-SCREENS.md.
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

CHOICE, QUESTION = 0x64, 0x65
PARTS = ("flags", "name", "teams", "state")


def places():
    """The name, the flags, the teams, and what says that a name is already kept."""
    if issubclass(team.GAME, team.Ie1):
        return 0x020C5014, 0x020D4280, 0x020E8E00, 0x020C4B0C
    return 0x020C4A14, 0x020D3B60, 0x020E8720, 0x020C44CC


def play(exe, work, sav, native, seeds):
    name_at, flags, teams, kept_at = places()
    folder = os.path.join(work, "page" if native else "ds")
    shutil.rmtree(folder, ignore_errors=True)
    os.makedirs(folder)
    shutil.copy(sav, folder + "/run.sav")
    g = Game(os.path.abspath(exe), folder, folder + "/run.sav", {"NTR_INTERFACE": "new" if native else "original", "NTR_CONFIG": folder + "/none.ini"})

    def poke(at, data):
        g.run(f"poke {at:x} {data.hex()}")

    out = []
    try:
        for command in chapters.BOOT.split(";"):
            g.run(command)
        g.run("ss 1")
        state, size = team.GAME.memory["state"]
        scenes, clock = team.GAME.scenes, team.GAME.play_frames - state
        for seed in seeds:
            r = random.Random(seed)
            g.run("sl 1")
            for _ in range(5):
                g.step()
            scene = CHOICE if seed % 3 == 0 else QUESTION
            name = bytes(r.choice(b"ABCdef gh") for _ in range(r.randint(1, 11)))
            poke(name_at + 0x14, name.ljust(0x19, b"\0"))
            poke(name_at + 0x5F, bytes([0x65 + r.randrange(24)]))
            poke(name_at + 0x72, b"\0")
            kept = r.random() < 0.5
            if scene == QUESTION and kept:
                poke(kept_at, (1).to_bytes(4, "little"))
            depth = team.u32(g, scenes + 0x18)
            poke(scenes + 0x20 + (depth + 1) * 0x18 + 8, (scene | (0x100 if native else 0)).to_bytes(4, "little"))
            poke(scenes + 8, (1).to_bytes(4, "little"))
            poke(scenes + 4, b"\1")
            for _ in range(220):
                g.step()
            if team.scene(g)[0] & 0xFF != scene:
                sys.exit(f"seed {seed}: scene {scene:#x} did not open ({'page' if native else 'ds'})")
            # A: the answer under the cursor; >A: the one on its right. The choice has one answer, or B.
            keys = [r.choice(("A", ">A")) for _ in range(3)] if scene == QUESTION else [r.choice("AB")]
            used = 0
            for key in keys:
                if key == ">A":
                    for f in range(30):
                        g.step("RIGHT" if f < 4 else "-")
                for f in range(110):
                    g.step(key[-1] if f < 4 else "-")
                used += 1
                if team.scene(g)[0] & 0xFF != scene:
                    break
            closed = team.scene(g)[0] & 0xFF != scene
            for _ in range(60):
                g.step()
            saved = bytearray(g.read(state, size)[:0x3000])
            saved[clock:clock + 4] = bytes(4)
            out.append(((scene, kept, keys, used, closed), g.read(flags, 0x400), g.read(name_at, 0x80), g.read(teams, 0x400), bytes(saved[0x100:])))
    finally:
        g.p.kill()
    return out


def main():
    p = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    p.add_argument("exe")
    p.add_argument("work")
    p.add_argument("sav")
    p.add_argument("--seeds", default="0-44")
    a = p.parse_args()
    team.choose_game(a.exe)
    first, _, last = a.seeds.partition("-")
    seeds = range(int(first), int(last or first) + 1)
    ds, page = (play(a.exe, a.work, a.sav, native, seeds) for native in (False, True))
    wrong = 0
    for seed, x, y in zip(seeds, ds, page):
        parts = [f"{n} {[hex(i) for i in range(len(b)) if b[i] != c[i]][:8]}" for n, b, c in zip(PARTS, x[1:], y[1:]) if b != c]
        if x[0] != y[0] or parts:
            wrong += 1
            print(seed, x[0], y[0], *parts)
    asked = sum(x[0][3] > 1 for x in ds)
    print(f"{len(ds)} tries, {asked} with more than one question, {wrong} differ")
    return wrong > 0


if __name__ == "__main__":
    sys.exit(main())
