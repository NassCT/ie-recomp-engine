#!/usr/bin/env python3
"""Mod authoring helper: create, extract, diff, patch and verify mods (see docs/modding/MODS.md).

Usage:
  python3 tools/mod.py new mods/my-mod --name "My mod"
  python3 tools/mod.py unpack ie2firestorm.pak build/original [--only 'data_iz/logic/*'] [--overlays]
  python3 tools/mod.py from-dump retail.nds hacked.nds mods/hack --name "Hack" [--patch]
  python3 tools/mod.py patch mods/hack ie2firestorm.pak
  python3 tools/mod.py expand mods/hack ie2firestorm.pak build/hack
  python3 tools/mod.py check mods/my-mod ie2firestorm.pak             (folder or .zip)
  python3 tools/mod.py pack mods/my-mod [my-mod.zip]

Layout of a mod: mod.ini, files/<NitroFS path> for replaced game files and
overlays/ovNNN.bin for replaced ARM9 overlays (decompressed, as loaded in RAM). Any of
those may instead be shipped as <path>.bps, a BPS patch against the retail bytes, so the
mod itself contains no game data. The data of the main program (the main menu's text) goes in
arm9.bin.bps, only as a patch: a whole arm9.bin is the game's own program, which a mod never
contains (patch turns it into arm9.bin.bps; check and pack refuse it). data.json changes rows,
texts and entries of packs, and adds up with the other mods'.

  new        empty mod skeleton with a mod.ini
  unpack     retail files (and optionally overlays or the main program) to start editing from
  from-dump  turn a modified dump with the retail ARM9 into a mod (only what differs)
  patch      replace the whole files of a mod by BPS patches
  expand     the reverse: a copy of the mod with every patch applied
  check      unknown paths, duplicates, broken patches, a whole arm9.bin, changed code
             (the game runs the same check when it loads mods: ie2 --check-mods)
  pack       the .zip the launcher installs

Wherever a retail image is expected, either the cartridge dump or the game data
package (ie2firestorm.pak) is accepted.
"""

from __future__ import annotations

import argparse
import configparser
import fnmatch
import json
import re
import sys
import tempfile
import zipfile
from collections.abc import Iterator
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))

from ntr import bps  # noqa: E402
from ntr.games import game_codes, game_of_code, language, mod_games  # noqa: E402
from ntr.pak import MAGIC, PakReader  # noqa: E402
from ntr.rom import Overlay, Rom  # noqa: E402

ROOT = Path(__file__).resolve().parent.parent
# Overlays the game decrypts at run time (copy protection): their bytes in the ROM are not
# what runs, so a mod can neither compare nor replace them (NTR_PROTECTED_OVERLAY of
# game_<game>.h). GAMES gives each game code of config/<game>/dumps.json (every version: IE2
# Tempête de Feu BEEF and Tempête de Glace BEBF, the same code; the European Firestorm BEEP and
# Blizzard BEBP, ie2en) its config folder and protected overlays.
PROTECTED = {"ie2fr": frozenset({97}), "ie2en": frozenset({97}), "ie2it": frozenset({97}), "ie2es": frozenset({97})}
GAMES = {code: (game, PROTECTED[game]) for game in PROTECTED for code in game_codes(game)}
DATA = "data.json"  # changes row by row (runtime/src/mod_data.h)
DEFAULT_GAME_CODE = "BEEF"  # the canonical version (code ranges)
PATCH = ".bps"
ARM9 = "arm9.bin"  # the main program, decompressed; in a mod, only as arm9.bin.bps
WHOLE_ARM9 = (f"is the game's own program, which a mod cannot contain: ship {ARM9}{PATCH} "
              "(tools/mod.py patch makes it)")

MOD_INI = """\
; Mod d'Inazuma Eleven (format dans docs/modding/MODS.md).
[mod]
name = {name}
version = 1.0
author = {author}
description = {description}
game = {game}
"""

_OVERLAY_NAME = re.compile(r"ov(\d{3})\.bin")
_FUNCTION_SYMBOL = re.compile(r"kind:function\(\w+,size=(0x[0-9a-f]+)\) addr:(0x[0-9a-f]+)")
_MAX_OVERLAY_GROWTH = 0x10000
_START_AREA = 0x1000  # of the main program: secure area, start code, module parameters (mod_program.cpp)


# --- reading mods and images ----------------------------------------------------------

def ini(text: str) -> dict[str, str]:
    """Key/value pairs of the [mod] section of a mod.ini ({} when there is none)."""
    cfg = configparser.RawConfigParser()
    cfg.read_string(text)
    if not cfg.has_section("mod"):
        return {}
    return dict(cfg["mod"])


def load_image(path: Path) -> Rom:
    """Open a retail image: a .nds dump as is, or a package (ie2firestorm.pak) expanded back to ROM layout.

    A package only stores some byte ranges of the cartridge; everything else reads 0xFF.
    """
    raw = path.read_bytes()
    if not raw.startswith(MAGIC):
        return Rom(raw)
    reader = PakReader(raw)
    rom = bytearray(b"\xff") * reader.rom_size
    for rom_offset, size, pak_offset in reader.ranges:
        rom[rom_offset:rom_offset + size] = raw[pak_offset:pak_offset + size]
    return Rom(bytes(rom))


def protected_overlays(game_code: str) -> frozenset[int]:
    """Copy-protected overlays of a game (none known when the game code is not in GAMES)."""
    return GAMES[game_code][1] if game_code in GAMES else frozenset()


def _overlay_symbols(game_code: str) -> Path | None:
    if game_code in GAMES:
        return ROOT / "config" / GAMES[game_code][0] / "dsd" / "arm9" / "overlays"
    return None


def code_ranges(ov: Overlay, game_code: str = DEFAULT_GAME_CODE) -> list[tuple[int, int]]:
    """Sorted [start, end) RAM ranges of the functions in an overlay (ds-decomp symbols).

    These are the function bodies the recompiler translated, literal pools and jump tables
    included, so a mod that touches them would no longer match the compiled code.
    """
    folder = _overlay_symbols(game_code)
    symbols = folder / f"ov{ov.id:03d}" / "symbols.txt" if folder else None
    return _function_ranges(symbols) if symbols else []


def _function_ranges(symbols: Path) -> list[tuple[int, int]]:
    """Sorted [start, end) of the functions of a symbols.txt (none when there is no such file)."""
    if not symbols.exists():
        return []
    ranges = []
    for line in symbols.read_text().splitlines():
        found = _FUNCTION_SYMBOL.search(line)
        if found is None:
            continue
        size, addr = int(found.group(1), 16), int(found.group(2), 16)
        ranges.append((addr, addr + size))
    ranges.sort()
    return ranges


def arm9_change(rom: Rom, retail: bytes, image: bytes) -> int | None:
    """RAM address of the first byte of the main program that a mod may not change and does: the
    start area, the functions, the addresses of functions, and what follows the program (ITCM,
    DTCM, autoload list). The game's own check is runtime/src/mod_program.cpp."""
    base = rom.header.arm9_ram
    params = rom.module_params()
    game = game_of_code(rom.header.game_code)
    ranges = [(base, base + _START_AREA)]
    if params.autoload_start:
        ranges.append((params.autoload_start, base + len(retail)))
    functions: set[int] = set()
    if game:
        config = ROOT / "config" / game
        ranges += _function_ranges(config / "dsd" / "arm9" / "symbols.txt")
        ranges += _code_blobs(config / "code_blobs.tsv", "main")
        for symbols in (config / "dsd" / "arm9").rglob("symbols.txt"):
            functions.update(start for start, _ in _function_ranges(symbols))
    changed = [at for start, end in ranges
               if (at := _first_difference(retail, image, start - base, end - base)) is not None]
    for at in range(0, len(retail) - 3, 4):
        if retail[at:at + 4] != image[at:at + 4] and int.from_bytes(retail[at:at + 4], "little") & ~1 in functions:
            changed.append(at)
            break
    return base + min(changed) if changed else None


def _code_blobs(path: Path, module: str) -> list[tuple[int, int]]:
    """The code of a module that ds-decomp takes for data (config/<game>/code_blobs.tsv)."""
    if not path.exists():
        return []
    rows = [line.split("\t") for line in path.read_text(encoding="utf-8").splitlines() if not line.startswith("#")]
    return [(int(row[1], 16), int(row[1], 16) + int(row[2], 16)) for row in rows if row[0] == module]


def _first_difference(old: bytes, new: bytes, start: int, end: int) -> int | None:
    start, end = max(start, 0), min(end, len(old))
    if start >= end or old[start:end] == new[start:end]:
        return None
    return next(at for at in range(start, end) if old[at] != new[at])


def code_change(ov: Overlay, retail: bytes, image: bytes, game_code: str = DEFAULT_GAME_CODE) -> int | None:
    """RAM address of the first byte of code that differs between retail and image.

    A shorter image is compared as if the missing tail were the retail bytes.
    """
    if len(image) < len(retail):
        image = image + retail[len(image):]
    base = ov.ram_address
    for start, end in code_ranges(ov, game_code):
        at = _first_difference(retail, image, start - base, end - base)
        if at is not None:
            return base + at
    return None


_index_cache: dict[int, tuple[Rom, dict[str, int]]] = {}


def file_ids(rom: Rom) -> dict[str, int]:
    """Map of lower-cased NitroFS path to file id (computed once per Rom object)."""
    entry = _index_cache.get(id(rom))
    if entry is None or entry[0] is not rom:
        entry = (rom, {path.lower(): fid for path, fid in rom.files()})
        _index_cache[id(rom)] = entry
    return entry[1]


def _overlay_by_name(rom: Rom, name: str) -> Overlay | None:
    found = _OVERLAY_NAME.fullmatch(name.lower())
    if found is None:
        return None
    wanted = int(found.group(1))
    return next((ov for ov in rom.overlays9() if ov.id == wanted), None)


def original(rom: Rom, rel: str) -> bytes | None:
    """Retail content replaced by a mod path ("files/<path>", "overlays/ovNNN.bin" or "arm9.bin")."""
    if rel.lower() == ARM9:
        return rom.arm9_decompressed()
    top, _, rest = rel.partition("/")
    if top == "files":
        fid = file_ids(rom).get(rest.lower())
        return rom.file_data(fid) if fid is not None else None
    ov = _overlay_by_name(rom, rest)
    if ov is None or ov.id in protected_overlays(rom.header.game_code):
        return None
    return rom.overlay_decompressed(ov)


def game_files(mod: Path) -> Iterator[tuple[str, Path]]:
    """Every file under files/ and overlays/ of a mod folder and its arm9.bin, patches included,
    as (posix path relative to the mod, path on disk)."""
    for path in sorted(mod.iterdir()):
        if path.is_file() and path.name.lower() in (ARM9, ARM9 + PATCH):
            yield path.name, path
    for top in ("files", "overlays"):
        folder = mod / top
        if not folder.is_dir():
            continue
        for path in sorted(folder.rglob("*")):
            if path.is_file():
                yield path.relative_to(mod).as_posix(), path


def _require_empty(folder: Path) -> None:
    if folder.exists() and any(folder.iterdir()):
        sys.exit(f"error: {folder} already exists and is not empty")


def _write_ini(folder: Path, name: str, author: str, description: str, game: str | None = None) -> None:
    """mod.ini; a new mod is for every version of IE2 (game = BEEF, BEBF)."""
    game = game or mod_games()
    text = MOD_INI.format(name=name, author=author, description=description, game=game)
    (folder / "mod.ini").write_text(text, encoding="utf-8")


def write(dst: Path, base: bytes, data: bytes, patch: bool):
    """Store a mod file at dst, either whole or as dst + ".bps" (a patch over base)."""
    dst.parent.mkdir(parents=True, exist_ok=True)
    if not patch:
        dst.write_bytes(data)
        return
    dst.with_name(dst.name + PATCH).write_bytes(bps.encode(base, data))


def merge_data(folder: Path, new: dict, files: dict[str, bytes], own: str) -> dict:
    """Puts what a tool made (the changes of a data.json and the files it names) in a mod that may hold other things:
    what the same tool put there before under `own` (the start of its files' names) goes, the rest stays."""
    path = folder / "data.json"
    data = json.loads(path.read_text(encoding="utf-8")) if path.exists() else {}
    (folder / "data").mkdir(parents=True, exist_ok=True)
    for pack, entries in list(data.get("packs", {}).items()):
        for key, spec in list(entries.items()):
            if any(str(spec.get(k, "")).startswith(own) for k in ("file", "patch")):
                del entries[key]
        if not entries:
            del data["packs"][pack]
    for old in (folder / "data").iterdir():
        if f"data/{old.name}".startswith(own):
            old.unlink()
    data["format"] = 2
    for table, spec in new.get("tables", {}).items():
        there = data.setdefault("tables", {}).setdefault(table, {k: v for k, v in spec.items() if k != "rows"})
        there.setdefault("rows", {}).update(spec["rows"])
    for kind in ("texts", "packs"):
        for name, entries in new.get(kind, {}).items():
            data.setdefault(kind, {}).setdefault(name, {}).update(entries)
    for name, content in files.items():
        (folder / name).write_bytes(content)
    path.write_text(json.dumps(data, ensure_ascii=False, indent=1) + "\n", encoding="utf-8")
    return data


# --- commands -------------------------------------------------------------------------

def cmd_new(args) -> int:
    folder: Path = args.dir
    _require_empty(folder)
    if "," in folder.name:
        sys.exit("error: the folder name cannot have commas")
    (folder / "files").mkdir(parents=True, exist_ok=True)
    (folder / "overlays").mkdir(exist_ok=True)
    _write_ini(folder, args.name or folder.name, args.author or "", args.description or "", mod_games(getattr(args, "game", None) or "ie2fr"))
    print(f"created {folder}: edit mod.ini, put files under files/ (same paths as in the game)")
    return 0


def cmd_unpack(args) -> int:
    rom = load_image(args.image)
    dest: Path = args.out
    patterns = args.only or []
    written = 0
    for path, fid in rom.files():
        if patterns and not any(fnmatch.fnmatch(path, p) for p in patterns):
            continue
        target = dest / "files" / path
        target.parent.mkdir(parents=True, exist_ok=True)
        target.write_bytes(rom.file_data(fid))
        written += 1
    print(f"{written} files in {dest / 'files'}")
    if args.overlays:
        ov_dir = dest / "overlays"
        ov_dir.mkdir(parents=True, exist_ok=True)
        for ov in rom.overlays9():
            if ov.id not in protected_overlays(rom.header.game_code):
                (ov_dir / f"ov{ov.id:03d}.bin").write_bytes(rom.overlay_decompressed(ov))
        print(f"overlays in {ov_dir} (only data may change, see docs/modding/MODS.md)")
    if getattr(args, "arm9", False):
        dest.mkdir(parents=True, exist_ok=True)
        (dest / ARM9).write_bytes(rom.arm9_decompressed())
        print(f"main program in {dest / ARM9} (only data may change; a mod ships it as {ARM9}{PATCH})")
    return 0


def cmd_from_dump(args) -> int:
    retail = load_image(args.retail)
    hacked = load_image(args.modified)
    if hacked.header.game_code != retail.header.game_code:
        sys.exit(f"error: {args.modified} is {hacked.header.game_code}, not {retail.header.game_code}")
    if hacked.arm9_decompressed() != retail.arm9_decompressed():
        sys.exit("error: the ARM9 of the modified dump is not the retail one; mods cannot change it")
    dest: Path = args.out
    _require_empty(dest)

    retail_ids = dict(retail.files())
    hacked_ids = dict(hacked.files())
    n_files = 0
    for path, fid in hacked_ids.items():
        base_id = retail_ids.get(path)
        if base_id is None:
            print(f"warning: {path} is not in the retail game (left out)")
            continue
        before, after = retail.file_data(base_id), hacked.file_data(fid)
        if before != after:
            write(dest / "files" / path, before, after, args.patch)
            n_files += 1
    for path in sorted(retail_ids.keys() - hacked_ids.keys()):
        print(f"warning: {path} was removed in the modified dump (the mod keeps the original)")

    retail_ovs, hacked_ovs = retail.overlays9(), hacked.overlays9()
    if len(retail_ovs) != len(hacked_ovs):
        sys.exit(f"error: the modified dump has {len(hacked_ovs)} overlays, not {len(retail_ovs)}")
    n_overlays = 0
    for ov, other in zip(retail_ovs, hacked_ovs):
        before, after = retail.overlay_decompressed(ov), hacked.overlay_decompressed(other)
        if before == after:
            continue
        if ov.id in protected_overlays(retail.header.game_code):
            print(f"note: overlay {ov.id} (copy protection) differs; it cannot be part of a mod (left out)")
            continue
        changed_at = code_change(ov, before, after, retail.header.game_code)
        if changed_at is not None:
            sys.exit(f"error: overlay {ov.id} changes code at {changed_at:#010x}; mods may only change data")
        # The game loads the whole overlay slot, so a shorter replacement is filled up
        # with the retail tail.
        full = after + before[len(after):]
        write(dest / "overlays" / f"ov{ov.id:03d}.bin", before, full, args.patch)
        n_overlays += 1

    dest.mkdir(parents=True, exist_ok=True)
    _write_ini(dest, args.name or dest.name, args.author or "",
               args.description or f"Made from {args.modified.name}", retail.header.game_code)
    print(f"{dest}: {n_files} files and {n_overlays} overlays")
    return 0


def cmd_patch(args) -> int:
    """Turn every whole file of the mod into a patch over the retail bytes.

    A whole file takes precedence over an existing patch for the same path (it is assumed
    to be the latest edit); a whole file identical to the retail one is simply dropped.
    """
    rom = load_image(args.image)
    converted = dropped = 0
    for rel, path in list(game_files(args.dir)):
        if rel.endswith(PATCH):
            continue
        base = original(rom, rel)
        if base is None:
            print(f"warning: {rel} is not part of the game (left as it is)")
            continue
        data = path.read_bytes()
        unchanged = data == base or (rel.startswith("overlays/") and base.startswith(data))
        if unchanged:
            print(f"note: {rel} is the original; removed (and its patch)")
            path.with_name(path.name + PATCH).unlink(missing_ok=True)
            dropped += 1
        else:
            write(path, base, data, True)
            converted += 1
        path.unlink()
    summary = f"{args.dir}: {converted} files turned into patches"
    if dropped:
        summary += f", {dropped} originals removed"
    print(summary)
    return 0


def cmd_expand(args) -> int:
    """Copy the mod to a new folder with every patch replaced by the whole file."""
    rom = load_image(args.image)
    dest: Path = args.out
    _require_empty(dest)
    for path in sorted(args.dir.rglob("*")):
        if not path.is_file():
            continue
        rel = path.relative_to(args.dir).as_posix()
        data = path.read_bytes()
        target = dest / rel
        if rel.endswith(PATCH) and (rel.startswith(("files/", "overlays/")) or rel.lower() == ARM9 + PATCH):
            plain = rel[:-len(PATCH)]
            target = dest / plain
            base = original(rom, plain)
            if base is None:
                sys.exit(f"error: {rel} is not part of the game")
            try:
                data = bps.apply(data, base)
            except bps.BpsError as exc:
                sys.exit(f"error: {rel}: {exc}")
        target.parent.mkdir(parents=True, exist_ok=True)
        target.write_bytes(data)
    print(f"{dest}: the mod with whole files")
    return 0


def data_problems(mod: Path, rom: Rom) -> list[str]:
    """What is wrong in a data.json: its files and those of the game it names. The game itself checks each row and
    entry (ie2 --check-mods)."""
    try:
        data = json.loads((mod / DATA).read_text(encoding="utf-8"))
        named = [(kind, path, spec) for kind in ("tables", "texts", "packs") for path, spec in data.get(kind, {}).items()]
        inside = [entry[key] for kind, _, spec in named if kind == "packs" for entry in spec.values() for key in ("file", "patch") if key in entry]
    except (OSError, ValueError, AttributeError, TypeError) as exc:
        return [f"{DATA}: {exc}"]
    known, folder = file_ids(rom), language(rom.header.game_code)
    out = []
    for kind, path, _ in named:
        for ending in (".pkh", ".pkb") if kind == "packs" else ("",):
            if path.replace("@", folder).lower() + ending not in known:
                out.append(f"{DATA}: {path}{ending} is not a file of the game")
    return out + [f"{DATA}: {name} is not in the mod" for name in inside if not (mod / name).is_file()]


def check(mod: Path, rom: Rom) -> tuple[list[str], list[str]]:
    """Validate a mod folder against the retail image: (errors, warnings)."""
    errors: list[str] = []
    warnings: list[str] = []
    if not (mod / "mod.ini").exists():
        errors.append("missing mod.ini")
    known_files = file_ids(rom)
    overlays = {ov.id: ov for ov in rom.overlays9()}
    claimed: dict[str, str] = {}  # lower-cased target -> the mod path that replaces it
    usable = 0

    for rel, path in game_files(mod):
        target = rel[:-len(PATCH)] if rel.endswith(PATCH) else rel
        key = target.lower()
        if key in claimed:
            errors.append(f"{claimed[key]} and {rel} change the same file (keep one)")
            continue
        claimed[key] = rel
        if key.rpartition("/")[2] == ARM9 and not rel.endswith(PATCH):
            errors.append(f"{rel} {WHOLE_ARM9}")
            continue

        top, _, rest = target.partition("/")
        ov: Overlay | None = None
        if key == ARM9:
            pass
        elif top == "files":
            if rest.lower() not in known_files:
                warnings.append(f"{rel} is not a file of the game (ignored)")
                continue
        else:
            found = _OVERLAY_NAME.fullmatch(rest.lower())
            if found is None:
                warnings.append(f"{rel}: expected overlays/ovNNN.bin (ignored)")
                continue
            number = int(found.group(1))
            ov = overlays.get(number)
            if ov is None or number in protected_overlays(rom.header.game_code):
                errors.append(f"{rel}: overlay {number} cannot be replaced")
                continue

        data = path.read_bytes()
        if rel.endswith(PATCH):
            try:
                data = bps.apply(data, original(rom, target))
            except bps.BpsError as exc:
                errors.append(f"{rel}: {exc}")
                continue
        if not data:
            errors.append(f"{rel} is empty")
            continue
        if key == ARM9:
            retail = rom.arm9_decompressed()
            if len(data) != len(retail):
                errors.append(f"{rel}: the main program must keep its size")
                continue
            changed_at = arm9_change(rom, retail, data)
            if changed_at is not None:
                errors.append(f"{rel} changes code at {changed_at:#010x}")
                continue
        if ov is not None:
            retail = rom.overlay_decompressed(ov)
            if len(data) > len(retail) + _MAX_OVERLAY_GROWTH:
                errors.append(f"{rel} is much larger than the original")
                continue
            changed_at = code_change(ov, retail, data, rom.header.game_code)
            if changed_at is not None:
                errors.append(f"{rel} changes code at {changed_at:#010x}")
                continue
        usable += 1

    if (mod / DATA).exists():
        errors += data_problems(mod, rom)
        usable += 1

    if usable == 0 and not errors:
        warnings.append("the mod changes nothing")
    return errors, warnings


def zip_root(extracted: Path) -> Path:
    """Folder holding mod.ini in an extracted archive: the top level, or its single
    sub-folder (the launcher accepts both)."""
    if (extracted / "mod.ini").exists():
        return extracted
    entries = list(extracted.iterdir())
    if len(entries) == 1 and entries[0].is_dir():
        return entries[0]
    return extracted


def cmd_check(args) -> int:
    rom = load_image(args.image)
    target: Path = args.dir
    if target.suffix.lower() == ".zip":
        with tempfile.TemporaryDirectory() as tmp, zipfile.ZipFile(target) as archive:
            archive.extractall(tmp)
            errors, warnings = check(zip_root(Path(tmp)), rom)
    else:
        errors, warnings = check(target, rom)
    if "," in target.name:
        errors.append("the name cannot have commas")
    for message in warnings:
        print(f"warning: {message}")
    for message in errors:
        print(f"error: {message}")
    if errors:
        print(f"{len(errors)} errors")
        return 1
    print("ok")
    return 0


def pack(mod: Path, out: Path):
    """Zip a mod for the launcher: everything inside one top folder named after the mod. A whole
    arm9.bin (the game's own program) is refused."""
    for path in sorted(mod.rglob("*")):
        if path.is_file() and path.name.lower() == ARM9:
            raise ValueError(f"{path.relative_to(mod).as_posix()} {WHOLE_ARM9}")
    with zipfile.ZipFile(out, "w", zipfile.ZIP_DEFLATED) as archive:
        for path in sorted(mod.rglob("*")):
            if path.is_file():
                archive.write(path, f"{mod.name}/{path.relative_to(mod).as_posix()}")


def cmd_pack(args) -> int:
    folder: Path = args.dir
    if not (folder / "mod.ini").exists():
        sys.exit(f"error: {folder} has no mod.ini")
    out: Path = args.out or folder.with_suffix(".zip")
    try:
        pack(folder, out)
    except ValueError as exc:
        sys.exit(f"error: {exc}")
    print(f"{out} ({out.stat().st_size} bytes): put it in the mods folder next to the game")
    return 0


# --- command line ---------------------------------------------------------------------

_IMAGE_HELP = "the game data package (ie2firestorm.pak) or the retail .nds"


def _parser() -> argparse.ArgumentParser:
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0], epilog=__doc__,
                                     formatter_class=argparse.RawDescriptionHelpFormatter)
    commands = parser.add_subparsers(dest="command", required=True)

    def command(name: str, fn, help_text: str) -> argparse.ArgumentParser:
        sub = commands.add_parser(name, help=help_text)
        sub.set_defaults(fn=fn)
        return sub

    def ini_options(sub: argparse.ArgumentParser) -> None:
        for option in ("--name", "--author", "--description"):
            sub.add_argument(option)

    sub = command("new", cmd_new, "create an empty mod folder with a mod.ini")
    sub.add_argument("dir", type=Path)
    sub.add_argument("--game", default="ie2fr",
                     help="config/<game> whose versions the mod is for: ie2fr (BEEF, BEBF, the default), "
                          "ie2en (BEEP, BEBP)")
    ini_options(sub)

    sub = command("unpack", cmd_unpack, "extract the retail files (and overlays) to edit")
    sub.add_argument("image", type=Path, help=_IMAGE_HELP)
    sub.add_argument("out", type=Path)
    sub.add_argument("--only", action="append",
                     help="NitroFS glob such as 'data_iz/logic/*' (may be repeated)")
    sub.add_argument("--overlays", action="store_true", help="also write the decompressed overlays")
    sub.add_argument("--arm9", action="store_true", help="also write the decompressed main program")

    sub = command("from-dump", cmd_from_dump, "make a mod from what a modified dump changes")
    sub.add_argument("retail", type=Path, help=_IMAGE_HELP)
    sub.add_argument("modified", type=Path)
    sub.add_argument("out", type=Path)
    ini_options(sub)
    sub.add_argument("--patch", action="store_true", help="write <path>.bps patches instead of whole files")

    sub = command("patch", cmd_patch, "replace the whole files of a mod by patches over the retail ones")
    sub.add_argument("dir", type=Path)
    sub.add_argument("image", type=Path, help=_IMAGE_HELP)

    sub = command("expand", cmd_expand, "copy a mod with its patches applied (whole files)")
    sub.add_argument("dir", type=Path)
    sub.add_argument("image", type=Path, help=_IMAGE_HELP)
    sub.add_argument("out", type=Path)

    sub = command("check", cmd_check, "report problems in a mod (folder or .zip)")
    sub.add_argument("dir", type=Path, help="the mod folder or .zip")
    sub.add_argument("image", type=Path, help=_IMAGE_HELP)

    sub = command("pack", cmd_pack, "zip a mod folder for the launcher")
    sub.add_argument("dir", type=Path)
    sub.add_argument("out", type=Path, nargs="?")
    return parser


def main() -> int:
    args = _parser().parse_args()
    return args.fn(args)


if __name__ == "__main__":
    sys.exit(main())
