#!/usr/bin/env python3
"""Native music and sound effects against the emulated driver (roadmap 4.9, step 4 of the native
port study).

Three comparisons, on runs of the same scripted scene (NTR_INPUT or a drive.py script, NTR_RTC
fixed, the same NTR_SAVE each time: another save changes the title screen and so the whole run):

  notes   the emulated driver's notes, from its SND trace (NTR_DUMP_SND=1, emulated run), against
          the native player's (tools/tests/cpp/native_sound_render.cpp writes them):
          python3 compare_native_sound.py notes <emulated.log> <sound.pkb> <M206> <notes.tsv>
          -> notes matched, timing, pitch (cents), channel volume against the native level
  music   the music alone, in three WAV recordings of the run (NTR_WAV): emulated
          (NTR_NATIVE_SOUND=0), native (=1) and native muted (=mute: the rest of the sound only):
          python3 compare_native_sound.py music <emulated.wav> <native.wav> <muted.wav> <first> <last>
          -> loudness, loudness envelope and spectrum correlations, per band; with --out <prefix>,
             the two music tracks as WAV files to listen to (never in the repository: game audio)

  sfx     the sound effects: the driver's key-ons on the channels of the sound effect banks (the
          SND trace of a run with NTR_DUMP_SND=1, emulated or native: the driver programs the
          channels either way) against the native players' notes ("[sfx] note" lines of a run
          with NTR_NATIVE_SOUND=sfx and NTR_LOG_MUSIC=1, which also names the banks):
          python3 compare_native_sound.py sfx <trace.log> <native.log>
          -> key-ons matched (same bank, within 50 ms), timing, pitch, panning, volume

For the sound effects alone, "music" takes three runs too: NTR_NATIVE_SOUND=0 (emulated),
=sfx (native sound effects, the music on the channels) and =sfxmute (the same, silent).
<first> and <last> are output samples (32728 Hz), e.g. the first and last key-on of the track in
the trace. Needs numpy for "music". A development tool, not a test: it needs the game.
"""
from __future__ import annotations

import argparse
import collections
import math
import re
import statistics
import struct
import sys
import wave

DS_RATE = 33513982 / 1024
TIMER_HZ = 33513982 / 2
SND = re.compile(r"\[snd\] cmd (\d+) (\w+) (\w+) (\w+) (\w+) @(\d+)")


def dse_files(pack: bytes) -> dict[str, bytes]:
    out = {}
    for magic in (b"smdl", b"swdl"):
        i = pack.find(magic)
        while i >= 0:
            if pack[i + 4:i + 8] == b"\0\0\0\0" and pack[i + 12:i + 14] == b"\x15\x04":
                size = struct.unpack_from("<I", pack, i + 8)[0]
                name = pack[i + 0x20:i + 0x30].split(b"\0")[0].decode("latin1")
                out[name] = pack[i:i + size]
            i = pack.find(magic, i + 4)
    return out


def bank_samples(swd: bytes) -> tuple[dict[int, int], int]:
    """Offset in "pcmd" -> sample id, and where "pcmd"'s data starts in the file."""
    slots = struct.unpack_from("<H", swd, 0x46)[0]
    by_pos = {}
    for off in struct.unpack_from(f"<{slots}H", swd, 0x60):
        if off:
            e = swd[0x60 + off:0x60 + off + 0x40]
            by_pos[struct.unpack_from("<I", e, 0x24)[0]] = struct.unpack_from("<H", e, 2)[0]
    p = 0x50
    while swd[p:p + 4] != b"pcmd":
        p = (p + 16 + struct.unpack_from("<I", swd, p + 12)[0] + 15) & ~15
    return by_pos, p + 16


def notes(args) -> int:
    files = dse_files(open(args.pack, "rb").read())
    by_pos, pcmd = bank_samples(files[args.track + ".SWD"])
    setup, keyons, votes = {}, [], collections.Counter()
    for line in open(args.log, errors="replace"):
        m = SND.search(line)
        if not m:
            continue
        cid, a, t = int(m.group(1)), [int(m.group(k), 16) for k in range(2, 6)], int(m.group(6))
        if cid == 14:
            setup[a[0] & 15] = (a[1], a[0] >> 16, (a[2] >> 24) & 127, (a[2] >> 22) & 3, (a[3] >> 16) & 127)
            for pos in by_pos:
                votes[a[1] - pcmd - pos] += 1
        elif cid == 12:
            keyons += [(t, ch) + setup[ch] for ch in range(16) if a[0] >> ch & 1 and ch in setup]
    header = votes.most_common(1)[0][0]
    emu = []
    for t, ch, addr, timer, vol, shift, pan in keyons:
        pos = addr - header - pcmd
        if pos in by_pos and timer:
            emu.append((t / DS_RATE, by_pos[pos], TIMER_HZ / timer, vol >> (0, 1, 2, 4)[shift], pan))
    nat = []
    for line in open(args.notes):
        f = line.rstrip("\n").split("\t")
        if int(f[5]) >= 0:
            nat.append((int(f[0]) / args.rate, int(f[5]), float(f[6]), float(f[7]) * 127, int(f[8])))
    if not emu or not nat:
        print("no notes to compare")
        return 1
    t0, n0 = emu[0][0], nat[0][0]
    span = min(emu[-1][0] - t0, nat[-1][0] - n0, args.until or 1e9)
    emu = [e for e in emu if e[0] - t0 <= span]
    nat = [n for n in nat if n[0] - n0 <= span]
    by_id = collections.defaultdict(list)
    for i, n in enumerate(nat):
        by_id[n[1]].append(i)
    used, dts, cents, vols, pans = set(), [], [], [], 0
    for e in emu:
        best = None
        for i in by_id[e[1]]:
            if i in used:
                continue
            d = (nat[i][0] - n0) - (e[0] - t0)
            if abs(d) < 0.05:
                key = (abs(math.log2(nat[i][2] / e[2])), abs(d))
                if best is None or key < best[2]:
                    best = (i, d, key)
        if best:
            n = nat[best[0]]
            used.add(best[0])
            dts.append(best[1] * 1000)
            cents.append(1200 * math.log2(n[2] / e[2]))
            if n[3] >= 20:
                vols.append(e[3] / n[3])
            pans += n[4] == e[4]
    print(f"{args.track}: {span:.1f} s, emulated notes {len(emu)}, native {len(nat)}, matched {len(dts)} "
          f"({100 * len(dts) / len(emu):.1f}%)")
    if dts:
        a = sorted(abs(x) for x in dts)
        print(f"  timing: median {statistics.median(dts):+.2f} ms, mean |dt| {statistics.mean(a):.2f} ms, "
              f"95% under {a[int(0.95 * len(a))]:.2f} ms, max {a[-1]:.2f} ms")
        c = sorted(abs(x) for x in cents)
        print(f"  pitch: mean |d| {statistics.mean(c):.2f} cents, max {c[-1]:.2f}, "
              f"{100 * sum(x < 5 for x in c) / len(c):.1f}% within 5 cents")
        print(f"  panning equal: {100 * pans / len(dts):.1f}%")
    if vols:
        print(f"  key-on volume, emulated / native: median {statistics.median(vols):.3f} "
              f"(envelopes starting below full level included)")
    return 0


SFX_BANK = re.compile(r"\[sfx\] (?:bank (\S+) at|(\S+) [0-9A-F]{4}:\d+ native \(bank at) ([0-9A-F]{8}), (\d+) bytes")
SFX_NOTE = re.compile(r"\[sfx\] note (\S+) (-?\d+) ([\d.]+) ([\d.]+) (\d+) @(\d+)")


def sfx(args) -> int:
    # The banks move in main RAM as the game loads others: each one is known from the line that
    # names it (when it is read, and at each sound started), and a key-on takes the latest bank
    # named at its address (looking a few lines ahead: a sound's first key-on is traced just
    # before its native player starts).
    banks, nat = [], []
    for pos, line in enumerate(open(args.native, errors="replace")):
        m = SFX_BANK.search(line)
        if m:
            lo = int(m.group(3), 16)
            banks.append((pos, lo, lo + int(m.group(4)), m.group(1) or m.group(2)))
            continue
        m = SFX_NOTE.search(line)
        if m and int(m.group(2)) >= 0:
            nat.append((int(m.group(6)) / DS_RATE, m.group(1), float(m.group(3)), float(m.group(4)) * 127, int(m.group(5))))

    def bank_of(addr: int, pos: int) -> str | None:
        best = None
        for b in banks:
            if b[0] > pos + 40:
                break
            if b[1] <= addr < b[2]:
                best = b[3]
        return best

    setup, emu = {}, []
    for pos, line in enumerate(open(args.trace, errors="replace")):
        m = SND.search(line)
        if not m:
            continue
        cid, a, t = int(m.group(1)), [int(m.group(k), 16) for k in range(2, 6)], int(m.group(6))
        if cid == 14:
            setup[a[0] & 15] = (a[1], a[0] >> 16, (a[2] >> 24) & 127, (a[2] >> 22) & 3, (a[3] >> 16) & 127)
        elif cid == 12:
            for ch in range(16):
                if not (a[0] >> ch & 1) or ch not in setup:
                    continue
                addr, timer, vol, shift, pan = setup[ch]
                bank = bank_of(addr, pos if args.trace == args.native else 1 << 62)
                if bank and timer:
                    emu.append((t / DS_RATE, bank, TIMER_HZ / timer, vol >> (0, 1, 2, 4)[shift], pan))
    if not emu or not nat:
        print(f"nothing to compare: {len(emu)} key-ons, {len(nat)} native notes")
        return 1
    by_bank = collections.defaultdict(list)
    for i, n in enumerate(nat):
        by_bank[n[1]].append(i)
    used, dts, cents, vols, pans = set(), [], [], [], 0
    for e in emu:
        best = None
        for i in by_bank[e[1]]:
            if i in used or abs(nat[i][0] - e[0]) >= 0.05:
                continue
            key = (abs(math.log2(nat[i][2] / e[2])), abs(nat[i][0] - e[0]))
            if best is None or key < best[1]:
                best = (i, key)
        if best:
            n = nat[best[0]]
            used.add(best[0])
            dts.append((n[0] - e[0]) * 1000)
            cents.append(1200 * math.log2(n[2] / e[2]))
            if n[3] >= 5:
                vols.append(e[3] / n[3])
            pans += abs(n[4] - e[4]) <= 1
    names = sorted({e[1] for e in emu})
    print(f"sound effects ({', '.join(names)}): key-ons {len(emu)}, native notes {len(nat)}, matched {len(dts)} "
          f"({100 * len(dts) / len(emu):.1f}%), native notes without a key-on {len(nat) - len(used)}")
    if dts:
        a = sorted(abs(x) for x in dts)
        print(f"  timing: median {statistics.median(dts):+.2f} ms, mean |dt| {statistics.mean(a):.2f} ms, "
              f"95% under {a[int(0.95 * len(a))]:.2f} ms, max {a[-1]:.2f} ms")
        c = sorted(abs(x) for x in cents)
        print(f"  pitch: mean |d| {statistics.mean(c):.2f} cents, max {c[-1]:.2f}, "
              f"{100 * sum(x < 5 for x in c) / len(c):.1f}% within 5 cents")
        print(f"  panning within 1 step: {100 * pans / len(dts):.1f}%")
    if vols:
        print(f"  key-on volume, emulated / native: median {statistics.median(vols):.3f}")
    return 0


def music(args) -> int:
    import numpy as np

    def load(path):
        with wave.open(path) as w:
            rate = w.getframerate()
            data = np.frombuffer(w.readframes(w.getnframes()), dtype="<i2").reshape(-1, 2).astype(np.float64)
        return data, rate

    (e, rate), (n, _), (x, _) = load(args.emulated), load(args.native), load(args.muted)
    size = min(len(e), len(n), len(x))
    e, n, x = e[:size], n[:size], x[:size]
    s0, s1 = args.first, args.last
    print(f"before the music: emulated run = muted run: {np.array_equal(e[:s0], x[:s0])}, "
          f"native run = muted run: {np.array_equal(n[:s0], x[:s0])} (both must be True)")
    me, mn = (e - x)[s0:s1], (n - x)[s0:s1]
    rms_e, rms_n = np.sqrt((me ** 2).mean()), np.sqrt((mn ** 2).mean())
    print(f"{(s1 - s0) / rate:.1f} s of sound: RMS emulated {rms_e:.0f}, native {rms_n:.0f} "
          f"({20 * math.log10(rms_n / rms_e):+.2f} dB)")
    win = int(rate * 0.05)

    def envelope(a):
        m = a.mean(1)
        k = len(m) // win
        return np.sqrt((m[:k * win].reshape(k, win) ** 2).mean(1))

    print(f"  loudness envelope correlation (50 ms): {np.corrcoef(envelope(me), envelope(mn))[0, 1]:.3f}")

    def spectrum(a):
        m, size_fft = a.mean(1), 8192
        segs = [m[i:i + size_fft] * np.hanning(size_fft) for i in range(0, len(m) - size_fft, size_fft // 2)]
        return np.mean([np.abs(np.fft.rfft(s)) ** 2 for s in segs], 0)

    se, sn = spectrum(me), spectrum(mn)
    f = np.fft.rfftfreq(8192, 1 / rate)
    band = (f > 50) & (f < 14000)
    print(f"  spectrum correlation (dB, 50 Hz-14 kHz): "
          f"{np.corrcoef(10 * np.log10(se[band] + 1), 10 * np.log10(sn[band] + 1))[0, 1]:.3f}")
    for lo, hi in ((50, 250), (250, 2000), (2000, 6000), (6000, 14000)):
        b = (f >= lo) & (f < hi)
        print(f"    {lo:5d}-{hi:5d} Hz: native {10 * math.log10(sn[b].sum() / se[b].sum()):+.1f} dB")
    if args.out:
        for name, a in (("emulated", me), ("native", mn)):
            with wave.open(f"{args.out}_{name}_music.wav", "wb") as w:
                w.setnchannels(2)
                w.setsampwidth(2)
                w.setframerate(rate)
                w.writeframes(np.clip(np.round(a), -32768, 32767).astype("<i2").tobytes())
    return 0


def main() -> int:
    ap = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    sub = ap.add_subparsers(dest="what", required=True)
    a = sub.add_parser("notes")
    a.add_argument("log")
    a.add_argument("pack")
    a.add_argument("track")
    a.add_argument("notes")
    a.add_argument("--rate", type=float, default=48000, help="the render's rate")
    a.add_argument("--until", type=float, help="seconds from the first note (the game may pause its music later)")
    c = sub.add_parser("sfx")
    c.add_argument("trace")
    c.add_argument("native")
    b = sub.add_parser("music")
    for name in ("emulated", "native", "muted"):
        b.add_argument(name)
    b.add_argument("first", type=int)
    b.add_argument("last", type=int)
    b.add_argument("--out")
    args = ap.parse_args()
    return {"notes": notes, "sfx": sfx, "music": music}[args.what](args)


if __name__ == "__main__":
    sys.exit(main())
