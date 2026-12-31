#!/usr/bin/env python3
"""A team shared from one save to another, to play against it offline (IE1 and IE2).

The games keep the teams received in their Contact Mode ("Teamshare") in the save: ten places, played against in
Multiplayer > Contact Mode > Match. This tool takes the team of a save and puts it in a place of another one, as the
two consoles would have done. Format in docs/modding/SHARED-TEAMS.md.

  python3 tools/share_team.py export friend.sav friend.ieteam   # the team that plays in the story (--multi: the
                                                                # first multiplayer team)
  python3 tools/share_team.py list my.sav                       # the teams received
  python3 tools/share_team.py add my.sav friend.ieteam new.sav  # in the first free place (--place 1 to 10)
  python3 tools/share_team.py remove my.sav new.sav --place 1

The two saves must be of the same game (IE1 with IE1, IE2 with IE2), in any language. The input is never written over.
"""
from __future__ import annotations

import argparse
import json
import struct
import sys
import zlib
from dataclasses import dataclass
from pathlib import Path

try:
    import ie1_save
    import ie2_save
    from ie2_save import SaveError
except ImportError:  # imported as tools.share_team
    from tools import ie1_save, ie2_save
    from tools.ie2_save import SaveError

FILE_MAGIC = b"IETEAM1\0"
BLOCK_CRC, BLOCK_SIZE = 0x8C, 0x90  # in the summary: the received teams' block
PLACES = 10
CARD = 0x834                        # one received team
FIRST_CARD = 8                      # after u32 1 (the block holds something), u16 matches won, u16 0
PLAYER, LINEUP = 0x70, 16
CARD_PLAYERS, CARD_TEAM, CARD_LINEUP = 0xD4, 0x7D4, 0x814
FEWEST_PLAYERS = 11
FORMATION, CREST, MULTI_FORMATION = 0x22, 0x2D, 0x3E  # in the team's 0x40 bytes
CRESTS = range(101, 125)            # those a player chooses from; the first one for a team that has none
ELEVENS = range(1, 28)              # the formations of eleven players (fmt.pkb); the next ones are of matches of four
KITS, ITEMS, MOVES = 484, 1024, 512  # records of wearset.dat, item.dat, command.dat
PARTNERS, UIDS = 0x1C, 0x1000  # two partners for each technique; players' numbers stop at 2930 (unitno.dat)
SHIRT_NUMBER, MULTI_SHIRT_NUMBER = 0x57, 0x65         # in a player's record: his place in the lineup
GIFTS = (11, 21)                    # what the games offer for a win when they find nothing the sender lacks
MESSAGE = 0x80


@dataclass(frozen=True)
class Layout:
    game: str
    save: object      # the module that reads this game's saves
    players: int      # 100 records of 0x70
    team: int
    multi: int        # the lineup of the first multiplayer team, from the team
    joined: int       # one bit for each player who ever joined, 0x12C bytes
    records: int      # bytes of play records kept for each place, after the ten teams (IE2 only)

    @property
    def size(self) -> int:
        return FIRST_CARD + PLACES * (CARD + self.records)

    def card(self, place: int) -> int:
        return FIRST_CARD + place * CARD

    def record(self, place: int) -> int:
        return FIRST_CARD + PLACES * CARD + place * self.records


LAYOUTS = (Layout("ie1", ie1_save, 0x124C, 0x3E0C, 0x80, 0x728, 0),
           Layout("ie2", ie2_save, 0x13F8, 0x3FB8, 0x90, 0x72C, 0x28))


def layout_of(d: bytes) -> Layout:
    """The game a save is from; its checksums must be right."""
    for layout in LAYOUTS:
        try:
            sums = layout.save.check(d)
        except SaveError:
            continue
        except ie1_save.SaveError:
            continue
        if any(stored != computed for stored, computed in sums.values()):
            raise SaveError("a checksum of this save is wrong")
        return layout
    raise SaveError("not a save of Inazuma Eleven 1 or 2 (European version) with a game in it")


def u16(d: bytes, at: int) -> int:
    return struct.unpack_from("<H", d, at)[0]


def u32(d: bytes, at: int) -> int:
    return struct.unpack_from("<I", d, at)[0]


def count_starters(lineup: bytes) -> int:
    """Different players in the first eleven places: a game can be saved with one of them empty."""
    return len({uid for uid in struct.unpack_from(f"<{FEWEST_PLAYERS}H", lineup) if uid})


def make_card(d: bytes, multi: bool = False) -> tuple[Layout, bytes]:
    """What the game would send of this save's team."""
    layout = layout_of(d)
    team = bytearray(d[layout.team:layout.team + 0x40])
    lineup_at = layout.team + (layout.multi if multi else 0x40)
    lineup = d[lineup_at:lineup_at + 2 * LINEUP]
    uids = [uid for uid in struct.unpack(f"<{LINEUP}H", lineup) if uid]
    records = {}
    for i in range(100):
        record = d[layout.players + i * PLAYER:layout.players + (i + 1) * PLAYER]
        if u16(record, 4):
            records[u16(record, 4)] = record
    if (starters := count_starters(lineup)) < FEWEST_PLAYERS:
        raise SaveError(f"this team has {starters} starters: a match needs {FEWEST_PLAYERS}")
    if missing := [uid for uid in uids if uid not in records]:
        raise SaveError(f"players of the lineup are not in the save: {missing}")

    if multi:
        team[FORMATION:FORMATION + 2], team[MULTI_FORMATION:MULTI_FORMATION + 2] = \
            team[MULTI_FORMATION:MULTI_FORMATION + 2], team[FORMATION:FORMATION + 2]
    for at in (FORMATION, MULTI_FORMATION):
        if u16(team, at) not in ELEVENS:
            struct.pack_into("<H", team, at, ELEVENS[0])
    if team[CREST] not in CRESTS:
        team[CREST] = CRESTS[0]  # a team never named for the wireless modes has none

    card = bytearray(CARD)
    profile = layout.save.BODY_START + 0x400
    card[0x01] = d[profile + 0x4A]                             # chapter
    levels = [records[uid][0x4A] for uid in uids[:FEWEST_PLAYERS]]
    card[0x02] = (2 * sum(levels) + len(levels)) // (2 * len(levels))  # the mean, rounded
    card[0x03] = d[profile + 0x2C]                             # place of the story
    card[0x04:0x08] = d[profile + 0x1C:profile + 0x20]         # play time
    card[0x08:0x0C] = d[profile + 0x14:profile + 0x18]         # money
    card[0x0C:0x0E] = d[profile + 0x24:profile + 0x26]
    block = block_of(d, layout)
    card[0x10:0x12] = block[4:6]                               # matches won against received teams
    struct.pack_into("<H", card, 0x12, sum(b.bit_count() for b in d[layout.joined:layout.joined + 0x12C]))
    card[0x14:0x1C] = d[profile + 0x88:profile + 0x90]         # the cartridge's wireless number
    card[0x1C:0x30] = d[profile:profile + 0x14]                # the player's name
    card[0x34:0x48] = d[profile:profile + 0x14]                # who sent it
    card[0x4C:0x4C + MESSAGE] = d[profile + 0x90:profile + 0x90 + MESSAGE]
    struct.pack_into("<HH", card, 0xCC, *GIFTS)
    if layout.records:
        card[0xD0] = 2                                         # sent once (IE2 counts it)
    for i, uid in enumerate(uids):
        record = bytearray(records[uid])
        if multi:
            record[SHIRT_NUMBER] = record[MULTI_SHIRT_NUMBER]
        card[CARD_PLAYERS + i * PLAYER:CARD_PLAYERS + (i + 1) * PLAYER] = record  # no gap, as the game does
    card[CARD_TEAM:CARD_TEAM + 0x40] = team
    card[CARD_LINEUP:CARD_LINEUP + 2 * LINEUP] = lineup
    check_card(card)
    return layout, bytes(card)


def pack(layout: Layout, card: bytes) -> bytes:
    body = FILE_MAGIC + layout.game.encode().ljust(8, b"\0") + card
    return body + struct.pack("<I", zlib.crc32(body))


def unpack(data: bytes) -> tuple[Layout, bytes]:
    if len(data) != 16 + CARD + 4 or data[:8] != FILE_MAGIC:
        raise SaveError("not a shared team")
    if u32(data, len(data) - 4) != zlib.crc32(data[:-4]):
        raise SaveError("this shared team is damaged")
    game = data[8:16].rstrip(b"\0").decode("ascii", "replace")
    for layout in LAYOUTS:
        if layout.game == game:
            card = data[16:-4]
            check_card(card)
            return layout, card
    raise SaveError(f"a team of an unknown game: {game}")


def check_card(card: bytes) -> None:
    """Nothing the game would read past its end: a file can come from anyone."""
    uids = [uid for uid in struct.unpack_from(f"<{LINEUP}H", card, CARD_LINEUP) if uid]
    records = [CARD_PLAYERS + i * PLAYER for i in range(LINEUP)]
    records = [at for at in records if u16(card, at + 4)]
    if count_starters(card[CARD_LINEUP:]) < FEWEST_PLAYERS or len(set(uids)) != len(uids) \
            or sorted(uids) != sorted(u16(card, at + 4) for at in records) \
            or not all(1 <= card[at + 0x4A] <= 99 for at in records):
        raise SaveError("the players of this shared team do not match its lineup")
    if any(u16(card, CARD_TEAM + at) not in ELEVENS for at in (FORMATION, MULTI_FORMATION)):
        raise SaveError("this shared team asks for a formation that is not one of eleven players")
    if card[CARD_TEAM + CREST] not in CRESTS:
        raise SaveError("this shared team asks for a crest that no player can choose")
    items = [CARD_TEAM + at for at in (0x30, 0x32, 0x34)] + [at + o for at in records for o in (0x0E, 0x10, 0x12, 0x14)]
    if u16(card, CARD_TEAM + 0x26) >= KITS or any(u16(card, at) >= ITEMS for at in items) \
            or any(u16(card, at + 0x38 + 2 * i) >= MOVES for at in records for i in range(6)) \
            or any(u16(card, at + o) >= UIDS for at in records for o in (4, *range(PARTNERS, PARTNERS + 24, 2))):
        raise SaveError("this shared team asks for a thing that is not in the game's tables")
    for at, size in ((0x1C, 0x18), (0x34, 0x18), (0x4C, MESSAGE), (CARD_TEAM, 0x20)):
        if 0 not in card[at:at + size]:
            raise SaveError("a text of this shared team has no end")


def block_of(d: bytes, layout: Layout) -> bytearray:
    """The received teams of a save; an empty block when it never had one."""
    start = layout.save.data_end(d)
    block = bytearray(d[start:start + layout.size])
    if u32(d, BLOCK_CRC) and u32(block, 0) == 1:
        if zlib.crc32(block) != u32(d, BLOCK_CRC):
            raise SaveError("the received teams of this save are damaged")
        return block
    return bytearray(layout.size)


def with_block(d: bytes, layout: Layout, block: bytearray) -> bytes:
    out = bytearray(d)
    start = layout.save.data_end(d)
    struct.pack_into("<I", block, 0, 1)
    out[start:start + layout.size] = block
    struct.pack_into("<II", out, BLOCK_CRC, zlib.crc32(block), layout.size)
    layout.save.fix_crcs(out)
    return bytes(out)


def add(d: bytes, data: bytes, place: int | None = None) -> tuple[bytes, int]:
    layout = layout_of(d)
    other, card = unpack(data)
    if other is not layout:
        raise SaveError(f"a team of {other.game} cannot go in a save of {layout.game}")
    block = block_of(d, layout)
    if place is None:
        place = next((i for i in range(PLACES) if not block[layout.card(i)]), None)
        if place is None:
            raise SaveError("the ten places are taken: choose one with --place")
    at = layout.card(place)
    block[at:at + CARD] = card
    block[at] = 1
    struct.pack_into("<HH", block, at + 0xCC, *GIFTS)  # never what a file asks for: it could be any item
    at = layout.record(place)
    block[at:at + layout.records] = bytes(layout.records)
    if layout.records:  # its play records: only the play time is known
        minutes = u32(card, 4) // 3600
        struct.pack_into("<HH", block, at + 0x18, min(minutes // 60, 999), minutes % 60)
    return with_block(d, layout, block), place


def remove(d: bytes, place: int) -> bytes:
    layout = layout_of(d)
    block = block_of(d, layout)
    if not block[layout.card(place)]:
        raise SaveError(f"place {place + 1} is empty")
    block[layout.card(place):layout.card(place) + CARD] = bytes(CARD)
    block[layout.record(place):layout.record(place) + layout.records] = bytes(layout.records)
    return with_block(d, layout, block)


def describe(card: bytes) -> dict:
    text = ie2_save.text
    return {"team": text(card[CARD_TEAM:CARD_TEAM + 0x20]), "player": text(card[0x1C:0x34]), "level": card[2],
            "hours": u32(card, 4) // 216000,
            "players": sum(1 for uid in struct.unpack_from(f"<{LINEUP}H", card, CARD_LINEUP) if uid)}


def list_teams(d: bytes) -> list[dict]:
    layout = layout_of(d)
    block = block_of(d, layout)
    return [{"place": i + 1} | describe(block[layout.card(i):layout.card(i) + CARD])
            for i in range(PLACES) if block[layout.card(i)]]


def write(path: Path, data: bytes, source: Path) -> None:
    if path.exists() and path.samefile(source):
        raise SaveError("the input is not written over: choose another file")
    path.write_bytes(data)


def main(argv=None) -> int:
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    commands = parser.add_subparsers(dest="command", required=True)
    p = commands.add_parser("export")
    p.add_argument("save", type=Path)
    p.add_argument("team", type=Path)
    p.add_argument("--multi", action="store_true", help="the first multiplayer team, not the story's")
    p = commands.add_parser("list")
    p.add_argument("save", type=Path)
    p = commands.add_parser("add")
    p.add_argument("save", type=Path)
    p.add_argument("team", type=Path)
    p.add_argument("out", type=Path)
    p.add_argument("--place", type=int, choices=range(1, PLACES + 1))
    p = commands.add_parser("remove")
    p.add_argument("save", type=Path)
    p.add_argument("out", type=Path)
    p.add_argument("--place", type=int, choices=range(1, PLACES + 1), required=True)
    args = parser.parse_args(argv)
    try:
        d = args.save.read_bytes()
        if args.command == "export":
            layout, card = make_card(d, args.multi)
            write(args.team, pack(layout, card), args.save)
            print(json.dumps(describe(card), ensure_ascii=False))
        elif args.command == "list":
            print(json.dumps(list_teams(d), ensure_ascii=False, indent=1))
        elif args.command == "add":
            out, place = add(d, args.team.read_bytes(), None if args.place is None else args.place - 1)
            write(args.out, out, args.save)
            print(f"in place {place + 1}")
        else:
            write(args.out, remove(d, args.place - 1), args.save)
    except (SaveError, ie1_save.SaveError, OSError) as error:
        print(f"error: {error}", file=sys.stderr)
        return 1
    return 0


if __name__ == "__main__":
    sys.exit(main())
