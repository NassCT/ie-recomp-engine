#!/usr/bin/env python3
"""Extract a dump into build/extract-<game>/<variant> and write its layout to config/<game>/layout/<variant>.json.

Usage: python3 tools/extract.py <rom.nds> [--game ie2fr] [--out build/extract-ie2fr] [--config config/ie2fr]
                                [--no-files] [--pak build/ie2fr.pak] [--allow-unknown]

The dump is recognised by its SHA-1, looked up in <config>/dumps.json. Extracted game
data is written under --out only (a gitignored directory). The layout JSON records
addresses, sizes and hashes and nothing taken from the game itself.

When the dump is a supported one, the game data package (--pak) is written as well; the
executable runs from it, so the dump is no longer needed afterwards. The canonical (retail)
dump's goes to build/<game>.pak; another version's (IE2 Tempête de Glace, BEBF: the same
code, its own data) to build/<game>-<variant>.pak, to be placed beside the executable as
<stem>.pak (ie2blizzard.pak). Modified variants get no package.
"""

import argparse
import hashlib
import json
import os
import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))

from ntr.pak import write_pak  # noqa: E402
from ntr.rom import Rom, RomError  # noqa: E402

ROOT = Path(__file__).resolve().parent.parent
DEFAULT_GAME = "ie2fr"


def sha1(data: bytes) -> str:
    return hashlib.sha1(data, usedforsecurity=False).hexdigest()


def safe_join(root: Path, rel: str) -> Path:
    """root / rel, refusing names that would land outside root."""
    resolved = (root / rel).resolve()
    if root.resolve() not in resolved.parents:
        raise RomError(f"refusing to write outside {root}: {rel!r}")
    return resolved


def write(path: Path, data: bytes):
    path.parent.mkdir(parents=True, exist_ok=True)
    path.write_bytes(data)


def identify(rom: Rom, known: dict, allow_unknown: bool) -> str:
    """The variant name of the dump, from the list of known dumps."""
    found = (rom.header.game_code, rom.header.maker_code)
    codes = [known["game_code"]] + [d["game_code"] for d in known["dumps"] if "game_code" in d]
    if found[0] not in codes or found[1] != known["maker_code"]:
        raise RomError(f"expected {' or '.join(dict.fromkeys(codes))}/{known['maker_code']}, got {found[0]}/{found[1]}")
    digest = sha1(rom.data)
    variant = next((d["variant"] for d in known["dumps"] if d["sha1"] == digest), None)
    if variant is not None:
        return variant
    if not allow_unknown:
        raise RomError(f"unknown dump (SHA-1 {digest}); see config/<game>/dumps.json or pass --allow-unknown")
    print(f"warning: unknown dump {digest}, extracting as unknown-{digest[:8]}", file=sys.stderr)
    return f"unknown-{digest[:8]}"


def parse_args(argv: list[str]) -> argparse.Namespace:
    """Parse the command line. --game (or NTR_GAME) selects config/<game>, build/extract-<game>
    and build/<game>.pak (as tools/analyze.py and build.py do)."""
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument("rom", type=Path)
    parser.add_argument("--game", default=os.environ.get("NTR_GAME") or DEFAULT_GAME,
                        help="config/<game> (default: NTR_GAME or ie2fr); sets the defaults below")
    parser.add_argument("--out", type=Path, help="default: build/extract-<game>")
    parser.add_argument("--config", type=Path, help="default: config/<game>")
    parser.add_argument("--no-files", action="store_true", help="skip dumping the NitroFS files")
    parser.add_argument("--allow-unknown", action="store_true", help="extract dumps not listed in dumps.json")
    parser.add_argument("--pak", type=Path, help="game data package for the executable (supported dumps only); "
                                                  "default: build/<game>.pak, build/<game>-<variant>.pak for "
                                                  "another version")
    args = parser.parse_args(argv)
    if args.out is None:
        args.out = ROOT / "build" / f"extract-{args.game}"
    if args.config is None:
        args.config = ROOT / "config" / args.game
    if args.pak is None:
        args.pak = ROOT / "build" / f"{args.game}.pak"
    return args


def _hex(n: int) -> str:
    return f"{n:#x}"


def _addr(n: int) -> str:
    return f"{n:#010x}"


def _dump_autoloads(rom: Rom, arm9: bytes, out: Path) -> list[dict]:
    described = []
    for ram, size, bss, block in rom.autoloads(arm9):
        write(out / "autoload" / f"{ram:08x}.bin", block)
        described.append({"ram_address": _addr(ram), "size": _hex(size), "bss_size": _hex(bss), "sha1": sha1(block)})
    return described


def _dump_overlays(rom: Rom, out: Path) -> list[dict]:
    described = []
    for ov in rom.overlays9():
        code = rom.overlay_decompressed(ov)
        if len(code) != ov.ram_size:
            raise RomError(f"overlay {ov.id} decompressed to {len(code):#x}, table says {ov.ram_size:#x}")
        write(out / "overlays" / f"ov{ov.id:03d}.bin", code)
        described.append({
            "id": ov.id,
            "ram_address": _addr(ov.ram_address),
            "ram_size": _hex(ov.ram_size),
            "bss_size": _hex(ov.bss_size),
            "sinit_start": _addr(ov.sinit_start),
            "sinit_end": _addr(ov.sinit_end),
            "file_id": ov.file_id,
            "compressed": ov.compressed,
            "sha1": sha1(code),
        })
    return described


def _layout(rom: Rom, variant: str, arm9: bytes, autoloads: list[dict], overlays: list[dict],
            file_count: int) -> dict:
    hdr, params = rom.header, rom.module_params()
    slots: dict[str, list[int]] = {}
    for entry in overlays:
        slots.setdefault(entry["ram_address"], []).append(entry["id"])
    return {
        "variant": variant,
        "input_sha1": sha1(rom.data),
        "header": {
            "title": hdr.title, "game_code": hdr.game_code, "maker_code": hdr.maker_code,
            "unit_code": hdr.unit_code, "rom_version": hdr.rom_version, "rom_size": _hex(hdr.rom_size),
        },
        "arm9": {
            "ram_address": _addr(hdr.arm9_ram), "entry": _addr(hdr.arm9_entry),
            "rom_size": _hex(hdr.arm9_size), "decompressed_size": _hex(len(arm9)),
            "module_params_offset": _hex(params.offset),
            "autoload_list": _addr(params.autoload_list),
            "autoload_list_end": _addr(params.autoload_list_end),
            "autoload_start": _addr(params.autoload_start),
            "bss_start": _addr(params.static_bss_start),
            "bss_end": _addr(params.static_bss_end),
            "compressed_static_end": _addr(params.compressed_static_end),
            "sdk_version": _addr(params.sdk_version),
            "sha1": sha1(arm9),
            "autoloads": autoloads,
        },
        "arm7": {
            "ram_address": _addr(hdr.arm7_ram), "entry": _addr(hdr.arm7_entry),
            "size": _hex(hdr.arm7_size), "sha1": sha1(rom.arm7),
        },
        "overlay_slots": slots,
        "overlays": overlays,
        "file_count": file_count,
    }


def main() -> int:
    args = parse_args(sys.argv[1:])
    known = json.loads((args.config / "dumps.json").read_text())
    rom = Rom.load(args.rom)
    variant = identify(rom, known, args.allow_unknown)
    out = args.out / variant
    print(f"dump: {variant}")

    params = rom.module_params()
    arm9 = rom.arm9_decompressed()
    write(out / "arm9.bin", arm9)
    write(out / "arm7.bin", rom.arm7)
    print(f"arm9: {len(rom.arm9):#x} -> {len(arm9):#x} bytes, NitroSDK {params.sdk_version_str}")

    autoloads = _dump_autoloads(rom, arm9, out)
    print(f"autoloads: {', '.join(block['ram_address'] for block in autoloads)}")

    overlays = _dump_overlays(rom, out)
    print(f"overlays: {len(overlays)}")

    files = rom.files()
    if not args.no_files:
        files_root = out / "files"
        for rel, file_id in files:
            write(safe_join(files_root, rel), rom.file_data(file_id))
        print(f"files: {len(files)} -> {files_root}")

    layout = _layout(rom, variant, arm9, autoloads, overlays, len(files))
    layout_path = args.config / "layout" / f"{variant}.json"
    layout_path.parent.mkdir(parents=True, exist_ok=True)
    layout_path.write_text(json.dumps(layout, indent=2) + "\n")
    print(f"layout: {layout_path}")

    dump = next((d for d in known["dumps"] if d["variant"] == variant), {"variant": variant})
    if not dump.get("supported", variant == known["canonical"]):
        print(f"package: skipped ({variant} is not a dump the game is played from)")
        return 0
    if variant != known["canonical"] and args.pak == ROOT / "build" / f"{args.game}.pak":
        args.pak = ROOT / "build" / f"{args.game}-{variant}.pak"  # never over the canonical one
    size = write_pak(rom, layout["input_sha1"], args.pak)
    print(f"package: {args.pak} ({size / 2**20:.0f} MiB); the executable no longer needs the dump")
    return 0


if __name__ == "__main__":
    try:
        sys.exit(main())
    except RomError as e:
        print(f"error: {e}", file=sys.stderr)
        sys.exit(1)
