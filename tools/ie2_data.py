#!/usr/bin/env python3
"""IE2's players and special techniques as JSON, and back into a mod (roadmap 4.1.b, 4.1.c, 4.3.a).

  python3 tools/ie2_data.py export build/ie2fr.pak data.json        # or the .nds
  python3 tools/ie2_data.py apply build/ie2fr.pak data.json mods/MyBalance
  python3 tools/ie2_data.py apply build/ie2fr.pak data.json mods/MyBalance --mod mods/Other  # over a mod

The tables (data_iz/logic/fr/, documented in docs/modding/IE2-DATA.md):
  unitbase.dat  96 bytes a player (2 400): names, team, position, element, sex
  unitstat.dat  80 bytes a player: FP, TP and the 7 stats (start, at level 99, growth), techniques
  command.dat   28 bytes a technique (512): type, TP, power, element, players and what a partner
                must have ({"technique": id}, {"element": ...} or {"list": n}); names in command.STR
  cmd_cond.dat  12 bytes a list (64): the players a technique's partners must be taken from ({"list": n})
  unitno.dat    2 bytes a player: its number in the teams ("uid")
  team.pkb      320 bytes a team (305): name, number, formation, kit, equipment, captain, 32 places (uid, shirt number)
  ../games.dat  48 bytes a match (512): the opponent (a team number), its level, the field, the rule,
                the half it starts in, the "VS" screen, the music and the script of the match
  gamerule.dat  72 bytes a match rule (256): the length of the first half
  ../HeadhuntData.dat, ../ScoutData.dat  the level and cost of a recruit, by transfer or search by place
  item.dat      48 bytes an item (1 024): kind, what it does (a technique, how much it gives back), price
  shop.dat      64 bytes a shop (64): the items it sells (32 at most); names in shopname.dat, a line each

`export` writes what is understood of each record; the bytes not yet understood are kept from the
game by `apply`, which writes only the fields of the JSON that differ from the game, as .bps patches
in the mod (files/data_iz/logic/fr/*.dat.bps): the mod holds no game data. Names of players change
in place (32 bytes, the game's letters: config/ie2fr/charset.tsv); technique names live in
command.STR with the other texts (tools/ie2_text.py) and are read-only here.

The JSON is made from the player's own game: keep it to yourself, share the mod (patches).
"""

import argparse
import json
import struct
import unicodedata
import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
import hd_text  # noqa: E402  (the game's one-byte letters)
import mod as modtool  # noqa: E402
from ntr import bps  # noqa: E402
from ntr import letters as added_letters  # noqa: E402
from ntr.games import game_of_rom, language, localize, mod_games  # noqa: E402

LOGIC = "data_iz/logic/fr"
UNIT_SIZE, STAT_SIZE, COMMAND_SIZE, TEAM_SIZE = 96, 80, 28, 320
FORMATION_SIZE = 1568  # fmt.pkb
FORMATION_PLAYERS, FORMATION_PLAYER = 0x40, 136  # fmt.pkb: 11 blocks, a role then 16 (x, y) points
ROLES = {1: "GK", 2: "DF", 3: "MF", 4: "FW"}  # fmt.pkb, first byte of a player's block
MATCH_SIZE = 48  # games.dat
RULE_SIZE = 72  # gamerule.dat
RULE_STEP = 4  # games.dat 0x0A: the rule is gamerule.dat record 4 times the byte
NO_VS_SCREEN = 0x01  # games.dat 0x10: no "Raimon VS ..." screen before the kick-off
ITEM_SIZE = 48  # item.dat: the name in the first 32 bytes
SHOP_SIZE, SHOP_ITEMS = 64, 32  # shop.dat: 32 item numbers (u16, 0: none)
ITEM_KINDS = {1: "drink", 2: "food", 3: "meal", 11: "story", 12: "key", 14: "formation", 15: "technique manual",
              17: "tactic", 21: "shirt", 22: "boots", 23: "gloves", 24: "bracelet", 25: "pendant"}  # item.dat 0x21
COMMON = "data_iz/logic"  # the tables of every language: fmt.pkb, games.dat
TEAM_PLACES = 32  # team.pkb 0x40: 8 bytes each
NAME, SHORT = 0x00, 0x20  # unitbase: 32 bytes each
POSITIONS = {0: "", 2: "GK", 4: "DF", 6: "MF", 8: "FW"}  # unitbase 0x55, high nibble
ELEMENTS = {0: "", 1: "wind", 2: "wood", 3: "fire", 4: "earth"}
SEXES = {1: "male", 2: "female"}
TYPES = {1: "dribble (basic)", 2: "block (basic)", 3: "shoot (basic)", 4: "catch (basic)", 5: "dribble", 6: "block",
         7: "shoot", 8: "catch", 9: "skill", 20: "system"}  # command 0x00; a skill's "power" is another value
PARTNER = {0x0E: "technique", 0x0F: "element", 0x51: "list"}  # command 0x0B: what a partner must have (0x0C, u16)
COND_SIZE = 12  # cmd_cond.dat: [kind][?][1 for a list of players][?] then 4 uids (u16)
COND_COUNT = {4: 4, 5: 3, 6: 2, 7: 1}  # cmd_cond.dat byte 0: how many of the 4 uids count
NO_PARTNER = (0x17, 1)  # command 0x0B, 0x0C of most techniques of several players: no condition
STATS = ("kick", "body", "guard", "control", "speed", "guts", "stamina")  # unitstat 0x10
MOVES = 4  # unitstat 0x2C: (technique, level) pairs


def stat_total(stat: bytes, at: int) -> int:
    """The seven stats of a record added up, at level 1 or 99, whichever is more."""
    return max(sum(stat[at + 0x10 + i * 4 + level] for i in range(len(STATS))) for level in (0, 1))


def letters() -> tuple[dict[int, str], dict[str, int]]:
    one = hd_text.charset("ie2fr")
    return one, {ch: code for code, ch in one.items()}


def own_letters(text: str) -> bytes | None:
    """A text of a data.json in the cartridge's own letters, as the game itself writes it; None if it lacks one."""
    _, back = letters()
    if any(ord(ch) >= 0x80 and ch not in back for ch in text):
        return None
    return bytes(ord(ch) if ord(ch) < 0x80 else back[ch] for ch in text)


def decode(b: bytes) -> str:
    one, _ = letters()
    b = b.split(b"\0")[0]
    out, i = "", 0
    while i < len(b):
        c = b[i]
        if c < 0x80:
            out += chr(c)
        elif 0xA1 <= c <= 0xDF and c in one:
            out += one[c]
        elif i + 1 < len(b):  # two bytes: Shift-JIS
            out += added_letters.CHARS.get(c << 8 | b[i + 1]) or bytes(b[i:i + 2]).decode("cp932", "replace")
            i += 1
        i += 1
    return out


def encode(s: str, size: int) -> bytes:
    _, back = letters()
    out = bytearray()
    for ch in s:
        if ord(ch) < 0x80:
            out.append(ord(ch))
        elif ch in back:
            out.append(back[ch])
        else:
            out += ch.encode("cp932")
    if len(out) >= size:
        raise SystemExit(f"error: {s!r} is {len(out)} bytes, the field holds {size - 1}")
    return bytes(out) + bytes(size - len(out))


SEARCH_SIZE = 56  # usearch.dat: short name (16), name (24), element (0x28), uid (0x2A), position (0x2D)


def search_records(usearch: bytes, uid: int) -> list[int]:
    """Where the usearch.dat records of a player (by uid; some players have several) start."""
    return [k * SEARCH_SIZE for k in range(len(usearch) // SEARCH_SIZE)
            if uid and struct.unpack_from("<H", usearch, k * SEARCH_SIZE + 0x2A)[0] == uid]


def players(unit: bytes, stat: bytes, uids: bytes | None = None, usearch: bytes = b"") -> list[dict]:
    out = []
    for k in range(len(unit) // UNIT_SIZE):
        u = unit[k * UNIT_SIZE:(k + 1) * UNIT_SIZE]
        s = stat[k * STAT_SIZE:(k + 1) * STAT_SIZE]
        name = decode(u[NAME:NAME + 32])
        if not name or not u[0x40:].strip(b"\0"):
            continue
        p = {"id": k, "uid": struct.unpack_from("<H", uids, k * 2)[0] if uids else k, "name": name, "short": decode(u[SHORT:SHORT + 32]), "team": u[0x41],
             "position": POSITIONS.get(u[0x55] >> 4, u[0x55] >> 4), "element": ELEMENTS.get(u[0x5A], u[0x5A]),
             "sex": SEXES.get(u[0x52], u[0x52]), "number": struct.unpack_from("<H", u, 0x5E)[0]}
        fp, fp99, fpg = struct.unpack_from("<HHH", s, 0x00)
        tp, tp99, tpg = struct.unpack_from("<HHH", s, 0x08)
        p["fp"], p["tp"] = [fp, fp99, fpg], [tp, tp99, tpg]
        for i, st in enumerate(STATS):
            p[st] = list(s[0x10 + i * 4:0x13 + i * 4])
        p["techniques"] = [list(struct.unpack_from("<HH", s, 0x2C + i * 4)) for i in range(MOVES)]
        found = search_records(usearch, p["uid"]) if uids else []
        if found:
            p["nickname"] = decode(usearch[found[0]:found[0] + 16])
            p["price"] = usearch[found[0] + 0x2C]  # its line of HeadhuntData.dat and ScoutData.dat (from 1)
        out.append(p)
    return out


def techniques(cmd: bytes, strs: bytes) -> list[dict]:
    out = []
    for k in range(len(cmd) // COMMAND_SIZE):
        r = cmd[k * COMMAND_SIZE:(k + 1) * COMMAND_SIZE]
        name, desc = struct.unpack_from("<HH", r, 0x14)
        label = decode(strs[name * 32:name * 32 + 128]) if name else ""
        if not label:
            continue
        tp, power = struct.unpack_from("<HB", r, 0x04)  # 0x07 is another value
        t = {"id": k, "name": label, "type": TYPES.get(r[0], r[0]),
             "tp": tp, "power": power, "element": ELEMENTS.get(r[8], r[8]), "players": 1 + r[0x0A]}
        kind, value = r[0x0B], struct.unpack_from("<H", r, 0x0C)[0]
        if r[0x0A] and (kind, value) != NO_PARTNER:
            what = PARTNER.get(kind, f"0x{kind:02X}")
            t["partner"] = {what: ELEMENTS.get(value, value) if what == "element" else value}
        out.append(t)
    return out


def partner_lists(cond: bytes, unit: bytes, uids: bytes) -> list[dict]:
    """cmd_cond.dat: the lists of players a technique's partners must come from (command 0x0B = 0x51)."""
    record = {struct.unpack_from("<H", uids, k * 2)[0]: k for k in range(len(uids) // 2)}
    out = []
    for k in range(len(cond) // COND_SIZE):
        r = cond[k * COND_SIZE:(k + 1) * COND_SIZE]
        members = [u for u in struct.unpack_from("<4H", r, 4)[:COND_COUNT.get(r[0], 0)] if u]
        if r[2] != 1 or not members:
            continue
        names = [decode(unit[record[u] * UNIT_SIZE:record[u] * UNIT_SIZE + 32]) if u in record else "" for u in members]
        out.append({"id": k, "players": [{"uid": u, "player": n} for u, n in zip(members, names)]})
    return out


def teams(team: bytes, unit: bytes, uids: bytes) -> list[dict]:
    record = {struct.unpack_from("<H", uids, k * 2)[0]: k for k in range(len(uids) // 2)}

    def who(uid: int) -> str:
        k = record.get(uid)
        return decode(unit[k * UNIT_SIZE:k * UNIT_SIZE + 32]) if k is not None else ""
    out = []
    for k in range(len(team) // TEAM_SIZE):
        r = team[k * TEAM_SIZE:(k + 1) * TEAM_SIZE]
        name = decode(r[:32])
        if not name:
            continue
        captain = struct.unpack_from("<H", r, 0x2E)[0]
        members = []
        for i in range(TEAM_PLACES):
            uid = struct.unpack_from("<H", r, 0x40 + i * 8)[0]
            if uid:
                members.append({"uid": uid, "number": r[0x42 + i * 8], "player": who(uid)})
        out.append({"id": k, "name": name, "number": struct.unpack_from("<H", r, 0x20)[0],
                    "formation": struct.unpack_from("<H", r, 0x22)[0],
                    "kit": struct.unpack_from("<H", r, 0x26)[0],
                    "equipment": list(struct.unpack_from("<3H", r, 0x30)), "captain": captain,
                    "captain_name": who(captain), "members": members})
    return out


def matches(games: bytes, team: bytes) -> list[dict]:
    """The matches of data_iz/logic/games.dat (48 bytes each) that name an opponent: the match's number
    (0x2E) and the opponent, a team number (team.pkb 0x20; checked in the game: the first match of the
    story, record 35, against Zeus instead of "???") and the opponent's level (0x03: checked in the game, a
    friendly match at 60 instead of 6 brings the opponent's players to level 60 and 61, stats and FP/TP
    with them) and the field (0x04, u16: checked in the game, the friendly match against the Services secrets
    with 0x78, the field of record 37, is played on snow instead of grass). Checked in the game too, on that
    friendly match (record 63): the rule (0x0A, u8: gamerule.dat record 4 times the byte, exported as that
    record's number; 2 instead of 1 makes the game copy rule 8 instead of rule 4), the half the match starts
    in (0x0C, "start_half": 1, or 2 in four matches of the story; at 2 the friendly match kicks off with
    "2e mi-temps 00:00" on the top screen), the "Raimon VS ..." screen before the kick-off (shown unless bit 0
    of 0x10 is set, as in the 4 against 4 matches; set in the friendly match, the game goes from the talk
    straight to the field; bits 1, 5 and 6 change nothing there), the music (0x12, u16:
    sequence P<n> of the sound archive, P11 "Vifs comme l'éclair" for most 11-a-side matches; 18 instead of
    11 plays P18) and the script (0x14, u32: an id of data_iz/script/fr/mch.pkb and of its texts mcht.pkb,
    what is said before the kick-off; record 65's instead of its own makes Mark say record 65's line). The
    opponent filter (0x0D, "opponent_filter": true for 0, the story matches; false for 1, the friendly matches
    and encounters) is read once when the opposing team is built (ITCM 0x01FFC738): with it, the opposing players
    you already have in your team, and their other versions, are taken out of the opposing team (read in the
    code, not yet checked in the game)."""
    names = {struct.unpack_from("<H", team, k * TEAM_SIZE + 0x20)[0]: decode(team[k * TEAM_SIZE:k * TEAM_SIZE + 32])
             for k in range(len(team) // TEAM_SIZE)}
    out = []
    for k in range(len(games) // MATCH_SIZE):
        opponent, number = (struct.unpack_from("<H", games, k * MATCH_SIZE + o)[0] for o in (0, 0x2E))
        if opponent:
            music = struct.unpack_from("<H", games, k * MATCH_SIZE + 0x12)[0]
            out.append({"id": k, "number": number, "opponent": opponent, "opponent_name": names.get(opponent, ""),
                        "level": games[k * MATCH_SIZE + 3],
                        "field": struct.unpack_from("<H", games, k * MATCH_SIZE + 4)[0],
                        "rule": games[k * MATCH_SIZE + 0x0A] * RULE_STEP, "start_half": games[k * MATCH_SIZE + 0x0C],
                        "vs_screen": not games[k * MATCH_SIZE + 0x10] & NO_VS_SCREEN,
                        "opponent_filter": games[k * MATCH_SIZE + 0x0D] == 0,
                        "music": music, "music_track": f"P{music:02d}",
                        "script": struct.unpack_from("<I", games, k * MATCH_SIZE + 0x14)[0]})
    return out


# gamerule.dat 0x00-0x03: what each side must do to win, a kind and a count, the player's side (team 0) first.
# Read by the match code with 0x0206FFCC (kind: byte 2 * team) and 0x0206FFD4 (count: signed byte 2 * team + 1);
# the meaning of each kind comes from the objective texts of the 4 against 4 rules (0x20) that use it. Checked in the
# game: rule 92 ("Interceptez le ballon!", steal 1 against hold) turned round to hold against steal 99 makes a random
# match where Raimon never touches the ball end in "Défi remporté!" when time is up instead of "Défi perdu!".
OBJECTIVES = {1: "goals",  # the 11-a-side matches and the training match: the most goals at the end (count 1)
              6: "lead",   # lead by <count> goals: "Marquez 1 but en premier!", "Gagnez avec 2 buts d'écart!"
              7: "hold",   # still standing when time runs out: the other side of "Défendez le but jusqu'au bout!"
              8: "steal"}  # take the ball <count> times: "Interceptez le ballon!", the other side of "Conservez le ballon!"
OBJECTIVE_KINDS = {name: kind for kind, name in OBJECTIVES.items()}
HOLD = 7
AFTER_TIME = 0x04 | 0x08 | 0x10  # gamerule.dat 0x06: extra time (its two halves), then the shoot-out
RULE_TEXT = 0x20  # gamerule.dat: the objective's text in the 4 against 4 rules, to the end of the record


def rules(gamerule: bytes) -> list[dict]:
    """The match rules of data_iz/logic/fr/gamerule.dat (72 bytes each) that are used. A match names a
    rule (games.dat 0x0A times 4), and the game copies that record and the three after it (288 bytes, all
    zero after the first in the retail tables) to 0x020E894C. Exported: the objectives (0x00-0x03, see
    OBJECTIVES), the flags (0x06, u16: tested bit by bit by the match code, functions 0x0206FEC4 to 0x0206FFB8;
    0x23 in most 11-a-side rules, 0x73A1 in "Marquez 1 but en premier!"), the length of the first half (0x08,
    u16: 1 800 in the 11-a-side rules; checked in the game: the friendly match against the Services secrets
    uses rule 4, and at 600 its half time comes at 11:30 on the clock), 0x0A (u16, 900; not yet checked),
    0x0C, 0x0D (11 and 11, 4 and 4; not the players on the field: 9 and 7 in rule 4 leave the friendly match as
    it was; never read during an 11-a-side match, NTR_WATCH) and the objective's text (0x20)."""
    out = []
    for k in range(len(gamerule) // RULE_SIZE):
        r = gamerule[k * RULE_SIZE:(k + 1) * RULE_SIZE]
        if any(r):
            sides = [{"kind": OBJECTIVES.get(r[2 * t], r[2 * t]), "count": struct.unpack_from("<b", r, 2 * t + 1)[0]}
                     for t in (0, 1)]
            out.append({"id": k, "objectives": sides, "flags": struct.unpack_from("<H", r, 0x06)[0],
                        "first_half": struct.unpack_from("<H", r, 0x08)[0],
                        "time_0a": struct.unpack_from("<H", r, 0x0A)[0], "bytes_0c": [r[0x0C], r[0x0D]],
                        "text": decode(r[RULE_TEXT:])})
    return out


def apply_rules(gamerule: bytearray, items: list[dict], hold_ends: bool = True):
    """The first half (60 to 65 535) and the objectives: for the player's side and the opponent's, a kind of
    OBJECTIVES (or its number) and a count from 0 to 99; the text (0x20) is not changed: a mod that changes the
    objective of a 4 against 4 rule changes its text with tools/ie2_text.py. When one side only has to hold out, the
    match ends with its time, as in the game's own rules of this kind: with the flags of a story match (0x3F) it went
    on to extra time and the shoot-out, which decided it (seen in the game). `hold_ends` False (IE1) keeps the
    flags: the story of IE1 reads the score, and an 11-a-side match that ends level leaves a black screen."""
    for r in items:
        if not 0 <= r["id"] < len(gamerule) // RULE_SIZE:
            raise SystemExit(f"error: no rule {r['id']}")
        at = r["id"] * RULE_SIZE
        if "first_half" in r:
            old = struct.unpack_from("<H", gamerule, at + 0x08)[0]
            if r["first_half"] != old and not 60 <= r["first_half"] <= 0xFFFF:
                raise SystemExit(f"error: rule {r['id']}: the first half is 60 to 65 535")
            struct.pack_into("<H", gamerule, at + 0x08, r["first_half"])
        if "objectives" in r:
            if not any(gamerule[at:at + RULE_SIZE]):
                raise SystemExit(f"error: rule {r['id']} is empty: no match uses it")
            if len(r["objectives"]) != 2:
                raise SystemExit(f"error: rule {r['id']}: two objectives, the player's side then the opponent's")
            for side, o in enumerate(r["objectives"]):
                kind = OBJECTIVE_KINDS.get(o["kind"], o["kind"])
                old_kind, old_count = gamerule[at + 2 * side], struct.unpack_from("<b", gamerule, at + 2 * side + 1)[0]
                if kind not in OBJECTIVES and kind != old_kind:
                    raise SystemExit(f"error: rule {r['id']}: objective {o['kind']!r} is not one of {', '.join(OBJECTIVES.values())}")
                count = o.get("count", old_count)
                if count != old_count and not 0 <= count <= 99:
                    raise SystemExit(f"error: rule {r['id']}: an objective's count is 0 to 99")
                gamerule[at + 2 * side] = kind
                struct.pack_into("<b", gamerule, at + 2 * side + 1, count)
            if hold_ends and (gamerule[at] == HOLD) != (gamerule[at + 2] == HOLD):
                gamerule[at + 6] &= ~AFTER_TIME & 0xFF


def items(item: bytes) -> list[dict]:
    """The items of item.dat that have a name: kind (0x21), value (0x22: the technique a manual teaches,
    how much a drink or food gives back, 999 for all; an equipment's own number) and price (0x24: 25 for
    the mineral water; checked in the game: at 5, a shop sells it at 5)."""
    out = []
    for k in range(len(item) // ITEM_SIZE):
        r = item[k * ITEM_SIZE:(k + 1) * ITEM_SIZE]
        if r[0] == 0:
            continue
        kind, (value, price) = r[0x21], struct.unpack_from("<HH", r, 0x22)
        out.append({"id": k, "name": decode(r[:32]), "kind": ITEM_KINDS.get(kind, kind), "value": value, "price": price})
    return out


def apply_items(item: bytearray, edits: list[dict]):
    for it in edits:
        if not 0 <= it["id"] < len(item) // ITEM_SIZE:
            raise SystemExit(f"error: no item {it['id']}")
        r = it["id"] * ITEM_SIZE
        for field, at in (("value", 0x22), ("price", 0x24)):
            if field in it:
                if not 0 <= it[field] <= 0xFFFF:
                    raise SystemExit(f"error: item {it['id']}: {field} is 0 to 65535")
                struct.pack_into("<H", item, r + at, it[field])


def shops(shop: bytes, names: bytes, item: bytes) -> list[dict]:
    """The shops of shop.dat that sell something: their name (the same line of shopname.dat) and items."""
    lines = names.split(b"\r\n")
    out = []
    for k in range(len(shop) // SHOP_SIZE):
        ids = [i for i in struct.unpack_from(f"<{SHOP_ITEMS}H", shop, k * SHOP_SIZE) if i]
        if ids:
            out.append({"id": k, "name": decode(lines[k]) if k < len(lines) else "",
                        "items": [{"id": i, "name": decode(item[i * ITEM_SIZE:i * ITEM_SIZE + 32])} for i in ids]})
    return out


def prices(data: bytes) -> list[dict]:
    """The recruitment prices of data_iz/logic/HeadhuntData.dat (transfers, "Transfert" at the caravan) or
    ScoutData.dat (the search by place): a u16 count, then a level and a cost (u16 each) a line, numbered from 1
    as usearch.dat 0x2C (a player's "price") names them. Checked in the game: Martin Ursus (price 20) shows level 8
    and 90 friendship points in the transfer screen, line 20 of HeadhuntData.dat; Gerald Pourer (price 222),
    found by place at level 14 for 50 points, line 222 of ScoutData.dat."""
    count = struct.unpack_from("<H", data, 0)[0]
    return [{"id": k + 1, "level": struct.unpack_from("<H", data, 2 + 4 * k)[0],
             "cost": struct.unpack_from("<H", data, 4 + 4 * k)[0]} for k in range(count)]


def apply_prices(data: bytearray, edits: list[dict], name: str):
    count = struct.unpack_from("<H", data, 0)[0]
    for e in edits:
        if not 1 <= e["id"] <= count:
            raise SystemExit(f"error: {name}: no line {e['id']} (1 to {count})")
        for key, off in (("level", 2), ("cost", 4)):
            if key in e:
                if not 0 <= e[key] <= 0xFFFF:
                    raise SystemExit(f"error: {name} {e['id']}: {key} is 0 to 65 535")
                struct.pack_into("<H", data, off + 4 * (e["id"] - 1), e[key])


def apply_shops(shop: bytearray, edits: list[dict], count: int):
    for sh in edits:
        if not 0 <= sh["id"] < len(shop) // SHOP_SIZE:
            raise SystemExit(f"error: no shop {sh['id']}")
        if "items" in sh:
            ids = [i["id"] if isinstance(i, dict) else i for i in sh["items"]]
            if len(ids) > SHOP_ITEMS or not all(0 < i < count for i in ids):
                raise SystemExit(f"error: shop {sh['id']}: at most {SHOP_ITEMS} items, numbers of item.dat")
            struct.pack_into(f"<{SHOP_ITEMS}H", shop, sh["id"] * SHOP_SIZE, *ids, *[0] * (SHOP_ITEMS - len(ids)))


def apply_matches(games: bytearray, items: list[dict], gamerule: bytes = b""):
    count = len(games) // MATCH_SIZE

    def used(off: int, fmt: str) -> set[int]:  # the values of a field in the matches of the game
        return {struct.unpack_from(fmt, games, k * MATCH_SIZE + off)[0] for k in range(count)
                if struct.unpack_from("<H", games, k * MATCH_SIZE)[0]}

    def field(m: dict, key: str, off: int, fmt: str, check):
        if key not in m:
            return
        if not 0 <= m["id"] < count:
            raise SystemExit(f"error: no match {m['id']}")
        if m[key] != struct.unpack_from(fmt, games, m["id"] * MATCH_SIZE + off)[0]:
            check(m)
        struct.pack_into(fmt, games, m["id"] * MATCH_SIZE + off, m[key])

    def level(m):
        if not 1 <= m["level"] <= 99:
            raise SystemExit(f"error: match {m['id']}: the level is 1 to 99")

    def ground(m):
        if m["field"] not in {struct.unpack_from("<H", games, k * MATCH_SIZE + 4)[0] for k in range(count)} - {0}:
            raise SystemExit(f"error: match {m['id']}: field {m['field']} is used by no match of the game")

    def rule(m):
        r = m["rule"]
        if not (isinstance(r, int) and r % RULE_STEP == 0 and 0 <= r < len(gamerule) // RULE_SIZE
                and any(gamerule[r * RULE_SIZE:(r + 1) * RULE_SIZE])):
            raise SystemExit(f"error: match {m['id']}: rule {r} is no rule of gamerule.dat (a multiple of {RULE_STEP})")

    def half(m):
        if m["start_half"] not in (1, 2):
            raise SystemExit(f"error: match {m['id']}: the match starts in half 1 or 2")

    def music(m):
        if m["music"] not in used(0x12, "<H"):
            raise SystemExit(f"error: match {m['id']}: music {m['music']} is played by no match of the game")

    def script(m):
        if m["script"] not in used(0x14, "<I"):
            raise SystemExit(f"error: match {m['id']}: script {m['script']:#x} is used by no match of the game")

    for m in items:
        field(m, "opponent", 0, "<H", lambda m: None)
        field(m, "level", 3, "B", level)
        field(m, "field", 4, "<H", ground)
        if "rule" in m:
            if not 0 <= m["id"] < count:
                raise SystemExit(f"error: no match {m['id']}")
            if m["rule"] != games[m["id"] * MATCH_SIZE + 0x0A] * RULE_STEP:
                rule(m)
                games[m["id"] * MATCH_SIZE + 0x0A] = m["rule"] // RULE_STEP
        field(m, "start_half", 0x0C, "B", half)
        if "vs_screen" in m:
            if not 0 <= m["id"] < count:
                raise SystemExit(f"error: no match {m['id']}")
            if not isinstance(m["vs_screen"], bool):
                raise SystemExit(f"error: match {m['id']}: vs_screen is true or false")
            games[m["id"] * MATCH_SIZE + 0x10] &= ~NO_VS_SCREEN & 0xFF
            games[m["id"] * MATCH_SIZE + 0x10] |= 0 if m["vs_screen"] else NO_VS_SCREEN
        if "opponent_filter" in m:
            if not 0 <= m["id"] < count:
                raise SystemExit(f"error: no match {m['id']}")
            if not isinstance(m["opponent_filter"], bool):
                raise SystemExit(f"error: match {m['id']}: opponent_filter is true or false")
            games[m["id"] * MATCH_SIZE + 0x0D] = 0 if m["opponent_filter"] else 1
        field(m, "music", 0x12, "<H", music)
        field(m, "script", 0x14, "<I", script)


FORMATION_POINTS = 14  # fmt.pkb: the (x, y) points of a player's block that differ; the last 2 are the same everywhere
FIELD_SIZE = 4096  # fmt.pkb: x and y of a point, 0 to 4 095 (the goalkeeper of "4-4-2" at y 3 930 to 4 083);
POINT_RANGE = (-1024, FIELD_SIZE + 1023)  # a few points of the game are off the field (x -1 001, 4 106): a margin


def formations(fmt: bytes) -> list[dict]:
    """The formations of data_iz/logic/fmt.pkb (1 568 bytes each, numbered from 1, as team.pkb 0x22 names
    them): their names, "4-4-2" (the minigames' are in Japanese), the roles of the 11 places and each place's
    14 (x, y) points (s32, mostly 0 to 4 095; the two after them are the same in every block and not exported). Checked
    in the game: the points of formation 24 (the Empereurs noirs') moved 1 300 nearer their goal leave the last
    match of the story the same up to the kick-off, image for image, and change the play from its first
    minute, so the game places the players with them during play."""
    out = []
    for k in range(len(fmt) // FORMATION_SIZE):
        r = fmt[k * FORMATION_SIZE:(k + 1) * FORMATION_SIZE]
        raw = r[5:0x30].split(b"\0")[0]
        roles = [r[FORMATION_PLAYERS + i * FORMATION_PLAYER] for i in range(11)]
        places = [{"role": ROLES.get(roles[i], roles[i]),
                   "points": [list(struct.unpack_from("<ii", r, FORMATION_PLAYERS + i * FORMATION_PLAYER + 8 + 8 * j))
                              for j in range(FORMATION_POINTS)]}
                  for i in range(11) if roles[i]]
        out.append({"id": k + 1, "name": unicodedata.normalize("NFKC", raw.decode("cp932", "replace")).replace("−", "-"),
                    "roles": [ROLES.get(x, x) for x in roles if x], "places": places})
    return out


def apply_formations(fmt: bytearray, items: list[dict]):
    """The points of a formation's places: "places", in the order of the export, each with its 14 [x, y]
    points; a point that changes is from -1 024 to 5 119 (the field is 0 to 4 095, and the game has a few
    points a little off it). A place left out or without "points" keeps its own. The roles and names are not
    changed."""
    count = len(fmt) // FORMATION_SIZE
    for f in items:
        if "places" not in f:
            continue
        if not 1 <= f["id"] <= count:
            raise SystemExit(f"error: no formation {f['id']}")
        base = (f["id"] - 1) * FORMATION_SIZE + FORMATION_PLAYERS
        used = [i for i in range(11) if fmt[base + i * FORMATION_PLAYER]]
        if len(f["places"]) > len(used):
            raise SystemExit(f"error: formation {f['id']} has {len(used)} places")
        for place, i in zip(f["places"], used):
            points = place.get("points")
            if points is None:
                continue
            if len(points) != FORMATION_POINTS or any(len(p) != 2 for p in points):
                raise SystemExit(f"error: formation {f['id']}: a place has {FORMATION_POINTS} [x, y] points")
            for j, (x, y) in enumerate(points):
                at = base + i * FORMATION_PLAYER + 8 + 8 * j
                if (x, y) != struct.unpack_from("<ii", fmt, at) and not all(POINT_RANGE[0] <= v <= POINT_RANGE[1] for v in (x, y)):
                    raise SystemExit(f"error: formation {f['id']}: a point is from {POINT_RANGE[0]} to {POINT_RANGE[1]}")
            for j, (x, y) in enumerate(points):
                struct.pack_into("<ii", fmt, base + i * FORMATION_PLAYER + 8 + 8 * j, x, y)


def apply_teams(team: bytearray, items: list[dict]):
    for t in items:
        r = t["id"] * TEAM_SIZE
        if "name" in t and decode(team[r:r + 32]) != t["name"]:
            team[r:r + 32] = encode(t["name"], 32)
        if "captain" in t:
            struct.pack_into("<H", team, r + 0x2E, t["captain"])
        if "formation" in t:
            struct.pack_into("<H", team, r + 0x22, t["formation"])
        if "kit" in t:
            struct.pack_into("<H", team, r + 0x26, t["kit"])
        if "equipment" in t:
            if len(t["equipment"]) != 3:
                raise SystemExit(f"error: team {t['id']}: equipment is [boots, boots, gloves], items of item.dat")
            struct.pack_into("<3H", team, r + 0x30, *t["equipment"])
        if "members" in t:
            members = t["members"]
            if len(members) > TEAM_PLACES:
                raise SystemExit(f"error: team {t['id']}: at most {TEAM_PLACES} members")
            places = [(struct.unpack_from("<H", team, r + 0x40 + i * 8)[0], team[r + 0x42 + i * 8]) for i in range(TEAM_PLACES)]
            if [(m["uid"], m.get("number", n)) for m, (_, n) in zip(members, [p for p in places if p[0]])] == \
                    [p for p in places if p[0]]:
                continue  # the same members: the team keeps its places
            used = [i for i, p in enumerate(places) if p[0]]
            if len(members) == len(used):  # as many: each takes a place in use (IE1's team 21 has an empty first one)
                for i, m in zip(used, members):
                    struct.pack_into("<H", team, r + 0x40 + i * 8, m["uid"])
                    team[r + 0x42 + i * 8] = m.get("number", places[i][1])
                continue
            for i in range(TEAM_PLACES):
                at = r + 0x40 + i * 8
                if i < len(members):
                    struct.pack_into("<H", team, at, members[i]["uid"])
                    team[at + 2] = members[i].get("number", team[at + 2])
                else:
                    struct.pack_into("<H", team, at, 0)


def back(table: dict, value, what: str) -> int:
    if isinstance(value, int):
        return value
    for k, v in table.items():
        if v == value:
            return k
    raise SystemExit(f"error: {what}: {value!r} is none of {', '.join(repr(v) for v in table.values() if v)}")


def apply_players(unit: bytearray, stat: bytearray, items: list[dict]):
    for p in items:
        k = p["id"]
        u, s = k * UNIT_SIZE, k * STAT_SIZE
        if "name" in p and decode(unit[u + NAME:u + NAME + 32]) != p["name"]:
            unit[u + NAME:u + NAME + 32] = encode(p["name"], 32)
        if "short" in p and decode(unit[u + SHORT:u + SHORT + 32]) != p["short"]:
            unit[u + SHORT:u + SHORT + 32] = encode(p["short"], 32)
        if "position" in p:
            unit[u + 0x55] = (unit[u + 0x55] & 0x0F) | (back(POSITIONS, p["position"], f"player {k}: position") << 4)
        if "element" in p:
            unit[u + 0x5A] = back(ELEMENTS, p["element"], f"player {k}: element")
        for field, at in (("fp", 0x00), ("tp", 0x08)):
            if field in p:
                struct.pack_into("<HHH", stat, s + at, *p[field])
        before = stat_total(stat, s)
        for i, st in enumerate(STATS):
            if st in p:
                stat[s + 0x10 + i * 4:s + 0x13 + i * 4] = bytes(p[st])
        most = struct.unpack_from("<H", stat, s + 0x3C)[0]
        if most and stat_total(stat, s) != before:  # the same room for training (docs/modding/IE2-DATA.md, 0x3C)
            struct.pack_into("<H", stat, s + 0x3C, max(1, most + stat_total(stat, s) - before))
        if "techniques" in p:
            moves = p["techniques"]
            if len(moves) != MOVES:
                raise SystemExit(f"error: player {k}: {MOVES} techniques, [id, level] each (0, 0: none)")
            for i, (tech, level) in enumerate(moves):
                struct.pack_into("<HH", stat, s + 0x2C + i * 4, tech, level)


def apply_search(usearch: bytearray, unit: bytes, uids: bytes, items: list[dict], before: bytes = b""):
    """Keeps the game's player search (usearch.dat) in step with unitbase.dat: the name, element and position of
    each player of items, and the short name (again at 0x00, 15 bytes) when items gives one, other than the one of
    `before`, the game's own unitbase.dat (IE1's cartridge itself has another one here for a player)."""
    for p in items:
        k = p["id"]
        u = k * UNIT_SIZE
        name = decode(unit[u + NAME:u + NAME + 32])
        short = decode(unit[u + SHORT:u + SHORT + 32]) if "short" in p else None
        if before and short == decode(before[u + SHORT:u + SHORT + 32]):
            short = None
        while short and len(encode(short, 33).rstrip(b"\0")) > 15:
            short = short[:-1]
        for at in search_records(usearch, struct.unpack_from("<H", uids, k * 2)[0]):
            for off, size, text in ((0x10, 24, name), (0x00, 16, short)):
                if text is not None and decode(usearch[at + off:at + off + size]) != text:
                    usearch[at + off:at + off + size] = encode(text, size)
            usearch[at + 0x28] = unit[u + 0x5A]
            if usearch[at + 0x2D]:
                usearch[at + 0x2D] = unit[u + 0x55] >> 5


def apply_techniques(cmd: bytearray, items: list[dict]):
    for t in items:
        r = t["id"] * COMMAND_SIZE
        if "type" in t:
            cmd[r] = back(TYPES, t["type"], f"technique {t['id']}: type")
        if "tp" in t or "power" in t:
            tp, power = struct.unpack_from("<HB", cmd, r + 0x04)
            if not 0 <= t.get("power", power) <= 255:
                raise SystemExit(f"error: technique {t['id']}: power is 0 to 255")
            struct.pack_into("<HB", cmd, r + 0x04, t.get("tp", tp), t.get("power", power))
        if "element" in t:
            cmd[r + 8] = back(ELEMENTS, t["element"], f"technique {t['id']}: element")
        if "players" in t:
            if not 1 <= t["players"] <= 3:
                raise SystemExit(f"error: technique {t['id']}: players is 1, 2 or 3")
            cmd[r + 0x0A] = t["players"] - 1
            if t["players"] > 1 and "partner" not in t and cmd[r + 0x0B] == 0:
                cmd[r + 0x0B], cmd[r + 0x0C] = NO_PARTNER
        if "partner" in t:
            kind, value = NO_PARTNER
            if t["partner"]:
                (what, v), = t["partner"].items()
                byname = {name: k for k, name in PARTNER.items()}
                kind = byname[what] if what in byname else int(what, 16)
                value = back(ELEMENTS, v, f"technique {t['id']}: partner") if what == "element" else int(v)
            cmd[r + 0x0B] = kind
            struct.pack_into("<H", cmd, r + 0x0C, value)


def read(image: Path, base: Path | None):
    rom = modtool.load_image(image)

    def get(name: str, folder: str = LOGIC) -> bytes:
        folder = localize(folder, language(rom.header.game_code))  # data_iz/logic/en on BEEP
        retail = modtool.original(rom, f"files/{folder}/{name}")
        if retail is None:
            raise SystemExit(f"error: {folder}/{name} is not in {image} (IE2?)")
        if base:
            whole, patch = base / "files" / folder / name, base / "files" / folder / (name + modtool.PATCH)
            if whole.exists():
                return whole.read_bytes()
            if patch.exists():
                return bps.apply(patch.read_bytes(), retail)
        return retail
    return get, rom


def export(get) -> dict:
    """Every table of the game (or of a mod, through read()'s get) as the JSON document of `export`."""
    unit, uids = get("unitbase.dat"), get("unitno.dat")
    return {"players": players(unit, get("unitstat.dat"), uids, get("usearch.dat")),
            "techniques": techniques(get("command.dat"), get("command.STR")),
            "partner_lists": partner_lists(get("cmd_cond.dat"), unit, uids),
            "teams": teams(get("team.pkb"), unit, uids),
            "formations": formations(get("fmt.pkb", COMMON)),
            "matches": matches(get("games.dat", COMMON), get("team.pkb")),
            "rules": rules(get("gamerule.dat")),
            "items": items(get("item.dat")),
            "shops": shops(get("shop.dat"), get("shopname.dat"), get("item.dat")),
            "transfer_prices": prices(get("HeadhuntData.dat", COMMON)),
            "search_prices": prices(get("ScoutData.dat", COMMON))}


def cmd_export(args) -> int:
    get, rom = read(args.image, args.mod)
    doc = export(get)
    args.out.write_text(json.dumps(doc, ensure_ascii=False, indent=1), encoding="utf-8")
    print(f"{len(doc['players'])} players, {len(doc['techniques'])} techniques, {len(doc['teams'])} teams, "
          f"{len(doc['matches'])} matches, {len(doc['items'])} items, {len(doc['shops'])} shops in {args.out}")
    return 0


def cmd_apply(args) -> int:
    get, rom = read(args.image, args.mod)
    doc = json.loads(args.json.read_text(encoding="utf-8"))
    unit, stat, cmd = bytearray(get("unitbase.dat")), bytearray(get("unitstat.dat")), bytearray(get("command.dat"))
    team, games = bytearray(get("team.pkb")), bytearray(get("games.dat", COMMON))
    item = bytearray(get("item.dat"))
    apply_items(item, doc.get("items", []))
    shop = bytearray(get("shop.dat"))
    apply_shops(shop, doc.get("shops", []), len(item) // ITEM_SIZE)
    gamerule = bytearray(get("gamerule.dat"))
    apply_rules(gamerule, doc.get("rules", []))
    apply_matches(games, doc.get("matches", []), gamerule)
    headhunt, scout = bytearray(get("HeadhuntData.dat", COMMON)), bytearray(get("ScoutData.dat", COMMON))
    apply_prices(headhunt, doc.get("transfer_prices", []), "transfer_prices")
    apply_prices(scout, doc.get("search_prices", []), "search_prices")
    apply_players(unit, stat, doc.get("players", []))
    usearch = bytearray(get("usearch.dat"))
    apply_search(usearch, unit, get("unitno.dat"), doc.get("players", []), get("unitbase.dat"))
    apply_techniques(cmd, doc.get("techniques", []))
    apply_teams(team, doc.get("teams", []))
    fmt = bytearray(get("fmt.pkb", COMMON))
    apply_formations(fmt, doc.get("formations", []))
    args.out.mkdir(parents=True, exist_ok=True)
    ini = args.out / "mod.ini"
    if not ini.exists():
        ini.write_text(f"[mod]\nname = {args.out.name}\nversion = 1.0\ndescription = Players and techniques\ngame = {mod_games(game_of_rom(rom.header.game_code))}\n",
                       encoding="utf-8")
    changed = []
    for name, data, folder in (("unitbase.dat", unit, LOGIC), ("unitstat.dat", stat, LOGIC), ("command.dat", cmd, LOGIC),
                               ("team.pkb", team, LOGIC), ("games.dat", games, COMMON), ("item.dat", item, LOGIC),
                               ("shop.dat", shop, LOGIC), ("usearch.dat", usearch, LOGIC),
                               ("gamerule.dat", gamerule, LOGIC), ("HeadhuntData.dat", headhunt, COMMON),
                               ("ScoutData.dat", scout, COMMON), ("fmt.pkb", fmt, COMMON)):
        folder = localize(folder, language(rom.header.game_code))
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
    e = sub.add_parser("export", help="players and techniques of the game (or of a mod) as JSON")
    e.add_argument("image", type=Path, help="the game: ie2fr.pak or the .nds")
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
