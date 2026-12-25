"""Code coverage of scripted runs: which recompiled functions the game actually entered.

    python3 tools/coverage.py build/recomp-ie2fr/gen/registry.cpp run1.cov [run2.cov ...]

Each .cov file is written by a game built with NTR_TRACE=ON and run with NTR_COVERAGE=path
(one line per function entered: the overlay loaded at its address, -1 for the main program,
then the address). The registry lists every recompiled function and its module ("main", "itcm",
"ov015"...). Prints the share of functions entered, for the whole game and for each module, so
the parts of the game no run has reached yet stand out.
"""
import re
import sys
from collections import defaultdict


def functions(registry: str) -> dict[str, set[int]]:
    """Module name -> addresses of its functions, from the generated registry."""
    out: dict[str, set[int]] = defaultdict(set)
    module = None
    for line in open(registry, encoding="utf-8"):
        if m := re.match(r"(?:static )?const (?:ntr::)?FuncEntry kFuncs_(\w+)\[\]", line):
            module = m.group(1)
        elif module and (m := re.match(r"\s*\{0x([0-9A-Fa-f]+)u,", line)):
            out[module].add(int(m.group(1), 16))
        elif line.startswith("};"):
            module = None
    return out


def module_of(overlay: int) -> str | None:
    return None if overlay < 0 else f"ov{overlay:03d}"


def entered(paths: list[str]) -> set[tuple[int, int]]:
    out = set()
    for path in paths:
        for line in open(path, encoding="utf-8"):
            overlay, addr = line.split()
            out.add((int(overlay), int(addr, 16)))
    return out


def report(funcs: dict[str, set[int]], hits: set[tuple[int, int]]) -> list[tuple[str, int, int]]:
    """(module, entered, total) for every module, main program first."""
    by_module: dict[str, set[int]] = defaultdict(set)
    fixed = [m for m in funcs if not m.startswith("ov")]  # main, itcm...: never swapped out
    for overlay, addr in hits:
        if (name := module_of(overlay)) is not None:
            if addr in funcs.get(name, ()):
                by_module[name].add(addr)
            continue
        for m in fixed:
            if addr in funcs[m]:
                by_module[m].add(addr)
    rows = [(m, len(by_module[m]), len(funcs[m])) for m in fixed]
    rows += sorted((m, len(by_module[m]), len(funcs[m])) for m in funcs if m.startswith("ov"))
    return rows


def main(argv: list[str]) -> int:
    if len(argv) < 3:
        print(__doc__)
        return 2
    rows = report(functions(argv[1]), entered(argv[2:]))
    hit = sum(r[1] for r in rows)
    total = sum(r[2] for r in rows)
    print(f"whole game: {hit} of {total} functions entered ({100 * hit / total:.1f} %)")
    never = [m for m, h, _ in rows if h == 0]
    print(f"modules never entered: {len(never)} of {len(rows)}: {' '.join(never)}")
    for m, h, t in rows:
        print(f"  {m:6} {h:5} / {t:5}  {100 * h / t if t else 0:5.1f} %")
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv))
