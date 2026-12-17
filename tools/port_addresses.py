#!/usr/bin/env python3
"""Carry guest addresses from one build of a game to another through the code that uses them.

  python tools/port_addresses.py --from ie1 --to ie1en 0x020FCCB0 0x020A4830
  python tools/port_addresses.py --from ie1 --to ie1en --header runtime/src/game_ie1.h

Two builds of the same game (Inazuma Eleven 1: the French, English and Italian cartridges) have
the same functions, but their data and BSS, and so their overlays, sit at other addresses. An
address is found again where the code loads or calls it: each relocation of the source game's
dsd that points at the address lies in a function at some offset; the same function of the
target game (matched by the sequence of function sizes of its module, as tools/port_names.py)
has a relocation at that offset, which gives the target's address. A function's own address is
carried the same way. Every reference votes; an address is reported with the votes for each
answer, and it is safe when they all agree.

--header reads the "#define NAME 0x...u" lines of a runtime/src/game_<game>.h and ports each
address (a value with several addresses, such as a list, is left to the reader).

Reads only the committed dsd configs (addresses, sizes and relocations), never game data.
"""

from __future__ import annotations

import argparse
import difflib
import re
import sys
from collections import Counter
from pathlib import Path
from typing import NamedTuple

ROOT = Path(__file__).resolve().parent.parent


class Func(NamedTuple):
    addr: int
    size: int
    mode: str


class Module(NamedTuple):
    funcs: list[Func]
    relocs: dict[int, int]  # from -> to


def module_dirs(game: str) -> dict[str, Path]:
    """The dsd folders of a game's modules: main, itcm, dtcm, ovNNN."""
    arm9 = ROOT / "config" / game / "dsd" / "arm9"
    dirs = {"main": arm9}
    for name in ("itcm", "dtcm"):
        if (arm9 / name).is_dir():
            dirs[name] = arm9 / name
    overlays = arm9 / "overlays"
    if overlays.is_dir():
        for sub in sorted(overlays.iterdir()):
            if sub.is_dir():
                dirs[sub.name] = sub
    return dirs


_FUNC = re.compile(r"\S+ kind:function\((\w+),size=(0x[0-9a-fA-F]+)[^)]*\) addr:(0x[0-9a-fA-F]+)")
_RELOC = re.compile(r"from:(0x[0-9a-fA-F]+) kind:\S+ to:(0x[0-9a-fA-F]+)")


def read_module(folder: Path) -> Module:
    funcs = []
    for line in (folder / "symbols.txt").read_text(encoding="utf-8").splitlines():
        m = _FUNC.match(line)
        if m:
            funcs.append(Func(int(m.group(3), 16), int(m.group(2), 16), m.group(1)))
    relocs = {}
    path = folder / "relocs.txt"
    if path.exists():
        for line in path.read_text(encoding="utf-8").splitlines():
            m = _RELOC.match(line)
            if m:
                relocs[int(m.group(1), 16)] = int(m.group(2), 16)
    return Module(sorted(funcs), relocs)


def read_game(game: str) -> dict[str, Module]:
    return {name: read_module(folder) for name, folder in module_dirs(game).items()}


def function_map(src: list[Func], dst: list[Func]) -> dict[int, Func]:
    """Source function address -> the target function in the same place of the size sequence."""
    a = [(f.size, f.mode) for f in src]
    b = [(f.size, f.mode) for f in dst]
    out = {}
    for block in difflib.SequenceMatcher(None, a, b, autojunk=False).get_matching_blocks():
        for k in range(block.size):
            out[src[block.a + k].addr] = dst[block.b + k]
    return out


def _owner(funcs: list[Func], addr: int) -> Func | None:
    for f in funcs:  # the lists are short enough
        if f.addr <= addr < f.addr + max(f.size, 1):
            return f
    return None


class Porter:
    def __init__(self, src_game: str, dst_game: str):
        self.src = read_game(src_game)
        self.dst = read_game(dst_game)
        self.maps = {name: function_map(mod.funcs, self.dst[name].funcs)
                     for name, mod in self.src.items() if name in self.dst}

    def votes(self, addr: int) -> Counter:
        """The target addresses the references to addr give, with their counts."""
        found: Counter = Counter()
        for name, mod in self.src.items():
            fmap = self.maps.get(name, {})
            # addr is code of this module: the same offset in the matched function
            own = _owner(mod.funcs, addr)
            if own and own.addr in fmap:
                found[fmap[own.addr].addr + addr - own.addr] += 1
            # references to addr from this module's code
            for frm, to in mod.relocs.items():
                if to != addr:
                    continue
                f = _owner(mod.funcs, frm)
                if f is None or f.addr not in fmap:
                    continue
                there = fmap[f.addr].addr + frm - f.addr
                target = self.dst[name].relocs.get(there)
                if target is not None:
                    found[target] += 1
        return found


def header_addresses(path: Path) -> list[tuple[str, int]]:
    out = []
    for line in path.read_text(encoding="utf-8").splitlines():
        m = re.match(r"#define (NTR_\w+) (0x[0-9a-fA-F]+)u?\b(?!\s*[,}])", line)
        if m and int(m.group(2), 16) >= 0x01000000:  # guest addresses, not sizes or flags
            out.append((m.group(1), int(m.group(2), 16)))
    return out


def describe(votes: Counter) -> str:
    if not votes:
        return "not found"
    total = sum(votes.values())
    best, count = votes.most_common(1)[0]
    text = f"{best:#010x} ({count}/{total} references)"
    if len(votes) > 1:
        text += " others: " + ", ".join(f"{a:#010x} x{n}" for a, n in votes.most_common()[1:])
    return text


def main(argv: list[str]) -> int:
    ap = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    ap.add_argument("--from", dest="src", required=True, help="game whose addresses are given")
    ap.add_argument("--to", dest="dst", required=True, help="game whose addresses are wanted")
    ap.add_argument("--header", type=Path, help="a runtime/src/game_<game>.h whose addresses are ported")
    ap.add_argument("addresses", nargs="*", help="addresses (hex)")
    args = ap.parse_args(argv)
    porter = Porter(args.src, args.dst)
    todo = [(a, int(a, 16)) for a in args.addresses]
    if args.header:
        todo += header_addresses(args.header)
    if not todo:
        ap.error("no address given")
    bad = 0
    for name, addr in todo:
        votes = porter.votes(addr)
        bad += len(votes) != 1
        print(f"{name}\t{addr:#010x}\t{describe(votes)}")
    return 1 if bad else 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
