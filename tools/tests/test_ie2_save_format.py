"""IE2's save file (tools/ie2_save.py, docs/modding/IE2-SAVE.md).

Without any save: a save is made up here (header, summary, inventory, two players, the team list)
with its three CRC32s, then read and changed; levels come from a made-up experience curve. Nothing
of a real save or of the game is in this repository.

With saves of the player's own (IE2_SAVES=<folder of .sav files>, skipped otherwise): every save of
the folder has its three CRCs right, the summary agrees with the data (money, play time, chapter,
area, the team level computed from the players' levels), and writing it again without changes gives
the same bytes. With the game's data package too (build/ie2fr.pak), every player's level is the one
his experience gives on his curve.
"""
import os
import struct
import sys
import tempfile
import unittest
import zlib
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
import ie2_save as S  # noqa: E402

ROOT = Path(__file__).resolve().parents[2]
PAK = ROOT / "build" / "ie2fr.pak"
SAVES = os.environ.get("IE2_SAVES")

CURVE = [10 * n * n for n in range(1, S.LEVELS + 1)]  # level 2 at 10, level 3 at 40...


def made_up_game() -> S.Game:
    lvup = struct.pack(f"<{2 * S.LEVELS}I", *([0] * S.LEVELS + CURVE))  # curve 1
    unitbase = bytearray(96 * 4)
    unitno = struct.pack("<4H", 0, 1, 7, 9)  # records 1, 2, 3 are uids 1, 7, 9
    for k in (1, 2, 3):
        unitbase[k * 96 + 0x40] = 1
    return S.Game(lvup, bytes(unitbase), unitno, {1: "Keeper", 7: "Forward"}, {1: "Water", 5: "Bar"})


def made_up_save() -> bytearray:
    d = bytearray(b"\xff") * S.SIZE
    d[0:0x40] = bytes(0x40)
    d[4:18] = b"INAZUMA2_12_EU"
    d[0x14:0x18] = b"BEEF"
    d[0x40:0x7F4C] = bytes(0x7F4C - 0x40)
    struct.pack_into("<I", d, S.DATA_SIZE, 0x7F0C)
    struct.pack_into("<I", d, S.S_FRAMES, 216000 + 3600 * 5)
    struct.pack_into("<I", d, S.B_FRAMES, 216000 + 3600 * 5)
    d[S.S_CHAPTER] = d[S.B_CHAPTER] = 3
    d[S.S_TEAM_COUNT], d[S.S_MEMBERS] = 2, 2
    d[S.S_TEAM_NAME:S.S_TEAM_NAME + 6] = b"Raimon"
    d[S.TEAM:S.TEAM + 6] = b"Raimon"
    for field in (S.S_MONEY, S.B_MONEY):
        struct.pack_into("<I", d, field, 1200)
    struct.pack_into("<I", d, S.B_FRIENDSHIP, 300)
    d[S.ITEMS + 1], d[S.ITEMS + 5] = 9, 2
    for slot, (uid, xp, level, techs) in enumerate(((1, 45, 3, (162, 182)), (7, 10, 2, (30,)))):
        o = S.PLAYERS + slot * S.PLAYER_SIZE
        struct.pack_into("<IH", d, o, xp, uid)
        d[o + S.P_LEVEL] = level
        struct.pack_into("<HH", d, o + S.P_FP, 40, 50)
        struct.pack_into(f"<{len(techs)}H", d, o + S.P_TECHS, *techs)
    struct.pack_into("<2H", d, S.TEAM + S.T_LINEUP, 1, 7)
    d[S.S_LEVEL] = 3  # (3 + 2) / 2, half rounded up
    S.fix_crcs(d)
    return d


class MadeUpSaveTest(unittest.TestCase):
    def test_crcs(self):
        d = made_up_save()
        self.assertEqual(struct.unpack_from("<I", d, 0x44)[0], zlib.crc32(bytes(d[0xC0:0x7F4C])))
        self.assertEqual(struct.unpack_from("<I", d, 0x40)[0], zlib.crc32(bytes(d[0x44:0xC0])))
        self.assertEqual(struct.unpack_from("<I", d, 0x00)[0], zlib.crc32(bytes(d[0x04:0x40])))
        self.assertTrue(all(a == b for a, b in S.check(d).values()))

    def test_info(self):
        out = S.info(made_up_save(), made_up_game())
        self.assertEqual(out["summary"]["play_time"], "1:05")
        self.assertEqual((out["money"], out["friendship"], out["chapter"]), (1200, 300, 3))
        self.assertEqual(out["items"], [{"id": 1, "count": 9, "name": "Water"}, {"id": 5, "count": 2, "name": "Bar"}])
        keeper = out["players"][0]
        self.assertEqual((keeper["uid"], keeper["name"], keeper["level"], keeper["level_from_xp"]), (1, "Keeper", 3, 3))
        self.assertEqual(keeper["techniques"], [162, 182])
        self.assertEqual(out["team"]["lineup"][:3], [1, 7, 0])

    def test_set(self):
        d, game = made_up_save(), made_up_game()
        S.apply(d, ["money=5000", "friendship=7", "item.5=99", "player.7.level=10"], game)
        self.assertTrue(all(a == b for a, b in S.check(d).values()))
        out = S.info(d, game)
        self.assertEqual((out["money"], out["summary"]["money"], out["friendship"]), (5000, 5000, 7))
        self.assertEqual(out["items"][1]["count"], 99)
        forward = out["players"][1]
        self.assertEqual((forward["level"], forward["xp"]), (10, CURVE[8]))
        self.assertEqual(out["summary"]["level"], 7)  # (3 + 10) / 2 = 6.5
        S.apply(d, ["player.1.xp=1000"], game)  # level 10 starts at 810, level 11 at 1000
        self.assertEqual(S.info(d, game)["players"][0]["level"], 11)

    def test_refused(self):
        game = made_up_game()
        for bad in ("chapter=4", "money=-1", "money=99999999", "item.1=100", "item.2=1", "item.1024=1",
                    "player.7.level=0", "player.7.level=100", "player.8.level=3", "player.1.fp=10", "money"):
            with self.subTest(bad), self.assertRaises(S.SaveError):
                S.apply(made_up_save(), [bad], game)
        with self.assertRaises(S.SaveError):  # the levels need the game
            S.apply(made_up_save(), ["player.1.level=5"])
        with self.assertRaises(S.SaveError):
            S.check(bytes(S.SIZE))

    def test_cli_keeps_input(self):
        with tempfile.TemporaryDirectory() as tmp:
            save, out = Path(tmp) / "a.sav", Path(tmp) / "b.sav"
            save.write_bytes(bytes(made_up_save()))
            before = save.read_bytes()
            self.assertEqual(S.main(["set", str(save), str(save), "money=1"]), 1)
            self.assertEqual(S.main(["set", str(save), str(out), "money=1", "item.1=3"]), 0)
            self.assertEqual(save.read_bytes(), before)
            self.assertEqual(S.info(out.read_bytes())["money"], 1)
            self.assertEqual(S.main(["set", str(save), str(out), "level=3"]), 1)


@unittest.skipUnless(SAVES and Path(SAVES).is_dir(), "IE2_SAVES (a folder of the player's own .sav files) not set")
class OwnSavesTest(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.saves = []
        for f in sorted(Path(SAVES).glob("*.sav")):
            d = f.read_bytes()
            if len(d) == S.SIZE and d[4:13] == b"INAZUMA2_" and any(b != 0xFF for b in d[0x40:0xC0]):
                cls.saves.append((f.name, d))
        cls.game = S.Game.load(PAK) if PAK.exists() else None

    def test_saves(self):
        self.assertTrue(self.saves, f"no IE2 save in {SAVES}")
        for name, d in self.saves:
            with self.subTest(name):
                self.assertTrue(all(a == b for a, b in S.check(d).values()))
                u32 = lambda o: struct.unpack_from("<I", d, o)[0]  # noqa: E731
                self.assertEqual(S.data_end(d), 0x7F4C)
                self.assertEqual(u32(S.S_MONEY), u32(S.B_MONEY))
                self.assertEqual(u32(S.S_FRAMES), u32(S.B_FRAMES))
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
