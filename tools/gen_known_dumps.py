"""Write or check runtime/src/known_dumps_<game>.h from config/<game>/dumps.json.

  python3 tools/gen_known_dumps.py --game ie2fr
  python3 tools/gen_known_dumps.py --check
  python3 tools/gen_known_dumps.py --check --game ie2fr

The header is committed: the launcher compiles the runtime on the player's PC without
Python, from the sources in runtime/src (tools/release.py copies them). CMake picks the
header of -DNTR_GAME (runtime/src/known_dumps.h; ie2fr by default).
"""

from __future__ import annotations

import argparse
import json
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
# What the player sees of the game, besides the title (optional keys of dumps.json, with the
# neutral values of DEFAULT_IDENTITY where missing):
#   short_name  the executable's name, NTR_FILE_STEM (ie2, ie2.exe), and the stem of the
#               player's files when no dump gives one; the game's config name when missing
#   number      the big digit after "Inazuma Eleven" on the launcher's logo
#   subtitle    the line under the logo (UTF-8)
#   pak_mb      the size of the game data package, rounded, for the first-run message
#   ui_language the interface's language until the player picks one: the cartridge's, en, fr, it or ja
#               (the launcher also knows pt)
#   update_repo the GitHub owner/name whose releases the launcher's Updates page offers;
#               empty: the game has no public releases, and the page offers none
#   discord     "true" or "false": kept as NTR_DISCORD_DEFAULT, no longer read by the runtime
#               (the presence is always on since 2026-12-10; runtime/src/discord.cpp)
#   discord_app_id the Discord application whose name follows "Playing" on the profile and
#               whose icon is the picture; empty: no presence in this build
#   discord_logo   the presence's big picture (an https URL or an asset key of the application);
#               empty: the application's icon
#   discord_game_image the small picture over its corner, this game's badge; empty: none
#   discord_invite     the community server (kept for a "Discord" button; unused while the
#                      presence has a join secret, which Discord refuses next to buttons)
#   discord_download   the latest release page (same: kept, unused; not the .exe itself,
#                      which Discord flags as a dangerous download)
#
# A game may come in several versions (IE2: Tempête de Feu BEEF, Tempête de Glace BEBF): the
# same code (config/<game>/code_variants.tsv), their own data. Each dump may then give its
# version's identity, the top-level values where missing:
#   game_code   the cartridge's game code
#   stem        the name of the player's files of this version (ie2firestorm.pak,
#               ie2blizzard.pak, the .ini, the default save, the savestates, the screenshots);
#               short_name when missing. The executable keeps short_name (ie2) for every version
#   old_stem    the stem older releases gave these files (ie2, ie2glace); empty: none. The game
#               reads a file under it when the new name is missing, the launcher renames them
#   title, subtitle, discord_game_image   as above, for this version
#   ui_language the pause menu's language until the player picks one, for this version: the
#               cartridge's language when the interface has it (the catalog's ui_language
#               otherwise); the game picks it from the package it plays
#   supported   the dump is played (default: it is the canonical one)
# Every dump also says where its cartridge was sold and what it speaks, for the launcher's list
# of games (not written into the header; check_dumps() checks them):
#   region      the cartridge's market, one of REGIONS: "EUR" (Europe, the "P" game codes:
#               BEEP), "FRA" (France, "F": BEEF), "ITA" (Italy, "I"), "JPN" (Japan, "J"),
#               "USA" ("E")...
#   languages   the languages of the game's text on that cartridge, ISO 639-1 codes ("en",
#               "fr"), the one the game shows by default first
REGIONS = ("EUR", "FRA", "DEU", "ESP", "ITA", "JPN", "USA", "KOR")
# The keys of a dump that name its version (optional; the catalog's identity otherwise).
VERSION_KEYS = ("game_code", "stem", "title", "subtitle", "discord_game_image", "ui_language")
# The fields of a version in NTR_GAME_VERSIONS, in the order of ntr::GameVersion.
VERSION_FIELDS = ("game_code", "stem", "title", "subtitle", "discord_game_image", "old_stem", "ui_language")
IDENTITY_KEYS = ("short_name", "number", "subtitle", "pak_mb", "ui_language", "update_repo", "discord",
                 "discord_app_id", "discord_logo", "discord_game_image", "discord_invite", "discord_download")
DEFAULT_IDENTITY = {"short_name": "", "number": "", "subtitle": "", "pak_mb": 0,
                    "ui_language": "en", "update_repo": "",
                    "discord": "false", "discord_app_id": "",
                    "discord_logo": "", "discord_game_image": "",
                    "discord_invite": "", "discord_download": ""}


def header_path(game: str, root: Path = ROOT) -> Path:
    return root / "runtime" / "src" / f"known_dumps_{game}.h"


def discover_games(root: Path = ROOT) -> list[str]:
    return sorted(p.parent.name for p in (root / "config").glob("*/dumps.json"))


def title_of(game: str, catalog: dict) -> str:
    return catalog.get("title") or game


def identity_of(game: str, catalog: dict) -> dict:
    """The optional identity keys of dumps.json, DEFAULT_IDENTITY's values where missing (the
    short name defaults to the game's config name)."""
    identity = {k: catalog.get(k, DEFAULT_IDENTITY[k]) for k in IDENTITY_KEYS}
    identity["short_name"] = identity["short_name"] or game
    return identity


def _c_string(text: str) -> str:
    return '"' + text.replace("\\", "\\\\").replace('"', '\\"') + '"'


def is_supported(catalog: dict, dump: dict) -> bool:
    return bool(dump.get("supported", dump["variant"] == catalog["canonical"]))


def versions_of(catalog: dict, title: str, identity: dict) -> list[dict]:
    """The game's versions, one per game code, in the order of their first dump (the canonical
    version first): game_code, stem, title, subtitle, discord_game_image, old_stem. The
    canonical version takes its stem and old_stem from its dump, if given there."""
    canonical = next((d for d in catalog["dumps"] if d["variant"] == catalog.get("canonical")), {})
    own = {"game_code": catalog["game_code"], "stem": canonical.get("stem") or identity["short_name"],
           "title": title, "subtitle": identity["subtitle"],
           "discord_game_image": identity["discord_game_image"], "old_stem": canonical.get("old_stem", ""),
           "ui_language": canonical.get("ui_language") or identity["ui_language"]}
    found = {catalog["game_code"]: own}
    for d in catalog["dumps"]:
        code = d.get("game_code", catalog["game_code"])
        if code not in found:
            found[code] = {k: d.get(k, own[k]) for k in VERSION_KEYS} | {"game_code": code,
                                                                          "old_stem": d.get("old_stem", "")}
            if found[code]["stem"] == own["stem"]:
                raise ValueError(f"dumps.json: version {code} needs its own stem")
    stems = [v["stem"] for v in found.values()]
    for v in found.values():
        if v["old_stem"] and v["old_stem"] in stems:
            raise ValueError(f"dumps.json: version {v['game_code']}: old_stem {v['old_stem']} is a current stem")
    return list(found.values())


def check_dumps(catalog: dict) -> None:
    """Raise ValueError when a dump lacks its region or languages (see REGIONS)."""
    for d in catalog["dumps"]:
        if d.get("region") not in REGIONS:
            raise ValueError(f"dumps.json: {d['variant']}: region {d.get('region')!r} is not one of {REGIONS}")
        langs = d.get("languages")
        if not langs or not all(isinstance(x, str) and len(x) == 2 and x.islower() for x in langs):
            raise ValueError(f"dumps.json: {d['variant']}: languages must be a list of ISO 639-1 codes")


def render_known_dumps(catalog: dict, title: str, identity: dict | None = None) -> str:
    identity = identity or {k: catalog.get(k, DEFAULT_IDENTITY[k]) for k in IDENTITY_KEYS}
    rows = []
    for d in catalog["dumps"]:
        supported = "true" if is_supported(catalog, d) else "false"
        code = d.get("game_code", catalog["game_code"])
        rows.append(f'    {{{_c_string(d["sha1"])}, {_c_string(d["variant"])}, {supported}, {_c_string(code)}}}, \\')
    versions = []
    for v in versions_of(catalog, title, identity):
        fields = ", ".join(_c_string(v[k]) for k in VERSION_FIELDS)
        versions.append(f"    {{{fields}}}, \\")
    return "\n".join([
        "// Generated by tools/gen_known_dumps.py from config/<game>/dumps.json: do not edit.",
        "#pragma once",
        f"#define NTR_GAME_CODE {_c_string(catalog['game_code'])}",
        f"#define NTR_GAME_TITLE {_c_string(title)}",
        f"#define NTR_GAME_SHORT_NAME {_c_string(identity['short_name'])}",
        "// The executable's name (<stem>.exe), the same for every version (NTR_GAME_VERSIONS name",
        "// the player's files).",
        f"#define NTR_FILE_STEM {_c_string(identity['short_name'])}",
        f"#define NTR_GAME_NUMBER {_c_string(identity['number'])}",
        f"#define NTR_GAME_SUBTITLE {_c_string(identity['subtitle'])}",
        f"#define NTR_GAME_PAK_MB {int(identity['pak_mb'])}",
        f"#define NTR_UI_LANGUAGE {_c_string(identity['ui_language'])}",
        f"#define NTR_UPDATE_REPO {_c_string(identity['update_repo'])}",
        f"#define NTR_DISCORD_DEFAULT {_c_string(identity['discord'])}",
        f"#define NTR_DISCORD_APP {_c_string(identity['discord_app_id'])}",
        f"#define NTR_DISCORD_LOGO {_c_string(identity['discord_logo'])}",
        "// The presence's buttons (empty: none): the community server and the download page.",
        f"#define NTR_DISCORD_INVITE {_c_string(identity['discord_invite'])}",
        f"#define NTR_DISCORD_DOWNLOAD {_c_string(identity['discord_download'])}",
        f"#define NTR_DISCORD_GAME_IMAGE {_c_string(identity['discord_game_image'])}",
        "// The dumps a package is made from (supported) or that are recognised and refused, with",
        "// their game code.",
        "#define NTR_KNOWN_DUMPS \\",
        *rows,
        "",
        "// The versions of the game (one per game code, the canonical one first): the same code,",
        "// their own data and player files. Game code, file stem, title, subtitle, Discord badge,",
        "// the stem of older releases (empty: none), the pause menu's default language.",
        "#define NTR_GAME_VERSIONS \\",
        *versions,
        "",
        "",
    ])


def check_game(game: str, root: Path = ROOT) -> str | None:
    """Return an error string if runtime/src/known_dumps_<game>.h is out of sync with dumps.json."""
    path = root / "config" / game / "dumps.json"
    if not path.is_file():
        return f"{path}: file not found"
    try:
        catalog = json.loads(path.read_text(encoding="utf-8"))
        check_dumps(catalog)
        expected = render_known_dumps(catalog, title_of(game, catalog), identity_of(game, catalog))
    except (OSError, ValueError, KeyError) as exc:
        return f"{path}: {exc}"
    out = header_path(game, root)
    if not out.is_file():
        return f"{out}: missing header (run python3 tools/gen_known_dumps.py --game {game})"
    actual = out.read_text(encoding="utf-8")
    if actual != expected:
        return f"{out}: out of date with {path} (run python3 tools/gen_known_dumps.py --game {game})"
    return None


def check_all(root: Path = ROOT, game: str | None = None) -> tuple[list[str], int]:
    """Check one game (when given) or every config/*/dumps.json and orphan known_dumps_*.h headers."""
    games = [game] if game else discover_games(root)
    errors: list[str] = []
    if not games:
        return ["no config/*/dumps.json found"], 0
    for g in games:
        err = check_game(g, root)
        if err:
            errors.append(err)
    if game is None:
        known = set(games)
        for hdr in sorted((root / "runtime" / "src").glob("known_dumps_*.h")):
            stem = hdr.stem.removeprefix("known_dumps_")
            if stem not in known:
                errors.append(f"{hdr}: no matching config/{stem}/dumps.json")
    return errors, len(games)


def main(argv: list[str], root: Path = ROOT) -> int:
    ap = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    ap.add_argument("--game", help="config/<game> (required unless --check is given)")
    ap.add_argument("--check", action="store_true",
                    help="verify generated known_dumps_<game>.h headers match dumps.json without writing")
    args = ap.parse_args(argv)
    if args.check:
        errors, checked = check_all(root=root, game=args.game)
        if errors:
            for err in errors:
                print(f"error: {err}", file=sys.stderr)
            return 1
        print(f"ok: {checked} known_dumps header(s) up to date")
        return 0
    if not args.game:
        ap.error("--game is required unless --check is given")
    path = root / "config" / args.game / "dumps.json"
    if not path.is_file():
        print(f"error: {path} not found", file=sys.stderr)
        return 2
    catalog = json.loads(path.read_text(encoding="utf-8"))
    check_dumps(catalog)
    out = header_path(args.game, root)
    out.write_text(render_known_dumps(catalog, title_of(args.game, catalog), identity_of(args.game, catalog)),
                   encoding="utf-8", newline="\n")
    print(f"wrote {out}")
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
