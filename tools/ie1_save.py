#!/usr/bin/env python3
"""IE1's save file (.sav): read fields and edit confirmed values safely (roadmap 3.1, 4.1, docs/modding/IE1-SAVE.md).

  python3 tools/ie1_save.py info SAVE [--game build/ie1.pak]            # the fields as JSON
  python3 tools/ie1_save.py set SAVE OUT money=5000 friendship=1000 item.1=20 [--game build/ie1.pak]
  python3 tools/ie1_save.py set SAVE OUT player.1.level=30 --game build/ie1.pak
  python3 tools/ie1_save.py set SAVE OUT sound=1 b_button=1

Supports European Inazuma Eleven 1 saves (YEEF French, YEEP English, YEEI Italian; magic
INAZUMA_11_EU). Japanese saves (YEEJ) have a different layout and are rejected.

The file is the cartridge's 64 KiB EEPROM: a header at 0x00 (CRC32 of 0x04-0x3F at 0x00), a
summary block at 0x40 (CRC32 of 0x44-0xBF at 0x40), then the game's data from 0xC0 to 0x7E04
(size 0x7DC4 from 0x40 stored at 0x4C; CRC32 at 0x44). `set` verifies all CRCs first, writes OUT
(never SAVE), and recomputes the three CRCs.

`set` only changes confirmed fields verified live in-game:
  money=N            motivation / prestige points, 0 to 999999 (0x4D4, mirrored at 0x58)
  friendship=N       friendship points ("Amitié"), 0 to 999999 (0x4D8)
  item.ID=N          inventory count for item.dat ID (0 to 1023), 0 to 99 (0xC0 + ID);
                     with --game, unknown items and story/key/reserved items are refused
  player.UID.xp=N    a player's experience (UID: unitno.dat); his level and team level follow
  player.UID.level=N a player's level, 1 to 99; his experience becomes the level's first point
  sound=0|1          System > Sound: 0 (speakers) or 1 (headphones) (0x9CA)
  b_button=0|1       System > B button: 0 (run) or 1 (walk) (0x9CB)

Player XP and level edits require --game (ie1.pak, ie1en.pak, ie1it.pak, or the .nds): levels come
from data_iz/logic/lvup_exp.dat using each player's curve index at unitbase.dat + 0x40.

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
MAGIC_PREFIX = b"INAZUMA_11"
MAGIC_EU = b"INAZUMA_11_EU"
# Verified European IE1 cartridges: French (YEEF), English (YEEP), Italian (YEEI), Spanish (YEES).
# All four share identical save serialization/deserialization code and offsets.
# Japanese (YEEJ) has a different layout and is strictly refused.
GAME_CODES = (b"YEEF", b"YEEP", b"YEEI", b"YEES")

HEADER_CRC, HEADER = 0x00, (0x04, 0x40)
SUMMARY, SUMMARY_CRC, SUMMARY_RANGE = 0x40, 0x40, (0x44, 0xC0)
BODY_CRC, BODY_START = 0x44, 0xC0
DATA_SIZE = 0x4C          # u32: 0x7DC4 (0x80 summary + 0x7D44 body -> data ends at 0x7E04)
DATA_SIZE_VALUE = 0x7DC4
BODY_END = SUMMARY + DATA_SIZE_VALUE  # 0x7E04

# Summary block (0x40..0xBF).
S_FRAMES, S_CHAPTER, S_LEVEL, S_TEAM_COUNT, S_MEMBERS = 0x50, 0x54, 0x55, 0x56, 0x57
S_MONEY, S_USER, S_TEAM_NAME = 0x58, 0x5C, 0x74
S_AREA, S_FIELD_88, S_EXTRA_CRC, S_EXTRA_SIZE, S_SAVES, S_FACES = 0x85, 0x88, 0x8C, 0x90, 0x94, 0x98
EXTRA_SIZE_VALUE = 0x5210

# Body (0xC0..0x7E03).
ITEMS, ITEM_COUNT, ITEM_MAX = 0xC0, 1024, 99  # 1 byte per item.dat ID
B_USER, B_MONEY, B_FRIENDSHIP, B_FRAMES = 0x4C0, 0x4D4, 0x4D8, 0x4DC
B_FIELD_4E4, B_AREA, B_CHAPTER = 0x4E4, 0x4EC, 0x50A
B_SOUND, B_B_BUTTON = 0x9CA, 0x9CB

# Player records (0x124C..0x3E0B: 100 records of 0x70 bytes = 0x2BC0 bytes).
PLAYERS, PLAYER_SIZE, PLAYER_SLOTS = 0x124C, 0x70, 100
P_XP, P_UID, P_MATCHES, P_FP, P_TP, P_TECHS, P_LEVEL = 0x00, 0x04, 0x0A, 0x34, 0x36, 0x38, 0x4A
P_TECH_COUNT = 6

# Team record (0x3E0C..0x3E9B: 0x40 header + 16 u16 active lineup + 16 u16 second + 8 u16 extra).
TEAM = 0x3E0C
T_NAME, T_LINEUP, T_LINEUP_COUNT = 0x00, 0x40, 16  # active lineup at 0x3E4C

# Place / objective strings in body.
LABEL, PLACE, OBJECTIVE, MAP, PREVIOUS_MAP = 0x4F24, 0x4F64, 0x4FA6, 0x5044, 0x5064

LEVEL_MAX, LEVELS = 99, 98  # data_iz/logic/lvup_exp.dat: 16 curves of 98 u32 (levels 2 to 99)
MONEY_MAX = 999999          # exact game clamp (0x000F423F) for both money and friendship
LOCKED_ITEM_KINDS = ("story", "key")
SOUND_NAMES = {"speakers": 0, "headphones": 1}
B_BUTTON_NAMES = {"run": 0, "walk": 1}


class SaveError(Exception):
    pass


def u8(d, o: int) -> int:
    return d[o]


def u16(d, o: int) -> int:
    return struct.unpack_from("<H", d, o)[0]


def u32(d, o: int) -> int:
    return struct.unpack_from("<I", d, o)[0]


def crc(d: bytes | bytearray, start: int, end: int) -> int:
    return zlib.crc32(bytes(d[start:end])) & 0xFFFFFFFF


def data_end(d: bytes | bytearray) -> int:
    return SUMMARY + u32(d, DATA_SIZE)


def check(d: bytes | bytearray) -> dict[str, tuple[int, int]]:
    """Validate container & header, returning {section: (stored_crc, computed_crc)}.

    Raises SaveError if the file is not a supported European IE1 save (including YEEJ).
    """
    if len(d) != SIZE:
        raise SaveError(f"{len(d)} bytes: an IE1 save is {SIZE}")
    if bytes(d[4:4 + len(MAGIC_PREFIX)]) != MAGIC_PREFIX:
        raise SaveError("not an Inazuma Eleven 1 save (no INAZUMA_11 at 0x04)")
    code = bytes(d[0x14:0x18])
    if code == b"YEEJ":
        raise SaveError("Japanese IE1 save (YEEJ) has a different layout and is not supported")
    if bytes(d[4:4 + len(MAGIC_EU)]) != MAGIC_EU or code not in GAME_CODES:
        label = code.decode("ascii", "replace")
        supported = ", ".join(c.decode("ascii") for c in GAME_CODES)
        raise SaveError(f"unsupported IE1 cartridge {label!r} (supported: {supported})")
    if all(b == 0xFF for b in d[SUMMARY:BODY_START]):
        raise SaveError("no game saved in this file yet")
    size = u32(d, DATA_SIZE)
    if size != DATA_SIZE_VALUE:
        raise SaveError(f"unexpected IE1 data size {size:#x} (expected {DATA_SIZE_VALUE:#x})")
    end = SUMMARY + size
    crcs = {
        "header": (u32(d, HEADER_CRC), crc(d, *HEADER)),
        "summary": (u32(d, SUMMARY_CRC), crc(d, *SUMMARY_RANGE)),
        "data": (u32(d, BODY_CRC), crc(d, BODY_START, end)),
    }
    extra_crc = u32(d, S_EXTRA_CRC)
    if extra_crc != 0:
        extra_size = u32(d, S_EXTRA_SIZE)
        if extra_size == 0 or end + extra_size > SIZE:
            raise SaveError(f"extra block size {extra_size:#x} out of range")
        crcs["extra"] = (extra_crc, crc(d, end, end + extra_size))
    return crcs


def verify(d: bytes | bytearray) -> dict[str, tuple[int, int]]:
    """Like check(), but also raises SaveError if any stored CRC32 does not match."""
    crcs = check(d)
    bad = [name for name, (stored, computed) in crcs.items() if stored != computed]
    if bad:
        raise SaveError(f"invalid CRC32 checksum ({', '.join(bad)})")
    return crcs


def fix_crcs(d: bytearray) -> None:
    """Recompute the three CRCs: data first (inside summary), then summary, then header."""
    struct.pack_into("<I", d, BODY_CRC, crc(d, BODY_START, data_end(d)))
    struct.pack_into("<I", d, SUMMARY_CRC, crc(d, *SUMMARY_RANGE))
    struct.pack_into("<I", d, HEADER_CRC, crc(d, *HEADER))


def text(b: bytes | bytearray, game_letters: bool = False) -> str:
    b = bytes(b).split(b"\0")[0]
    if game_letters:
        try:
            import ie1_data  # uses config/ie1/charset.tsv
            return ie1_data.d.decode(b)
        except (ImportError, OSError, KeyError):
            return b.decode("cp932", "replace")
    return b.decode("cp932", "replace")


def player_slots(d: bytes | bytearray):
    """Yield (slot, file_offset) for every occupied player record (uid != 0)."""
    for k in range(PLAYER_SLOTS):
        o = PLAYERS + k * PLAYER_SIZE
        if u16(d, o + P_UID):
            yield k, o


def find_player(d: bytes | bytearray, uid: int) -> int:
    for _, o in player_slots(d):
        if u16(d, o + P_UID) == uid:
            return o
    raise SaveError(f"player {uid} (uid) is not in the save")


def lineup(d: bytes | bytearray) -> list[int]:
    return list(struct.unpack_from(f"<{T_LINEUP_COUNT}H", d, TEAM + T_LINEUP))


def team_level(d: bytes | bytearray) -> int:
    """Summary team level (0x55): mean of active lineup levels, halves rounded up."""
    levels = []
    for uid in lineup(d):
        if uid:
            levels.append(u8(d, find_player(d, uid) + P_LEVEL))
    if not levels:
        return u8(d, S_LEVEL)
    return (2 * sum(levels) + len(levels)) // (2 * len(levels))


def is_locked_item_kind(kind: str | int | None) -> bool:
    return kind in LOCKED_ITEM_KINDS or kind == 0


class Game:
    """Cartridge tables needed by the save tool: experience curves, names, item kinds."""

    def __init__(self, lvup_exp: bytes, unitbase: bytes, unitno: bytes,
                 names: dict[int, str] | None = None,
                 items: dict[int, str] | None = None,
                 item_kinds: dict[int, str | int] | None = None,
                 techniques: dict[int, str] | None = None):
        n = len(lvup_exp) // 4
        values = struct.unpack(f"<{n}I", lvup_exp[:n * 4])
        self.curves = [values[k:k + LEVELS] for k in range(0, n - LEVELS + 1, LEVELS)]
        self.unitbase = unitbase
        self.record = {struct.unpack_from("<H", unitno, k * 2)[0]: k for k in range(len(unitno) // 2)}
        self.names = names or {}
        self.items = items or {}
        self.item_kinds = item_kinds or {}
        self.techniques = techniques or {}

    def curve(self, uid: int) -> tuple[int, ...]:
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
        import ie1_data
        try:
            get, _ = ie1_data.read(image, None)
        except SystemExit as e:
            raise SaveError(str(e)) from None
        unit, uids = get("unitbase.dat"), get("unitno.dat")
        names = {p["uid"]: p["name"] for p in ie1_data.d.players(unit, get("unitstat.dat"), uids)}
        item_list = ie1_data.d.items(get("item.dat"))
        items = {i["id"]: i["name"] for i in item_list}
        item_kinds = {i["id"]: i["kind"] for i in item_list}
        techniques = {t["id"]: t["name"] for t in ie1_data.d.techniques(get("command.dat"), get("command.STR"))}
        return cls(get("lvup_exp.dat", ie1_data.COMMON), unit, uids, names, items, item_kinds, techniques)


def info(d: bytes | bytearray, game: Game | None = None) -> dict:
    crcs = check(d)
    named = game is not None
    frames = u32(d, S_FRAMES)
    out = {
        "header": {
            "magic": bytes(d[0x04:0x14]).split(b"\0")[0].decode("ascii", "replace"),
            "game_code": bytes(d[0x14:0x18]).decode("ascii", "replace"),
            "crc_ok": {k: a == b for k, (a, b) in crcs.items()},
            "data_size": hex(u32(d, DATA_SIZE)),
            "data_end": hex(data_end(d)),
        },
        "summary": {
            "play_frames": frames,
            "play_time": f"{frames // 216000}:{frames // 3600 % 60:02d}",
            "chapter": u8(d, S_CHAPTER),
            "level": u8(d, S_LEVEL),
            "team_count": u8(d, S_TEAM_COUNT),
            "members": u8(d, S_MEMBERS),
            "money": u32(d, S_MONEY),
            "area": u8(d, S_AREA),
            "saves": u32(d, S_SAVES),
            "user": text(d[S_USER:S_USER + 24]),
            "team": text(d[S_TEAM_NAME:S_TEAM_NAME + 16]),
            "faces": [u16(d, S_FACES + 2 * k) for k in range(4)],
        },
        "money": u32(d, B_MONEY),
        "friendship": u32(d, B_FRIENDSHIP),
        "play_frames": u32(d, B_FRAMES),
        "chapter": u8(d, B_CHAPTER),
        "area": u8(d, B_AREA),
        "settings": {
            "sound": u8(d, B_SOUND),
            "b_button": u8(d, B_B_BUTTON),
        },
        "place": {
            "map": text(d[MAP:MAP + 16]),
            "previous_map": text(d[PREVIOUS_MAP:PREVIOUS_MAP + 16]),
            "label": text(d[LABEL:LABEL + 16]),
            "name": text(d[PLACE:PLACE + 32], True),
            "objective": text(d[OBJECTIVE:OBJECTIVE + 64], True),
        },
    }
    inventory = []
    for k in range(ITEM_COUNT):
        if d[ITEMS + k]:
            entry = {"id": k, "count": d[ITEMS + k]}
            if named and k in game.items:
                entry["name"] = game.items[k]
                kind = game.item_kinds.get(k)
                if kind is not None:
                    entry["kind"] = kind
                    entry["locked"] = is_locked_item_kind(kind)
            inventory.append(entry)
    out["items"] = inventory
    out["team"] = {
        "name": text(d[TEAM + T_NAME:TEAM + T_NAME + 32], True),
        "lineup": lineup(d),
    }
    roster = []
    for slot, o in player_slots(d):
        uid = u16(d, o + P_UID)
        p = {
            "slot": slot,
            "uid": uid,
            "level": u8(d, o + P_LEVEL),
            "xp": u32(d, o + P_XP),
            "matches": u8(d, o + P_MATCHES),
            "fp": u16(d, o + P_FP),
            "tp": u16(d, o + P_TP),
            "techniques": [t for t in struct.unpack_from(f"<{P_TECH_COUNT}H", d, o + P_TECHS) if t],
        }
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


def setting_value(value: str, names: dict[str, int], what: str) -> int:
    low = value.lower()
    if low in names:
        return names[low]
    return number(value, 0, 1, what)


def set_xp(d: bytearray, uid: int, xp: int, game: Game) -> None:
    o = find_player(d, uid)
    level = game.level(uid, xp)
    struct.pack_into("<I", d, o + P_XP, xp)
    d[o + P_LEVEL] = level


def apply(d: bytearray, assignments: list[str], game: Game | None = None) -> list[str]:
    """Modify confirmed fields in-place (all-or-nothing) and recompute all three CRCs."""
    verify(d)
    work = bytearray(d)
    done = []
    for a in assignments:
        field, eq, value = a.partition("=")
        parts = field.split(".")
        if not eq:
            raise SaveError(f"{a!r}: expected field=value")
        if field in ("money", "friendship"):
            n = number(value, 0, MONEY_MAX, field)
            struct.pack_into("<I", work, B_MONEY if field == "money" else B_FRIENDSHIP, n)
            if field == "money":
                struct.pack_into("<I", work, S_MONEY, n)
        elif field == "sound":
            work[B_SOUND] = setting_value(value, SOUND_NAMES, field)
        elif field == "b_button":
            work[B_B_BUTTON] = setting_value(value, B_BUTTON_NAMES, field)
        elif parts[0] == "item" and len(parts) == 2:
            k = number(parts[1], 0, ITEM_COUNT - 1, "item number")
            if game is not None and game.items:
                if k not in game.items:
                    raise SaveError(f"item {k}: no such item in item.dat")
                kind = game.item_kinds.get(k)
                if is_locked_item_kind(kind):
                    raise SaveError(f"item {k} ({game.items[k]}): {kind} item is locked")
            work[ITEMS + k] = number(value, 0, ITEM_MAX, field)
        elif parts[0] == "player" and len(parts) == 3 and parts[2] in ("xp", "level"):
            if game is None:
                raise SaveError(f"{field}: needs --game (levels come from the game's lvup_exp.dat)")
            uid = number(parts[1], 1, 0xFFFF, "player uid")
            if parts[2] == "xp":
                set_xp(work, uid, number(value, 0, game.curve(uid)[-1], field), game)
            else:
                set_xp(work, uid, game.first_xp(uid, number(value, 1, LEVEL_MAX, field)), game)
            work[S_LEVEL] = team_level(work)
        else:
            raise SaveError(
                f"{field}: not a field this tool changes "
                "(money, friendship, item.ID, player.UID.xp, player.UID.level, sound, b_button)"
            )
        done.append(a)
    fix_crcs(work)
    d[:] = work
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
    i.add_argument("--game", type=Path, help="ie1.pak (ie1en.pak, ie1it.pak) or the .nds: names, levels")
    s = sub.add_parser("set", help="change confirmed fields, write OUT with the CRCs computed again")
    s.add_argument("save", type=Path)
    s.add_argument("out", type=Path)
    s.add_argument("fields", nargs="+", metavar="field=value")
    s.add_argument("--game", type=Path, help="ie1.pak (ie1en.pak, ie1it.pak) or the .nds (needed for player.UID.xp/level)")
    args = ap.parse_args(argv)
    try:
        return cmd_info(args) if args.cmd == "info" else cmd_set(args)
    except SaveError as e:
        print(f"error: {e}", file=sys.stderr)
        return 1


if __name__ == "__main__":
    sys.exit(main())
