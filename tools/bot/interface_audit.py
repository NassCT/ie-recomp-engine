"""Counts the pictures where the game's own dialogue box is seen while ours takes its place (docs/features/DIALOGUE-BOX.md).

  python3 tools/bot/interface_audit.py --saves FOLDER --only 'ie2-ch0[1-5]' --jobs 3 --work DIR

The saves are those of tools/bot/chapters.py, the games already built. For each chapter, in the game's window (on
DISPLAY: a real one, or Xvfb with an SDL built for X11): the scene that follows the save, then up to three characters
of the map are spoken to until they are done, then the menu is opened and left. NTR_INTERFACE_AUDIT looks at every
picture shown. Each chapter is played four ways (--way): our box, our box with the 3D smoothed for a 120 Hz display,
the game's box with the sharp font, and our box in a menu theme.

--exe FILE plays with another build of the game (with --only: one game). Exit status: 0 none was seen, 1 some, or a
chapter where our box was never shown, 2 something needed is missing.
"""
import argparse
import concurrent.futures
import multiprocessing
import os
import re
import struct
import sys
import tempfile
from pathlib import Path

HERE = Path(__file__).resolve().parent
sys.path[:0] = [str(HERE), str(HERE.parent)]
import chapters  # noqa: E402
import ie_world  # noqa: E402
import world as walk  # noqa: E402

WAYS = {
    "ours": {"NTR_INTERFACE": "native"},
    "ours-120": {"NTR_INTERFACE": "native", "NTR_INTERPOLATE": "1", "NTR_DISPLAY_HZ": "120", "NTR_PRESENT_FRAMES": "0-0"},
    "sharp": {},
    "themed": {"NTR_THEME": "inazuma"},
}
SEEN = re.compile(r"\[interface\] picture (\d+)-\d+: (\d+) pieces")
SHOWN = re.compile(r"\[interface\] (\d+) pictures, (\d+) with our box, (\d+) in between")


def speak(w: "walk.Walker", people: int = 3) -> int:
    """Speaks to the nearest characters, each until nothing more is said."""
    here, party = w.place(), {h >> 8 for h in w.party()}
    spots = sorted({(round(x, 1), round(z, 1)) for n, (x, _, z) in w.characters().items() if n not in party} - {(0, 0)},
                   key=lambda s: abs(s[0] - here[0]) + abs(s[1] - here[2]))
    spoken = 0
    for x, z in spots[:people + 2]:
        if spoken == people:
            break
        if w.talk(x, z):
            spoken += 1
            for _ in range(40):
                if not w.dialogue():
                    break
                w.send("k A 4 40")
        w.leave_menus()
        w.send("w 40")
    return spoken


def play(name: str, way: str, save: dict, exe: Path, pak: Path, work: Path) -> dict:
    folder = work / f"{name}-{way}"
    folder.mkdir(parents=True, exist_ok=True)
    ini, sav = folder / "game.ini", folder / "game.sav"
    ini.write_text("[video]\napi = opengl\nlayout = overlay\nfullscreen = false\nwidescreen = 16:9\n"
                   f"text_font = {'modern' if way == 'sharp' else 'ds'}\n[ui]\nachievement_popups = false\n")
    env = {"NTR_WINDOW": "1", "NTR_INTERFACE_AUDIT": "1", "NTR_CONFIG": str(ini), "PAK": str(pak),
           "NTR_3D_SCALE": "2",  # at native size the polygons are not kept
           "NTR_WINDOW_SIZE": "640x360", "NTR_DISPLAY_SIZE": "640x360", "SDL_AUDIODRIVER": "dummy"} | WAYS[way]
    if "NTR_PRESENT_FRAMES" in env:  # the pictures in between, however fast this PC is: as on an ideal display
        env["NTR_PRESENT_DUMP"] = str(folder)
    chapters.copy_save(save["path"], sav)
    trouble, spoken = "", 0
    run = chapters.Run(exe, folder, sav, ie_world.World(pak), env=env)
    try:
        run.send(chapters.BOOT)
        chapters.settle(run.walker, run)
        spoken = speak(run.walker)
        run.send("k X 6 90;w 30;k B 6 90;w 30")
    except Exception as e:  # what was seen until then still counts
        trouble = f"{type(e).__name__}: {e}"
    log = run.close()
    seen = SEEN.findall(log)
    shown = SHOWN.findall(log)
    pictures, ours, between = map(int, shown[-1]) if shown else (0, 0, 0)
    if "cannot be looked at" in log:
        trouble = trouble or "pictures could not be looked at"
    if way == "ours-120" and not between:
        trouble = trouble or "no picture in between was shown"
    return {"name": f"{name}-{way}", "pictures": pictures, "ours": ours, "spoken": spoken, "trouble": trouble,
            "seen": len(seen), "frames": [int(f) for f, _ in seen[:6]]}


def main(argv=None) -> int:
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--saves", default=os.environ.get(chapters.ENV), help=f"folder of starting saves (or {chapters.ENV})")
    ap.add_argument("--work", type=Path)
    ap.add_argument("--build", type=Path, default=chapters.ROOT / "build")
    ap.add_argument("--exe", type=Path)
    ap.add_argument("--only", action="append", help="chapters to play, as ie2-ch07 (may repeat; a regex)")
    ap.add_argument("--way", action="append", choices=sorted(WAYS))
    ap.add_argument("--jobs", type=int, default=1)
    args = ap.parse_args(argv)
    if not args.saves or not Path(args.saves).is_dir():
        print("The saves are needed: --saves FOLDER. Nothing was run.", file=sys.stderr)
        return 2
    work = args.work or Path(tempfile.mkdtemp(prefix="interface-audit-"))
    todo = []
    for name, save in chapters.choose(Path(args.saves)).items():
        if args.only and not any(re.fullmatch(p, name) for p in args.only):
            continue
        exe, pak = chapters.game_of(args.build, chapters.CARTRIDGES[save["code"]][1])
        exe = args.exe or exe
        if not exe.exists() or not pak.exists():
            print(f"error: {exe} or {pak.name} is missing", file=sys.stderr)
            return 2
        todo += [(name, way, save, exe, pak, work) for way in args.way or WAYS]
    if not todo:
        print("error: no chapter to play", file=sys.stderr)
        return 2
    bad = 0
    with concurrent.futures.ProcessPoolExecutor(max(1, args.jobs), multiprocessing.get_context("spawn"), max_tasks_per_child=1) as pool:
        for done in concurrent.futures.as_completed([pool.submit(play, *t) for t in todo]):
            r = done.result()
            wrong = r["seen"] or r["trouble"] or not r["ours"]
            bad += bool(wrong)
            print(f"{'FAIL' if wrong else 'PASS'} {r['name']}: {r['seen']} of {r['pictures']} pictures show the game's own box "
                  f"({r['ours']} with ours, {r['spoken']} spoken to) {r['frames'] or ''} {r['trouble']}".rstrip(), flush=True)
    return 1 if bad else 0


if __name__ == "__main__":
    sys.exit(main())
