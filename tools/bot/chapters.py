"""One check per story chapter of IE1 and IE2 (French cartridges), from a save of your own (roadmap 1.7.a, 1.9.b).

  python3 tools/bot/chapters.py --saves FOLDER              # or IE_CHAPTER_SAVES=FOLDER
  python3 tools/bot/chapters.py --saves FOLDER --only ie2-ch07 --jobs 2 --work DIR
  python3 tools/bot/chapters.py --saves FOLDER --language es   # on the Spanish cartridges (en, es, it), from the same saves
  python3 tools/bot/chapters.py --saves FOLDER --language fr-blizzard   # on IE2's other cartridge, Tempête de Glace (also en-, es-, it-)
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
  match   into a match, the bot plays up to the first duel: the story's, with steps for it (below) and its save,
          else a friendly match where the chapter gives one (Silvia's in IE1, Mr Veteran's in IE2)

--mod FOLDER (may repeat) plays with this mod (a randomizer's, a translation) made for the cartridge; --whole-match
plays the match to its end, or to the title after a lost one, instead of its first duel.

--screens opens the game's window (on DISPLAY: a real one, or Xvfb with an SDL built for X11; SDL's offscreen driver
crops the picture) with the screens the port draws itself ("Nouveaux écrans"), and adds one step:
  pages   each line of the menu that has a page opens it, and B comes back to the field

FOLDER/chapters.json may give, for a chapter, the commands of tools/bot/drive.py that lead from a loaded
save to the next story match, and that save when it is not the chapter's (a file of the folder):
{"ie2-ch07": {"match_save": "match-ie2-ch07.sav", "match": ["k UP 4 4;k A 6 90"]}}
"match_screens" replaces "match" with --screens, when these commands touch a screen the port draws itself.

Exit status: 0 all passed, 1 a chapter failed, 2 something needed is missing.
The work folder (screenshots of the game, copies of the saves) stays on your PC.
"""
import argparse
import concurrent.futures
import json
import multiprocessing
import os
import re
import shutil
import struct
import sys
import tempfile
import threading
import traceback
import zlib
from pathlib import Path

HERE = Path(__file__).resolve().parent
sys.path[:0] = [str(HERE), str(HERE.parent)]
import drive  # noqa: E402
import ie1_save  # noqa: E402
import ie2_save  # noqa: E402
import world as walk  # noqa: E402

ROOT = HERE.parents[1]
ENV = "IE_CHAPTER_SAVES"
MODS_ENV, WHOLE_ENV = "IE_CHAPTER_MODS", "IE_CHAPTER_WHOLE"  # from the command line to each chapter's process
# cartridge: game, build, the save module (its offsets)
CARTRIDGES = {"YEEF": ("ie1", "ie1", ie1_save), "BEEF": ("ie2", "ie2fr", ie2_save)}
# The same story on the cartridges of another language, played from the French saves (--language).
LANGUAGES = {"en": {"YEEF": "YEEP", "BEEF": "BEEP"}, "es": {"YEEF": "YEES", "BEEF": "BEES"}, "it": {"YEEF": "YEEI", "BEEF": "BEEI"}}
OTHERS = {code: (CARTRIDGES[fr][0], CARTRIDGES[fr][0] + lang, CARTRIDGES[fr][2])
          for lang, codes in LANGUAGES.items() for fr, code in codes.items()}
# IE2's other version (Tempête de Glace, Blizzard...): the same executable, another package.
BLIZZARD = {"fr": ("BEBF", "ie2fr", "ie2fr-glace"), "en": ("BEBP", "ie2en", "ie2en-blizzard"),
            "es": ("BEBS", "ie2es", "ie2es-blizzard"), "it": ("BEBI", "ie2it", "ie2it-blizzard")}
LANGUAGES |= {f"{lang}-blizzard": {"BEEF": code} for lang, (code, _, _) in BLIZZARD.items()}
OTHERS |= {code: ("ie2", build, ie2_save) for code, build, _ in BLIZZARD.values()}
PACKAGES = {code: pak for code, _, pak in BLIZZARD.values()}
MAGIC = {"ie1": b"INAZUMA_11_EU", "ie2": b"INAZUMA2_12_EU"}
# From the title to the loaded save (tools/regress_cases.json).
BOOT = "w 600;k START 6 200;k A 6 200;t 128 96 6 200;k A 6 200;k A 6 300"
SAVE_DOWN = {"ie1": 5, "ie2": 6}  # "Sauvegarde" in the menu (test_ie1_regions.py, test_ie2_save.py)
STEPS = ("load", "scene", "walk", "menu", "pages", "save", "reload", "talk", "match")
PAGES = {"ie1": (0, 1, 2, 3, 4), "ie2": (0, 1, 2, 3, 4, 5)}  # the menu's lines before "Sauvegarde"
# An organiser of friendly matches: route, map, his place, from which chapter
FRIENDLY = {"ie1": ("PracticeGame0", "mr01i11", 1.1, -0.2, 4), "ie2": ("PracticeGame0F", "mr99i03", 0.0, 6.0, 4)}
TIMEOUT = 900  # seconds for one run of the game (three times as many in a window: Xvfb draws without a graphics card)
LAST = 11  # both stories: chapters 1 to 10, then 11 after the credits


class Failed(Exception):
    pass


# --- the saves ----------------------------------------------------------------------------------

def read_save(path: Path, cartridges: dict = CARTRIDGES) -> dict | None:
    """What a .sav says of itself; None when it is not a save of one of these cartridges."""
    data = path.read_bytes()[:0x10000]
    if len(data) != 0x10000:
        return None
    code = data[0x14:0x18].decode("latin1")
    if code not in cartridges:
        return None
    game, _, mod = cartridges[code]
    if not data[4:].startswith(MAGIC[game]):
        return None
    word = lambda at: struct.unpack_from("<I", data, at)[0]  # noqa: E731
    return {"path": path, "code": code, "game": game, "chapter": data[mod.S_CHAPTER],
            "frames": word(mod.S_FRAMES), "money": word(mod.B_MONEY),
            "map": data[mod.MAP:mod.MAP + 16].split(b"\0")[0].decode("latin1"),
            "items": data[mod.ITEMS:mod.ITEMS + mod.ITEM_COUNT],
            "players": data[mod.PLAYERS:mod.PLAYERS + mod.PLAYER_SIZE * mod.PLAYER_SLOTS]}


def copy_save(source: Path, to: Path, language: str = "") -> None:
    """The save, as a cartridge of this language takes it: its code in the header, and the header's checksum. What the
    game wrote in words (the player's name, the place, the objective) stays as it was."""
    data = bytearray(source.read_bytes())
    if language:
        data[0x14:0x18] = LANGUAGES[language][data[0x14:0x18].decode("latin1")].encode()
        struct.pack_into("<I", data, 0, zlib.crc32(data[4:0x40]))
    to.write_bytes(data)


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


def learnt(old: bytes, new: bytes) -> bytes:
    """`old` with, player by player, the techniques `new` has where `old` had none, and for the players who got one,
    the FP and TP of `new` when a little lower: a skill can take some (IE2's "Sans élément": 65 TP to 60). Every other
    difference stays one."""
    size, techs = ie2_save.PLAYER_SIZE, slice(ie2_save.P_TECHS, ie2_save.P_TECHS + 12)
    uid = slice(ie2_save.P_UID, ie2_save.P_UID + 2)
    now = {new[i:i + size][uid]: new[i:i + size] for i in range(0, len(new), size)}  # the order may have changed
    out = bytearray()
    for i in range(0, len(old), size):
        r = bytearray(old[i:i + size])
        n = now.get(bytes(r[uid]))
        if n and r[techs] != n[techs]:
            for k in range(techs.start, techs.stop, 2):
                if r[k:k + 2] == b"\0\0":
                    r[k:k + 2] = n[k:k + 2]
            for k in (ie2_save.P_FP, ie2_save.P_TP):
                was, is_ = (int.from_bytes(x[k:k + 2], "little") for x in (r, n))
                if 0 < was - is_ <= was // 5:
                    r[k:k + 2] = n[k:k + 2]
        out += r
    return bytes(out)


def squad(players: bytes) -> list[bytes]:
    """The players' records whatever their order. Leaving the Players page, the DS's own as well as the port's,
    puts the eleven in the order of the pitch and numbers them again (byte 0x58)."""
    size = ie2_save.PLAYER_SIZE  # the same in both games
    records = (players[i:i + size] for i in range(0, len(players), size))
    return sorted(r[:0x58] + r[0x59:] for r in records)


def team_size(players: bytes) -> int:
    """How many wear the team's shirt (the eleven and the bench): byte 0x57, their place in it, 0 for the reserve."""
    size = ie2_save.PLAYER_SIZE
    return sum(1 for i in range(0, len(players), size) if players[i + 0x57])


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

    def __init__(self, exe: Path, folder: Path, sav: Path, world, screens: bool = False, pak: Path | None = None, env: dict | None = None):
        folder.mkdir(parents=True, exist_ok=True)
        self.dir = folder
        self.screens = screens
        self.whole = bool(os.environ.get(WHOLE_ENV))
        self.limit = TIMEOUT * (3 if screens else 1) * (6 if self.whole else 1)
        self.late = False  # stopped here, for want of time
        more = {"NTR_WINDOW": "1", "NTR_NATIVE_SCREENS": "1"} if screens else {}
        more |= env or {}
        if pak and pak.stem in PACKAGES.values():
            more["PAK"] = str(pak)  # not the package beside the executable
        mods = [Path(m) for m in os.environ.get(MODS_ENV, "").split(os.pathsep) if m]
        for m in mods:
            shutil.copytree(m, folder / "mods" / m.name, dirs_exist_ok=True)
        if mods:
            more["NTR_MODS"] = ",".join(m.name for m in mods)
        self.game = drive.Game(str(exe), str(folder), str(sav), {"NTR_RTC": "2026-12-08 01:00:00"} | more)
        self.walker = walk.Walker(str(folder), world, self.send)
        self.watchdog = threading.Timer(self.limit, self.expire)
        self.watchdog.start()

    def expire(self) -> None:
        self.late = True
        self.game.p.kill()

    def send(self, commands: str) -> str:
        out = ""
        for c in commands.split(";"):
            if c.strip():
                out = self.game.run(c.strip())
        return out

    def shot(self, name: str) -> None:
        self.send(f"{'window' if self.screens else 'shot'} {name};w 1")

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


def opened(folder: Path, line: int) -> bool:
    """A page took the menu's place: the left half, where the menu has its lines, is another picture. (Measured on the
    21 chapters: 0.75 or more with a page, 0.29 or less with the menu and a list open; the whole picture is no measure,
    the bag's page is as dark as the menu.)"""
    from PIL import Image, ImageChops
    with Image.open(folder / "shots" / "menu.bmp") as a, Image.open(folder / "shots" / f"page_{line}_in.bmp") as b:
        lines = (0, a.height // 10, a.width * 11 // 20, a.height * 9 // 10)
        dark, light = b.convert("L").getextrema()
        change = ImageChops.difference(a.convert("RGB").crop(lines), b.convert("RGB").crop(lines)).convert("L").histogram()
    return light - dark > 64 and sum(change[8:]) > sum(change) / 2  # (a picture of one colour is no page)


def pages(w: "walk.Walker", run: Run) -> None:
    """Each line of the menu, then the first line of its list, seen in shots/page_N.bmp; B comes back to the field.
    The lists a chapter still keeps shut ("Infos" at the beginning) are after the players, the bag and the formation."""
    for line in PAGES[w.world.game]:
        w.send("k X 6 90;" + ";".join(["k DOWN 6 24"] * line + ["k A 6 150"]))
        run.shot(f"page_{line}")
        w.send("k A 6 240")
        run.shot(f"page_{line}_in")
        if line < 3 and (w.walking() or not opened(run.dir, line)):
            raise Failed(f"the menu's line {line + 1} opens no page (shots/page_{line}_in.bmp)")
        for _ in range(6):  # B alone: on a page, A takes a player again
            if w.walking():
                break
            w.send("k B 6 90")
        if not w.leave_menus():
            raise Failed(f"B does not come back from the menu's line {line + 1} (shots/page_{line}_in.bmp)")


def save_game(w: "walk.Walker", run: Run, sav: Path, start: dict, scene: bool,
              opened: bool = False) -> dict:
    """Saves from the menu: the new save holds what the game holds. Without a scene since the load,
    also the same team as the starting save (the same players only, once the pages were `opened`)."""
    before, now = sav.read_bytes(), ram_state(w)
    w.send("k X 6 90;" + ";".join(["k DOWN 6 24"] * SAVE_DOWN[w.world.game]))
    w.send(";".join(["k A 6 194"] * 6))
    run.shot("saved")
    if sav.read_bytes() == before:
        raise Failed("nothing was written from the Save menu (shots/saved.bmp)")
    new = read_save(sav, CARTRIDGES | OTHERS)
    if new is None:
        raise Failed("the written .sav is not a save")
    wrong = differences(now, new, ("chapter", "money", "map", "items"))
    mods = [Path(m) for m in os.environ.get(MODS_ENV, "").split(os.pathsep) if m]
    if any((m / "randomizer.json").is_file() for m in mods):  # the techniques learnt by now fill the empty places
        start = start | {"players": learnt(start["players"], new["players"])}
    if not scene and (squad(start["players"]) != squad(new["players"]) if opened else start["players"] != new["players"]):
        wrong.append("players")
    if wrong or new["frames"] <= start["frames"]:
        raise Failed(f"the new save differs: {', '.join(wrong) or 'play time'}")
    if not sav.with_suffix(".iesave").exists():
        raise Failed("no .iesave written beside the .sav")
    w.leave_menus()
    return new


def talk(w: "walk.Walker", run: Run) -> str:
    """Next to each thing the map holds, until one answers. "skip" when the map holds nobody."""
    first, here = w.ram["pos"], w.place()
    party = {h >> 8 for h in w.party()}
    spots = [(round(x, 1), round(z, 1)) for number, (x, _, z) in w.characters().items() if number not in party]
    near_first = lambda s: abs(s[0] - here[0]) + abs(s[1] - here[2])  # noqa: E731
    people = sorted({s for s in spots if s != (0, 0)}, key=near_first)[:4]  # then a few of the other things
    spots = []
    for i in range(1, walk.OBJECTS):
        x, _, z = (v / 4096 for v in struct.unpack("<3i", w.read(first + i * walk.OBJECT, 12)))
        spot = (round(x, 1), round(z, 1))
        if spot != (0, 0) and abs(x) < 300 and abs(z) < 300 and spot not in spots + people:
            spots.append(spot)
    spots = people + sorted(spots, key=near_first)
    for x, z in spots[:6]:
        if w.talk(x, z):
            run.shot("talk")
            return ""
        w.flee()
        w.leave_menus()
    return "nobody on this map" if not spots else f"nobody answered ({min(len(spots), 6)} tried)"


def friendly(w: "walk.Walker", run: Run) -> str:
    """The first friendly match open in this chapter, up to the first duel; why not, when there is none to play."""
    route, there, x, z, _ = FRIENDLY[w.world.game]
    if w.map() != there and not w.visit(there):
        return f"no way to the friendly matches from {w.map()}"
    size = 92 if w.world.game == "ie1" else 72
    data = w.world.get(f"data_iz/logic/fr/{route}.dat")
    start = next(n for n in w.world.routes()[route] if n["kind"] == "start")
    nodes = {k: struct.unpack_from("<4h", data, size * k)[2:] for k in start["links"]}

    for _ in range(3):  # the first words may belong to the story (the bus leaves), the next ones to the matches
        settle(w, run)
        if not w.talk(x, z):
            return "the organiser of the friendly matches is not there"
        for _ in range(16):
            for k, (nx, ny) in nodes.items():
                if w.route_page() and k in w.open_matches(route):
                    # The port's page takes a click on the team (kFriendlySpot + k), the DS's the stylus; neither sees the other's.
                    w.send((f"k PAGE@{256 + k} 1 60;" if run.screens else f"t {nx + 21} {ny + 20} 4 60;") + "k A 4 90;k A 4 120;k A 4 120;k A 4 260")
                    to_first_duel(w, run, [])
                    return ""
            if w.walking() and not w.dialogue():
                break
            w.send("k A 4 90")
        else:
            break  # neither the field nor an open match: B, below
    run.shot("friendly")
    w.leave_menus()
    return "no friendly match open (shots/friendly.bmp)"


def to_the_end(w: "walk.Walker", run: Run, words: str) -> None:
    """The rest of the match: back on the field, or the game started again after a lost one."""
    (run.dir / "manual").unlink(missing_ok=True)
    before = run.game.restarts()
    for turn in range(200):
        run.send(f"bot 600{words}")
        if turn % 10 == 5:
            run.shot(f"match{turn:03d}")
        if w.on_field() or run.game.restarts() > before:
            run.shot("after")
            return
    raise Failed("the match did not end (shots)")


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
    words = w.bot()
    for turn in range(40):
        reply = run.send(f"bot 600{words}" + (" new" if turn == 0 else ""))
        if reply.startswith("stopped"):
            run.shot("duel")
            return to_the_end(w, run, words) if run.whole else None
        if w.on_field():
            break
    run.shot("duel")
    raise Failed("the match gave no first duel (shots/duel.bmp)")


def check(name: str, save: dict, steps: dict, exe: Path, pak: Path, work: Path, screens: bool = False,
          language: str = "") -> dict:
    """The result of one chapter: every step "ok", "skip: why", or "FAIL: why" (the later ones not run)."""
    import ie_world

    out = {"chapter": name, "save": save["path"].name, "steps": {}}
    folder = work / name
    shutil.rmtree(folder, ignore_errors=True)
    folder.mkdir(parents=True)
    sav = folder / "game.sav"
    copy_save(save["path"], sav, language)
    step = "load"

    late = 0  # the time a run was given, when it was not enough

    def phase(sub: str, path: Path, body) -> None:
        nonlocal late
        run = Run(exe, folder / sub, path, ie_world_, screens, pak)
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
            late = round(run.limit) if run.late else late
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
            if screens:
                step = "pages"
                pages(w, run)
                out["steps"]["pages"] = "ok"
            step = "save"
            saved.update(place=w.place(), map=w.map(), save=save_game(w, run, sav, save, scene, screens))
            out["steps"]["save"] = "ok"

        def second(run, w):
            nonlocal step
            load(run, saved["save"])
            scene = settle(w, run)  # (one that waited at that spot, as in the first run once the game had saved, moves the team)
            if not (scene and w.map() == saved["map"]) and not near(saved["place"], w.place()):
                raise Failed(f"another place after reload: {saved['place']} then {w.place()}")
            out["steps"]["reload"] = "ok"
            step = "talk"
            why = talk(w, run)
            out["steps"]["talk"] = f"skip: {why}" if why else "ok"

        phase("play", sav, first)
        step = "reload"
        phase("again", sav, second)
        given = steps.get(name, {})
        commands, at = given.get("match_screens" if screens and "match_screens" in given else "match"), save
        if "match_save" in given:
            path = save["path"].parent / given["match_save"]
            at = read_save(path) if path.exists() else None
            if path.exists() and (at is None or at["code"] != save["code"]):
                step = "match"
                raise Failed("script: the match's save is not one of this cartridge")
        story = commands is not None and at is not None
        gone = f" ({given['match_save']} is missing: the story's match not played)" if at is None else ""
        if not story and save["chapter"] < FRIENDLY[save["game"]][-1]:
            out["steps"]["match"] = f"skip: no steps for it{gone}"
        elif not story and (n := team_size(save["players"])) < 11:  # (IE2, chapters 7 and 8: "Il faut au moins 11 joueurs")
            out["steps"]["match"] = f"skip: the game wants eleven players for a friendly match, the team has {n}{gone}"
        else:
            step = "match"
            copy = folder / "match.sav"
            copy_save((at if story else save)["path"], copy, language)

            def third(run, w):
                load(run, at if story else save)
                if story:
                    to_first_duel(w, run, commands)
                    why = ""
                else:
                    settle(w, run)
                    why = friendly(w, run)
                out["steps"]["match"] = f"skip: {why}{gone}" if why else f"friendly match only{gone}" if gone else "ok"

            phase("match", copy, third)
    except Failed as e:
        out["steps"][step] = f"FAIL: {e}"
    except Exception as e:
        if late or isinstance(e, EOFError):  # stopped for want of time, the game may end in the middle of any exchange
            why = f"more than {late} s in one run" if late else e
            out["steps"][step] = f"FAIL: engine: the game stopped or hung ({why})"
        else:  # the script's own fault: said as such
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
    return folder / (("ie2" if name == "ie2fr" else name) + (".exe" if os.name == "nt" else "")), build / f"{name}.pak"


def main(argv=None) -> int:
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--saves", default=os.environ.get(ENV), help=f"folder of starting saves (or {ENV})")
    ap.add_argument("--work", type=Path, help="work folder (default: a new one under the system's temporary folder)")
    ap.add_argument("--build", type=Path, default=ROOT / "build")
    ap.add_argument("--only", action="append", help="chapters to run, as ie2-ch07 (may repeat; a regex)")
    ap.add_argument("--jobs", type=int, default=1, help="chapters run at once")
    ap.add_argument("--screens", action="store_true", help="in the game's window, with the screens the port draws")
    ap.add_argument("--language", choices=sorted(LANGUAGES), default="", help="the same saves on the cartridges of this language")
    ap.add_argument("--list", action="store_true", help="only say which save stands for which chapter")
    ap.add_argument("--mod", type=Path, action="append", default=[], help="a mod's folder to play with (may repeat)")
    ap.add_argument("--whole-match", action="store_true", help="play the match to its end")
    args = ap.parse_args(argv)
    if missing := [str(m) for m in args.mod if not (m / "mod.ini").is_file()]:
        ap.error(f"no mod.ini in {', '.join(missing)}")
    os.environ[MODS_ENV] = os.pathsep.join(str(m.resolve()) for m in args.mod)
    os.environ[WHOLE_ENV] = "1" if args.whole_match else ""
    if not args.saves or not Path(args.saves).is_dir():
        print(f"The chapter checks need your own saves: a folder of .sav files of the French cartridges, given by\n"
              f"--saves FOLDER or the {ENV} environment variable. Nothing was run.", file=sys.stderr)
        return 2
    folder = Path(args.saves)
    chosen = choose(folder)
    if args.language:
        chosen = {k: v for k, v in chosen.items() if v["code"] in LANGUAGES[args.language]}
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
        code = LANGUAGES[args.language][save["code"]] if args.language else save["code"]
        build = (CARTRIDGES | OTHERS)[code][1]
        exe, pak = game_of(args.build, build)
        if code in PACKAGES:
            pak = args.build / f"{PACKAGES[code]}.pak"
        if not exe.exists() or not pak.exists():
            print(f"error: {exe} or {pak.name} is missing (tools/build.py --game {build})", file=sys.stderr)
            return 2
        todo.append((name, save, steps, exe, pak, work, args.screens, args.language))
    results = []
    # A process for each chapter: the match bot keeps the addresses of its game in its module (ie2_match, ie1_match).
    with concurrent.futures.ProcessPoolExecutor(max(1, args.jobs), multiprocessing.get_context("spawn"), max_tasks_per_child=1) as pool:
        running = {pool.submit(check, *t): t for t in todo}
        for done in concurrent.futures.as_completed(running):
            try:
                results.append(done.result())
            except Exception as e:  # its process died: the other chapters are still reported
                name, save = running[done][:2]
                results.append({"chapter": name, "save": save["path"].name, "steps": {"load": f"FAIL: script: {e!r}"}, "ok": False})
            print(line_of(results[-1]), flush=True)
    results.sort(key=lambda r: r["chapter"])
    work.mkdir(parents=True, exist_ok=True)
    (work / "report.json").write_text(json.dumps(results, ensure_ascii=False, indent=1), encoding="utf-8")
    failed = [r for r in results if not r["ok"]]
    print(f"{len(results) - len(failed)} passed, {len(failed)} failed; details in {work}")
    return 1 if failed else 0


if __name__ == "__main__":
    sys.exit(main())
