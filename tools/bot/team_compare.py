"""The "Players" page against the cartridge's screen (runtime/src/native_team.cpp): the same changes of the team made on
both, each in its own way (the arrows and the buttons there, the page's areas here), then the game's memory compared.
Needs a game built from your own cartridge and a savestate of the field; nothing of the game is written to the repository.

    python3 tools/bot/team_compare.py play EXE WORKDIR SAV STATE OUT [--native] [--window] [--save]
                                                                          [--seeds 0-99] [--changes 12]
    python3 tools/bot/team_compare.py spots EXE WORKDIR SAV STATE OUT [--seeds 0-29] [--from OUT_DS] [--save]
    python3 tools/bot/team_compare.py diff OUT_DS OUT_PAGE

play: loads the savestate STATE (slot file of this very build, taken on the field with the menu closed), and for each
seed opens the menu and the screen, makes the changes drawn from the seed (a swap, one of the options' screens and back, an
exclusion), notes after each one the 128 places with who is there, comes back to the field and keeps the roster, the
team's tables and the flags; --save then saves from the menu and keeps the save file. spots: players of the match's team
exchanged on the cartridge's "Formation" screen, with buttons drawn from the seed; with --from (what that gave), the same
exchanges on the page instead. diff: where the two differ, by seed, first by change, then by address.
"""
import argparse, ctypes, os, pickle, random, re, shutil, sys
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from drive import Game

class Ie2:  # Firestorm, French
    scenes, model = 0x0219B920, 0x02172C00
    play_frames = 0x020CA84C  # 1/60 s, in the profile
    memory = {"roster": (0x020E0300, 0x8420), "tables": (0x020E8720, 0x11B00), "asked": (0x020C4A14, 0x100), "state": (0x020CA380, 0x1400)}
    sound_error = 0x020FA1EC  # the sound library's last error: a sound the page asks for wrongly is only silent
    save_line, formation_line = 6, 3  # of the field menu
    bag, kept, items = 0x020CA430, 0x02172C00, 0xC20  # the bag, what a page keeps, then from the tables: the items'
    clocks = (0xC24, 0xC48, 0xCD4, 0xCD8, 0x11AF4)  # from the tables: files only its screens open, the frames since the start
    menu_line = 2  # of the field menu: the inventory's screens
    places, after = 128, 0  # of the DS screen's grid, and how much nearer what follows it is


class Ie1:  # French
    scenes, model = 0x02197960, 0x0216F400
    play_frames = 0x020CB108
    memory = {"roster": (0x020E09E0, 0x8420), "tables": (0x020E8E00, 0x1196C), "asked": (0x020C5014, 0x100), "state": (0x020CAC40, 0x1400)}
    sound_error = 0x020FA738
    save_line, formation_line = 5, 2
    bag, kept, items = 0x020CACEC, 0x0216F400, 0xBBC
    clocks = (0xBC0, 0xBE4, 0x11960)
    menu_line = 1
    places, after = 112, 0x1384


GAME = Ie2  # Ie1 when the program played is called ie1
MARK = 0x50071004  # the page 0x71 and the version of what it keeps (native_team.cpp, kMark)


LANGUAGE, SHIFT = "fr", 0  # of the cartridge played, and how much lower than the French one it has all this (runtime/src/game_address.h)


def choose_game(exe):
    """The addresses of the game a program was built for, by its name: ie1, ie1en, ie2, ie2es..."""
    global GAME, LANGUAGE, SHIFT
    name = os.path.splitext(os.path.basename(exe))[0]
    GAME = Ie1 if name.startswith("ie1") else Ie2
    LANGUAGE = name[3:] if name[3:] in ("en", "es", "it") else "fr"
    SHIFT = 0
    if LANGUAGE == "fr": return
    header = open(os.path.join(os.path.dirname(os.path.abspath(__file__)), f"../../runtime/src/game_{name}.h"), encoding="utf-8").read()
    SHIFT = int(re.search(r"#define NTR_BP_SHIFT \((0x[0-9A-F]+)u\)", header)[1], 16)
    GAME = type(GAME.__name__, (GAME,), {k: getattr(GAME, k) - SHIFT for k in ("scenes", "model", "play_frames", "sound_error", "bag", "kept")}
                | {"memory": {k: (at - SHIFT, size) for k, (at, size) in GAME.memory.items()}})


class Player(ctypes.LittleEndianStructure):  # team_rules.h
    _fields_ = [("uid", ctypes.c_uint16), ("flags", ctypes.c_uint16), ("spot", ctypes.c_uint8), ("walk", ctypes.c_uint8),
                ("walking", ctypes.c_uint8), ("captain", ctypes.c_uint8), ("stats", ctypes.c_int16 * 8)]


class Page(ctypes.LittleEndianStructure):
    _fields_ = [("mark", ctypes.c_uint32)] + [(n, ctypes.c_uint8) for n in (
        "mode", "under", "place", "carried", "dragged", "option", "line", "yes", "sort", "reversed", "position", "element", "scroll",
        "shown", "walkers", "leave", "forms", "swapped0", "swapped1", "fixed", "formation")] + [
        ("role", ctypes.c_uint8 * 11), ("spots", ctypes.c_int16 * 22)] + [
        (n, ctypes.c_int16) for n in ("count", "gaps", "frames", "leaving", "moved", "unused2")] + [
        ("form", ctypes.c_uint16 * 36), ("search", ctypes.c_uint16 * 12), ("undo", ctypes.c_uint16 * 16), ("start", ctypes.c_uint16 * 128), ("at", Player * 128),
        ("order", ctypes.c_uint8 * 112)]


def u32(g, a): return int.from_bytes(g.read(a, 4), "little")


def scene(g):
    out = []
    for screen in (0, 1):
        depth = u32(g, GAME.scenes + 0x18 + 4 * screen)
        out.append(u32(g, GAME.scenes + 0x20 + depth * 0x18 + screen * 12 + 4))
    return tuple(0x71 if s == 0x171 else s for s in out)


def held(g):
    """What the open screen holds: the same tuple for the page and for the cartridge's screen."""
    s = u32(g, GAME.scenes + 0x80)
    if s == 0:
        p = Page.from_buffer_copy(g.read(GAME.model, ctypes.sizeof(Page)))
        if p.mark != MARK: return None
        return (p.mode, tuple((w.uid, w.spot, w.walk, w.walking, w.captain, w.flags & 0x1FE0, *w.stats) if w.uid else (0,) for w in p.at))
    word = lambda a: u32(g, s + a)
    grid, places = g.read(s + 0x40, GAME.places * 0x68), []
    for i in range(GAME.places):
        r = grid[i * 0x68:(i + 1) * 0x68]
        w = lambda a: int.from_bytes(r[a:a + 4], "little")
        uid = w(0) & 0xFFFF
        places.append((uid, w(8), w(12), r[0x12], r[0x10], w(0x14), *(w(0x48 + 4 * k) for k in range(8))) if uid else (0,))
    return (word(0x10), tuple(places) + ((0,),) * (128 - GAME.places))


LIST, CANNOT_MOVE = 0, 6  # the modes that both have by the same number
PICK, MENU, OPTION, ORDER = 0x1000, 0x1100, 0x40, 0x1500  # native_team.h, TeamArea


def choose(g, place):
    """The cartridge's marker on a place: its page, then its line. False: IE1 keeps the page while a player is held."""
    s = u32(g, GAME.scenes + 0x80) - GAME.after
    now = lambda: (u32(g, s + 0x9E04), u32(g, s + 0x9E60))
    for _ in range(9):
        if now()[0] == place // 16: break
        tap(g, "R" if (place // 16 - now()[0]) % 7 < 4 else "L")
    else: return False
    while now()[1] != place % 16: tap(g, "DOWN" if now()[1] < place % 16 else "UP")
    return True


def change(g, what, a, b):
    """One change of the team, from the list and back to it unless the screen leaves."""
    ds = u32(g, GAME.scenes + 0x80) != 0
    if what == "swap":
        if ds: choose(g, a)
        else: tap(g, f"PAGE@{PICK + a}")
        tap(g, "A")
        if held(g)[0] != LIST and held(g)[0] != CANNOT_MOVE:
            if not ds: tap(g, f"PAGE@{ORDER + b}")
            elif choose(g, b): tap(g, "A")
    else:  # the line of the menu: 0 to 2 the other screens, 3 exclude
        if ds:
            choose(g, a)
            tap(g, "Y")
            s = u32(g, GAME.scenes + 0x80) - GAME.after  # the menu opens on its last line after one of its screens
            while held(g)[0] == 1 and u32(g, s + 0x9E84) != (1 if b == 3 else 2 + b): tap(g, "DOWN")
            tap(g, "A")
        else:
            tap(g, f"PAGE@{MENU + a}")
            tap(g, f"PAGE@{OPTION + (4 if b == 3 else b)}")
        if b == 3 and held(g) and held(g)[0] == 4: tap(g, "LEFT"), tap(g, "A")
    for _ in range(4):
        if scene(g) != (0x71, 0x71) or not held(g) or held(g)[0] == LIST: break
        tap(g, "A" if held(g)[0] >= CANNOT_MOVE else "B")


def draw(r, places):
    """The next change, from who is where: both sides draw the same one as long as they agree."""
    people = [i for i, p in enumerate(places) if p[0]]
    x = r.random()
    if x < 0.90:
        team = [i for i in people if i < 16]
        a = r.choice(team if r.random() < 0.5 else people)
        return "swap", a, r.choice(range(16) if r.random() < 0.6 else people)
    return "menu", r.choice(people), 3 if x > 0.97 else r.randint(0, 2)


def busy(g):
    """A move of the marker, a swap or a redraw is going on: a button now would be lost."""
    s = u32(g, GAME.scenes + 0x80)
    if s == 0:
        p = Page.from_buffer_copy(g.read(GAME.model, ctypes.sizeof(Page)))
        return p.mark != MARK or p.leaving != 0 or p.frames < 6
    return u32(g, s + 0xC) != 7 or u32(g, s + 0x10) == 7 or any(u32(g, s - GAME.after + a) for a in (0x9DF8, 0x9DFC, 0x9E54, *range(0x9E7C, 0x9E7C + 6 * 0x24, 0x24)))


def tap(g, keys):
    if "PAGE@" in keys: g.step(keys)  # a click is one frame
    else:
        for _ in range(4): g.step(keys)
    idle = 0
    for _ in range(250):
        g.step()
        if scene(g) != (0x71, 0x71): break
        idle = 0 if busy(g) else idle + 1
        if idle == 8: break


def press(g, keys, wait):
    for _ in range(4): g.step(keys)
    for _ in range(wait): g.step()


def forbid(g, seed):
    """Every other seed, the players' own flags (what the story forbids to do with them) are drawn too."""
    r = random.Random(~seed)
    for i in range(0x84 if seed % 2 else 0):
        e = GAME.memory["roster"][0] + i * 0xFC
        flags = int.from_bytes(g.read(e + 0xBA, 2), "little") & ~0x15E0 | r.choice([0, 0, 0, 0, 0x20, 0x40, 0x80, 0x100, 0x400, 0x1000])
        if g.read(e + 0xF0, 1)[0] & 1: g.run(f"poke {e + 0xBA:x} {flags.to_bytes(2, 'little').hex()}")


def play(g, seed, count):
    g.run("sl 1")
    for _ in range(40): g.step()
    forbid(g, seed)
    press(g, "X", 90)
    press(g, "A", 150)
    out = {"seen": [(None, scene(g), held(g))]}
    r = random.Random(seed)
    for _ in range(count):
        before = scene(g)
        if before != (0x71, 0x71) or not held(g): break
        todo = draw(r, held(g)[1])
        keys = "{} {} {}".format(*todo)
        change(g, *todo)
        now = scene(g)
        if now != before:  # leaving: let the next screen come
            for _ in range(150): g.step()
            now = scene(g)
            for _ in range(8):  # one of the options' screens goes back with B
                if now[0] in (0x71, 0x82, 0x83): break
                press(g, "B", 200)
                now = scene(g)
            for _ in range(300):
                if now[0] == now[1] and not (now[0] == 0x71 and busy(g)): break
                g.step()
                now = scene(g)
            for _ in range(120): g.step()  # its first frames do not take the buttons
        out["seen"].append((keys, now, held(g) if now == (0x71, 0x71) else None))
    if out["seen"][-1][1] == (0x83, 0x83): press(g, "A", 200)  # excluded: the field says so
    for _ in range(12):  # back to the field
        if scene(g) in ((0x82, 0x82), (0x83, 0x83)): break
        press(g, "B", 200)
    out["end"] = scene(g)
    out["memory"] = {name: b"".join(g.read(a + i, min(0x1000, n - i)) for i in range(0, n, 0x1000)) for name, (a, n) in GAME.memory.items()}
    return out


def spots(g):
    """Who is at each of the 16 spots of the match's team, on the field."""
    data = g.read(GAME.memory["roster"][0], 0x84 * 0xFC)
    team = {}
    for at in range(0, len(data), 0xFC):
        spot = data[at + 0xB7]
        if data[at + 0xF0] & 1 and 1 <= spot <= 16: team[spot] = int.from_bytes(data[at + 0x42:at + 0x44], "little")
    return team


def exchange(g, seed, wanted):
    """Some exchanges on the cartridge's screen, or `wanted` (who is where at the end) made on the page."""
    g.run("sl 1")
    for _ in range(40): g.step()
    before = spots(g)
    press(g, "X", 90)
    if wanted is None:
        for _ in range(GAME.formation_line): press(g, "DOWN", 26)
        press(g, "A", 60), press(g, "A", 220)  # "Match", the first of its formations
        r = random.Random(seed)
        for _ in range(r.randint(1, 4)):
            for _ in range(2):
                for _ in range(r.randint(1, 5)): press(g, r.choice(["UP", "DOWN", "LEFT", "RIGHT"]), 30)
                press(g, "A", 90)
    else:
        press(g, "A", 150)
        now = dict(before)
        for spot, uid in sorted(wanted.items()):
            if now[spot] == uid: continue
            other = next(k for k, v in now.items() if v == uid)
            at = {p[1]: i for i, p in enumerate(held(g)[1]) if len(p) > 1}  # by spot: the page shows some players in another form
            for key in (f"PAGE@{PICK + at[spot]}", "A", f"PAGE@{PICK + at[other]}"): tap(g, key)
            now[spot], now[other] = now[other], now[spot]
    for _ in range(12):
        if scene(g) in ((0x82, 0x82), (0x83, 0x83)): break
        press(g, "B", 200)
    if wanted is None:  # its "Players" screen writes the team again, as the page does: opened too, so that only the exchanges count
        press(g, "X", 90), press(g, "A", 200)
        for _ in range(4):
            if scene(g) in ((0x82, 0x82), (0x83, 0x83)): break
            press(g, "B", 200)
    after = spots(g)
    return {"seen": [(None, None, None), (str(sum(before[k] != after[k] for k in before)) + " moved", after, None)], "end": scene(g), "spots": after,
            "memory": {name: b"".join(g.read(a + i, min(0x1000, n - i)) for i in range(0, n, 0x1000)) for name, (a, n) in GAME.memory.items()}}


def save(g, sav):
    """Saves from the field's menu, with the play time of every run made the same: what the cartridge then holds."""
    g.run(f"poke {GAME.play_frames:x} 00000100")
    press(g, "X", 100)
    for _ in range(GAME.save_line): press(g, "DOWN", 26)  # "Sauvegarde"
    before = open(sav, "rb").read()
    for _ in range(6): press(g, "A", 196)
    now = open(sav, "rb").read()
    if now == before: print("nothing was saved")
    return now


def diff(a, b):
    bad, places, saves = 0, {}, []
    for seed in sorted(set(a) & set(b)):
        x, y = a[seed], b[seed]
        lines = []
        for n, (p, q) in enumerate(zip(x["seen"], y["seen"])):
            if p != q:
                keys = ", ".join(k or "" for k, _, _ in x["seen"][:n + 1])
                lines.append(f"change {n} {p[0]}: scenes {p[1]} {q[1]}, mode {p[2] and p[2][0]} {q[2] and q[2][0]}; places "
                             + str([(i, u, v) for i, (u, v) in enumerate(zip(p[2][1], q[2][1])) if u != v][:4] if p[2] and q[2] else "-")
                             + f"\n    {keys}")
                break
        if len(x["seen"]) != len(y["seen"]): lines.append(f"{len(x['seen'])} and {len(y['seen'])} changes")
        if x["end"] != y["end"]: lines.append(f"ends on {x['end']} {y['end']}")
        for name in x["memory"]:
            u, v = x["memory"][name], y["memory"][name]
            for at in (i for i in range(len(u)) if u[i] != v[i]): places.setdefault(f"{name}+0x{at:04x}", []).append(seed)
        if x.get("save") and y.get("save"):
            other = [i for i in range(len(x["save"])) if x["save"][i] != y["save"][i]]
            saves.append(len(other))
            if other: lines.append(f"{len(other)} bytes of the save differ: {[hex(i) for i in other[:24]]}")
        if lines: bad += 1; print(f"seed {seed}: " + "\n  ".join(lines))
    presses = sum(len(v["seen"]) - 1 for v in b.values())
    kinds = [max(len({s[2][1] for s in v["seen"] if s[2]}) - 1, 0) for v in b.values()]
    print(f"{len(set(a) & set(b))} sequences, {presses} changes asked for, {sum(kinds)} arrangements seen, {bad} sequences differ on the screen")
    if saves: print(f"{len(saves)} saves compared, {sum(map(bool, saves))} differ")
    print("addresses that differ at the end:", len(places))
    for at, seeds in sorted(places.items())[:60]: print(f"  {at} in {len(seeds)}: {seeds[:6]}")


def main():
    if sys.argv[1] == "diff":
        diff(*(pickle.load(open(p, "rb")) for p in sys.argv[2:4]))
        return
    p = argparse.ArgumentParser()
    for a in ("cmd", "exe", "dir", "sav", "state", "out"): p.add_argument(a)
    p.add_argument("--native", action="store_true"); p.add_argument("--window", action="store_true")
    p.add_argument("--save", action="store_true")
    p.add_argument("--from", dest="before")
    p.add_argument("--seeds", default="0-99"); p.add_argument("--changes", type=int, default=12)
    o = p.parse_args()
    choose_game(o.exe)
    given = pickle.load(open(o.before, "rb")) if o.before else {}
    if o.before: o.native = True
    shutil.rmtree(o.dir, ignore_errors=True)
    os.makedirs(f"{o.dir}/savestates")
    shutil.copy(o.sav, f"{o.dir}/run.sav")
    shutil.copy(o.state, f"{o.dir}/savestates/")
    g = Game(o.exe, os.path.abspath(o.dir), os.path.abspath(f"{o.dir}/run.sav"), {"NTR_NATIVE_SCREENS": "1" if o.native else "0", "NTR_LIGHT_FRAMES": "1-99999999",
                                                                                     **({"NTR_WINDOW": "1"} if o.window else {})})
    done = {}
    first, last = map(int, o.seeds.split("-"))
    for seed in range(first, last + 1):
        done[seed] = play(g, seed, o.changes) if o.cmd == "play" else exchange(g, seed, given[seed]["spots"] if given else None)
        if o.save: done[seed]["save"] = save(g, f"{o.dir}/run.sav")
        print(seed, [s[0] for s in done[seed]["seen"]][1:], done[seed]["end"], flush=True)
        with open(o.out, "wb") as f: pickle.dump(done, f)
    g.p.terminate()


if __name__ == "__main__":
    main()
