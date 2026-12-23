"""The "Players" page against the cartridge's screen (runtime/src/native_team.cpp): the same random buttons on both,
then the game's memory compared. Needs a game built from your own cartridge and a savestate of the field; nothing of
the game is written to the repository.

    python3 tools/bot/team_compare.py play EXE WORKDIR SAV STATE OUT [--native] [--window] [--save]
                                                                          [--seeds 0-99] [--keys 40]
    python3 tools/bot/team_compare.py diff OUT_DS OUT_PAGE

play: loads the savestate STATE (slot file of this very build, taken on the field with the menu closed), and for each
seed opens the menu and the screen, presses the buttons drawn from the seed, notes after each one what the screen
holds (mode, page, cell, and the 128 places with who is there), comes back to the field and keeps the roster, the
team's tables and the flags; --save then saves from the menu and keeps the save file. diff: where the two differ, by seed, first by button, then by address.
"""
import argparse, ctypes, os, pickle, random, shutil, sys
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from drive import Game

SCENES = 0x0219B920
MODEL = 0x02172C00
MARK = 0x50071001  # the page 0x71 and the version of what it keeps (native_team.cpp, kMark)
PLAY_FRAMES = 0x020CA84C  # 1/60 s, in the profile
MEMORY = {"roster": (0x020E0300, 0x8420), "tables": (0x020E8720, 0x11B00), "asked": (0x020C4A14, 0x100), "state": (0x020CA380, 0x1400)}


class Player(ctypes.LittleEndianStructure):  # team_rules.h
    _fields_ = [("uid", ctypes.c_uint16), ("flags", ctypes.c_uint16), ("spot", ctypes.c_uint8), ("walk", ctypes.c_uint8),
                ("walking", ctypes.c_uint8), ("captain", ctypes.c_uint8), ("stats", ctypes.c_int16 * 8)]


class Page(ctypes.LittleEndianStructure):
    _fields_ = [("mark", ctypes.c_uint32)] + [(n, ctypes.c_uint8) for n in (
        "mode", "page", "cell", "option", "sort_line", "stat_line", "yes", "sorted", "shown_other", "carried_page",
        "carried_cell", "walkers", "leave", "forms", "first_option", "unused0", "unused1", "unused2")] + [(n, ctypes.c_int16) for n in ("count", "gaps", "frames", "leaving", "moved")] + [
        ("form", ctypes.c_uint16 * 36),
        ("start", ctypes.c_uint16 * 128), ("at", Player * 128), ("order", ctypes.c_uint8 * 128)]


def u32(g, a): return int.from_bytes(g.read(a, 4), "little")


def scene(g):
    out = []
    for screen in (0, 1):
        depth = u32(g, SCENES + 0x18 + 4 * screen)
        out.append(u32(g, SCENES + 0x20 + depth * 0x18 + screen * 12 + 4))
    return tuple(0x71 if s == 0x171 else s for s in out)


def held(g):
    """What the open screen holds: the same tuple for the page and for the cartridge's screen."""
    s = u32(g, SCENES + 0x80)
    if s == 0:
        p = Page.from_buffer_copy(g.read(MODEL, ctypes.sizeof(Page)))
        if p.mark != MARK: return None
        at = [p.at[i] for i in p.order]
        return ((p.mode, p.page, p.cell, p.option, p.sort_line, p.stat_line, p.sorted),
                tuple((w.uid, w.spot, w.walk, w.walking, w.captain, w.flags & 0x1FE0, *w.stats) if w.uid else (0,) for w in at))
    word = lambda a: u32(g, s + a)
    grid, places = g.read(s + 0x40, 0x3400), []
    for i in range(128):
        r = grid[i * 0x68:(i + 1) * 0x68]
        w = lambda a: int.from_bytes(r[a:a + 4], "little")
        uid = w(0) & 0xFFFF
        places.append((uid, w(8), w(12), r[0x12], r[0x10], w(0x14), *(w(0x48 + 4 * k) for k in range(8))) if uid else (0,))
    return (tuple(word(a) for a in (0x10, 0x9E04, 0x9E60, 0x9E84, 0x9EA8, 0x9ECC, 0x9E08)), tuple(places))


def buttons(seed, count):
    """COUNT buttons: drawn one by one, and the longer gestures a player does (a swap, a sort, an exclusion)."""
    r, out = random.Random(seed), []
    walk = lambda n: [r.choice(["UP", "DOWN", "LEFT", "RIGHT", "DOWN", "R", "L"]) for _ in range(n)]
    while len(out) < count:
        x = r.random()
        if x < 0.45: out += ["A"] + walk(r.randint(1, 5)) + ["A"]
        elif x < 0.60: out += ["Y", "A"] + ["DOWN"] * r.randint(0, 3) + ["A"] + ["DOWN"] * r.randint(0, 6) + ["A"]
        elif x < 0.66: out += ["Y", "DOWN", "A", "LEFT", "A"]
        elif x < 0.69: out += [r.choice("LR"), "A", r.choice("LR")] + ["RIGHT"] + walk(2) + ["A"]
        elif x < 0.72: out += ["Y"] + ["DOWN"] * r.randint(2, 4) + ["A"]
        elif x < 0.80: out += ["B"]
        else: out += [r.choice(["A", "B", "X", "Y", "UP", "DOWN", "LEFT", "RIGHT", "L", "R", "Y+B", "A+Y", "UP+R"]) for _ in range(3)]
    return out[:count]


def busy(g):
    """A move of the marker, a swap or a redraw is going on: a button now would be lost."""
    s = u32(g, SCENES + 0x80)
    if s == 0:
        p = Page.from_buffer_copy(g.read(MODEL, ctypes.sizeof(Page)))
        return p.mark != MARK or p.mode == 7 or p.leaving != 0 or p.frames < 6
    return u32(g, s + 0xC) != 7 or u32(g, s + 0x10) == 7 or any(u32(g, s + a) for a in (0x9DF8, 0x9DFC, 0x9E54, *range(0x9E7C, 0x9E7C + 6 * 0x24, 0x24)))


def tap(g, keys):
    s = u32(g, SCENES + 0x80)  # the cartridge sorts a few places a frame, several seconds for a full team: wait for it
    mode, line = (u32(g, s + 0x10), u32(g, s + 0x9EA8)) if s else (0, 0)
    sorts = "A" in keys.split("+") and (mode == 3 or (mode == 2 and line < 3))
    for _ in range(4): g.step(keys)
    idle = 0
    for _ in range(1500 if sorts else 250):
        g.step()
        if scene(g) != (0x71, 0x71): break
        idle = 0 if busy(g) or (sorts and u32(g, s + 0x10) != 0) else idle + 1
        if idle == 8: break


def press(g, keys, wait):
    for _ in range(4): g.step(keys)
    for _ in range(wait): g.step()


def forbid(g, seed):
    """Every other seed, the players' own flags (what the story forbids to do with them) are drawn too."""
    r = random.Random(~seed)
    for i in range(0x84 if seed % 2 else 0):
        e = MEMORY["roster"][0] + i * 0xFC
        flags = int.from_bytes(g.read(e + 0xBA, 2), "little") & ~0x15E0 | r.choice([0, 0, 0, 0, 0x20, 0x40, 0x80, 0x100, 0x400, 0x1000])
        if g.read(e + 0xF0, 1)[0] & 1: g.run(f"poke {e + 0xBA:x} {flags.to_bytes(2, 'little').hex()}")


def play(g, seed, count):
    g.run("sl 1")
    for _ in range(40): g.step()
    forbid(g, seed)
    press(g, "X", 90)
    press(g, "A", 150)
    out = {"seen": [(None, scene(g), held(g))]}
    for keys in buttons(seed, count):
        before = scene(g)
        if before != (0x71, 0x71): break
        tap(g, keys)
        now = scene(g)
        if now != before:  # leaving: let the next screen come
            for _ in range(150): g.step()
            now = scene(g)
            for _ in range(8):  # one of the options' screens goes back with B
                if now[0] in (0x71, 0x82, 0x83): break
                press(g, "B", 200)
                now = scene(g)
            for _ in range(1500):  # back on a sorted list, the cartridge sorts it again before the second screen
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
    out["memory"] = {name: b"".join(g.read(a + i, min(0x1000, n - i)) for i in range(0, n, 0x1000)) for name, (a, n) in MEMORY.items()}
    return out


def save(g, sav):
    """Saves from the field's menu, with the play time of every run made the same: what the cartridge then holds."""
    g.run(f"poke {PLAY_FRAMES:x} 00000100")
    press(g, "X", 100)
    for _ in range(6): press(g, "DOWN", 26)  # "Sauvegarde"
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
                keys = " ".join(k or "" for k, _, _ in x["seen"][:n + 1])
                lines.append(f"button {n} {p[0]}: scenes {p[1]} {q[1]}, held {p[2] and p[2][0]} {q[2] and q[2][0]}; places "
                             + str([(i, u, v) for i, (u, v) in enumerate(zip(p[2][1], q[2][1])) if u != v][:4] if p[2] and q[2] else "-")
                             + f"\n    {keys}")
                break
        if len(x["seen"]) != len(y["seen"]): lines.append(f"{len(x['seen'])} and {len(y['seen'])} buttons")
        if x["end"] != y["end"]: lines.append(f"ends on {x['end']} {y['end']}")
        for name in x["memory"]:
            u, v = x["memory"][name], y["memory"][name]
            for at in (i for i in range(len(u)) if u[i] != v[i]): places.setdefault(MEMORY[name][0] + at, []).append(seed)
        if x.get("save") and y.get("save"):
            other = [i for i in range(len(x["save"])) if x["save"][i] != y["save"][i]]
            saves.append(len(other))
            if other: lines.append(f"{len(other)} bytes of the save differ: {[hex(i) for i in other[:24]]}")
        if lines: bad += 1; print(f"seed {seed}: " + "\n  ".join(lines))
    presses = sum(len(v["seen"]) - 1 for v in b.values())
    kinds = [len({s[2][1] for s in v["seen"] if s[2]}) - 1 for v in b.values()]
    print(f"{len(set(a) & set(b))} sequences, {presses} buttons, {sum(kinds)} changes of the places shown, {bad} sequences differ on the screen")
    if saves: print(f"{len(saves)} saves compared, {sum(map(bool, saves))} differ")
    print("addresses that differ at the end:", len(places))
    for at, seeds in sorted(places.items())[:60]: print(f"  {at:08x} in {len(seeds)}: {seeds[:6]}")


def main():
    if sys.argv[1] == "diff":
        diff(*(pickle.load(open(p, "rb")) for p in sys.argv[2:4]))
        return
    p = argparse.ArgumentParser()
    for a in ("cmd", "exe", "dir", "sav", "state", "out"): p.add_argument(a)
    p.add_argument("--native", action="store_true"); p.add_argument("--window", action="store_true")
    p.add_argument("--save", action="store_true")
    p.add_argument("--seeds", default="0-99"); p.add_argument("--keys", type=int, default=40)
    o = p.parse_args()
    shutil.rmtree(o.dir, ignore_errors=True)
    os.makedirs(f"{o.dir}/savestates")
    shutil.copy(o.sav, f"{o.dir}/run.sav")
    shutil.copy(o.state, f"{o.dir}/savestates/")
    g = Game(o.exe, os.path.abspath(o.dir), os.path.abspath(f"{o.dir}/run.sav"), {"NTR_NATIVE_SCREENS": "1" if o.native else "0", "NTR_LIGHT_FRAMES": "1-99999999",
                                                                                     **({"NTR_WINDOW": "1"} if o.window else {})})
    done = {}
    first, last = map(int, o.seeds.split("-"))
    for seed in range(first, last + 1):
        done[seed] = play(g, seed, o.keys)
        if o.save: done[seed]["save"] = save(g, f"{o.dir}/run.sav")
        print(seed, [s[0] for s in done[seed]["seen"]][1:], done[seed]["end"], flush=True)
        with open(o.out, "wb") as f: pickle.dump(done, f)
    g.p.terminate()


if __name__ == "__main__":
    main()
