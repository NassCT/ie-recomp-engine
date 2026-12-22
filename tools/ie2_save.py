#!/usr/bin/env python3
"""IE2's save file (.sav): what is in it, and a few fields changed safely (roadmap 2.3.d, docs/modding/IE2-SAVE.md).

  python3 tools/ie2_save.py info SAVE [--game build/ie2fr.pak]          # the fields as JSON
  python3 tools/ie2_save.py set SAVE OUT money=5000 item.1=20 [--game build/ie2fr.pak]
  python3 tools/ie2_save.py set SAVE OUT player.1.level=30 --game build/ie2fr.pak

The file is the cartridge's 64 KiB EEPROM: a header at 0 (CRC32 of 0x04-0x3F at 0), a summary block
at 0x40 (CRC32 of 0x44-0xBF at 0x40, what the load screen shows), then the game's data from 0xC0 to
0x7F4C (CRC32 at 0x44). `set` writes OUT (never SAVE) with the three CRCs computed again.

`set` only takes the fields seen changing the same way in a whole playthrough:
  money=N            the points the matches give and the shops take, "Motivation" in the menu (0x4D4, copied to the summary)
  friendship=N       the friendship points, "Amitié" in the menu (0x4D8)
  item.ID=N          how many of item ID (item.dat) the inventory holds, 0 to 99
  player.UID.xp=N    a player's experience (UID: unitno.dat); his level follows
  player.UID.level=N a player's level, 1 to 99; his experience becomes the level's first point
The last two need --game (the player's own package, ie2fr.pak or ie2en.pak, or .nds): a player's level is read from his
experience with his curve (unitbase.dat 0x40) in lvup_exp.dat. The summary's team level (0x55)
is computed again like the game does. --game also adds names to `info`.

The save is the player's own: keep it and the JSON to yourself.
"""

import argparse
import json
import struct
import sys
import zlib
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))

SIZE = 0x10000
MAGICS = (b"INAZUMA2_",)
# European IE2 cartridges (FR BEEF/BEBF, EN BEEP/BEBP, IT BEEI/BEBI, ES BEES/BEBS): the same layout,
# the same magic INAZUMA2_12_EU; only the game code at 0x14 differs.
GAME_CODES = (b"BEEF", b"BEBF", b"BEEP", b"BEBP", b"BEEI", b"BEBI", b"BEES", b"BEBS")

HEADER_CRC, HEADER = 0x00, (0x04, 0x40)
SUMMARY, SUMMARY_CRC, SUMMARY_RANGE = 0x40, 0x40, (0x44, 0xC0)
BODY_CRC, BODY_START = 0x44, 0xC0
DATA_SIZE = 0x4C  # u32: the bytes the game wrote from 0x40 (0x7F0C, so the data ends at 0x7F4C)

# Summary block (0x40).
S_FRAMES, S_CHAPTER, S_LEVEL, S_TEAM_COUNT, S_MEMBERS = 0x50, 0x54, 0x55, 0x56, 0x57
S_MONEY, S_USER, S_TEAM_NAME, S_AREA, S_SAVES, S_FACES = 0x58, 0x5C, 0x74, 0x85, 0x94, 0x98

# The game's data.
ITEMS, ITEM_COUNT, ITEM_MAX = 0xC0, 1024, 99  # one byte an item, by item.dat number
B_USER, B_MONEY, B_FRIENDSHIP, B_FRAMES, B_AREA, B_CHAPTER = 0x4C0, 0x4D4, 0x4D8, 0x4DC, 0x4EC, 0x50A
PLAYERS, PLAYER_SIZE, PLAYER_SLOTS = 0x13F8, 0x70, 100  # up to the team record (Team_Save, 0x0206EA80 on BEEF)
P_XP, P_UID, P_MATCHES, P_FP, P_TP, P_TECHS, P_LEVEL = 0x00, 0x04, 0x0A, 0x34, 0x36, 0x38, 0x4A
P_TECH_COUNT = 6
TEAM = 0x3FB8  # laid out like a team.pkb record: name, number, formation... then the players
T_NAME, T_LINEUP, T_LINEUP_COUNT, T_FACES = 0x00, 0x40, 16, 0x80
LABEL, PLACE, OBJECTIVE, MAP, PREVIOUS_MAP = 0x5130, 0x5170, 0x51B2, 0x5250, 0x5270

LEVEL_MAX, LEVELS = 99, 98  # lvup_exp.dat: 98 u32 a curve (the experience of levels 2 to 99)
MONEY_MAX = 999999  # the tool's limit; the game's own is not known


class SaveError(Exception):
    pass


def u8(d, o):
    return d[o]


def u16(d, o):
    return struct.unpack_from("<H", d, o)[0]


def u32(d, o):
    return struct.unpack_from("<I", d, o)[0]


def crc(d: bytes, start: int, end: int) -> int:
    return zlib.crc32(bytes(d[start:end])) & 0xFFFFFFFF


def data_end(d: bytes) -> int:
    return SUMMARY + u32(d, DATA_SIZE)


def check(d: bytes) -> dict:
    """The three CRCs: stored, computed. Raises SaveError when the file is not an IE2 save."""
    if len(d) != SIZE:
        raise SaveError(f"{len(d)} bytes: an IE2 save is {SIZE}")
    if not any(d[4:4 + len(m)] == m for m in MAGICS):
        raise SaveError("not an Inazuma Eleven 2 save (no INAZUMA2_ at 4)")
    if all(b == 0xFF for b in d[SUMMARY:BODY_START]):
        raise SaveError("no game saved in this file yet")
    end = data_end(d)
    if not BODY_START < end <= SIZE:
        raise SaveError(f"data size {end - SUMMARY:#x} out of range")
    return {"header": (u32(d, HEADER_CRC), crc(d, *HEADER)),
            "summary": (u32(d, SUMMARY_CRC), crc(d, *SUMMARY_RANGE)),
            "data": (u32(d, BODY_CRC), crc(d, BODY_START, end))}


def fix_crcs(d: bytearray) -> None:
    """Data first: its CRC is inside the summary, whose CRC is computed after."""
    struct.pack_into("<I", d, BODY_CRC, crc(d, BODY_START, data_end(d)))
    struct.pack_into("<I", d, SUMMARY_CRC, crc(d, *SUMMARY_RANGE))
    struct.pack_into("<I", d, HEADER_CRC, crc(d, *HEADER))


def text(b: bytes, game_letters: bool = False) -> str:
    b = bytes(b).split(b"\0")[0]
    if game_letters:
        try:
            import ie2_data  # the game's one-byte letters (config/ie2fr/charset.tsv)
            return ie2_data.decode(b)
        except Exception:
            pass
    return b.decode("cp932", "replace")


def player_slots(d: bytes):
    """(slot, offset) of the player records in use (uid not 0)."""
    for k in range(PLAYER_SLOTS):
        o = PLAYERS + k * PLAYER_SIZE
        if u16(d, o + P_UID):
            yield k, o


def find_player(d: bytes, uid: int) -> int:
    for _, o in player_slots(d):
        if u16(d, o + P_UID) == uid:
            return o
    raise SaveError(f"player {uid} (uid) is not in the save")


def lineup(d: bytes) -> list[int]:
    return list(struct.unpack_from(f"<{T_LINEUP_COUNT}H", d, TEAM + T_LINEUP))


def team_level(d: bytes) -> int:
    """The summary's level: the players of the team list, their levels' mean, halves rounded up
    (true of every save studied)."""
    levels = []
    for uid in lineup(d):
        if uid:
            levels.append(u8(d, find_player(d, uid) + P_LEVEL))
    if not levels:
        return u8(d, S_LEVEL)
    return (2 * sum(levels) + len(levels)) // (2 * len(levels))


class Game:
    """What the save needs from the game: players' curves and the experience tables, names."""

    def __init__(self, lvup_exp: bytes, unitbase: bytes, unitno: bytes, names: dict | None = None,
                 items: dict | None = None, techniques: dict | None = None):
        n = len(lvup_exp) // 4
        values = struct.unpack(f"<{n}I", lvup_exp[:n * 4])
        self.curves = [values[k:k + LEVELS] for k in range(0, n - LEVELS + 1, LEVELS)]
        self.unitbase = unitbase
        self.record = {struct.unpack_from("<H", unitno, k * 2)[0]: k for k in range(len(unitno) // 2)}
        self.names, self.items, self.techniques = names or {}, items or {}, techniques or {}

    def curve(self, uid: int) -> tuple:
        k = self.record.get(uid)
        if k is None or k * 96 + 0x40 >= len(self.unitbase):
            raise SaveError(f"player {uid}: not in unitno.dat")
        c = self.unitbase[k * 96 + 0x40]
        if not 0 < c < len(self.curves) or not any(self.curves[c]):
            raise SaveError(f"player {uid}: no experience curve {c}")
        return self.curves[c]

    def level(self, uid: int, xp: int) -> int:
        table = self.curve(uid)
        return 1 + sum(1 for need in table if xp >= need)

    def first_xp(self, uid: int, level: int) -> int:
        return 0 if level <= 1 else self.curve(uid)[level - 2]

    @classmethod
    def load(cls, image: Path) -> "Game":
        import ie2_data
        get, _ = ie2_data.read(image, None)
        unit, uids = get("unitbase.dat"), get("unitno.dat")
        names = {p["uid"]: p["name"] for p in ie2_data.players(unit, get("unitstat.dat"), uids)}
        items = {i["id"]: i["name"] for i in ie2_data.items(get("item.dat"))}
        techniques = {t["id"]: t["name"] for t in ie2_data.techniques(get("command.dat"), get("command.STR"))}
        return cls(get("lvup_exp.dat", ie2_data.COMMON), unit, uids, names, items, techniques)


def info(d: bytes, game: Game | None = None) -> dict:
    crcs = check(d)
    named = game is not None
    frames = u32(d, S_FRAMES)
    out = {"header": {"game_code": d[0x14:0x18].decode("ascii", "replace"),
                      "crc_ok": {k: a == b for k, (a, b) in crcs.items()},
                      "data_end": hex(data_end(d))},
           "summary": {"play_frames": frames, "play_time": f"{frames // 216000}:{frames // 3600 % 60:02d}",
                       "chapter": u8(d, S_CHAPTER), "level": u8(d, S_LEVEL), "team_count": u8(d, S_TEAM_COUNT),
                       "members": u8(d, S_MEMBERS), "money": u32(d, S_MONEY), "saves": u32(d, S_SAVES),
                       "area": u8(d, S_AREA), "user": text(d[S_USER:S_USER + 24]),
                       "team": text(d[S_TEAM_NAME:S_TEAM_NAME + 16]),
                       "faces": [u16(d, S_FACES + 2 * k) for k in range(4)]},
           "money": u32(d, B_MONEY), "friendship": u32(d, B_FRIENDSHIP), "play_frames": u32(d, B_FRAMES),
           "chapter": u8(d, B_CHAPTER), "area": u8(d, B_AREA),
           "place": {"map": text(d[MAP:MAP + 16]), "previous_map": text(d[PREVIOUS_MAP:PREVIOUS_MAP + 16]),
                     "label": text(d[LABEL:LABEL + 16]), "name": text(d[PLACE:PLACE + 32], True),
                     "objective": text(d[OBJECTIVE:OBJECTIVE + 64], True)}}
    inventory = []
    for k in range(ITEM_COUNT):
        if d[ITEMS + k]:
            entry = {"id": k, "count": d[ITEMS + k]}
            if named and k in game.items:
                entry["name"] = game.items[k]
            inventory.append(entry)
    out["items"] = inventory
    out["team"] = {"name": text(d[TEAM + T_NAME:TEAM + T_NAME + 32], True), "lineup": lineup(d)}
    roster = []
    for slot, o in player_slots(d):
        uid = u16(d, o + P_UID)
        p = {"slot": slot, "uid": uid, "level": u8(d, o + P_LEVEL), "xp": u32(d, o + P_XP),
             "matches": u8(d, o + P_MATCHES), "fp": u16(d, o + P_FP), "tp": u16(d, o + P_TP),
             "techniques": [t for t in struct.unpack_from(f"<{P_TECH_COUNT}H", d, o + P_TECHS) if t]}
        if named:
            p["name"] = game.names.get(uid, "")
            p["technique_names"] = [game.techniques.get(t, "") for t in p["techniques"]]
            try:
                p["level_from_xp"] = game.level(uid, p["xp"])
            except SaveError:
                pass
        roster.append(p)
    out["players"] = roster
    return out


def number(value: str, low: int, high: int, what: str) -> int:
    try:
        n = int(value, 0)
    except ValueError:
        raise SaveError(f"{what}: {value!r} is not a number") from None
    if not low <= n <= high:
        raise SaveError(f"{what}: {n} is not between {low} and {high}")
    return n


def set_xp(d: bytearray, uid: int, xp: int, game: Game) -> None:
    o = find_player(d, uid)
    level = game.level(uid, xp)
    struct.pack_into("<I", d, o + P_XP, xp)
    d[o + P_LEVEL] = level


def apply(d: bytearray, assignments: list[str], game: Game | None = None) -> list[str]:
    """Changes the fields named in `assignments` ("field=value"); returns what changed."""
    check(d)
    done = []
    for a in assignments:
        field, eq, value = a.partition("=")
        parts = field.split(".")
        if not eq:
            raise SaveError(f"{a!r}: expected field=value")
        if field in ("money", "friendship"):
            n = number(value, 0, MONEY_MAX, field)
            struct.pack_into("<I", d, B_MONEY if field == "money" else B_FRIENDSHIP, n)
            if field == "money":
                struct.pack_into("<I", d, S_MONEY, n)
        elif parts[0] == "item" and len(parts) == 2:
            k = number(parts[1], 0, ITEM_COUNT - 1, "item number")
            if game is not None and game.items and k not in game.items:
                raise SaveError(f"item {k}: no such item in item.dat")
            d[ITEMS + k] = number(value, 0, ITEM_MAX, field)
        elif parts[0] == "player" and len(parts) == 3 and parts[2] in ("xp", "level"):
            if game is None:
                raise SaveError(f"{field}: needs --game (the levels come from the game's lvup_exp.dat)")
            uid = number(parts[1], 1, 0xFFFF, "player uid")
            if parts[2] == "xp":
                set_xp(d, uid, number(value, 0, game.curve(uid)[-1], field), game)
            else:
                set_xp(d, uid, game.first_xp(uid, number(value, 1, LEVEL_MAX, field)), game)
            d[S_LEVEL] = team_level(d)
        else:
            raise SaveError(f"{field}: not a field this tool changes (money, friendship, item.ID, "
                            "player.UID.xp, player.UID.level)")
        done.append(a)
    fix_crcs(d)
    return done


def cmd_info(args) -> int:
    d = args.save.read_bytes()
    game = Game.load(args.game) if args.game else None
    print(json.dumps(info(d, game), ensure_ascii=False, indent=1))
    return 0


def cmd_set(args) -> int:
    if args.out.exists() and args.out.resolve() == args.save.resolve():
        raise SaveError("OUT is the save itself: write the changes to another file")
    d = bytearray(args.save.read_bytes())
    game = Game.load(args.game) if args.game else None
    done = apply(d, args.fields, game)
    args.out.write_bytes(bytes(d))
    print(f"{args.out}: {', '.join(done)}")
    return 0


def main(argv=None) -> int:
    ap = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    sub = ap.add_subparsers(dest="cmd", required=True)
    i = sub.add_parser("info", help="the save's fields as JSON")
    i.add_argument("save", type=Path)
    i.add_argument("--game", type=Path, help="ie2fr.pak or the .nds: names, levels")
    s = sub.add_parser("set", help="change fields, write OUT with the CRCs computed again")
    s.add_argument("save", type=Path)
    s.add_argument("out", type=Path)
    s.add_argument("fields", nargs="+", metavar="field=value")
    s.add_argument("--game", type=Path, help="ie2fr.pak or the .nds (needed for player.UID.xp/level)")
    args = ap.parse_args(argv)
    try:
        return cmd_info(args) if args.cmd == "info" else cmd_set(args)
    except SaveError as e:
        print(f"error: {e}", file=sys.stderr)
        return 1


if __name__ == "__main__":
    sys.exit(main())
