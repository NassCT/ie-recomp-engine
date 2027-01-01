#!/usr/bin/env python3
"""IE1's players, techniques, teams, matches, items, shops and recruitment as JSON, and back into a mod.

  python3 tools/ie1_data.py export build/ie1.pak data.json          # or the .nds (YEEF, YEEP, YEEI)
  python3 tools/ie1_data.py apply build/ie1.pak data.json mods/MyBalance
  python3 tools/ie1_data.py apply build/ie1.pak data.json mods/MyBalance --mod mods/Other  # over a mod

IE1 keeps the tables of IE2 (tools/ie2_data.py, docs/modding/IE2-DATA.md) with the same records:
unitbase.dat (96 bytes a player), unitstat.dat (80), unitno.dat, usearch.dat (56), command.dat (28) and
command.STR, cmd_cond.dat (12), team.pkb (320), gamerule.dat (72), item.dat (48), shop.dat (64) and its
names (ShopName.dat), fmt.pkb (1 568), HeadhuntData.dat and ScoutData.dat; this tool reads and writes
them with ie2_data's functions, and the JSON has the same keys. What differs (docs/modding/IE1-DATA.md):
  games.dat   in data_iz/logic/<language>/ (data_iz/logic/ in IE2)
  music       games.dat 0x12 is one byte, the sequence P<n> of the match; 0x13 another, the sequence
              SR_<nnn> played with it (0: none), both given to the sound code by ov001 (0x020FD738, its
              "P%02d" and "SR_%03d" names at 0x02039EF8 and 0x02039F3C). IE2 has 0 there in every match,
              so its u16 is the same number.
Every European cartridge works: the French (YEEF, config/ie1, tables in data_iz/logic/fr), the
English (YEEP, config/ie1en, logic/en) and the Italian (YEEI, config/ie1it, logic/it) one; the tool
picks the config by the game code of the image. The mods it write say "game = YEEF" (YEEP, YEEI): the
tables hold names, so a mod is made for one cartridge. The JSON is made from the player's own game:
keep it to yourself, share the mod (patches).
"""

import argparse
import json
import struct
import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
import hd_text  # noqa: E402
import ie2_data as d  # noqa: E402  (the tables, shared with IE2)
import mod as modtool  # noqa: E402
from ntr import bps  # noqa: E402
from ntr.games import catalog, game_codes, language, localize, mod_games  # noqa: E402

GAME = "ie1"  # the cartridge's config, set by read() from the image's game code
LOGIC, COMMON = d.LOGIC, d.COMMON
SHOP_NAMES = "ShopName.dat"
GAMES = ("ie1", "ie1en", "ie1it", "ie1es")  # the IE1 cartridges' configs


def select(code: str) -> str:
    """Point GAME and LOGIC at the cartridge of this game code; its config name."""
    global GAME, LOGIC
    game = next((g for g in GAMES if code in game_codes(g)), None)
    if game is None:
        raise SystemExit(f"error: game code {code} is not an Inazuma Eleven 1 cartridge this tool knows ({', '.join(GAMES)})")
    GAME = game
    # The cartridge's one language (Spanish uses data_iz/logic/sp via localize).
    LOGIC = localize("data_iz/logic/fr", language(code))
    return game


def letters() -> tuple[dict[int, str], dict[str, int]]:
    one = hd_text.charset(GAME)
    return one, {ch: code for code, ch in one.items()}


d.letters = letters  # decode() and encode() of ie2_data read IE1's letters (the same codes as IE2's)


def matches(games: bytes, team: bytes) -> list[dict]:
    """ie2_data.matches, with the music as IE1 reads it: P<n> from 0x12 (one byte) and, when 0x13 is set,
    the second sequence SR_<nnn> (the first match of the story: P01 with SR_001)."""
    out = d.matches(games, team)
    for m in out:
        at = m["id"] * d.MATCH_SIZE
        m["music"], second = games[at + 0x12], games[at + 0x13]
        m["music_track"] = f"P{m['music']:02d}"
        if second:
            m["music_sr"], m["music_sr_track"] = second, f"SR_{second:03d}"
    return out


def apply_matches(games: bytearray, items: list[dict], gamerule: bytes = b""):
    """ie2_data.apply_matches, with IE1's music bytes: "music" (0x12) and "music_sr" (0x13, 0: none), each
    a value some match of the game has."""
    count = len(games) // d.MATCH_SIZE
    rest = []
    for m in items:
        m = dict(m)
        for key, off in (("music", 0x12), ("music_sr", 0x13)):
            if key not in m:
                continue
            if not 0 <= m["id"] < count:
                raise SystemExit(f"error: no match {m['id']}")
            value, at = m.pop(key), m["id"] * d.MATCH_SIZE + off
            used = {games[k * d.MATCH_SIZE + off] for k in range(count) if struct.unpack_from("<H", games, k * d.MATCH_SIZE)[0]}
            if value != games[at] and value not in used | ({0} if key == "music_sr" else set()):
                raise SystemExit(f"error: match {m['id']}: {key} {value} is played by no match of the game")
            games[at] = value
        rest.append(m)
    d.apply_matches(games, rest, gamerule)


def read(image: Path, base: Path | None):
    rom = modtool.load_image(image)
    if not rom.header.game_code.startswith("YEE"):
        raise SystemExit(f"error: {image} is not Inazuma Eleven (game code {rom.header.game_code}; IE2: tools/ie2_data.py)")
    select(rom.header.game_code)

    def get(name: str, folder: str | None = None) -> bytes:
        folder = folder or LOGIC  # games.dat too: in the language's folder (IE2: data_iz/logic)
        retail = modtool.original(rom, f"files/{folder}/{name}")
        if retail is None:
            raise SystemExit(f"error: {folder}/{name} is not in {image} ({GAME}: {rom.header.game_code})")
        if base:
            whole, patch = base / "files" / folder / name, base / "files" / folder / (name + modtool.PATCH)
            if whole.exists():
                return whole.read_bytes()
            if patch.exists():
                return bps.apply(patch.read_bytes(), retail)
        return retail
    return get, rom


def export(get) -> dict:
    unit, uids = get("unitbase.dat"), get("unitno.dat")
    return {"game": GAME,
            "players": d.players(unit, get("unitstat.dat"), uids, get("usearch.dat")),
            "techniques": d.techniques(get("command.dat"), get("command.STR")),
            "partner_lists": d.partner_lists(get("cmd_cond.dat"), unit, uids),
            "teams": d.teams(get("team.pkb"), unit, uids),
            "formations": d.formations(get("fmt.pkb", COMMON)),
            "matches": matches(get("games.dat"), get("team.pkb")),
            "rules": d.rules(get("gamerule.dat")),
            "items": d.items(get("item.dat")),
            "shops": d.shops(get("shop.dat"), get(SHOP_NAMES), get("item.dat")),
            "transfer_prices": d.prices(get("HeadhuntData.dat", COMMON)),
            "search_prices": d.prices(get("ScoutData.dat", COMMON))}


def cmd_export(args) -> int:
    get, _ = read(args.image, args.mod)
    doc = export(get)
    args.out.write_text(json.dumps(doc, ensure_ascii=False, indent=1), encoding="utf-8")
    print(f"{len(doc['players'])} players, {len(doc['techniques'])} techniques, {len(doc['teams'])} teams, "
          f"{len(doc['matches'])} matches, {len(doc['items'])} items, {len(doc['shops'])} shops in {args.out}")
    return 0


def cmd_apply(args) -> int:
    get, rom = read(args.image, args.mod)
    doc = json.loads(args.json.read_text(encoding="utf-8"))
    if doc.get("game", "ie1") != GAME:
        raise SystemExit(f"error: {args.json} is made from {doc.get('game', 'ie1')}, not {GAME} (the image's cartridge)")
    unit, stat, cmd = bytearray(get("unitbase.dat")), bytearray(get("unitstat.dat")), bytearray(get("command.dat"))
    team, games = bytearray(get("team.pkb")), bytearray(get("games.dat"))
    item = bytearray(get("item.dat"))
    d.apply_items(item, doc.get("items", []))
    shop = bytearray(get("shop.dat"))
    d.apply_shops(shop, doc.get("shops", []), len(item) // d.ITEM_SIZE)
    gamerule = bytearray(get("gamerule.dat"))
    d.apply_rules(gamerule, doc.get("rules", []), hold_ends=False)
    apply_matches(games, doc.get("matches", []), gamerule)
    headhunt, scout = bytearray(get("HeadhuntData.dat", COMMON)), bytearray(get("ScoutData.dat", COMMON))
    d.apply_prices(headhunt, doc.get("transfer_prices", []), "transfer_prices")
    d.apply_prices(scout, doc.get("search_prices", []), "search_prices")
    d.apply_players(unit, stat, doc.get("players", []))
    usearch = bytearray(get("usearch.dat"))
    d.apply_search(usearch, unit, get("unitno.dat"), doc.get("players", []), get("unitbase.dat"))
    d.apply_techniques(cmd, doc.get("techniques", []))
    d.apply_teams(team, doc.get("teams", []))
    fmt = bytearray(get("fmt.pkb", COMMON))
    d.apply_formations(fmt, doc.get("formations", []))
    args.out.mkdir(parents=True, exist_ok=True)
    ini = args.out / "mod.ini"
    if not ini.exists():
        ini.write_text(f"[mod]\nname = {args.out.name}\nversion = 1.0\ndescription = Players and techniques\n"
                       f"game = {mod_games(GAME)}\n", encoding="utf-8")
    changed = []
    for name, data, folder in (("unitbase.dat", unit, LOGIC), ("unitstat.dat", stat, LOGIC), ("command.dat", cmd, LOGIC),
                               ("team.pkb", team, LOGIC), ("games.dat", games, LOGIC), ("item.dat", item, LOGIC),
                               ("shop.dat", shop, LOGIC), ("usearch.dat", usearch, LOGIC),
                               ("gamerule.dat", gamerule, LOGIC), ("HeadhuntData.dat", headhunt, COMMON),
                               ("ScoutData.dat", scout, COMMON), ("fmt.pkb", fmt, COMMON)):
        retail = modtool.original(rom, f"files/{folder}/{name}")
        dst = args.out / "files" / folder / name
        dst.with_name(name + modtool.PATCH).unlink(missing_ok=True)
        if bytes(data) != retail:
            modtool.write(dst, retail, bytes(data), patch=True)
            changed.append(name)
    print(f"{args.out}: {', '.join(changed) or 'nothing changes'}")
    return 0


def main() -> int:
    ap = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    sub = ap.add_subparsers(dest="cmd", required=True)
    e = sub.add_parser("export", help="the game's tables (or a mod's) as JSON")
    e.add_argument("image", type=Path, help="the game: ie1.pak (ie1en.pak, ie1it.pak) or the .nds")
    e.add_argument("out", type=Path)
    e.add_argument("--mod", type=Path, help="read the tables of this mod instead of the game's")
    a = sub.add_parser("apply", help="a mod (patches) from an edited JSON")
    a.add_argument("image", type=Path)
    a.add_argument("json", type=Path)
    a.add_argument("out", type=Path, help="the mod folder")
    a.add_argument("--mod", type=Path, help="start from this mod's tables")
    args = ap.parse_args()
    return cmd_export(args) if args.cmd == "export" else cmd_apply(args)


if __name__ == "__main__":
    sys.exit(main())
