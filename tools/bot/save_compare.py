"""The "Sauvegarde" page against the cartridge's screen (runtime/src/native_save.cpp): each save given is loaded and saved
again on both, then the two files are compared, and the page's is loaded once more. Needs a game built from your own
cartridge and your own saves; nothing of the game is written to the repository.

    python3 tools/bot/save_compare.py EXE WORKDIR SAV... [--window]

The play time is left aside, the two screens do not take as long to answer, and with it the checksums that count it: they
are only checked.
"""
import argparse, os, shutil, sys, zlib
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import chapters, team_compare as team
from drive import Game

ASIDE = {i for at in (0x40, 0x44, 0x50, 0x4DC) for i in range(at, at + 4)}


def play(args, sav, name, native):
    work = os.path.join(args.workdir, name)
    shutil.rmtree(work, ignore_errors=True)
    os.makedirs(work)
    file = os.path.join(work, "run.sav")
    shutil.copy(sav, file)
    env = {"NTR_INTERFACE": "new" if native else "original", "NTR_CONFIG": os.path.join(work, "none.ini")}
    if args.window: env["NTR_WINDOW"] = "1"
    g = Game(os.path.abspath(args.exe), work, file, env)
    try:
        for c in chapters.BOOT.split(";"): g.run(c)
        start = team.scene(g)
        g.run(f"poke {team.GAME.play_frames:x} 00007000")  # further than the save, which is replaced without another question
        team.press(g, "X", 100)
        for _ in range(team.GAME.save_line): team.press(g, "DOWN", 26)
        team.press(g, "A", 200)
        shown = team.scene(g)
        before = after = open(file, "rb").read()
        for _ in range(6):  # until it is written: the DS screen asks one more question
            team.press(g, "A", 200)
            after = open(file, "rb").read()
            if after != before: break
        for n in range(12):
            if team.scene(g) == start: break
            team.press(g, "B" if native or n else "A", 200)  # "OK" first, on the DS
        return {"file": after, "path": file, "shown": shown, "back": team.scene(g) == start, "start": start}
    finally:
        g.p.kill()
        g.p.wait(timeout=30)


def sums(save):  # the three checksums of the file, right or not
    u32 = lambda at: int.from_bytes(save[at:at + 4], "little")
    return u32(0) == zlib.crc32(save[4:0x40]) and u32(0x40) == zlib.crc32(save[0x44:0xC0]) and u32(0x44) == zlib.crc32(save[0xC0:0x40 + u32(0x4C)])


def other(a, b): return {i for i in range(max(len(a), len(b))) if a[i:i + 1] != b[i:i + 1]} - ASIDE


def spans(places):
    out = []
    for i in sorted(places):
        if out and i <= out[-1][1] + 4: out[-1][1] = i
        else: out.append([i, i])
    return " ".join(f"{a:x}-{b:x}" if a != b else f"{a:x}" for a, b in out)


def main():
    p = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    p.add_argument("exe"), p.add_argument("workdir"), p.add_argument("saves", nargs="+"), p.add_argument("--window", action="store_true")
    args = p.parse_args()
    team.choose_game(args.exe)
    bad = unopened = 0
    for n, sav in enumerate(args.saves):
        before = open(sav, "rb").read()
        runs = [play(args, sav, f"{n}ds", False), play(args, sav, f"{n}page", True)]
        if all(r["file"] == before and r["shown"] == r["start"] for r in runs):
            unopened += 1
            print(f"{os.path.basename(sav)}: the field's menu does not open there")
            continue
        more = other(*(r["file"] for r in runs))
        again = play(args, runs[1]["path"], f"{n}again", True)
        said = [
            "" if all(r["file"] != before for r in runs) else "nothing was saved",
            "" if runs[1]["shown"][0] == 0x160 and runs[0]["shown"][0] == 0x60 else f"the screens are {runs[0]['shown']} {runs[1]['shown']}",
            "" if all(sums(r["file"]) for r in runs) else "a checksum is wrong",
            "" if all(r["back"] for r in runs) else "does not come back to the field",
            "" if again["start"] == runs[1]["start"] and again["back"] and sums(again["file"]) else "the page's save does not load as it was",
        ]
        said = [s for s in said if s]
        bad += bool(said or more)
        print(f"{os.path.basename(sav)}: {len(more)} bytes differ {spans(more)} {'; '.join(said)}", flush=True)
    print(f"{len(args.saves) - unopened} saves compared, {bad} differ")
    return bad != 0 or unopened == len(args.saves)


if __name__ == "__main__":
    sys.exit(main())
