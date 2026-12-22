#!/usr/bin/env python3
"""Makes the tables of the game layer (runtime/game) from its .tsv files.

  python3 tools/game_layout.py gen      # writes runtime/game/layout_tables.h, address_tables.h,
                                        # letters.h and objects/
  python3 tools/game_layout.py check    # fails when a table does not match its source (CI)
  python3 tools/game_layout.py share    # how much of a save is understood

layout/<game>.tsv says what is in the save of a game and where the same bytes live in memory;
symbols.tsv gives the few objects those places are counted from, on one cartridge per game. The
other cartridges are found by comparing code: tools/carry_names.py pairs the functions, and the
functions that use an object on one cartridge give its address on the other. Every reference must
agree. Two places of the cartridge's own code that hold the address go in the table with it: the
engine reads them at start-up, so a wrong table is reported instead of writing over something else.

Reads only the committed configs and tables, never game data.
"""

from __future__ import annotations

import argparse
import sys
from pathlib import Path
from typing import NamedTuple

sys.path.insert(0, str(Path(__file__).resolve().parent))
import carry_names  # noqa: E402

ROOT = Path(__file__).resolve().parent.parent
LAYER = ROOT / "runtime" / "game"
GAMES = ("ie1", "ie2")
SOURCE = {"ie1": "ie1", "ie2": "ie2fr"}  # the config the addresses of symbols.tsv come from
# Config -> game and game codes. YEEJ has another save (three slots) and no layout here.
CARTRIDGES = {"ie1": ("ie1", ("YEEF",)), "ie1en": ("ie1", ("YEEP",)), "ie1it": ("ie1", ("YEEI",)),
              "ie1es": ("ie1", ("YEES",)), "ie2fr": ("ie2", ("BEEF", "BEBF")), "ie2en": ("ie2", ("BEEP", "BEBP")),
              "ie2it": ("ie2", ("BEEI", "BEBI")), "ie2es": ("ie2", ("BEES", "BEBS"))}
SCALARS = {"u8": 1, "i8": 1, "u16": 2, "i16": 2, "u32": 4, "i32": 4}
DATA_END = {"ie1": 0x7E04, "ie2": 0x7F4C}
REPLAY = {"ie1": 0x5210, "ie2": 0x53A0}


class Block(NamedTuple):
    name: str
    at: int
    size: int
    symbol: str  # "" when it has no single place in memory
    offset: int
    copied: bool


class Field(NamedTuple):
    path: str
    at: int
    type: str
    count: int
    confirmed: bool

    def size(self, records: dict[str, "Record"]) -> int:
        if self.type in records:
            return records[self.type].size * self.count
        if self.type == "flags":
            return self.count // 8
        return self.count * {"text": 1, "counts": 1, "words": 4}.get(self.type, SCALARS.get(self.type, 0))


class Record(NamedTuple):
    name: str
    size: int
    fields: list[Field]


class Layout(NamedTuple):
    game: str
    blocks: list[Block]
    records: dict[str, Record]
    fields: list[Field]


class LayoutError(Exception):
    pass


def rows(path: Path):
    for n, line in enumerate(path.read_text(encoding="utf-8").splitlines(), 1):
        if line.strip() and not line.startswith("#"):
            yield n, line.split("\t")


def read_layout(game: str, path: Path | None = None) -> Layout:
    path = path or LAYER / "layout" / f"{game}.tsv"
    out = Layout(game, [], {}, [])
    for n, row in rows(path):
        try:
            if row[0] == "block":
                symbol, _, offset = row[4].partition("+")
                out.blocks.append(Block(row[1], int(row[2], 16), int(row[3], 16), "" if symbol == "-" else symbol,
                                        int(offset, 16) if offset else 0, row[5] == "copy"))
            elif row[0] == "record":
                out.records[row[1]] = Record(row[1], int(row[3], 16), [])
            elif row[0] == "field":
                if row[5] not in ("confirmed", "guessed"):
                    raise ValueError(f"status {row[5]!r}")
                owner = out.records.get(row[1].split(".")[0]) if "." in row[1] else None
                field = Field(row[1].split(".", 1)[1] if owner else row[1], int(row[2], 16), row[3], int(row[4]),
                              row[5] == "confirmed")
                (owner.fields if owner else out.fields).append(field)
            else:
                raise ValueError(f"unknown row {row[0]!r}")
        except (ValueError, IndexError) as e:
            raise LayoutError(f"{path.name}:{n}: {e}") from None
    validate(out)
    return out


def validate(layout: Layout) -> None:
    """Every field has a known type and stays inside; two fields never cover the same byte, but the
    lists that skip what is already covered (flags, counts, words)."""
    def check(fields: list[Field], size: int, where: str) -> None:
        taken: dict[int, str] = {}
        for f in fields:
            length = f.size(layout.records)
            if not length:
                raise LayoutError(f"{layout.game}: {where}{f.path}: unknown type {f.type}")
            if f.at + length > size:
                raise LayoutError(f"{layout.game}: {where}{f.path} goes past the end")
            for k in range(f.at, f.at + length):
                if k in taken and f.type not in ("flags", "counts", "words"):
                    raise LayoutError(f"{layout.game}: {where}{f.path} covers {k:#x}, already in {taken[k]}")
                taken.setdefault(k, f.path)
        if len({f.path for f in fields}) != len(fields):
            raise LayoutError(f"{layout.game}: {where} two fields have the same name")
    for r in layout.records.values():
        check(r.fields, r.size, r.name + ".")
    end = DATA_END[layout.game]
    check(layout.fields, end, "")
    at = 0
    for b in layout.blocks:
        if b.at < at:  # a few bytes between two blocks are never written by the game: 0
            raise LayoutError(f"{layout.game}: block {b.name} starts at {b.at:#x}, the one before ends at {at:#x}")
        at = b.at + b.size
    if at != end + REPLAY[layout.game]:
        raise LayoutError(f"{layout.game}: the blocks end at {at:#x}")


def read_symbols() -> list[tuple[str, dict[str, int], str]]:
    return [(r[0], {"ie1": int(r[1], 16), "ie2": int(r[2], 16)}, r[3]) for _, r in rows(LAYER / "symbols.tsv")]


# --- addresses ------------------------------------------------------------------------------------

def find_addresses() -> dict[str, dict[str, tuple[int, list[int], int]]]:
    """{config: {symbol: (address, the places in main's code that hold it, references that agree)}}"""
    symbols = read_symbols()
    games: dict[str, carry_names.Game] = {}
    out = {}
    for config, (game, _) in CARTRIDGES.items():
        source = SOURCE[game]
        for g in (source, config):
            games.setdefault(g, carry_names.Game(g))
        matcher = None if config == source else carry_names.Matcher(games[source], games[config])
        holders: dict[int, list[int]] = {}
        for (module, addr), refs in games[config].refs.items():
            if module == "main":
                for r in refs:
                    if r.kind == "load":
                        holders.setdefault(r.to, []).append(addr + r.offset)
        table = {}
        for name, at, _what in symbols:
            if matcher is None:
                address, agree = at[game], 0
            else:
                votes = matcher.data(at[game])
                if len(votes) != 1:
                    raise LayoutError(f"{config}: {name}: the code gives {dict(votes)}")
                address, agree = votes.most_common(1)[0]
            places = sorted(holders.get(address, []))
            if len(places) < 2:
                raise LayoutError(f"{config}: {name}: {len(places)} places of the code hold {address:#x}")
            table[name] = (address, [places[0], places[-1]], agree)
        out[config] = table
    return out


# --- C++ tables -----------------------------------------------------------------------------------

BANNER = "// Generated by tools/game_layout.py from %s: do not edit.\n"


def cpp_type(t: str) -> str:
    return {"u8": "U8", "u16": "U16", "u32": "U32", "i8": "I8", "i16": "I16", "i32": "I32", "flags": "Flags",
            "text": "Text", "counts": "Counts", "words": "Words"}.get(t, "Record")


def cpp_fields(name: str, fields: list[Field], layout: Layout, prefix: str) -> str:
    lines = [f"inline constexpr Field {name}[] = {{"]
    for f in fields:
        record = f"&k{prefix}Record_{f.type}" if f.type in layout.records else "nullptr"
        lines.append(f'    {{"{f.path}", {f.at:#06x}, Type::{cpp_type(f.type)}, {f.count}, {record}, '
                     f'{"true" if f.confirmed else "false"}}},')
    return "\n".join(lines + ["};"])


def layout_tables() -> str:
    symbols = [s[0] for s in read_symbols()]
    out = [BANNER % "layout/*.tsv and symbols.tsv" + "#pragma once\n", '#include "layout.h"\n', "namespace ntr::game {\n"]
    for game in GAMES:
        layout, prefix = read_layout(game), game.capitalize()
        for r in layout.records.values():
            out.append(cpp_fields(f"k{prefix}Fields_{r.name}", r.fields, layout, prefix))
            out.append(f'inline constexpr Record k{prefix}Record_{r.name} = {{"{r.name}", {r.size:#x}, '
                       f"k{prefix}Fields_{r.name}, std::size(k{prefix}Fields_{r.name})}};\n")
        out.append(cpp_fields(f"k{prefix}Fields", layout.fields, layout, prefix))
        out.append(f"inline constexpr Block k{prefix}Blocks[] = {{")
        for b in layout.blocks:
            symbol = f"Symbol::{b.symbol}" if b.symbol else "Symbol::none"
            if b.symbol and b.symbol not in symbols:
                raise LayoutError(f"{game}: block {b.name}: unknown symbol {b.symbol}")
            out.append(f'    {{"{b.name}", {b.at:#06x}, {b.size:#x}, {symbol}, {b.offset:#x}, '
                       f'{"true" if b.copied else "false"}}},')
        out.append("};")
        out.append(f'inline constexpr SaveLayout k{prefix}Layout = {{"{game}", {DATA_END[game]:#x}, {REPLAY[game]:#x},\n'
                   f"    k{prefix}Fields, std::size(k{prefix}Fields), k{prefix}Blocks, std::size(k{prefix}Blocks)}};\n")
    out.append("}  // namespace ntr::game")
    return "\n".join(out) + "\n"


def address_tables(found) -> str:
    symbols = read_symbols()
    out = [BANNER % "symbols.tsv and the dsd configs" + "#pragma once\n", '#include "layout_tables.h"\n',
           "namespace ntr::game {\n",
           "// Each address with two places of the cartridge's own code that hold it (Cartridge::check).",
           "inline constexpr Cartridge kCartridges[] = {"]
    for config, (game, codes) in CARTRIDGES.items():
        for code in codes:
            out.append(f'    {{"{code}", "{config}", &k{game.capitalize()}Layout, {{{{')
            for name, _, _ in symbols:
                address, places, agree = found[config][name]
                note = f"{agree} references agree" if agree else "read in the code"
                out.append(f"        {{{address:#010x}, {{{places[0]:#010x}, {places[1]:#010x}}}}},  // {name}: {note}")
            out.append("    }}},")
    return "\n".join(out + ["};", "", "}  // namespace ntr::game"]) + "\n"


def object_headers(found) -> dict[Path, str]:
    """runtime/game/objects/<config>.h: the addresses as macros, for runtime/src/game_<config>.h."""
    out = {}
    for config, (game, _) in CARTRIDGES.items():
        lines = [BANNER % "symbols.tsv and the dsd configs" + "#pragma once\n", f"#define NTR_OBJ_GAME {game[2:]}"]
        lines += [f"#define NTR_OBJ_{name.upper()} {found[config][name][0]:#010x}u" for name, _, _ in read_symbols()]
        out[LAYER / "objects" / f"{config}.h"] = "\n".join(lines) + "\n"
    return out


def place_macros(config: str) -> dict[str, int]:
    """The addresses runtime/game/places.h gives a cartridge (what a C++ file gets from it)."""
    values = {}
    for line in (LAYER / "objects" / f"{config}.h").read_text(encoding="utf-8").splitlines():
        if line.startswith("#define"):
            _, name, value = line.split()
            values[name] = int(value.rstrip("u"), 0)
    out, active = {}, True
    for line in (LAYER / "places.h").read_text(encoding="utf-8").splitlines():
        if line.startswith("#if "):
            active = values["NTR_OBJ_GAME"] == int(line.split()[-1])
        elif line.startswith("#else"):
            active = not active
        elif line.startswith("#endif"):
            active = True
        elif line.startswith("#define") and active:
            _, name, value = line.split(maxsplit=2)
            base, _, offset = value.strip("()").partition(" + ")
            out[name] = values[base] + int(offset.rstrip("u"), 16)
    return out


def letters_table() -> str:
    letters = {int(r[0], 16): r[1] for _, r in rows(ROOT / "config" / "ie1" / "charset.tsv")}
    for config in CARTRIDGES:
        if {int(r[0], 16): r[1] for _, r in rows(ROOT / "config" / config / "charset.tsv")} != letters:
            raise LayoutError(f"{config}: its charset.tsv is not ie1's")
    out = [BANNER % "config/*/charset.tsv", "// The one-byte letters of the European cartridges above ASCII (A1 to DF), in UTF-8; null: none.",
           "#pragma once\n", "namespace ntr::game {\n", "inline constexpr const char* kLetters[] = {"]
    cells = [f'"{letters[c]}"' if c in letters else "nullptr" for c in range(0xA1, 0xE0)]
    out += ["    " + ", ".join(cells[k:k + 12]) + "," for k in range(0, len(cells), 12)]
    return "\n".join(out + ["};", "", "}  // namespace ntr::game"]) + "\n"


def outputs() -> dict[Path, str]:
    found = find_addresses()
    return {LAYER / "layout_tables.h": layout_tables(), LAYER / "letters.h": letters_table(),
            LAYER / "address_tables.h": address_tables(found), **object_headers(found)}


def share(layout: Layout) -> dict[str, int]:
    """Bytes of the save (header, summary, data) by how well they are known."""
    end = DATA_END[layout.game]
    level = bytearray(end)
    for b in layout.blocks:
        for k in range(b.at, min(end, b.at + b.size)):
            level[k] = 1
    def mark(fields: list[Field], base: int) -> None:
        for f in fields:
            if f.type in layout.records:
                r = layout.records[f.type]
                for i in range(f.count):
                    mark(r.fields, base + f.at + i * r.size)
            else:
                for k in range(base + f.at, base + f.at + f.size(layout.records)):
                    level[k] = max(level[k], 3 if f.confirmed else 2)
    mark(layout.fields, 0)
    for at, size in ((0, 4), (0x40, 8), (0x8C, 4)):  # the checksums: computed again
        level[at:at + size] = b"\3" * size
    return {"total": end, "confirmed": level.count(3), "guessed": level.count(2), "origin only": level.count(1),
            "unknown": level.count(0)}


def main(argv: list[str]) -> int:
    ap = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    ap.add_argument("command", choices=("gen", "check", "share"))
    command = ap.parse_args(argv).command
    try:
        if command == "share":
            for game in GAMES:
                s = share(read_layout(game))
                print(f"{game}: " + ", ".join(f"{k} {v} ({v / s['total']:.0%})" for k, v in s.items()))
            return 0
        bad = 0
        for path, text in outputs().items():
            if command == "gen":
                path.parent.mkdir(exist_ok=True)
                path.write_text(text, encoding="utf-8")
                print(path.relative_to(ROOT))
            elif not path.exists() or path.read_text(encoding="utf-8") != text:
                print(f"error: {path.relative_to(ROOT)} is not up to date: run tools/game_layout.py gen")
                bad = 1
        return bad
    except LayoutError as e:
        print(f"error: {e}")
        return 1


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
