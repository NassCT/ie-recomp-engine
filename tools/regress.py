#!/usr/bin/env python3
"""Non-regression suite: short replays from in-game saves, compared with local references.

Each case of tools/regress_cases.json loads one in-game save (Continue on the title screen),
plays a short tools/bot/drive.py command script and, at the frames it lists, keeps the picture
of both screens and a hash of main RAM. A replay is deterministic (same build, same input, fixed
clock, no settings file, no mods: same frame, same picture), so the references recorded once
with a good build must come back identical from the next builds, unless the change meant to
alter the picture. The match bot (drive.py "bot") plays from what it reads and sees: after a
change, it may play otherwise, and the check says from which frame its input differs.

  python3 tools/regress.py record               # (re)write the references of every case
  python3 tools/regress.py check                # compare; exit 1 if a case differs
  python3 tools/regress.py check -k match       # only the cases whose name contains "match"
  python3 tools/regress.py list                 # the cases, and whether save and references exist

The saves and the references are game data: they stay out of git. The saves are read from
build/checkpoints (--saves), the references go to build/regress/ref (--ref) as PNG files and a
JSON of RAM hashes per case (with the input played, inputs.txt); a failed check writes, in build/regress/out (--out), the new picture
and a diff picture (reference | new | differing pixels in red) for every frame that differs.
A pixel differs when one of its channels moves by more than --tolerance (default 0); a frame
fails when more than --max-pixels of its pixels differ (default 0). RAM hashes are compared
per 64 KiB block (--no-ram leaves them out). The executable is build/cmake-rel-ie2fr/game/ie2 by
default (--exe); its ie2firestorm.pak must sit next to it.
"""
import argparse
import hashlib
import json
import multiprocessing
import os
import shutil
import struct
import subprocess
import sys
import tempfile
import threading
import time
import zlib
from concurrent.futures import ProcessPoolExecutor
from pathlib import Path

TOOLS = Path(__file__).resolve().parent
ROOT = TOOLS.parent
sys.path.insert(0, str(TOOLS / "bot"))
import drive  # noqa: E402
import hd_text  # noqa: E402  (tools/hd_text.py)

CASES = TOOLS / "regress_cases.json"
DEFAULT_EXE = ROOT / "build" / "cmake-rel-ie2fr" / "game" / ("ie2.exe" if os.name == "nt" else "ie2")
DEFAULT_SAVES = ROOT / "build" / "checkpoints"
DEFAULT_REF = ROOT / "build" / "regress" / "ref"
DEFAULT_OUT = ROOT / "build" / "regress" / "out"
RAM_BASE, RAM_SIZE, RAM_BLOCK = 0x02000000, 0x400000, 0x10000
# The same run everywhere: no settings file (headless defaults, 3D at 1x), no mods, a fixed clock.
BASE_ENV = {"NTR_MODS": "", "NTR_RTC": "2026-01-01 12:00:00"}


# ------------------------------------------------------------------------------------------
# Pictures: BMP in (the game's captures), PNG out and in (8-bit RGB, written and read here)

def read_bmp(path: Path) -> tuple[int, int, bytes]:
    """(width, height, RGB bytes top to bottom) of an uncompressed 24 or 32-bit BMP."""
    data = path.read_bytes()
    offset = int.from_bytes(data[10:14], "little")
    width = int.from_bytes(data[18:22], "little", signed=True)
    height = int.from_bytes(data[22:26], "little", signed=True)
    step = int.from_bytes(data[28:30], "little") // 8
    stride = (width * step + 3) & ~3
    rows = []
    for y in range(abs(height)):
        row = data[offset + y * stride: offset + y * stride + width * step]
        if step == 3:
            px = bytearray(row)
        else:
            px = bytearray(width * 3)
            for c in range(3):
                px[c::3] = row[c::step]
        px[0::3], px[2::3] = px[2::3], px[0::3]  # BGR -> RGB
        rows.append(bytes(px))
    if height > 0:  # stored bottom up
        rows.reverse()
    return width, abs(height), b"".join(rows)


def write_png(path: Path, width: int, height: int, rgb: bytes) -> None:
    raw = b"".join(b"\0" + rgb[y * width * 3:(y + 1) * width * 3] for y in range(height))

    def chunk(kind: bytes, body: bytes) -> bytes:
        return struct.pack(">I", len(body)) + kind + body + struct.pack(">I", zlib.crc32(kind + body))
    path.write_bytes(b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", struct.pack(">IIBBBBB", width, height, 8, 2, 0, 0, 0))
                     + chunk(b"IDAT", zlib.compress(raw, 9)) + chunk(b"IEND", b""))


def read_png(path: Path) -> tuple[int, int, bytes]:
    """Reads the PNG files write_png makes (8-bit RGB, not interlaced; every filter type)."""
    data = path.read_bytes()
    pos, idat, width, height = 8, b"", 0, 0
    while pos < len(data):
        n = struct.unpack(">I", data[pos:pos + 4])[0]
        kind, body = data[pos + 4:pos + 8], data[pos + 8:pos + 8 + n]
        if kind == b"IHDR":
            width, height, depth, ctype = struct.unpack(">IIBB", body[:10])
            if (depth, ctype) != (8, 2):
                raise ValueError(f"{path}: only 8-bit RGB PNG files are read")
        elif kind == b"IDAT":
            idat += body
        pos += 12 + n
    raw, stride = zlib.decompress(idat), width * 3
    out, prev = bytearray(), bytearray(stride)
    for y in range(height):
        f, line = raw[y * (stride + 1)], bytearray(raw[y * (stride + 1) + 1:(y + 1) * (stride + 1)])
        for i in range(stride):
            a = line[i - 3] if i >= 3 else 0
            b, c = prev[i], prev[i - 3] if i >= 3 else 0
            if f == 1: line[i] = (line[i] + a) & 255
            elif f == 2: line[i] = (line[i] + b) & 255
            elif f == 3: line[i] = (line[i] + (a + b) // 2) & 255
            elif f == 4:
                p = a + b - c
                pa, pb, pc = abs(p - a), abs(p - b), abs(p - c)
                line[i] = (line[i] + (a if pa <= pb and pa <= pc else b if pb <= pc else c)) & 255
        out += line
        prev = line
    return width, height, bytes(out)


def compare(ref: tuple, new: tuple, tolerance: int) -> tuple[int, bytes | None]:
    """(pixels that differ, diff picture: reference | new | differing pixels in red on grey)."""
    (w, h, a), (w2, h2, b) = ref, new
    if (w, h) != (w2, h2):
        return w * h, None
    if a == b:
        return 0, None
    mask = bytearray(w * h * 3)
    count = 0
    for i in range(w * h):
        j = i * 3
        if max(abs(a[j] - b[j]), abs(a[j + 1] - b[j + 1]), abs(a[j + 2] - b[j + 2])) > tolerance:
            count += 1
            mask[j:j + 3] = b"\xff\x00\x00"
        else:
            g = (a[j] + a[j + 1] + a[j + 2]) // 6
            mask[j:j + 3] = bytes((g, g, g))
    rows = (a[y * w * 3:(y + 1) * w * 3] + b[y * w * 3:(y + 1) * w * 3] + mask[y * w * 3:(y + 1) * w * 3]
            for y in range(h))
    return count, b"".join(rows)


# ------------------------------------------------------------------------------------------
# Running a case

class Done(Exception):
    """Every listed frame is captured: the run stops there."""


class Capture(drive.Game):
    """drive.Game that keeps the screens and the RAM hashes at the listed frames."""

    def setup(self, frames, shots: Path, ram: bool):
        self.todo, self.shots, self.ram, self.hashes = set(frames), shots, ram, {}
        self.asked = None  # a capture already asked for this frame (by the match bot)
        shots.mkdir(parents=True, exist_ok=True)

    def send(self, s):
        if s.startswith("shot "):
            self.asked = s[5:]
        super().send(s)

    def step(self, keys="-", x=-1, y=-1):
        f, mine = self.frame, None
        if f in self.todo:
            self.todo.discard(f)
            if self.ram:  # the RAM as this frame starts, the picture as it ends
                data = self.read(RAM_BASE, RAM_SIZE)
                self.hashes[str(f)] = [hashlib.sha1(data[i:i + RAM_BLOCK]).hexdigest()[:16]
                                       for i in range(0, RAM_SIZE, RAM_BLOCK)]
            mine = self.shots / f"f{f}.bmp"
            # The game keeps one capture per frame: share the bot's instead of taking its place
            # (the bot would see an older picture and play otherwise than without the capture).
            if self.asked is None:
                super().send(f"shot {mine}")
        asked, self.asked = self.asked, None
        super().step(keys, x, y)
        if mine and asked:
            shutil.copyfile(asked, mine)
        if not self.todo:
            raise Done


def add_mods(data: Path, mods: dict, env: dict, image: Path) -> None:
    """Makes the case's mods (TexteHD: tools/hd_text.py) in the data folder and turns them on, each
    option of {"Mod": {"option": "choice"}} as the player would have chosen it."""
    if not mods:
        return
    for name, options in mods.items():
        dest = data / "mods" / name
        if name != "TexteHD":
            raise ValueError(f"no such mod: {name}")
        for rel, body in hd_text.files(image, "ie2fr").items():
            (dest / rel).parent.mkdir(parents=True, exist_ok=True)
            (dest / rel).write_bytes(body)
        if options:
            path = dest / "settings.json"
            doc = json.loads(path.read_text(encoding="utf-8"))
            for setting in doc["settings"]:
                if setting["id"] in options:
                    setting["default"] = options[setting["id"]]
            path.write_text(json.dumps(doc, ensure_ascii=False), encoding="utf-8")
    env["NTR_MODS"] = ",".join(mods)


def run_case(case: dict, exe: Path, saves: Path, ram: bool, timeout: float) -> dict:
    """Plays a case: {"pics": {frame: (w, h, rgb)}, "ram": {frame: RAM block hashes}, "log", "inputs"}."""
    frames = sorted(case["frames"])
    for k in [k for k in os.environ if k.startswith("NTR_")]:  # the player's own NTR_CONFIG, NTR_3D_SCALE...
        del os.environ[k]  # (each case runs in its own process)
    with tempfile.TemporaryDirectory(prefix="regress-") as tmp:
        d = Path(tmp)
        sav = d / "game.sav"
        shutil.copyfile(saves / case["save"], sav)  # the game may write to it
        env = dict(BASE_ENV, **case.get("env", {}))
        add_mods(d, case.get("mods", {}), env, exe.parent / "ie2firestorm.pak")
        g = Capture(str(exe), str(d), str(sav), env)
        g.setup(frames, d / "shots", ram)
        watchdog = threading.Timer(timeout, g.p.kill)  # a game that hangs ends the case
        watchdog.start()
        try:
            cmds = [x for line in case["commands"] for x in line.split(";") if x.strip()]
            for c in cmds:
                g.run(c)
            while g.frame <= frames[-1]:  # the script ended early: wait for the rest
                g.step()
        except Done:
            pass
        except EOFError:
            if not watchdog.is_alive():
                raise TimeoutError(f"stopped at frame {g.frame} after {timeout:.0f} s") from None
            raise
        finally:
            watchdog.cancel()
            try:
                g.send("quit")
                g.p.wait(timeout=30)
            except (OSError, subprocess.TimeoutExpired):
                g.p.kill()
            for f in (g.fr, g.to, g.log, g.inp):
                try:
                    f.close()
                except OSError:  # the pipe to a killed game
                    pass
        shots = d / "shots"
        return {"pics": {f: read_bmp(shots / f"f{f}.bmp") for f in frames if (shots / f"f{f}.bmp").exists()},
                "ram": g.hashes, "log": (d / "log").read_text(errors="replace"),
                "inputs": (d / "inputs.txt").read_text()}


def first_input_change(old: str, new: str) -> str | None:
    """The first frame whose input differs between two inputs.txt ("frame keys x y" lines)."""
    for a, b in zip(old.splitlines(), new.splitlines()):
        if a != b:
            return a.split()[0]
    return None


# ------------------------------------------------------------------------------------------

def load_cases(path: Path) -> dict:
    return json.loads(path.read_text(encoding="utf-8"))


def expand(cfg: dict) -> list[dict]:
    """Cases with the shared boot script put in front of their commands."""
    boot = cfg.get("boot", [])
    named = {c["name"]: c for c in cfg["cases"]}
    # "like": another case's save and commands, played with this case's own frames, env and mods.
    cases = [dict({k: v for k, v in named[c["like"]].items() if k not in ("env", "mods")}, **c) if "like" in c else c
             for c in cfg["cases"]]
    return [dict(c, commands=(boot if c.get("boot", True) else []) + c.get("commands", [])) for c in cases]


def record(case, args) -> tuple[str, str]:
    run = run_case(case, args.exe, args.saves, not args.no_ram, args.timeout)
    pics, hashes = run["pics"], run["ram"]
    missing = [f for f in case["frames"] if f not in pics]
    if missing:
        return "ERROR", f"no picture at frames {missing}"
    ref = args.ref / case["name"]
    if ref.exists():
        shutil.rmtree(ref)
    ref.mkdir(parents=True)
    for f, (w, h, rgb) in pics.items():
        write_png(ref / f"f{f}.png", w, h, rgb)
    meta = {"save": case["save"], "frames": case["frames"], "recorded": time.strftime("%Y-%m-%d %H:%M:%S"),
            "exe": str(args.exe), "ram": hashes}
    (ref / "ref.json").write_text(json.dumps(meta, indent=1), encoding="utf-8")
    (ref / "inputs.txt").write_text(run["inputs"], encoding="utf-8")  # what was played, frame by frame
    return "RECORDED", f"{len(pics)} frames"


def check(case, args) -> tuple[str, str]:
    ref = args.ref / case["name"]
    if not (ref / "ref.json").exists():
        return "NOREF", f"no reference in {ref} (record it first)"
    meta = json.loads((ref / "ref.json").read_text(encoding="utf-8"))
    run = run_case(case, args.exe, args.saves, not args.no_ram, args.timeout)
    pics, hashes = run["pics"], run["ram"]
    out = args.out / case["name"]
    if out.exists():
        shutil.rmtree(out)
    problems = []
    for f in case["frames"]:
        if not (ref / f"f{f}.png").exists():
            problems.append(f"f{f}: no reference picture")
            continue
        if f not in pics:
            problems.append(f"f{f}: no picture")
            continue
        r = read_png(ref / f"f{f}.png")
        count, diff = compare(r, pics[f], case.get("tolerance", args.tolerance))
        if count > case.get("max_pixels", args.max_pixels):
            out.mkdir(parents=True, exist_ok=True)
            w, h, rgb = pics[f]
            write_png(out / f"f{f}-new.png", w, h, rgb)
            if diff:
                write_png(out / f"f{f}-diff.png", w * 3, h, diff)
            problems.append(f"f{f}: {count} pixels differ")
        if not args.no_ram and str(f) in meta.get("ram", {}) and case.get("ram", True):
            old, new = meta["ram"][str(f)], hashes.get(str(f), [])
            blocks = [i for i, (x, y) in enumerate(zip(old, new)) if x != y]
            if blocks:
                problems.append(f"f{f}: RAM differs in {len(blocks)} blocks of 64 KiB, first at "
                                f"0x{RAM_BASE + blocks[0] * RAM_BLOCK:08X}")
    if problems:
        out.mkdir(parents=True, exist_ok=True)
        (out / "log.txt").write_text(run["log"], encoding="utf-8")
        (out / "inputs.txt").write_text(run["inputs"], encoding="utf-8")
        if (ref / "inputs.txt").exists():  # the match bot plays from what it sees: it may have played otherwise
            f = first_input_change((ref / "inputs.txt").read_text(encoding="utf-8"), run["inputs"])
            if f:
                problems.append(f"input differs from frame {f} on (match bot)")
        return "FAIL", "; ".join(problems)
    return "OK", f"{len(case['frames'])} frames identical"


def one(c: dict, args) -> tuple[dict, str, str, float]:
    """Records or checks one case (in its own process)."""
    t = time.monotonic()
    if not (args.saves / c["save"]).exists():
        status, msg = "NOSAVE", f"{args.saves / c['save']} is missing"
        print(f"  {status:8} {c['name']}: {msg}", flush=True)
        return c, status, msg, 0.0
    try:
        status, msg = (record if args.mode == "record" else check)(c, args)
    except Exception as e:  # one broken case does not stop the others
        status, msg = "ERROR", repr(e)
    dt = time.monotonic() - t
    print(f"  {status:8} {c['name']} ({dt:.0f} s): {msg}", flush=True)
    return c, status, msg, dt


def main(argv=None) -> int:
    ap = argparse.ArgumentParser(description=__doc__.splitlines()[0],
                                 formatter_class=argparse.RawDescriptionHelpFormatter, epilog=__doc__)
    ap.add_argument("mode", choices=("record", "check", "list"))
    ap.add_argument("-k", dest="pattern", help="only the cases whose name contains this text")
    ap.add_argument("--case", action="append", help="only this case (exact name; repeatable)")
    ap.add_argument("--cases", type=Path, default=CASES, help=f"case file (default {CASES.relative_to(ROOT)})")
    ap.add_argument("--exe", type=Path, default=Path(os.environ.get("NTR_REGRESS_EXE", DEFAULT_EXE)))
    ap.add_argument("--saves", type=Path, default=Path(os.environ.get("NTR_REGRESS_SAVES", DEFAULT_SAVES)))
    ap.add_argument("--ref", type=Path, default=Path(os.environ.get("NTR_REGRESS_REF", DEFAULT_REF)))
    ap.add_argument("--out", type=Path, default=DEFAULT_OUT, help="new and diff pictures of failed frames")
    ap.add_argument("--tolerance", type=int, default=0, help="channel difference still counted as equal")
    ap.add_argument("--max-pixels", type=int, default=0, help="differing pixels allowed per frame")
    ap.add_argument("--no-ram", action="store_true", help="compare the pictures only")
    ap.add_argument("-j", "--jobs", type=int, default=2, help="cases played at once (default 2)")
    ap.add_argument("--timeout", type=float, default=900, help="seconds per case")
    args = ap.parse_args(argv)
    args.exe, args.saves, args.ref, args.out = (p.resolve() for p in (args.exe, args.saves, args.ref, args.out))

    cases = [c for c in expand(load_cases(args.cases))
             if (not args.pattern or args.pattern in c["name"]) and (not args.case or c["name"] in args.case)]
    if not cases:
        print("no case matches", file=sys.stderr)
        return 2
    if args.mode == "list":
        for c in cases:
            print(f"{c['name']:24} save {'yes' if (args.saves / c['save']).exists() else 'NO '}  "
                  f"ref {'yes' if (args.ref / c['name'] / 'ref.json').exists() else 'NO '}  "
                  f"frames {','.join(map(str, c['frames']))}  {c.get('what', '')}")
        return 0
    if not args.exe.exists() or not (args.exe.parent / "ie2firestorm.pak").exists():
        print(f"error: {args.exe} or its ie2firestorm.pak is missing", file=sys.stderr)
        return 2

    print(f"{args.mode}: {len(cases)} cases, {args.exe}, references in {args.ref}", flush=True)
    # One fresh process per case: the match bot (tools/bot/ie2_match.py) keeps module-level state,
    # which two cases played at once, or one after the other, would share.
    with ProcessPoolExecutor(max(1, args.jobs), mp_context=multiprocessing.get_context("spawn"),
                             max_tasks_per_child=1) as pool:
        results = list(pool.map(one, cases, [args] * len(cases)))
    counts = {}
    for _, s, _, _ in results:
        counts[s] = counts.get(s, 0) + 1
    print("summary: " + ", ".join(f"{n} {s}" for s, n in sorted(counts.items())))
    bad = [c["name"] for c, s, _, _ in results if s in ("FAIL", "ERROR")]
    if bad:
        print(f"failed: {' '.join(bad)} (pictures in {args.out})")
    return 1 if bad else 0


if __name__ == "__main__":
    sys.exit(main())
