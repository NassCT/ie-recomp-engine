#!/usr/bin/env python3
"""Carry names and data addresses between the games and their cartridges by comparing code.

  python3 tools/carry_names.py report                       # what is matched and named, per pair
  python3 tools/carry_names.py apply [--dry-run]            # adds the carried names to config/*/names.tsv
  python3 tools/carry_names.py explain ie1 ie2fr 0x020384e0 # why one function is matched
  python3 tools/carry_names.py accessors --code ie1=DIR     # names for the small functions that only
                                                            # read or write one field of the state
  python3 tools/carry_names.py check --code ie1=DIR --code ie2fr=DIR
                                                            # measures the matches against the code itself

Inazuma Eleven 1 and 2 are built from the same engine, and each game's cartridges from the same
sources, so most functions exist in several of our nine configs at other addresses. This tool finds
which is which from the committed dsd configs only (no game data): for each function its size, its
mode and its "shape", the offsets and kinds of its relocations (each call and each pointer in its
literal pool).

How a pair is found, in this order (each step only keeps answers that are the only one):
  shape      the same shape exists once in each game;
  sequence   between two paired neighbours, the same shapes in the same order;
  reference  a paired function calls or loads it at the same place as its pair does.

Evidence counted for a pair, and the confidence it gives:
  refs       places in other paired functions that point at both sides of the pair
  against    places that point at one side but at something else on the other
  calls      its own calls and pointers that lead to paired functions
  data       its own pointers to data, when at least two other pairs use the same two addresses
  near       its previous and next functions are paired together too (0 to 2)
  certain    same shape, nothing against, and at least 3 pieces of evidence (refs + calls + data + near)
  likely     same shape, more for than against, at least 1 piece of evidence
  weak       everything else (another shape, or nothing around to confirm): never used for names

`check` reads the code (build/recomp-<game>, made from the player's own cartridge) and compares the
paired functions instruction by instruction, the addresses left out: it is the measure of how often
each confidence is right. `apply` writes certain pairs only, and says in names.tsv where a name
comes from; a name that two configs give differently is reported and left alone.
"""

from __future__ import annotations

import argparse
import re
import struct
import sys
from collections import Counter, defaultdict
from pathlib import Path
from typing import NamedTuple

ROOT = Path(__file__).resolve().parent.parent
IE1 = ("ie1", "ie1en", "ie1it", "ie1es", "ie1jp")
IE2 = ("ie2fr", "ie2en", "ie2it", "ie2es")
GAMES = IE1 + IE2
# Names travel along these pairs, the reference cartridges first.
PAIRS = (("ie1", "ie2fr"), ("ie1", "ie1en"), ("ie1", "ie1it"), ("ie1", "ie1es"), ("ie1", "ie1jp"),
         ("ie2fr", "ie2en"), ("ie2fr", "ie2it"), ("ie2fr", "ie2es"))
CONFIDENCES = ("certain", "likely", "weak")

Key = tuple[str, int]  # module, address

_FUNC = re.compile(r"(\S+) kind:function\((\w+),size=(0x[0-9a-fA-F]+)[^)]*\) addr:(0x[0-9a-fA-F]+)")
_RELOC = re.compile(r"from:(0x[0-9a-fA-F]+) kind:(\w+) to:(0x[0-9a-fA-F]+)(?: add:\S+)? module:(\S+)")
_OVERLAY = re.compile(r"overlays?\(([\d,]+)\)")


class Func(NamedTuple):
    module: str
    addr: int
    size: int
    mode: str
    name: str

    @property
    def key(self) -> Key:
        return self.module, self.addr


class Ref(NamedTuple):
    offset: int
    kind: str
    to: int
    modules: tuple[str, ...]


class Game:
    """One dsd config: its functions in order, and the relocations of each."""

    def __init__(self, name: str, root: Path = ROOT):
        self.name = name
        self.modules: dict[str, list[Func]] = {}
        self.refs: dict[Key, list[Ref]] = defaultdict(list)
        arm9 = root / "config" / name / "dsd" / "arm9"
        folders = {"main": arm9}
        folders.update({n: arm9 / n for n in ("itcm", "dtcm") if (arm9 / n).is_dir()})
        if (arm9 / "overlays").is_dir():
            folders.update({p.name: p for p in sorted((arm9 / "overlays").iterdir()) if p.is_dir()})
        for module, folder in folders.items():
            funcs = []
            for line in (folder / "symbols.txt").read_text(encoding="utf-8").splitlines():
                m = _FUNC.match(line)
                if m:
                    funcs.append(Func(module, int(m[4], 16), int(m[3], 16), m[2], m[1]))
            funcs.sort(key=lambda f: f.addr)
            self.modules[module] = funcs
            self._read_refs(module, folder / "relocs.txt", funcs)
        self.funcs = {f.key: f for funcs in self.modules.values() for f in funcs}
        self.place = {f.key: k for funcs in self.modules.values() for k, f in enumerate(funcs)}
        self.shapes = {key: self._shape(f) for key, f in self.funcs.items()}

    def _read_refs(self, module: str, path: Path, funcs: list[Func]) -> None:
        if not path.exists():
            return
        k = 0
        rows = sorted((int(m[1], 16), m[2], int(m[3], 16), m[4])
                      for m in map(_RELOC.match, path.read_text(encoding="utf-8").splitlines()) if m)
        for frm, kind, to, target in rows:
            while k < len(funcs) and funcs[k].addr + funcs[k].size <= frm:
                k += 1
            if k == len(funcs) or frm < funcs[k].addr:
                continue
            overlays = _OVERLAY.match(target)
            modules = tuple(f"ov{int(n):03d}" for n in overlays[1].split(",")) if overlays else (target,)
            self.refs[(module, funcs[k].addr)].append(Ref(frm - funcs[k].addr, kind, to, modules))

    def _shape(self, f: Func) -> tuple:
        return f.size, f.mode, tuple((r.offset, r.kind) for r in self.refs.get(f.key, ()))

    def target(self, ref: Ref) -> Key | None:
        """The function a relocation points at, None for data and for an address two overlays share."""
        found = [(m, ref.to) for m in ref.modules if (m, ref.to) in self.funcs]
        return found[0] if len(found) == 1 else None


class Match(NamedTuple):
    dst: Key
    how: str
    refs: int
    against: int
    calls: int
    data: int
    near: int
    same_shape: bool

    @property
    def confidence(self) -> str:
        support = self.refs + self.calls + self.data + self.near
        if self.same_shape and self.against == 0 and support >= 3:
            return "certain"
        if self.same_shape and support > 2 * self.against:
            return "likely"
        return "weak"


class Matcher:
    def __init__(self, src: Game, dst: Game):
        self.src, self.dst = src, dst
        self.pair: dict[Key, Key] = {}
        self.back: dict[Key, Key] = {}
        self.how: dict[Key, str] = {}
        self._by_shape()
        while self._by_sequence() + self._by_reference():
            pass
        self.matches = self._evidence()

    def _add(self, a: Key, b: Key, how: str) -> bool:
        if a in self.pair or b in self.back:
            return False
        self.pair[a], self.back[b], self.how[a] = b, a, how
        return True

    def _by_shape(self) -> None:
        def once(game: Game) -> dict[tuple, Key]:
            count = Counter(game.shapes.values())
            return {s: k for k, s in game.shapes.items() if count[s] == 1 and (len(s[2]) >= 3 or s[0] >= 0x80)}
        there = once(self.dst)
        for shape, key in once(self.src).items():
            if shape in there:
                self._add(key, there[shape], "shape")

    def _by_sequence(self) -> int:
        """Walks up and down from each pair while the neighbours have the same shape."""
        added = 0
        for a, b in list(self.pair.items()):
            for step in (1, -1):
                fa, fb = self.src.modules[a[0]], self.dst.modules[b[0]]
                i, j = self.src.place[a] + step, self.dst.place[b] + step
                while 0 <= i < len(fa) and 0 <= j < len(fb):
                    ka, kb = fa[i].key, fb[j].key
                    if ka in self.pair or kb in self.back or self.src.shapes[ka] != self.dst.shapes[kb]:
                        break
                    self._add(ka, kb, "sequence")
                    added += 1
                    i, j = i + step, j + step
        return added

    def _aligned(self, a: Key, b: Key):
        """The relocations of a pair that sit at the same place; none when the shapes differ."""
        if self.src.shapes[a] != self.dst.shapes[b]:
            return ()
        return zip(self.src.refs.get(a, ()), self.dst.refs.get(b, ()))

    def _votes(self):
        votes: dict[Key, Counter] = defaultdict(Counter)
        for a, b in self.pair.items():
            for ra, rb in self._aligned(a, b):
                ta, tb = self.src.target(ra), self.dst.target(rb)
                if ta and tb:
                    votes[ta][tb] += 1
        return votes

    def _by_reference(self) -> int:
        added = 0
        votes = self._votes()
        for ta, found in votes.items():
            if ta in self.pair or len(found) != 1:
                continue
            tb = next(iter(found))
            fa, fb = self.src.funcs[ta], self.dst.funcs[tb]
            if tb in self.back or fa.mode != fb.mode:
                continue
            added += self._add(ta, tb, "reference")
        return added

    def _evidence(self) -> dict[Key, Match]:
        votes = self._votes()
        out = {}
        uses: dict[int, Counter] = defaultdict(Counter)  # data: the addresses used at the same places
        for a, b in self.pair.items():
            for ra, rb in {(x.to, y.to) for x, y in self._aligned(a, b) if not self.src.target(x) and not self.dst.target(y)}:
                uses[ra][rb] += 1
        for a, b in self.pair.items():
            found = votes.get(a, Counter())
            calls = against = data = 0
            for x, y in {(x.to, y.to) for x, y in self._aligned(a, b) if not self.src.target(x) and not self.dst.target(y)}:
                others = sum(uses[x].values()) - 1
                if uses[x][y] - 1 >= 2 and uses[x][y] - 1 == others:
                    data += 1
                elif uses[x][y] == 1 and others >= 2:
                    against += 1
            for ra, rb in self._aligned(a, b):
                ta, tb = self.src.target(ra), self.dst.target(rb)
                if ta and tb and ta != a:
                    if self.pair.get(ta) == tb:
                        calls += 1
                    elif ta in self.pair or tb in self.back:
                        against += 1
            i, j = self.src.place[a], self.dst.place[b]
            fa, fb = self.src.modules[a[0]], self.dst.modules[b[0]]
            near = sum(0 <= i + s < len(fa) and 0 <= j + s < len(fb) and self.pair.get(fa[i + s].key) == fb[j + s].key
                       for s in (1, -1))
            out[a] = Match(b, self.how[a], found[b], against + sum(found.values()) - found[b], calls, data, near,
                           self.src.shapes[a] == self.dst.shapes[b])
        return out

    def data(self, addr: int) -> Counter:
        """The addresses the paired code uses where the source uses `addr` (data, not functions)."""
        found: Counter = Counter()
        for a, m in self.matches.items():
            if m.confidence == "weak":
                continue
            for ra, rb in self._aligned(a, m.dst):
                if ra.to == addr:
                    found[rb.to] += 1
        return found


# --- names --------------------------------------------------------------------------------------

def auto_name(name: str) -> bool:
    return name.startswith(("func_", "_dsd_gap", "blob_", ".L")) or bool(re.match(r"FUN_|sub_", name))


def names_file(game: str, root: Path = ROOT) -> Path:
    return root / "config" / game / "names.tsv"


def read_names(game: str, root: Path = ROOT) -> dict[Key, str]:
    out = {}
    for line in names_file(game, root).read_text(encoding="utf-8").splitlines():
        if line.strip() and not line.startswith("#"):
            module, addr, name = line.split("\t")[:3]
            out[(module, int(addr, 16))] = name
    return out


def carry(games: dict[str, Game], names: dict[str, dict[Key, str]], matchers: dict[tuple[str, str], Matcher]):
    """New names per game as {key: (name, evidence)}, and the conflicts met."""
    new: dict[str, dict[Key, tuple[str, str]]] = {g: {} for g in games}
    conflicts = []
    known = {g: dict(t) for g, t in names.items()}
    used = {g: set(t.values()) for g, t in names.items()}
    changed = True
    while changed:
        changed = False
        for (a, b), matcher in matchers.items():
            for ka, m in matcher.matches.items():
                if m.confidence != "certain":
                    continue
                for src, ks, dst, kd in ((a, ka, b, m.dst), (b, m.dst, a, ka)):
                    name = known[src].get(ks)
                    if name is None or name.startswith("blob_"):
                        continue
                    have = known[dst].get(kd)
                    if have is None and name not in used[dst]:
                        known[dst][kd] = name
                        used[dst].add(name)
                        new[dst][kd] = (name, f"same function as {src} {ks[1]:#010x} ({m.how}, {m.refs} refs, "
                                              f"{m.calls} calls, {m.data} data, {m.near} neighbours)")
                        changed = True
                    elif have != name:
                        conflicts.append((src, ks, name, dst, kd, have))
    return new, sorted(set(c for c in conflicts if c[5] is not None))


# --- the code itself, for `check` ----------------------------------------------------------------

class Code:
    """The code of a game, from build/recomp-<game>/manifest.tsv (made from the player's cartridge)."""

    def __init__(self, folder: Path):
        self.images = {}
        for line in (folder / "manifest.tsv").read_text(encoding="utf-8").splitlines():
            p = line.split("\t")
            if p[0] == "module":
                self.images[p[1]] = (int(p[2], 16), Path(p[3]).read_bytes())

    def words(self, game: Game, f: Func) -> list[int] | None:
        base, data = self.images.get(f.module, (0, b""))
        raw = data[f.addr - base:f.addr - base + f.size]
        if len(raw) != f.size:
            return None
        step = "<H" if f.mode == "thumb" else "<I"
        width = struct.calcsize(step)
        words = [struct.unpack_from(step, raw, k)[0] for k in range(0, len(raw) - width + 1, width)]
        for r in game.refs.get(f.key, ()):  # the addresses differ by nature: left out
            for k in range(r.offset // width, min(len(words), (r.offset + 4) // width)):
                words[k] = words[k] & 0xFF000000 if r.kind == "arm_call" else 0
        return words


def same_code(a: list[int], b: list[int]) -> tuple[float, bool]:
    """How much of two functions is the same, and whether they are identical. An instruction whose
    only difference is its low 12 bits (a structure offset that moved) counts as the same."""
    if len(a) != len(b) or not a:
        return 0.0, False
    return sum(x & 0xFFFFF000 == y & 0xFFFFF000 for x, y in zip(a, b)) / len(a), a == b


# --- the small functions that read or write one field of the state -------------------------------

def field_name(path: str) -> str:
    """profile.play_frames -> PlayFrames, options.b_button -> OptionsBButton."""
    parts = path.split(".")
    if parts[0] == "profile":
        parts = parts[1:]
    return "".join(word.capitalize() for part in parts for word in part.split("_"))


def accessor(words: list[int]) -> tuple[str, int, int] | None:
    """("Get" or "Set", address, bytes) of a function that is only: load an address from its literal
    pool, read or write one place next to it, return."""
    if len(words) != 4 or words[2] != 0xE12FFF1E:  # bx lr
        return None
    load_pool, access, pool = words[0], words[1], words[3]
    if load_pool & 0xFFFF0FFF != 0xE59F0004:  # ldr rN, [pc, #4]
        return None
    base = (load_pool >> 12) & 15
    if (access >> 16) & 15 != base:
        return None
    if access & 0xFF900000 == 0xE5900000:  # ldr, ldrb rD, [rN, #imm12]
        return "Get", pool + (access & 0xFFF), 1 if access & (1 << 22) else 4
    if access & 0xFF900000 == 0xE5800000:
        return "Set", pool + (access & 0xFFF), 1 if access & (1 << 22) else 4
    if access & 0xFFD000F0 in (0xE1D000B0, 0xE1C000B0, 0xE1D000D0, 0xE1D000F0):  # halfwords, signed ones
        imm = (access >> 4 & 0xF0) | (access & 15)
        size = 1 if access & 0xF0 == 0xD0 else 2
        return "Get" if access & (1 << 20) else "Set", pool + imm, size
    return None


def find_accessors(game: Game, code: "Code", layout, symbols: dict[str, int]) -> dict[Key, tuple[str, str]]:
    """{function: (name, evidence)} for the accessors of the fields copied from memory."""
    places = {}
    for f in layout.fields:
        if f.count != 1 or not f.confirmed or f.type not in ("u8", "u16", "u32", "i8", "i16", "i32"):
            continue
        for b in layout.blocks:
            if b.copied and b.symbol and b.at <= f.at < b.at + b.size:
                places[symbols[b.symbol] + b.offset + f.at - b.at] = (f, int(f.type[1:]) // 8)
    found = defaultdict(list)
    for f in game.funcs.values():
        if f.mode != "arm" or f.size != 16:
            continue
        base, data = code.images.get(f.module, (0, b""))
        raw = data[f.addr - base:f.addr - base + 16]
        hit = accessor(list(struct.unpack("<4I", raw))) if len(raw) == 16 else None
        if hit and hit[1] in places and hit[2] == places[hit[1]][1]:
            field = places[hit[1]][0]
            found[f"State_{hit[0]}{field_name(field.path)}"].append((f.key, f"{hit[0].lower()}s {field.path} and nothing else"))
    return {key: (name, why) for name, hits in found.items() if len(hits) == 1 for key, why in hits}


# --- commands -------------------------------------------------------------------------------------

def load(pairs) -> tuple[dict[str, Game], dict[tuple[str, str], Matcher]]:
    games = {g: Game(g) for g in dict.fromkeys(x for p in pairs for x in p)}
    return games, {(a, b): Matcher(games[a], games[b]) for a, b in pairs}


def cmd_report(_args) -> int:
    games, matchers = load(PAIRS)
    names = {g: read_names(g) for g in games}
    print("pair\tfunctions\tcertain\tlikely\tweak")
    for (a, b), m in matchers.items():
        count = Counter(x.confidence for x in m.matches.values())
        print(f"{a} -> {b}\t{len(games[a].funcs)}\t" + "\t".join(str(count[c]) for c in CONFIDENCES))
    new, conflicts = carry(games, names, matchers)
    print("\ngame\tfunctions\tnamed\tto add")
    for g, game in games.items():
        print(f"{g}\t{len(game.funcs)}\t{len(names[g])}\t{len(new[g])}")
    for c in conflicts:
        print("conflict: %s %s:%#010x is %s, %s %s:%#010x is %s" % (c[0], *c[1], c[2], c[3], *c[4], c[5]))
    return 0


def cmd_apply(args) -> int:
    games, matchers = load(PAIRS)
    names = {g: read_names(g) for g in games}
    new, conflicts = carry(games, names, matchers)
    for g, table in new.items():
        print(f"{g}: {len(table)} names added")
        if table and not args.dry_run:
            rows = [f"{m}\t{a:#010x}\t{n}\t{e}" for (m, a), (n, e) in sorted(table.items(), key=lambda r: (r[0][0], r[0][1]))]
            path = names_file(g)
            path.write_text(path.read_text(encoding="utf-8").rstrip("\n") + "\n" + "\n".join(rows) + "\n", encoding="utf-8")
    print(f"{len(conflicts)} conflicts (see report); now run tools/analyze.py --game <game> names for each")
    return 0


def cmd_explain(args) -> int:
    _, matchers = load(((args.src, args.dst),))
    matcher = next(iter(matchers.values()))
    addr = int(args.address, 16)
    found = [(k, m) for k, m in matcher.matches.items() if k[1] == addr]
    for (module, at), m in found:
        print(f"{module} {at:#010x} -> {m.dst[0]} {m.dst[1]:#010x}: {m.confidence} (found by {m.how}; refs {m.refs}, "
              f"against {m.against}, calls {m.calls}, data {m.data}, neighbours {m.near}, same shape {m.same_shape})")
    if not found:
        votes = matcher.data(addr)
        for to, n in votes.most_common():
            print(f"data {addr:#010x} -> {to:#010x}: {n} references")
        if not votes:
            print("not found")
            return 1
    return 0


def cmd_accessors(args) -> int:
    import game_layout  # it uses this module: imported here only
    for item in args.code:
        config, folder = item.split("=", 1)
        game_id = game_layout.CARTRIDGES[config][0]
        symbols = {name: at[game_id] for name, at, _ in game_layout.read_symbols()}
        found = find_accessors(Game(config), Code(Path(folder)), game_layout.read_layout(game_id), symbols)
        names = read_names(config)
        rows = [(m, a, n, e) for (m, a), (n, e) in sorted(found.items()) if (m, a) not in names and n not in names.values()]
        print(f"{config}: {len(rows)} names added")
        for m, a, n, e in rows:
            print(f"  {m} {a:#010x} {n}")
        if rows and not args.dry_run:
            path = names_file(config)
            path.write_text(path.read_text(encoding="utf-8").rstrip("\n") + "\n" +
                            "".join(f"{m}\t{a:#010x}\t{n}\t{e}\n" for m, a, n, e in rows), encoding="utf-8")
    return 0


def cmd_check(args) -> int:
    folders = dict(item.split("=", 1) for item in args.code)
    if len(folders) != 2:
        sys.exit("error: give the code of two games: --code ie1=build/recomp-ie1 --code ie2fr=build/recomp-ie2fr")
    a, b = folders
    games, matchers = load(((a, b),))
    code = {g: Code(Path(folder)) for g, folder in folders.items()}
    result: dict[str, Counter] = {c: Counter() for c in CONFIDENCES}
    worst = []
    for ka, m in matchers[(a, b)].matches.items():
        wa, wb = code[a].words(games[a], games[a].funcs[ka]), code[b].words(games[b], games[b].funcs[m.dst])
        if wa is None or wb is None:
            continue
        s, identical = same_code(wa, wb)
        kind = "identical" if identical else "same with changes" if s >= 0.8 else "different"
        result[m.confidence][kind] += 1
        if kind == "different" and m.confidence == "certain":
            worst.append((s, ka, m.dst))
    print("confidence\tidentical\tsame with changes\tdifferent")
    for c in CONFIDENCES:
        print(c + "\t" + "\t".join(str(result[c][k]) for k in ("identical", "same with changes", "different")))
    for s, ka, kb in sorted(worst)[:args.show]:
        print(f"certain but different ({s:.0%}): {a} {ka[0]}:{ka[1]:#010x} {b} {kb[0]}:{kb[1]:#010x}")
    return 0


def main(argv: list[str]) -> int:
    ap = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    sub = ap.add_subparsers(dest="command", required=True)
    sub.add_parser("report").set_defaults(run=cmd_report)
    p = sub.add_parser("apply")
    p.add_argument("--dry-run", action="store_true")
    p.set_defaults(run=cmd_apply)
    p = sub.add_parser("explain")
    p.add_argument("src")
    p.add_argument("dst")
    p.add_argument("address")
    p.set_defaults(run=cmd_explain)
    p = sub.add_parser("accessors")
    p.add_argument("--code", action="append", required=True, metavar="GAME=DIR")
    p.add_argument("--dry-run", action="store_true")
    p.set_defaults(run=cmd_accessors)
    p = sub.add_parser("check")
    p.add_argument("--code", action="append", default=[], metavar="GAME=DIR")
    p.add_argument("--show", type=int, default=20)
    p.set_defaults(run=cmd_check)
    args = ap.parse_args(argv)
    return args.run(args)


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
