"""One check per story chapter of IE1 and IE2 (French cartridges), from a save of your own (roadmap 1.7.a, 1.9.b).

  python3 tools/bot/chapters.py --saves FOLDER              # or IE_CHAPTER_SAVES=FOLDER
  python3 tools/bot/chapters.py --saves FOLDER --only ie2-ch07 --jobs 2 --work DIR
  python3 tools/bot/chapters.py --saves FOLDER --list       # which save stands for which chapter

FOLDER holds in-game saves (.sav, any names); they are never changed and never belong in a repository.
The game and the chapter are read in each save. When a chapter has several saves, the one named
ieG-chNN*.sav stands for it, else the least played one. Files whose name says "porteur" are not read.

Each chapter, in its own copy of the save, with the games already built (build/cmake-rel-<game>):
  load    title, "Continue": the save's map, money, chapter and bag are in the game
  scene   the story scene that follows, when there is one, is played until one walks about
  walk    the leader moves
  menu    X opens the menu, B leaves it
  save    saved from the game's menu (.sav and .iesave written, the same chapter, team, bag and money)
  reload  the game started again, "Continue": the same map, place, money and bag
  talk    next to a character of the map, a dialogue opens
  match   only with steps for it (below): into the match, the bot plays up to the first duel

FOLDER/chapters.json may give, for a chapter, the commands of tools/bot/drive.py that lead from a loaded
save to the next story match, and that save when it is not the chapter's (a file of the folder):
{"ie2-ch07": {"match_save": "match-ie2-ch07.sav", "match": ["k UP 4 4;k A 6 90"]}}

Exit status: 0 all passed, 1 a chapter failed, 2 something needed is missing.
The work folder (screenshots of the game, copies of the saves) stays on your PC.
"""
import argparse
import concurrent.futures
import json
import os
import re
import shutil
import struct
import sys
import tempfile
import threading
import traceback
from pathlib import Path

HERE = Path(__file__).resolve().parent
sys.path[:0] = [str(HERE), str(HERE.parent)]
import drive  # noqa: E402
import ie1_save  # noqa: E402
import ie2_save  # noqa: E402
import world as walk  # noqa: E402

ROOT = HERE.parents[1]
ENV = "IE_CHAPTER_SAVES"
# cartridge: game, build, the save module (its offsets)
CARTRIDGES = {"YEEF": ("ie1", "ie1", ie1_save), "BEEF": ("ie2", "ie2fr", ie2_save)}
MAGIC = {"ie1": b"INAZUMA_11_EU", "ie2": b"INAZUMA2_12_EU"}
# From the title to the loaded save (tools/regress_cases.json).
BOOT = "w 600;k START 6 200;k A 6 200;t 128 96 6 200;k A 6 200;k A 6 300"
SAVE_DOWN = {"ie1": 5, "ie2": 6}  # "Sauvegarde" in the menu (test_ie1_regions.py, test_ie2_save.py)
STEPS = ("load", "scene", "walk", "menu", "save", "reload", "talk", "match")
TIMEOUT = 900  # seconds for one run of the game
LAST = 11  # both stories: chapters 1 to 10, then 11 after the credits


class Failed(Exception):
    pass


# --- the saves ----------------------------------------------------------------------------------

def read_save(path: Path) -> dict | None:
    """What a .sav says of itself; None when it is not a save of a supported cartridge."""
    data = path.read_bytes()[:0x10000]
    if len(data) != 0x10000:
        return None
    code = data[0x14:0x18].decode("latin1")
    if code not in CARTRIDGES:
        return None
    game, _, mod = CARTRIDGES[code]
    if not data[4:].startswith(MAGIC[game]):
        return None
    word = lambda at: struct.unpack_from("<I", data, at)[0]  # noqa: E731
    return {"path": path, "code": code, "game": game, "chapter": data[mod.S_CHAPTER],
            "frames": word(mod.S_FRAMES), "money": word(mod.B_MONEY),
            "map": data[mod.MAP:mod.MAP + 16].split(b"\0")[0].decode("latin1"),
            "items": data[mod.ITEMS:mod.ITEMS + mod.ITEM_COUNT],
            "players": data[mod.PLAYERS:mod.PLAYERS + mod.PLAYER_SIZE * mod.PLAYER_SLOTS]}


def key(save: dict) -> str:
    return f"{save['game']}-ch{save['chapter']:02d}"


def choose(folder: Path) -> dict[str, dict]:
    """One save per chapter. A save of a new game (chapter 0, no map) is nobody's starting point."""
    found: dict[str, list[dict]] = {}
    for path in sorted(folder.glob("*.sav")):
        if "porteur" in path.name.lower():
            continue
        save = read_save(path)
        if save and 1 <= save["chapter"] <= LAST and save["map"]:
            found.setdefault(key(save), []).append(save)
    return {k: min(v, key=lambda s: (not s["path"].name.startswith(k), s["frames"], s["path"].name))
            for k, v in sorted(found.items())}


def steps_of(folder: Path) -> dict:
    path = folder / "chapters.json"
    return json.loads(path.read_text(encoding="utf-8")) if path.exists() else {}


# --- what must stay the same ---------------------------------------------------------------------

def differences(before: dict, after: dict, fields: tuple[str, ...]) -> list[str]:
    return [f for f in fields if before[f] != after[f]]


def ram_state(w: "walk.Walker") -> dict:
    """The same things in the running game. The save's bag is at "inventory"; the money and the chapter
    are at their distance from it in the save."""
    mod = ie1_save if w.world.game == "ie1" else ie2_save
    bag = w.ram["inventory"]
    return {"map": w.map(), "money": struct.unpack("<I", w.read(bag + mod.B_MONEY - mod.ITEMS, 4))[0],
            "chapter": w.read(bag + mod.B_CHAPTER - mod.ITEMS, 1)[0], "items": w.read(bag, mod.ITEM_COUNT)}


def near(a: tuple, b: tuple, within: float = 1.5) -> bool:
    return abs(a[0] - b[0]) <= within and abs(a[2] - b[2]) <= within


# --- one run of the game --------------------------------------------------------------------------

class Run:
    """The game on a save, driven in this process (drive.Game, no socket)."""

    def __init__(self, exe: Path, folder: Path, sav: Path, world):
        folder.mkdir(parents=True, exist_ok=True)
        self.dir = folder
        self.game = drive.Game(str(exe), str(folder), str(sav), {"NTR_RTC": "2026-12-08 01:00:00"})
        self.walker = walk.Walker(str(folder), world, self.send)
        self.watchdog = threading.Timer(TIMEOUT, self.game.p.kill)
        self.watchdog.start()

    def send(self, commands: str) -> str:
        out = ""
        for c in commands.split(";"):
            if c.strip():
                out = self.game.run(c.strip())
        return out

    def shot(self, name: str) -> None:
        self.send(f"shot {name};w 1")

    def close(self) -> str:
        self.watchdog.cancel()
        g = self.game
        try:
            g.send("quit")
            g.p.wait(timeout=30)
        except Exception:  # a game already gone or hung: it is ours, by its own handle
            g.p.kill()
        for f in (g.fr, g.to, g.log, g.inp):
            try:
                f.close()
            except OSError:
                pass
        return (self.dir / "log").read_text(errors="replace")


def check_log(log: str) -> None:
    for line in log.splitlines():
        if "unhandled at" in line:
            raise Failed(f"engine: {line.strip()[:120]}")


def load(run: Run, save: dict) -> None:
    w = run.walker
    run.send(BOOT)
    run.shot("loaded")
    if not w.on_field():
        raise Failed("not on the field after Continue (shots/loaded.bmp)")
    now = ram_state(w)
    wrong = differences(save, now, ("map", "money", "chapter", "items"))
    if wrong:
        raise Failed(f"loaded game differs from the save: {', '.join(wrong)}")


def settle(w: "walk.Walker", run: Run, presses: int = 700) -> bool:
    """A story scene that starts with the loaded save is played to its end (A), until one walks about and
    nothing is said for a while (a scene may stay quiet between two boxes). True when there was one."""
    quiet = said = 0
    while said <= presses:
        if w.walking() and not w.dialogue():
            quiet += 1
            if quiet == 3:
                return said > 0
            w.send("w 120")
        else:
            quiet, said = 0, said + 1
            w.send("k A 6 54")
    run.shot("scene")
    raise Failed("the scene that follows the loaded save never gives the control back (shots/scene.bmp)")


def move(w: "walk.Walker", run: Run) -> None:
    for _ in range(3):
        start = w.place()
        for direction in ("LEFT", "RIGHT", "UP", "DOWN"):
            w.send(f"k {direction} 30 20")
            w.flee()
            if not near(start, w.place(), 0.5):
                return
        w.send("k A 6 180")  # an objective banner holds the leader until A closes it (1.7.c-12)
        settle(w, run)
    raise Failed("the leader does not move")


def menu(w: "walk.Walker", run: Run) -> None:
    w.send("k X 6 90")
    run.shot("menu")
    if w.walking():
        raise Failed("X opens no menu (shots/menu.bmp)")
    if not w.leave_menus():
        raise Failed("B does not leave the menu")


def save_game(w: "walk.Walker", run: Run, sav: Path, start: dict, scene: bool) -> dict:
    """Saves from the menu: the new save holds what the game holds. Without a scene since the load,
    also the same team and money as the starting save."""
    before, now = sav.read_bytes(), ram_state(w)
    w.send("k X 6 90;" + ";".join(["k DOWN 6 24"] * SAVE_DOWN[w.world.game]))
    w.send(";".join(["k A 6 194"] * 6))
    run.shot("saved")
    if sav.read_bytes() == before:
        raise Failed("nothing was written from the Save menu (shots/saved.bmp)")
    new = read_save(sav)
    if new is None:
        raise Failed("the written .sav is not a save")
    wrong = differences(now, new, ("chapter", "money", "map", "items"))
    if not scene:
        wrong += differences(start, new, ("players",))
    if wrong or new["frames"] <= start["frames"]:
        raise Failed(f"the new save differs: {', '.join(wrong) or 'play time'}")
    if not sav.with_suffix(".iesave").exists():
        raise Failed("no .iesave written beside the .sav")
    w.leave_menus()
    return new


def talk(w: "walk.Walker", run: Run) -> str:
    """Next to each thing the map holds, until one answers. "skip" when the map holds nobody."""
    first, here = w.ram["pos"], w.place()
    spots = []
    for i in range(1, walk.OBJECTS):
        x, _, z = (v / 4096 for v in struct.unpack("<3i", w.read(first + i * walk.OBJECT, 12)))
        spot = (round(x, 1), round(z, 1))
        if spot != (0, 0) and abs(x) < 300 and abs(z) < 300 and spot not in spots:
            spots.append(spot)
    spots.sort(key=lambda s: abs(s[0] - here[0]) + abs(s[1] - here[2]))
    for x, z in spots[:6]:
        if w.talk(x, z):
            run.shot("talk")
            return ""
        w.flee()
        w.leave_menus()
    return "nobody on this map" if not spots else f"nobody answered ({min(len(spots), 6)} tried)"


def to_first_duel(w: "walk.Walker", run: Run, commands: list[str]) -> None:
    for line in commands:
        run.send(line)
    for n in range(150):
        if not w.on_field():
            break
        # A goes through the talk. The team's pages before a match are still the field's code: when A
        # alone does not get through, OK on a box, B to leave the page, or the formation's "OK" button.
        if n > 30 and n % 12 == 11:
            w.send("t 128 116 4 60;k B 4 90;k A 4 90")
        elif n > 30 and n % 12 == 5:
            w.send("t 127 181 4 90")
        else:
            w.send("k A 4 60")
    else:
        raise Failed("no match started")
    w.send("w 200")
    (run.dir / "manual").write_text("shot duel defense", encoding="utf-8")
    ie1 = " ie1" if w.world.game == "ie1" else ""
    for turn in range(40):
        reply = run.send(f"bot 600{ie1}" + (" new" if turn == 0 else ""))
        if reply.startswith("stopped"):
            run.shot("duel")
            return
        if w.on_field():
            break
    run.shot("duel")
    raise Failed("the match gave no first duel (shots/duel.bmp)")


def check(name: str, save: dict, steps: dict, exe: Path, pak: Path, work: Path) -> dict:
    """The result of one chapter: every step "ok", "skip: why", or "FAIL: why" (the later ones not run)."""
    import ie_world

    out = {"chapter": name, "save": save["path"].name, "steps": {}}
    folder = work / name
    shutil.rmtree(folder, ignore_errors=True)
    folder.mkdir(parents=True)
    sav = folder / "game.sav"
    shutil.copyfile(save["path"], sav)
    step = "load"

    def phase(sub: str, path: Path, body) -> None:
        run = Run(exe, folder / sub, path, ie_world_)
        try:
            body(run, run.walker)
        except BaseException:
            try:
                run.shot("failure")
            except Exception:
                pass
            raise
        finally:
            log = run.close()
        check_log(log)

    try:
        ie_world_ = ie_world.World(pak)
        saved: dict = {}

        def first(run, w):
            nonlocal step
            load(run, save)
            out["steps"]["load"] = "ok"
            step = "scene"
            scene = settle(w, run)
            if scene:
                out["steps"]["scene"] = "ok"
            step = "walk"
            move(w, run)
            out["steps"]["walk"] = "ok"
            step = "menu"
            menu(w, run)
            out["steps"]["menu"] = "ok"
            step = "save"
            saved.update(place=w.place(), save=save_game(w, run, sav, save, scene))
            out["steps"]["save"] = "ok"

        def second(run, w):
            nonlocal step
            load(run, saved["save"])
            settle(w, run)
            if not near(saved["place"], w.place()):
                raise Failed(f"another place after reload: {saved['place']} then {w.place()}")
            out["steps"]["reload"] = "ok"
            step = "talk"
            why = talk(w, run)
            out["steps"]["talk"] = f"skip: {why}" if why else "ok"

        phase("play", sav, first)
        step = "reload"
        phase("again", sav, second)
        commands = steps.get(name, {}).get("match")
        if commands is None:
            out["steps"]["match"] = "skip: no steps for it"
        else:
            step = "match"
            copy, at = folder / "match.sav", save
            if "match_save" in steps[name]:
                at = read_save(save["path"].parent / steps[name]["match_save"])
                if at is None or at["code"] != save["code"]:
                    raise Failed("script: the match's save is not one of this cartridge")
            shutil.copyfile(at["path"], copy)

            def third(run, w):
                load(run, at)
                to_first_duel(w, run, commands)
                out["steps"]["match"] = "ok"

            phase("match", copy, third)
    except Failed as e:
        out["steps"][step] = f"FAIL: {e}"
    except EOFError as e:
        out["steps"][step] = f"FAIL: engine: the game stopped or hung ({e})"
    except Exception as e:  # the script's own fault: said as such
        out["steps"][step] = f"FAIL: script: {e!r}"
        (folder / "traceback.txt").write_text(traceback.format_exc(), encoding="utf-8")
    out["ok"] = not any(v.startswith("FAIL") for v in out["steps"].values())
    return out


def line_of(result: dict) -> str:
    notes = "; ".join(f"{s} {result['steps'][s]}" for s in STEPS
                      if result["steps"].get(s, "ok") != "ok")
    passed = ",".join(s for s in STEPS if result["steps"].get(s) == "ok")
    return f"{'PASS' if result['ok'] else 'FAIL'} {result['chapter']} ({result['save']}) [{passed}] {notes}".rstrip()


def game_of(build: Path, name: str) -> tuple[Path, Path]:
    folder = build / f"cmake-rel-{name}" / "game"
    return folder / (name[:3] + (".exe" if os.name == "nt" else "")), build / f"{name}.pak"


def main(argv=None) -> int:
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--saves", default=os.environ.get(ENV), help=f"folder of starting saves (or {ENV})")
    ap.add_argument("--work", type=Path, help="work folder (default: a new one under the system's temporary folder)")
    ap.add_argument("--build", type=Path, default=ROOT / "build")
    ap.add_argument("--only", action="append", help="chapters to run, as ie2-ch07 (may repeat; a regex)")
    ap.add_argument("--jobs", type=int, default=1, help="chapters run at once")
    ap.add_argument("--list", action="store_true", help="only say which save stands for which chapter")
    args = ap.parse_args(argv)
    if not args.saves or not Path(args.saves).is_dir():
        print(f"The chapter checks need your own saves: a folder of .sav files of the French cartridges, given by\n"
              f"--saves FOLDER or the {ENV} environment variable. Nothing was run.", file=sys.stderr)
        return 2
    folder = Path(args.saves)
    chosen = choose(folder)
    if args.only:
        chosen = {k: v for k, v in chosen.items() if any(re.fullmatch(p, k) for p in args.only)}
    if not chosen:
        print(f"error: no chapter save to run in {folder}", file=sys.stderr)
        return 2
    every = choose(folder)
    for game in ("ie1", "ie2"):
        missing = [n for n in range(1, LAST + 1) if f"{game}-ch{n:02d}" not in every]
        if missing:
            print(f"{game}: no save for chapter {', '.join(map(str, missing))}")
    if args.list:
        for name, save in chosen.items():
            print(f"{name}: {save['path'].name} ({save['map']})")
        return 0
    steps = steps_of(folder)
    work = args.work or Path(tempfile.mkdtemp(prefix="chapters-"))
    todo = []
    for name, save in chosen.items():
        build = CARTRIDGES[save["code"]][1]
        exe, pak = game_of(args.build, build)
        if not exe.exists() or not pak.exists():
            print(f"error: {exe} or {pak.name} is missing (tools/build.py --game {build})", file=sys.stderr)
            return 2
        todo.append((name, save, steps, exe, pak, work))
    results = []
    with concurrent.futures.ThreadPoolExecutor(max(1, args.jobs)) as pool:
        for done in concurrent.futures.as_completed([pool.submit(check, *t) for t in todo]):
            results.append(done.result())
            print(line_of(results[-1]), flush=True)
    results.sort(key=lambda r: r["chapter"])
    work.mkdir(parents=True, exist_ok=True)
    (work / "report.json").write_text(json.dumps(results, ensure_ascii=False, indent=1), encoding="utf-8")
    failed = [r for r in results if not r["ok"]]
    print(f"{len(results) - len(failed)} passed, {len(failed)} failed; details in {work}")
    return 1 if failed else 0


if __name__ == "__main__":
    sys.exit(main())
