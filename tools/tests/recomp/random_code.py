"""Random ARM and Thumb routines for the translator's semantic test (test_recomp_semantics.py).

Two routines in three are Thumb. Instructions are random, with conditions and opcodes
weighted towards what compilers emit; each routine ends with "bx lr". ARM words in the
halfword-transfer space that no ARMv5 instruction uses are skipped.
"""
import random
import struct
from pathlib import Path

BASE = 0x02000000


def _thumb(rnd: random.Random) -> list[int]:
    k = rnd.random()
    if k < 0.80:
        return [rnd.randrange(0, 0xD000)]           # data processing, loads and stores
    if k < 0.90:
        return [rnd.randrange(0xD000, 0xE000)]      # conditional branches, swi
    if k < 0.95:
        return [rnd.randrange(0xE000, 0xE800)]      # b
    second = 0xF800 if rnd.random() < 0.7 else 0xE800
    return [0xF000 | rnd.randrange(0x800), second | rnd.randrange(0x800)]  # bl / blx


def _arm_word(rnd: random.Random) -> int:
    while True:
        r = rnd.random()
        cond = 0xE if r < 0.7 else (0xF if r < 0.72 else rnd.randrange(0, 0xE))
        w = (rnd.getrandbits(32) & 0x0FFFFFFF) | cond << 28
        unused = (w & 0x0E0000F0) == 0x90 and not (
            (w & 0x0FC000F0) == 0x90 or (w & 0x0F8000F0) == 0x00800090 or (w & 0x0FB00FF0) == 0x01000090)
        if not unused:
            return w


def write(seed: int, count: int, out: Path) -> Path:
    """Writes code.bin and manifest.tsv into `out`; returns the manifest."""
    rnd = random.Random(seed)
    code = bytearray()
    routines = []
    for n in range(count):
        thumb = n % 3 != 2
        start = BASE + len(code)
        length = rnd.randrange(8, 40)
        if thumb:
            halves: list[int] = []
            while len(halves) < length:
                halves += _thumb(rnd)
            halves.append(0x4770)          # bx lr
            if len(halves) % 2:
                halves.append(0x46C0)      # nop, keeps the next routine word aligned
            code += b"".join(struct.pack("<H", h) for h in halves)
        else:
            words = [_arm_word(rnd) for _ in range(length)] + [0xE12FFF1E]
            code += b"".join(struct.pack("<I", w) for w in words)
        routines.append((start, BASE + len(code) - start, thumb))
    out.mkdir(parents=True, exist_ok=True)
    (out / "code.bin").write_bytes(code)
    lines = [f"module\tmain\t{BASE:#x}\t{out / 'code.bin'}", f"section\t{BASE:#x}\t{BASE + len(code):#x}\tcode"]
    lines += [f"func\t{a:#x}\t{s:#x}\t{'thumb' if t else 'arm'}\tf_{a:08x}" for a, s, t in routines]
    (out / "manifest.tsv").write_text("\n".join(lines) + "\n")
    return out / "manifest.tsv"
