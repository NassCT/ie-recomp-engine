#!/usr/bin/env python3
"""Sorts the sounds the game starts, from a log of the sound driver (roadmap 1.6.b).

  NTR_DUMP_SND=1 NTR_WAV=out.wav ./ie2 2> snd.log
  python3 tools/snd_report.py snd.log [out.wav]

Each "SETUP_CHANNEL_PCM" command (number 14) starts a sample on one of the 16 channels. IE2
plays everything this way, without the SDK's sequencer:
  music     samples that repeat (loop), many channels at once; on the title screen and in
            some scenes, the game's own ARM9 mix instead, a PCM16 ring buffer looped on
            channels 8 and 9
  effects   short samples played once (a kick, a menu sound)
  voices    long samples played once, started on two channels at the same moment with the
            same address (left and right): "Main céleste !"
With a WAV file, also prints the loudness and the "flatness" of each second: music and voices
are near 0 (notes), noise is near 1.
"""
import re
import sys
import wave
from collections import Counter

FORMATS = ["PCM8", "PCM16", "ADPCM", "PSG"]
LOOPS = ["manual", "repeat", "once", "?"]
LONG = 12000  # bytes: a sample played once and longer than this is counted as a voice candidate


def parse(path: str) -> list[dict]:
    starts = []
    for n, line in enumerate(open(path, errors="replace")):
        m = re.match(r"\[snd\] cmd 14 (\w+) (\w+) (\w+) (\w+)", line)
        if not m:
            continue
        a = [int(x, 16) for x in m.groups()]
        starts.append({"line": n, "channel": a[0] & 15, "addr": a[1], "length": (a[2] & 0x3FFFFF) * 4,
                       "format": FORMATS[(a[3] >> 24) & 3], "loop": LOOPS[(a[3] >> 26) & 3]})
    return starts


def voices(starts: list[dict]) -> list[dict]:
    """Long one-shot samples started twice in a row with the same address (left and right)."""
    out = []
    for prev, cur in zip(starts, starts[1:]):
        if (cur["loop"] == "once" and cur["length"] > LONG and cur["addr"] == prev["addr"]
                and cur["channel"] != prev["channel"] and cur["line"] - prev["line"] <= 3):
            out.append(cur)
    return out


def wav_report(path: str) -> None:
    import numpy as np  # only for the WAV part
    with wave.open(path) as w:
        rate = w.getframerate()
        x = np.frombuffer(w.readframes(w.getnframes()), dtype="<i2").reshape(-1, 2).mean(axis=1)
    for s in range(len(x) // rate):
        part = x[s * rate:s * rate + 4096]
        spec = np.abs(np.fft.rfft(part * np.hanning(len(part)))) ** 2 + 1e-9
        flat = np.exp(np.log(spec).mean()) / spec.mean()
        rms = np.sqrt((x[s * rate:(s + 1) * rate] ** 2).mean())
        print(f"  {s:4d} s  loudness {rms:6.0f}  flatness {flat:.3f}")


def main() -> int:
    if len(sys.argv) < 2:
        print(__doc__.strip())
        return 2
    starts = parse(sys.argv[1])
    kinds = Counter((s["format"], s["loop"]) for s in starts)
    print(f"{len(starts)} samples started, channels used: {sorted({s['channel'] for s in starts})}")
    for (fmt, loop), count in sorted(kinds.items()):
        print(f"  {fmt:6s} {loop:7s} {count}")
    found = voices(starts)
    print(f"voice candidates (long, once, left + right): {len(found)}")
    for v in found:
        print(f"  log line {v['line']}: {v['length']} bytes at {v['addr']:08X}")
    if len(sys.argv) > 2:
        wav_report(sys.argv[2])
    return 0


if __name__ == "__main__":
    sys.exit(main())
