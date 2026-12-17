"""IE1's save file (tools/ie1_save.py, docs/modding/IE1-SAVE.md).

Without any save: a synthetic European IE1 save (YEEF, YEEP, YEEI) is constructed here with
header, summary, inventory, players (at 0x124C, stride 0x70, 100 slots), active lineup (at
0x3E4C, 16 u16), System settings (0x9CA, 0x9CB), and deterministic sentinel bytes across the
body, then validated, read, edited, and round-tripped. Zero real save or game bytes are stored
in this repository.

With saves of the player's own (IE1_SAVES=<folder of .sav files>, skipped otherwise): verifies
all CRCs, summary/body consistency, and optional build/ie1.pak experience curves.
"""

import os
import struct
import sys
import tempfile
import unittest
import zlib
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
import ie1_save as S

ROOT = Path(__file__).resolve().parents[2]
PAK = ROOT / "build" / "ie1.pak"
SAVES = os.environ.get("IE1_SAVES")

# Synthetic experience curve: level 2 at 10, level 3 at 40, ..., level 99 at 10 * 98^2.
CURVE = [10 * n * n for n in range(1, S.LEVELS + 1)]


def made_up_game() -> S.Game:
    lvup = struct.pack(f"<{2 * S.LEVELS}I", *([0] * S.LEVELS + CURVE))  # curve 1
    unitbase = bytearray(96 * 5)
    unitno = struct.pack("<5H", 0, 1, 7, 9, 12)  # records 1..4 -> uids 1, 7, 9, 12
    for k in (1, 2, 3, 4):
        unitbase[k * 96 + 0x40] = 1
    names = {1: "Keeper", 7: "Forward", 9: "Bench", 12: "Reserve"}
    items = {
        0: "None",
        1: "Water",
        5: "Bar",
        36: "Soccer Magazine",
        62: "Keycard 1",
        512: "Friendship Placeholder",
    }
    item_kinds = {
        0: 0,
        1: "drink",
        5: "food",
        36: "story",
        62: "key",
        512: 0,
    }
    techniques = {146: "Grenade Shot", 162: "God Hand"}
    return S.Game(lvup, bytes(unitbase), unitno, names, items, item_kinds, techniques)


def made_up_save(code: bytes = b"YEEF", sound: int = 0, b_button: int = 0,
                 with_sentinels: bool = False, extra_block: bool = False) -> bytearray:
    d = bytearray(b"\xff") * S.SIZE
    d[0:S.BODY_END] = bytes(S.BODY_END)
    d[0x04:0x11] = S.MAGIC_EU
    d[0x14:0x18] = code
    struct.pack_into("<I", d, 0x18, 0x19150A04)
    struct.pack_into("<I", d, 0x1C, 0x40)
    d[0x24] = 1
    struct.pack_into("<I", d, 0x48, 0x19150A04)
    struct.pack_into("<I", d, S.DATA_SIZE, S.DATA_SIZE_VALUE)
    struct.pack_into("<I", d, S.S_EXTRA_SIZE, S.EXTRA_SIZE_VALUE)

    if with_sentinels:
        for i in range(0x28, 0x40):
            d[i] = (i * 7) & 0xFF
        for i in range(0x520, 0x9C0):
            d[i] = (i * 13 + 5) & 0xFF
        for i in range(0x4000, 0x4E00):
            d[i] = (i * 17 + 3) & 0xFF

    frames = 216000 + 3600 * 5
    struct.pack_into("<I", d, S.S_FRAMES, frames)
    struct.pack_into("<I", d, S.B_FRAMES, frames)
    d[S.S_CHAPTER] = d[S.B_CHAPTER] = 3
    d[S.S_AREA] = d[S.B_AREA] = 37
    d[S.S_TEAM_COUNT], d[S.S_MEMBERS] = 2, 3
    d[S.S_USER:S.S_USER + 4] = b"MARK"
    d[S.B_USER:S.B_USER + 4] = b"MARK"
    d[S.S_TEAM_NAME:S.S_TEAM_NAME + 6] = b"Raimon"
    d[S.TEAM:S.TEAM + 6] = b"Raimon"
    for field in (S.S_MONEY, S.B_MONEY):
        struct.pack_into("<I", d, field, 1200)
    struct.pack_into("<I", d, S.B_FRIENDSHIP, 300)
    d[S.B_SOUND] = sound
    d[S.B_B_BUTTON] = b_button
    d[S.ITEMS + 1], d[S.ITEMS + 5], d[S.ITEMS + 36], d[S.ITEMS + 62] = 9, 2, 1, 1

    # Three players: uid 1 (Lv 3) and uid 7 (Lv 2) in active lineup; uid 9 (Lv 50) on bench.
    players_data = (
        (1, 45, 3, 37, 41, (146, 162)),
        (7, 10, 2, 30, 35, (146,)),
        (9, CURVE[48], 50, 90, 95, ()),
    )
    for slot, (uid, xp, level, fp, tp, techs) in enumerate(players_data):
        o = S.PLAYERS + slot * S.PLAYER_SIZE
        struct.pack_into("<IH", d, o, xp, uid)
        d[o + S.P_LEVEL] = level
        struct.pack_into("<HH", d, o + S.P_FP, fp, tp)
        if techs:
            struct.pack_into(f"<{len(techs)}H", d, o + S.P_TECHS, *techs)

    struct.pack_into("<2H", d, S.TEAM + S.T_LINEUP, 1, 7)
    struct.pack_into("<2H", d, S.S_FACES, 1, 7)
    d[S.S_LEVEL] = 3  # (3 + 2) / 2 = 2.5 -> 3 (half rounded up; bench uid 9 excluded)

    d[S.LABEL:S.LABEL + 10] = b"mr01b04_mn"
    d[S.PLACE:S.PLACE + 12] = b"School Field"
    d[S.OBJECTIVE:S.OBJECTIVE + 14] = b"Practice hard!"
    d[S.MAP:S.MAP + 7] = b"mr01b04"
    d[S.PREVIOUS_MAP:S.PREVIOUS_MAP + 7] = b"mr01i11"

    if extra_block:
        extra_end = S.BODY_END + S.EXTRA_SIZE_VALUE
        for i in range(S.BODY_END, extra_end):
            d[i] = (i * 11) & 0xFF
        struct.pack_into("<I", d, S.S_EXTRA_CRC, S.crc(d, S.BODY_END, extra_end))

    S.fix_crcs(d)
    return d


class Ie1SaveFormatTest(unittest.TestCase):
    def test_crcs_and_all_european_regions(self):
        for code in S.GAME_CODES:
            with self.subTest(code=code):
                d = made_up_save(code=code)
                self.assertEqual(S.data_end(d), 0x7E04)
                self.assertEqual(struct.unpack_from("<I", d, 0x44)[0], zlib.crc32(bytes(d[0xC0:0x7E04])))
                self.assertEqual(struct.unpack_from("<I", d, 0x40)[0], zlib.crc32(bytes(d[0x44:0xC0])))
                self.assertEqual(struct.unpack_from("<I", d, 0x00)[0], zlib.crc32(bytes(d[0x04:0x40])))
                self.assertTrue(all(a == b for a, b in S.verify(d).values()))

    def test_optional_extra_block_crc(self):
        d = made_up_save(extra_block=True)
        crcs = S.verify(d)
        self.assertIn("extra", crcs)
        self.assertEqual(crcs["extra"][0], crcs["extra"][1])
        # Editing main body keeps extra block and its CRC valid.
        S.apply(d, ["money=2000"])
        self.assertTrue(all(a == b for a, b in S.verify(d).values()))
        # Corrupting the extra block fails verify and apply.
        d[S.BODY_END + 10] ^= 0x01
        with self.assertRaises(S.SaveError):
            S.verify(d)
        with self.assertRaises(S.SaveError):
            S.apply(d, ["money=100"])

    def test_info_reads_all_confirmed_fields(self):
        out = S.info(made_up_save(sound=1, b_button=1), made_up_game())
        self.assertEqual(out["header"]["magic"], "INAZUMA_11_EU")
        self.assertEqual(out["header"]["game_code"], "YEEF")
        self.assertEqual(out["header"]["data_size"], "0x7dc4")
        self.assertEqual(out["header"]["data_end"], "0x7e04")
        self.assertEqual(out["header"]["crc_ok"], {"header": True, "summary": True, "data": True})
        self.assertEqual(out["summary"]["play_time"], "1:05")
        self.assertEqual(out["summary"]["team_count"], 2)
        self.assertEqual(out["summary"]["members"], 3)
        self.assertEqual(out["summary"]["level"], 3)
        self.assertEqual(out["summary"]["user"], "MARK")
        self.assertEqual(out["summary"]["team"], "Raimon")
        self.assertEqual((out["money"], out["friendship"], out["chapter"], out["area"]), (1200, 300, 3, 37))
        self.assertEqual(out["settings"], {"sound": 1, "b_button": 1})
        self.assertEqual(out["place"]["map"], "mr01b04")
        self.assertEqual(out["place"]["previous_map"], "mr01i11")
        self.assertEqual(out["place"]["label"], "mr01b04_mn")
        self.assertEqual(out["items"], [
            {"id": 1, "count": 9, "name": "Water", "kind": "drink", "locked": False},
            {"id": 5, "count": 2, "name": "Bar", "kind": "food", "locked": False},
            {"id": 36, "count": 1, "name": "Soccer Magazine", "kind": "story", "locked": True},
            {"id": 62, "count": 1, "name": "Keycard 1", "kind": "key", "locked": True},
        ])
        keeper = out["players"][0]
        self.assertEqual((keeper["uid"], keeper["name"], keeper["level"], keeper["level_from_xp"]), (1, "Keeper", 3, 3))
        self.assertEqual((keeper["fp"], keeper["tp"]), (37, 41))
        self.assertEqual(keeper["techniques"], [146, 162])
        self.assertEqual(keeper["technique_names"], ["Grenade Shot", "God Hand"])
        self.assertEqual(out["team"]["lineup"][:3], [1, 7, 0])

    def test_set_edits_every_confirmed_field_and_preserves_unrelated_bytes(self):
        orig = made_up_save(code=b"YEEP", sound=0, b_button=0, with_sentinels=True)
        d = bytearray(orig)
        game = made_up_game()

        S.apply(d, [
            "money=5000",
            "friendship=777",
            "item.5=99",
            "player.7.level=10",
            "sound=headphones",
            "b_button=walk",
        ], game)
        self.assertTrue(all(a == b for a, b in S.verify(d).values()))

        out = S.info(d, game)
        self.assertEqual((out["money"], out["summary"]["money"], out["friendship"]), (5000, 5000, 777))
        self.assertEqual(next(i for i in out["items"] if i["id"] == 5)["count"], 99)
        forward = out["players"][1]
        self.assertEqual((forward["level"], forward["xp"], forward["fp"], forward["tp"]), (10, CURVE[8], 30, 35))
        # Summary team level: (3 + 10) / 2 = 6.5 -> 7 (bench player Lv 50 is ignored).
        self.assertEqual(out["summary"]["level"], 7)
        self.assertEqual(out["settings"], {"sound": 1, "b_button": 1})

        # Verify no unrelated byte anywhere in the 64 KiB image changed.
        p7 = S.PLAYERS + 1 * S.PLAYER_SIZE
        allowed = (
            set(range(0x40, 0x48))           # summary + body CRCs
            | {S.S_LEVEL}
            | set(range(S.S_MONEY, S.S_MONEY + 4))
            | {S.ITEMS + 5}
            | set(range(S.B_MONEY, S.B_MONEY + 4))
            | set(range(S.B_FRIENDSHIP, S.B_FRIENDSHIP + 4))
            | {S.B_SOUND, S.B_B_BUTTON}
            | set(range(p7, p7 + 4))         # player 7 XP
            | {p7 + S.P_LEVEL}               # player 7 level
        )
        for i in range(S.SIZE):
            if i not in allowed:
                self.assertEqual(d[i], orig[i], f"unexpected byte diff at {i:#x}")

        # Edit player 1 by XP directly: level 10 starts at 810, level 11 at 1000.
        S.apply(d, ["player.1.xp=1000", "sound=0", "b_button=0"], game)
        out2 = S.info(d, game)
        self.assertEqual((out2["players"][0]["level"], out2["players"][0]["xp"]), (11, 1000))
        self.assertEqual(out2["summary"]["level"], 11)  # (11 + 10) / 2 = 10.5 -> 11
        self.assertEqual(out2["settings"], {"sound": 0, "b_button": 0})

        # Revert everything back to original values -> byte-for-byte identical to orig!
        S.apply(d, ["money=1200", "friendship=300", "item.5=2", "player.1.xp=45", "player.7.xp=10"], game)
        self.assertEqual(d, orig)

    def test_rejects_yeej_and_unsupported_headers(self):
        jp = made_up_save(code=b"YEEJ")
        with self.assertRaises(S.SaveError) as ctx:
            S.check(jp)
        self.assertIn("YEEJ", str(ctx.exception))
        with self.assertRaises(S.SaveError):
            S.apply(jp, ["money=1"])

        # Unverified European code (e.g. German YEED) rejected.
        de = made_up_save(code=b"YEED")
        with self.assertRaises(S.SaveError):
            S.check(de)

        # IE2 save rejected.
        ie2 = bytearray(made_up_save())
        ie2[4:18] = b"INAZUMA2_12_EU"
        ie2[0x14:0x18] = b"BEEF"
        with self.assertRaises(S.SaveError):
            S.check(ie2)

        # Blank/empty summary rejected.
        blank = bytearray(made_up_save())
        blank[0x40:0xC0] = b"\xff" * 0x80
        with self.assertRaises(S.SaveError):
            S.check(blank)

        # Wrong data_size (e.g. IE2's 0x7F0C) rejected.
        bad_sz = bytearray(made_up_save())
        struct.pack_into("<I", bad_sz, S.DATA_SIZE, 0x7F0C)
        with self.assertRaises(S.SaveError):
            S.check(bad_sz)

        # Wrong file length rejected.
        with self.assertRaises(S.SaveError):
            S.check(bytes(0x8000))

    def test_rejects_invalid_crcs(self):
        for label, flip in (("header", 0x20), ("summary", 0x55), ("data", 0x200)):
            with self.subTest(section=label):
                bad = made_up_save()
                bad[flip] ^= 0x01
                snapshot = bytes(bad)
                crcs = S.check(bad)
                self.assertFalse(crcs[label][0] == crcs[label][1])
                with self.assertRaises(S.SaveError):
                    S.verify(bad)
                with self.assertRaises(S.SaveError):
                    S.apply(bad, ["money=10"])
                self.assertEqual(bytes(bad), snapshot)

    def test_rejects_locked_story_items_and_bad_values(self):
        game = made_up_game()
        bad_edits = (
            "chapter=4",
            "money=-1",
            "money=1000000",
            "friendship=-1",
            "friendship=1000000",
            "item.1=100",
            "item.2=1",       # not in item.dat
            "item.0=1",       # reserved kind 0
            "item.512=1",     # reserved kind 0
            "item.36=0",      # locked story item
            "item.36=5",      # locked story item
            "item.62=0",      # locked key item
            "item.1024=1",    # out of range
            "player.7.level=0",
            "player.7.level=100",
            "player.8.level=3",   # uid not in save
            "player.1.fp=10",
            "sound=2",
            "sound=stereo",
            "b_button=2",
            "b_button=jump",
            "money",
        )
        for bad in bad_edits:
            with self.subTest(bad=bad):
                d = made_up_save()
                snapshot = bytes(d)
                with self.assertRaises(S.SaveError):
                    S.apply(d, [bad], game)
                self.assertEqual(bytes(d), snapshot)

        # Atomic rollback when a second assignment in the same call fails.
        d = made_up_save()
        snapshot = bytes(d)
        with self.assertRaises(S.SaveError):
            S.apply(d, ["money=5000", "item.36=0"], game)
        self.assertEqual(bytes(d), snapshot)

        # Player XP/level edits require --game.
        with self.assertRaises(S.SaveError):
            S.apply(made_up_save(), ["player.1.level=5"])

    def test_slot_limit_is_100(self):
        # Slot 99 (0x124C + 99 * 0x70 = 0x3D9C) is the last valid player slot before TEAM (0x3E0C).
        self.assertEqual(S.PLAYERS + S.PLAYER_SLOTS * S.PLAYER_SIZE, S.TEAM)
        d = made_up_save()
        o99 = S.PLAYERS + 99 * S.PLAYER_SIZE
        struct.pack_into("<IH", d, o99, 10, 12)
        d[o99 + S.P_LEVEL] = 2
        S.fix_crcs(d)
        self.assertEqual(S.find_player(d, 12), o99)
        S.apply(d, ["player.12.level=5"], made_up_game())
        self.assertEqual(d[o99 + S.P_LEVEL], 5)

    def test_cli_keeps_input(self):
        with tempfile.TemporaryDirectory() as tmp:
            save, out = Path(tmp) / "a.sav", Path(tmp) / "b.sav"
            save.write_bytes(bytes(made_up_save()))
            before = save.read_bytes()
            self.assertEqual(S.main(["set", str(save), str(save), "money=1"]), 1)
            self.assertEqual(S.main(["set", str(save), str(out), "money=1", "item.1=3", "sound=1", "b_button=1"]), 0)
            self.assertEqual(save.read_bytes(), before)
            parsed = S.info(out.read_bytes())
            self.assertEqual(parsed["money"], 1)
            self.assertEqual(parsed["settings"], {"sound": 1, "b_button": 1})
            self.assertEqual(S.main(["set", str(save), str(out), "chapter=3"]), 1)


@unittest.skipUnless(SAVES and Path(SAVES).is_dir(), "IE1_SAVES (a folder of the player's own .sav files) not set")
class OwnSavesTest(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.saves = []
        for f in sorted(Path(SAVES).glob("*.sav")):
            d = f.read_bytes()
            if len(d) == S.SIZE and d[4:17] == S.MAGIC_EU and d[0x14:0x18] in S.GAME_CODES and any(b != 0xFF for b in d[0x40:0xC0]):
                cls.saves.append((f.name, d))
        cls.game = S.Game.load(PAK) if PAK.exists() else None

    def test_saves(self):
        self.assertTrue(self.saves, f"no European IE1 save in {SAVES}")
        for name, d in self.saves:
            with self.subTest(name):
                self.assertTrue(all(a == b for a, b in S.verify(d).values()))
                self.assertEqual(S.data_end(d), S.BODY_END)
                self.assertEqual(S.u32(d, S.S_MONEY), S.u32(d, S.B_MONEY))
                self.assertEqual(S.u32(d, S.S_FRAMES), S.u32(d, S.B_FRAMES))
                self.assertEqual(d[S.S_CHAPTER], d[S.B_CHAPTER])
                self.assertEqual(d[S.S_AREA], d[S.B_AREA])
                self.assertEqual(d[S.S_TEAM_COUNT], sum(1 for u in S.lineup(d) if u))
                self.assertEqual(d[S.S_LEVEL], S.team_level(d))
                again = bytearray(d)
                S.apply(again, [])
                self.assertEqual(bytes(again), d)
                if self.game:
                    for p in S.info(d, self.game)["players"]:
                        self.assertEqual(p["level"], p["level_from_xp"], p["uid"])


if __name__ == "__main__":
    unittest.main()
