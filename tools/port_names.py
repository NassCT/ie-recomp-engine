#!/usr/bin/env python3
"""Carry function names from one game's config to another's by runs of function sizes.

  python tools/port_names.py --from <game> --to ie2fr   # writes config/ie2fr/names.tsv
  python tools/analyze.py --game ie2fr names            # then applies it to config/ie2fr/dsd

Games built with the same NitroSDK / CodeWarrior libraries have the same library code at
other addresses. A named function of the source game is matched in the target game when
it and its neighbours (WINDOW on each side, as far as they exist) have exactly the same
sizes there, at exactly one place. Labels (alternate entry points) follow their function.
Only main, itcm and dtcm are ported: overlays differ from game to game.

Reads only the committed dsd configs (addresses and sizes), never game data.
"""

import argparse
import sys
from pathlib import Path
from typing import Callable, NamedTuple

ROOT = Path(__file__).resolve().parent.parent
MODULES = ("main", "itcm", "dtcm")
WINDOW = 3


class Sym(NamedTuple):
    name: str
    addr: int
    size: int
    kind: str  # "function" or "label"


def symbols_file(game: str, module: str) -> Path:
    base = ROOT / "config" / game / "dsd" / "arm9"
    return base / "symbols.txt" if module == "main" else base / module / "symbols.txt"


def read_symbols(path: Path) -> list[Sym]:
    """Functions and labels of a dsd symbols.txt, by address."""
    out = []
    for line in path.read_text().splitlines():
        parts = line.split(" ")
        if len(parts) < 3:
            continue
        addr = next((int(p[5:], 16) for p in parts if p.startswith("addr:")), None)
        kind = parts[1]
        if addr is None:
            continue
        if kind.startswith("kind:function("):
            params = kind[len("kind:function("):-1].split(",")
            size = int(next(p[5:] for p in params if p.startswith("size=")), 16)
            out.append(Sym(parts[0], addr, size, "function"))
        elif kind.startswith("kind:label("):
            out.append(Sym(parts[0], addr, 0, "label"))
    return sorted(out, key=lambda s: s.addr)


def match(src: list[Sym], dst: list[Sym], addr: int, window: int = WINDOW) -> int | None:
    """Address in dst of the src function or label at addr, or None when not unique."""
    src_funcs = [s for s in src if s.kind == "function"]
    dst_funcs = [s for s in dst if s.kind == "function"]
    owner = next((i for i, s in enumerate(src_funcs) if s.addr <= addr < s.addr + max(s.size, 1)), None)
    if owner is None:
        return None
    sizes = [s.size for s in dst_funcs]
    lo, hi = max(0, owner - window), min(len(src_funcs), owner + window + 1)
    # Both sides first; one side only when that finds nothing (a function added or changed
    # on the other side), never when it is ambiguous.
    for lo, hi in ((lo, hi), (lo, owner + 1), (owner, hi)):
        run = [s.size for s in src_funcs[lo:hi]]
        places = [j for j in range(len(sizes) - len(run) + 1) if sizes[j:j + len(run)] == run]
        if places:
            break
    if len(places) != 1:
        return None
    target = dst_funcs[places[0] + owner - lo].addr + (addr - src_funcs[owner].addr)
    if addr != src_funcs[owner].addr and not any(s.kind == "label" and s.addr == target for s in dst):
        return None  # cmd_names needs a dsd label there
    return target


Row = tuple[str, int, str, str]  # module, address, name, evidence


def port_rows(names: list[Row], match: Callable[[str, int], int | None]) -> tuple[list[Row], list[str]]:
    """Map each named address with match(module, addr); drop names sharing a target."""
    mapped: dict[tuple[str, int], list[str]] = {}
    unmatched = []
    for module, addr, name, _ in names:
        target = match(module, addr) if module in MODULES else None
        if target is None:
            unmatched.append(name)
        else:
            mapped.setdefault((module, target), []).append(name)
    rows = []
    for (module, target), found in mapped.items():
        if len(found) == 1:
            rows.append((module, target, found[0], ""))
        else:
            unmatched.extend(found)
    return sorted(rows, key=lambda r: (MODULES.index(r[0]), r[1])), unmatched


def read_names(game: str) -> list[Row]:
    rows = []
    for line in (ROOT / "config" / game / "names.tsv").read_text().splitlines():
        if line.strip() and not line.startswith("#"):
            module, addr, name, *rest = line.split("\t")
            rows.append((module, int(addr, 16), name, rest[0] if rest else ""))
    return rows


def port(src_game: str, dst_game: str, window: int = WINDOW) -> tuple[list[Row], list[str]]:
    tables = {m: (read_symbols(symbols_file(src_game, m)), read_symbols(symbols_file(dst_game, m)))
              for m in MODULES}
    rows, unmatched = port_rows(read_names(src_game),
                                lambda module, addr: match(*tables[module], addr, window))
    evidence = f"port {src_game}: same function sizes as there, {window} neighbours on each side"
    return [(m, a, n, evidence) for m, a, n, _ in rows], unmatched


def main() -> int:
    ap = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    ap.add_argument("--from", dest="src", required=True, help="game whose names.tsv is read")
    ap.add_argument("--to", dest="dst", required=True, help="game whose names.tsv is written")
    ap.add_argument("--window", type=int, default=WINDOW, help="neighbours on each side that must match")
    args = ap.parse_args()
    for game in (args.src, args.dst):
        if not symbols_file(game, "main").exists():
            sys.exit(f"error: config/{game}/dsd not found (run tools/analyze.py --game {game} dsd)")

    rows, unmatched = port(args.src, args.dst, args.window)
    path = ROOT / "config" / args.dst / "names.tsv"
    header = [line for line in path.read_text().splitlines() if line.startswith("#")] if path.exists() else []
    path.write_text("\n".join(header + [f"{m}\t{a:#010x}\t{n}\t{e}" for m, a, n, e in rows]) + "\n")
    print(f"{path}: {len(rows)} names ported from {args.src}, {len(unmatched)} not found")
    if unmatched:
        print("not found: " + ", ".join(unmatched))
    return 0


if __name__ == "__main__":
    sys.exit(main())
