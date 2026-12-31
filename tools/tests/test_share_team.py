"""A team copied from one save to another (tools/share_team.py, docs/modding/SHARED-TEAMS.md).

On saves made up here. That the games play against such a team was checked by hand in IE1 and IE2, and IE2's own
0x834 bytes for a team compared with the tool's: the same, the two gifts (drawn at random) apart.
"""

import struct
import sys
import tempfile
import unittest
import zlib
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
import share_team as T

ENDS = {"ie1": 0x7E04, "ie2": 0x7F4C}


def made_up_save(game: str, players: int = 12, name: bytes = b"Ana", crest: int = 0, level: int = 20) -> bytes:
    layout = next(l for l in T.LAYOUTS if l.game == game)
    d = bytearray(b"\xFF" * layout.save.SIZE)
    d[:ENDS[game]] = bytes(ENDS[game])
    d[4:4 + 16] = {"ie1": b"INAZUMA_11_EU", "ie2": b"INAZUMA2_12_EU"}[game].ljust(16, b"\0")
    d[0x14:0x18] = {"ie1": b"YEEF", "ie2": b"BEEF"}[game]
    d[0x24] = 1
    struct.pack_into("<II", d, 0x48, 1, ENDS[game] - 0x40)
    struct.pack_into("<I", d, 0x1C, 0x40)
    d[0x4C0:0x4C0 + len(name)] = name
    struct.pack_into("<I", d, 0x4DC, 216000 * 5 + 3600 * 7)  # 5 h 07
    for i in range(players):
        at = layout.players + i * T.PLAYER
        struct.pack_into("<IH", d, at, 1000 + i, 10 + i)
        d[at + 0x4A], d[at + 0x57], d[at + 0x65] = level + i, i + 1, players - i
        struct.pack_into("<H", d, layout.team + 0x40 + 2 * i, 10 + i)
        struct.pack_into("<H", d, layout.team + layout.multi + 2 * (players - 1 - i), 10 + i)
        d[layout.joined + i] = 1
    d[layout.team:layout.team + 6] = b"Raimon"
    d[layout.team + T.CREST] = crest
    struct.pack_into("<H", d, layout.team + T.FORMATION, 3)
    struct.pack_into("<H", d, layout.team + T.MULTI_FORMATION, 8)
    layout.save.fix_crcs(d)
    return bytes(d)


class ShareTeam(unittest.TestCase):
    def test_a_team_goes_to_another_save(self):
        for game in ENDS:
            with self.subTest(game):
                layout, card = T.make_card(made_up_save(game, name=b"Ana"))
                mine = made_up_save(game, name=b"Bo", level=5)
                out, place = T.add(mine, T.pack(layout, card))
                self.assertEqual(place, 0)
                self.assertEqual(T.list_teams(mine), [])
                self.assertEqual(T.list_teams(out), [{"place": 1, "team": "Raimon", "player": "Ana", "level": 25,
                                                      "hours": 5, "players": 12}])
                # Only the block and what tells of it changed, and every checksum is right.
                end = ENDS[game]
                self.assertEqual(out[0xC0:end], mine[0xC0:end])
                self.assertEqual(out[end + layout.size:], mine[end + layout.size:])
                self.assertTrue(all(a == b for a, b in layout.save.check(out).values()))
                block = out[end:end + layout.size]
                self.assertEqual(struct.unpack_from("<II", out, 0x8C), (zlib.crc32(block), layout.size))
                self.assertEqual(struct.unpack_from("<I", block)[0], 1)
                # The nine other places are free (0xFF there would be nine teams made of nothing).
                self.assertEqual([block[8 + i * T.CARD] for i in range(10)], [1] + [0] * 9)

    def test_the_block_has_the_games_size(self):
        self.assertEqual([layout.size for layout in T.LAYOUTS], [0x5210, 0x53A0])

    def test_players_and_team_are_the_saves(self):
        save = made_up_save("ie2", crest=104)
        layout, card = T.make_card(save)
        self.assertEqual(card[0xD4:0xD4 + 12 * 0x70], save[layout.players:layout.players + 12 * 0x70])
        self.assertEqual(card[0xD4 + 12 * 0x70:0x7D4], bytes(4 * 0x70))
        self.assertEqual(card[0x7D4:0x814], save[layout.team:layout.team + 0x40])
        self.assertEqual(struct.unpack_from("<H", card, 0x12)[0], 12)
        _, multi = T.make_card(save, multi=True)
        self.assertEqual(struct.unpack_from("<H", multi, 0xD4 + 4)[0], 21)  # the other order
        self.assertEqual(multi[0xD4 + 0x57], 1)
        self.assertEqual(struct.unpack_from("<H", multi, 0x7D4 + T.FORMATION)[0], 8)

    def test_a_team_without_a_crest_gets_one(self):
        self.assertEqual(T.make_card(made_up_save("ie2"))[1][0x801], T.CRESTS[0])

    def test_ten_places(self):
        layout, card = T.make_card(made_up_save("ie2"))
        data, save = T.pack(layout, card), made_up_save("ie2")
        for i in range(10):
            save, place = T.add(save, data)
            self.assertEqual(place, i)
        with self.assertRaisesRegex(T.SaveError, "taken"):
            T.add(save, data)
        self.assertEqual(T.add(save, data, 4)[1], 4)
        save = T.remove(save, 4)
        self.assertEqual(len(T.list_teams(save)), 9)
        with self.assertRaisesRegex(T.SaveError, "empty"):
            T.remove(save, 4)
        self.assertEqual(T.add(save, data)[1], 4)

    def test_refused(self):
        layout, card = T.make_card(made_up_save("ie1"))
        good = T.pack(layout, card)
        with self.assertRaisesRegex(T.SaveError, "cannot go"):
            T.add(made_up_save("ie2"), good)
        with self.assertRaisesRegex(T.SaveError, "10 starters"):
            T.make_card(made_up_save("ie1", players=10))
        with self.assertRaisesRegex(T.SaveError, "damaged"):
            T.unpack(good[:100] + bytes([good[100] ^ 1]) + good[101:])
        with self.assertRaisesRegex(T.SaveError, "not a shared team"):
            T.unpack(b"\0" * 50)
        endless = bytearray(card)
        endless[0x7D4:0x7F4] = b"A" * 32
        with self.assertRaisesRegex(T.SaveError, "no end"):
            T.unpack(T.pack(layout, bytes(endless)))
        stranger = bytearray(card)
        struct.pack_into("<H", stranger, 0x814, 999)
        with self.assertRaisesRegex(T.SaveError, "lineup"):
            T.unpack(T.pack(layout, bytes(stranger)))
        twice = bytearray(card)  # one player, two records
        twice[0xD4 + 12 * 0x70:0xD4 + 13 * 0x70] = card[0xD4:0xD4 + 0x70]
        too_strong = bytearray(card)
        too_strong[0xD4 + 0x4A] = 200
        no_starter = bytearray(card)  # twelve players, but the third place is empty
        struct.pack_into("<H", no_starter, 0x814 + 4, 0)
        struct.pack_into("<H", no_starter, 0x814 + 2 * 12, 12)
        for bad in (twice, too_strong, no_starter):
            with self.assertRaisesRegex(T.SaveError, "lineup"):
                T.unpack(T.pack(layout, bytes(bad)))
        # No such formation, one of four players, none for the wireless modes; no such crest.
        for at, value, what in ((T.FORMATION, 0xFFFF, "formation"), (T.FORMATION, 0, "formation"), (T.FORMATION, 28, "formation"),
                                (T.MULTI_FORMATION, 0xFFFF, "formation"), (T.CREST, 100, "crest"), (T.CREST, 125, "crest")):
            bad = bytearray(card)
            struct.pack_into("<H" if what == "formation" else "<B", bad, 0x7D4 + at, value)
            with self.subTest(at=at, value=value), self.assertRaisesRegex(T.SaveError, what):
                T.unpack(T.pack(layout, bytes(bad)))
        # Past the end of the tables: kit, gloves, a player's boots, partner and technique.
        for at, value in ((0x7D4 + 0x26, T.KITS), (0x7D4 + 0x34, T.ITEMS), (0xD4 + 0x10, T.ITEMS), (0xD4 + T.PARTNERS + 22, T.UIDS),
                          (0xD4 + 0x38 + 10, T.MOVES)):
            bad = bytearray(card)
            struct.pack_into("<H", bad, at, value)
            with self.subTest(at=at), self.assertRaisesRegex(T.SaveError, "tables"):
                T.unpack(T.pack(layout, bytes(bad)))
        broken = bytearray(made_up_save("ie1"))
        broken[0x4D4] ^= 1
        with self.assertRaisesRegex(T.SaveError, "checksum"):
            T.make_card(bytes(broken))

    def test_a_file_does_not_choose_what_is_won(self):
        layout, card = T.make_card(made_up_save("ie1"))
        greedy = bytearray(card)
        struct.pack_into("<HH", greedy, 0xCC, 62, 0xFFFF)
        out, _ = T.add(made_up_save("ie1"), T.pack(layout, bytes(greedy)))
        self.assertEqual(struct.unpack_from("<HH", out, ENDS["ie1"] + 8 + 0xCC), T.GIFTS)

    def test_never_over_the_input(self):
        with tempfile.TemporaryDirectory() as tmp:
            save = Path(tmp) / "a.sav"
            save.write_bytes(made_up_save("ie1"))
            before = save.read_bytes()
            self.assertEqual(T.main(["export", str(save), str(save)]), 1)
            self.assertEqual(save.read_bytes(), before)


if __name__ == "__main__":
    unittest.main()
