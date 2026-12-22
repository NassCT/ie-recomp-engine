#!/usr/bin/env python3
"""Every sequence and sound effect of a cartridge: the native player against the game's own sound
driver, offline (roadmap 4.9, step 4 of the native port study).

The driver's ARM9 code, from your own cartridge (tools/extract.py), runs in a CPU emulator
(unicorn) with nothing else of the game: its start, its loading of a bank and a sequence, its
"play", then its tick, 100 times a second. What it asks of the DS channels (the SND calls) is the
reference. tools/tests/cpp/native_sound_compare.cpp plays the same file with
runtime/src/native_sound.cpp and compares every channel at every tick; it can also write both as
sound, whose loudness, loudness envelope and spectrum are compared here.

  python3 tools/tests/dse_reference.py ie2fr            # all the music and effects, tick by tick
  python3 tools/tests/dse_reference.py ie1 --music --audio --seconds 60
  python3 tools/tests/dse_reference.py ie2fr --only M206 --audio --keep build/dse   # keeps the files

Needs `pip install unicorn numpy`, a C++20 compiler and build/extract-<game>/ with its files. Nothing
of the game goes in the repository: the traces and sounds are written to a temporary folder (or
--keep). A development tool, not a unit test: it takes about 15 minutes for a game, on one core.
"""
import argparse
import concurrent.futures
import os
import shutil
import struct
import subprocess
import sys
import tempfile
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
RAM, RETURN = 0x02000000, 0x01000000
SETUP, START, STOP, TIMER, VOLUME, PAN, PSG, NOISE = range(8)
TIMER_HZ = 33513982 / 2

# The driver of IE2 (BEEF) and what it calls of the SDK; IE1 (YEEF) has the same code elsewhere.
DRIVER = dict(init=0x02040B98, load_bank=0x020417A4, load_music=0x02041EB0, play_music=0x02042004, load_effects=0x02042E58,
              play_effect=0x02043168, tick=0x02043B34)
DRIVER_SKIPPED = (0x02043934, 0x02041678)  # its two threads: the tick is called directly
OTHER_SKIPPED = {0x0205108C: 0x02050ED4, 0x02048450: 0x020481F0, 0x02049768: 0x020495B0}  # its streams (IE2: IE1)
SDK_SKIPPED = (0x0200791C, 0x02007AB4, 0x02007BAC, 0x0200A518, 0x0200A358)  # OS_InitTick..., SND_FlushCommand
SND = dict(setup=0x0200A084, psg=0x0200A0D0, noise=0x0200A0F8, start=0x02009ED0, stop=0x02009EF8, timer=0x0200A01C,
           volume=0x0200A03C, pan=0x0200A064, busy=0x0200AA5C)
GAMES = {"ie2fr": ("sound.pkb", 0, 0), "ie1": ("sound.pb", -0x274, 0x38)}


class Driver:
    BANK, SEQUENCE, OPTIONS = RAM + 0x100000, RAM + 0x260000, RAM + 0x390000
    PARAMS, HEAP, HEAP_SIZE, STACK = RAM + 0x380000, RAM + 0x300000, 0x40000, 0x027F0000

    def __init__(self, folder: Path, game: str):
        import unicorn
        from unicorn import arm_const
        self.uc = uc = unicorn.Uc(unicorn.UC_ARCH_ARM, unicorn.UC_MODE_ARM | unicorn.UC_MODE_ARM946)
        self.const = arm_const
        _, driver, sdk = GAMES[game]
        code = (folder / "arm9.bin").read_bytes()
        for base, size in ((RAM, 0x400000), (RETURN, 0x1000), (0x04000000, 0x1000), (0x027E0000, 0x20000), (0x01FF8000, 0x8000)):
            uc.mem_map(base, size)
        uc.mem_write(RAM, code)
        for name in ("01ff8000", "027e0000"):
            uc.mem_write(int(name, 16), (folder / "autoload" / f"{name}.bin").read_bytes())
        self.at = {k: v + driver for k, v in DRIVER.items()}
        self.hooks = {a + driver: None for a in DRIVER_SKIPPED}
        self.hooks |= {(b if game == "ie1" else a): None for a, b in OTHER_SKIPPED.items()}
        self.hooks |= {a + sdk: None for a in SDK_SKIPPED}
        self.hooks |= {a + sdk: name for name, a in SND.items()}
        for a in self.hooks:
            uc.hook_add(unicorn.UC_HOOK_CODE, self._hook, begin=a, end=a)
        # the driver's globals, from the first literal of its tick (ldr r6, [pc, #n])
        at = self.at["tick"] + 0x0C
        load = struct.unpack_from("<I", code, at - RAM)[0]
        if load & 0xFFFFF000 != 0xE59F6000:
            raise SystemExit("not the driver expected at this address")
        self.globals = struct.unpack_from("<I", code, at + 8 + (load & 0xFFF) - RAM)[0]
        self._clear()
        uc.reg_write(arm_const.UC_ARM_REG_CPSR, 0x1F)  # system mode, once: each mode has its own lr and sp
        uc.mem_write(self.PARAMS, struct.pack("<8xIIBBBxhhHH", self.HEAP, self.HEAP_SIZE, 5, 0, 6, 0, 15, 4, 4) + b"\0\0\2\0" * 16)
        if self.call("init", self.PARAMS) != 0:
            raise SystemExit("the driver does not start")
        uc.mem_write(self.globals + 0x40, b"\x7F" * 16)  # the volume classes, as the games set them
        self.fresh = bytes(uc.mem_read(RAM, 0x400000))

    def _clear(self) -> None:
        self.log, self.now, self.until, self.setup = [], 0, [0.0] * 16, {}

    def _hook(self, uc, address, _size, _data) -> None:
        name, c = self.hooks[address], self.const
        a = [uc.reg_read(c.UC_ARM_REG_R0 + i) for i in range(4)]
        channels = [i for i in range(16) if a[0] >> i & 1]
        result = 0
        if name == "setup":  # channel, format, data, loop | loop start, length, volume, divider, timer, pan
            s = struct.unpack("<6I", uc.mem_read(uc.reg_read(c.UC_ARM_REG_SP), 24))
            samples = (s[0] + s[1]) * {0: 4, 1: 2, 2: 8}.get(a[1], 8)
            self.setup[a[0]] = float("inf") if a[3] == 1 else samples * s[4] / TIMER_HZ * 100
            self.log.append((self.now, SETUP, a[0], a[2] - self.BANK, a[1], a[3], *s))
        elif name == "start":
            for ch in channels:
                self.log.append((self.now, START, ch) + (0,) * 9)
                self.until[ch] = self.now + self.setup.get(ch, 0)
        elif name == "stop":
            for ch in channels:
                self.log.append((self.now, STOP, ch) + (0,) * 9)
                self.until[ch] = 0
        elif name in ("timer", "volume", "pan"):
            self.log.append((self.now, {"timer": TIMER, "volume": VOLUME, "pan": PAN}[name], a[0], a[1], a[2]) + (0,) * 7)
        elif name in ("psg", "noise"):
            raise RuntimeError("a PSG channel: not handled")
        elif name == "busy":
            result = sum(1 << i for i in range(16) if self.until[i] > self.now)
        uc.reg_write(c.UC_ARM_REG_R0, result)
        uc.reg_write(c.UC_ARM_REG_PC, uc.reg_read(c.UC_ARM_REG_LR))

    def _run(self, start: int, end: int) -> None:
        self.uc.reg_write(self.const.UC_ARM_REG_SP, self.STACK)
        self.uc.emu_start(start, end)

    def call(self, name: str, *args: int) -> int:
        for i, v in enumerate(args):
            self.uc.reg_write(self.const.UC_ARM_REG_R0 + i, v & 0xFFFFFFFF)
        self.uc.reg_write(self.const.UC_ARM_REG_LR, RETURN)
        self._run(self.at[name], RETURN)
        r = self.uc.reg_read(self.const.UC_ARM_REG_R0)
        return r - (1 << 32) if r >> 31 else r

    def word(self, address: int) -> int:
        return struct.unpack("<I", self.uc.mem_read(address, 4))[0]

    def tick(self) -> None:
        self.uc.reg_write(self.const.UC_ARM_REG_R6, self.globals)
        self._run(self.at["tick"] + 0xD0, self.at["tick"] + 0x114)  # the body of its thread's loop
        self.now += 1

    def play(self, sequence: bytes, bank: bytes, entry: int | None, ticks: int, options: list[int] | None = None) -> list:
        """The SND calls of the first `ticks` driver ticks; `entry`: of a sound effect file; `options`:
        the tempo rate, pitch, volume and panning the game asks for when it starts it."""
        self.uc.mem_write(RAM, self.fresh)
        self._clear()
        self.uc.mem_write(self.BANK, bank)
        self.uc.mem_write(self.SEQUENCE, sequence)
        self.uc.mem_write(self.OPTIONS, b"\0" * 32)
        if options:
            rate, pitch, volume, pan = options
            self.uc.mem_write(self.OPTIONS, struct.pack("<BxhhHhHhHHH", 15, 0, rate, 0, pitch, 0, volume, 0, pan, 0))
        ok = self.call("load_bank", self.BANK, 0, 0) >= 0
        if ok and entry is None:
            handle = self.call("load_music", self.SEQUENCE)
            ok = handle >= 0 and self.call("play_music", handle, self.OPTIONS, 0) >= 0
        elif ok:
            number = self.call("load_effects", self.SEQUENCE)
            ok = number >= 0 and self.call("play_effect", (number & 0xFFFF) | entry << 16, 1, self.OPTIONS) >= 0
        if not ok:
            raise RuntimeError("the driver refuses the file")
        for _ in range(ticks):
            self.tick()
            players, p = 0, self.word(self.globals + (0x668 if entry is None else 0x66C))
            while p:
                players += self.uc.mem_read(p + 4, 1)[0]
                p = self.word(p + 0xA4)
            if not players and not any(t > self.now for t in self.until):
                break
        return self.log


def dse_files(pack: bytes) -> dict[str, bytes]:
    out = {}
    for magic in (b"smdl", b"swdl", b"sedl"):
        i = pack.find(magic)
        while i >= 0:
            if pack[i + 4:i + 8] == b"\0\0\0\0" and pack[i + 12:i + 14] == b"\x15\x04":
                name = pack[i + 0x20:i + 0x30].split(b"\0")[0].decode("latin1")
                out[name] = pack[i:i + struct.unpack_from("<I", pack, i + 8)[0]]
            i = pack.find(magic, i + 4)
    return out


BANDS = ((60, 250), (250, 1000), (1000, 4000), (4000, 8000), (8000, 14000))
OTHER_BANKS = {"SR_000_D": "SR_000", "E01_EDIT": "E01"}


def sound_difference(prefix: Path) -> dict | None:
    """The native sound against the trace played as the DS channels do."""
    import numpy as np
    ref, nat = (np.fromfile(f"{prefix}.{e}", "<f4").reshape(-1, 2).astype(np.float64) for e in ("ref", "nat"))
    n = min(len(ref), len(nat))
    ref, nat = ref[:n], nat[:n]
    power = [float((x ** 2).mean()) for x in (ref, nat)]
    if min(power) < 1e-12:
        return {"loudness": 0.0, "envelope": 1.0, "spectrum": 1.0, "bands": [0.0] * 5} if max(power) < 1e-12 else None

    def db(a: float, b: float) -> float:
        return 10 * float(np.log10(b / a))

    w = 1636  # 50 ms
    env = [np.sqrt((x[:n // w * w] ** 2).sum(1).reshape(-1, w).mean(1)) for x in (ref, nat)]
    flat = len(env[0]) < 3 or min(e.std() for e in env) < 1e-9
    size = 4096
    if n < size:
        ref, nat = (np.pad(x, ((0, size - n), (0, 0))) for x in (ref, nat))
    spectra = []
    for x in (ref, nat):
        m = x.sum(1)
        frames = np.lib.stride_tricks.sliding_window_view(m, size)[::size // 2] * np.hanning(size)
        spectra.append((np.abs(np.fft.rfft(frames, axis=1)) ** 2).mean(0))
    f = np.fft.rfftfreq(size, 1024 / 33513982)
    total = spectra[0].sum()
    bands = []
    for lo, hi in BANDS:
        k = (f >= lo) & (f < hi)
        a, b = spectra[0][k].sum(), spectra[1][k].sum()
        bands.append(db(a, b) if a > total * 1e-5 else 0.0)  # nothing under -50 dB
    k = (f >= 50) & (f < 14000) & (spectra[0] > total * 1e-9)
    logs = [np.log10(s[k] + total * 1e-12) for s in spectra]
    return {"loudness": db(*power), "envelope": 1.0 if flat else float(np.corrcoef(env[0], env[1])[0, 1]),
            "spectrum": float(np.corrcoef(logs[0], logs[1])[0, 1]), "bands": bands}


def main() -> int:
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("game", choices=GAMES)
    ap.add_argument("--music", action="store_true", help="the music only")
    ap.add_argument("--effects", action="store_true", help="the sound effects only")
    ap.add_argument("--only", help="the files whose name starts with this")
    ap.add_argument("--seconds", type=int, default=60, help="of each music track (a sound effect: 10 at most)")
    ap.add_argument("--audio", action="store_true", help="compare the sound too")
    ap.add_argument("--options", help="what the game asks of each sequence: rate,pitch,volume,pan (256,0,127,64: nothing)")
    ap.add_argument("--hold", action="store_true", help="native samples held as the DS does, not interpolated")
    ap.add_argument("--keep", type=Path, help="keep the traces and sounds in this folder")
    ap.add_argument("--jobs", type=int, default=2)
    args = ap.parse_args()
    folder = ROOT / "build" / f"extract-{args.game}" / "retail"
    files = dse_files((folder / "files/data_iz/sound/fr" / GAMES[args.game][0]).read_bytes())
    work = args.keep or Path(tempfile.mkdtemp(prefix="dse-"))
    work.mkdir(parents=True, exist_ok=True)
    try:
        exe = work / "native_sound_compare"
        subprocess.run([shutil.which("c++") or shutil.which("g++"), "-std=c++20", "-O2", "-I", ROOT / "runtime/src",
                        ROOT / "runtime/src/native_sound.cpp", ROOT / "tools/tests/cpp/native_sound_compare.cpp", "-o", exe], check=True)
        jobs = []
        for name in sorted(files):
            stem, ext = name.rsplit(".", 1)
            if ext not in ("SMD", "SED") or (args.only and not stem.startswith(args.only)):
                continue
            if (ext == "SMD" and args.effects) or (ext == "SED" and args.music):
                continue
            bank = files.get(OTHER_BANKS.get(stem, stem) + ".SWD")
            if bank is None:
                print(f"{stem}: no bank of its name, left out")
                continue
            if ext == "SMD":
                jobs.append((stem, name, bank, None))
            else:
                offsets = struct.unpack_from(f"<{struct.unpack_from('<H', files[name], 0x30)[0]}H", files[name], 0x40)
                jobs += [(stem, name, bank, i) for i, off in enumerate(offsets) if off]
        driver = Driver(folder, args.game)
        env = dict(os.environ, **({"NATIVE_COMPARE_HOLD": "1"} if args.hold else {}))
        options = [int(v) for v in args.options.split(",")] if args.options else None
        if options:
            env["NATIVE_COMPARE_OPTIONS"] = args.options

        def compare(job, trace: Path, ticks: int):
            stem, name, _, entry = job
            cmd = [exe, trace, work / name, work / f"{stem}.bank", str(-1 if entry is None else entry), str(ticks)]
            prefix = trace.with_suffix("")
            if args.audio:
                cmd.append(prefix)
            run = subprocess.run(cmd, capture_output=True, text=True, env=env)
            result = [int(v) for v in run.stdout.split()] if run.returncode == 0 else run.stdout.strip()
            sound = sound_difference(prefix) if args.audio and run.returncode == 0 else None
            if not args.keep:
                for path in (trace, Path(f"{prefix}.ref"), Path(f"{prefix}.nat")):
                    path.unlink(missing_ok=True)
            return job, result, sound

        done = {"music": [], "effects": []}
        with concurrent.futures.ThreadPoolExecutor(args.jobs) as pool:
            pending = []
            for job in jobs:
                stem, name, bank, entry = job
                if not (work / name).exists():  # once: another of its effects may be being compared
                    (work / f"{stem}.bank").write_bytes(bank)
                    (work / name).write_bytes(files[name])
                log = driver.play(files[name], bank, entry, args.seconds * 100 if entry is None else 1000, options)
                trace = work / (f"{stem}.trace" if entry is None else f"{stem}-{entry}.trace")
                trace.write_bytes(b"".join(struct.pack("<12i", *(v if v < 1 << 31 else v - (1 << 32) for v in row)) for row in log))
                pending.append(pool.submit(compare, job, trace, driver.now - 1))
            for p in pending:
                job, result, sound = p.result()
                done["music" if job[3] is None else "effects"].append((job, result, sound))
        bad = False
        for kind, rows in done.items():
            if not rows:
                continue
            good = [r for _, r, _ in rows if isinstance(r, list)]
            same = [r for r in good if r[0] == r[1] == r[2] and r[4] == 0]
            t = [sum(c) for c in zip(*good)] or [0] * 5
            print(f"{args.game} {kind}: {len(rows)} compared, {len(same)} identical at every tick; key-ons of the driver {t[0]}, "
                  f"native {t[1]}, the same {t[2]}; channel ticks {t[3]}, different {t[4]}")
            for job, r, _ in rows:
                if not (isinstance(r, list) and r[0] == r[1] == r[2] and r[4] == 0):
                    bad = True
                    print(f"  {job[0]}{'' if job[3] is None else f':{job[3]}'}: {r}")
            if args.audio:
                heard = [(j, s) for (j, _, s) in rows if s]
                for key in ("loudness", "envelope", "spectrum"):
                    v = sorted(s[key] for _, s in heard)
                    print(f"  {key}: median {v[len(v) // 2]:+.3f}, from {v[0]:+.3f} to {v[-1]:+.3f}")
                for i, (lo, hi) in enumerate(BANDS):
                    v = sorted(s["bands"][i] for _, s in heard)
                    print(f"  {lo}-{hi} Hz: median {v[len(v) // 2]:+.2f} dB, from {v[0]:+.2f} to {v[-1]:+.2f}")
                print("  outliers (loudness over 0.3 dB, envelope under 0.99, or a band over 1.5 dB):")
                for j, s in heard:
                    if abs(s["loudness"]) > 0.3 or s["envelope"] < 0.99 or max(map(abs, s["bands"])) > 1.5:
                        print(f"    {j[0]}{'' if j[3] is None else f':{j[3]}'}: {s['loudness']:+.2f} dB, envelope {s['envelope']:.3f}, "
                              f"spectrum {s['spectrum']:.3f}, bands " + " ".join(f"{b:+.1f}" for b in s["bands"]))
        return 1 if bad else 0
    finally:
        if not args.keep:
            shutil.rmtree(work, ignore_errors=True)


if __name__ == "__main__":
    sys.exit(main())
