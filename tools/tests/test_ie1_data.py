"""IE1's tables as JSON and back into a mod (tools/ie1_data.py, on top of tools/ie2_data.py).

Without the game: the music bytes of IE1's games.dat (0x12 the sequence P<n>, 0x13 SR_<nnn>) are read
from and written to made-up records. With the game's data package (build/ie1.pak, made from the
player's own dump): export finds Mark Evans (goalkeeper, earth, "Main céleste"), Raimon and the Royal
Academy, the first match of the story (against the Royal Academy, P01 with SR_001), the school shop;
applying the JSON unchanged makes no patch (team 21 has an empty first place, which stays); an edited
name, stat, price and music come back through export --mod, in games.dat of data_iz/logic/fr/. Nothing
of the game is kept: the files are in a temporary folder.
"""
import json
import struct
import sys
import tempfile
import unittest
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
import ie1_data  # noqa: E402
import ie2_data  # noqa: E402

ROOT = Path(__file__).resolve().parents[2]
PAK = ROOT / "build" / "ie1.pak"


class MusicTest(unittest.TestCase):
    def games(self) -> tuple[bytearray, bytes]:
        games = bytearray(ie2_data.MATCH_SIZE * 3)
        for k, (opponent, music, second) in enumerate([(2, 1, 1), (3, 7, 0), (0, 9, 9)]):
            o = k * ie2_data.MATCH_SIZE
            struct.pack_into("<H", games, o, opponent)
            games[o + 0x12], games[o + 0x13] = music, second
        team = bytearray(ie2_data.TEAM_SIZE)
        team[0:6] = b"Royal\0"
        struct.pack_into("<H", team, 0x20, 2)
        return games, bytes(team)

    def test_read(self):
        games, team = self.games()
        first, second = ie1_data.matches(bytes(games), team)
        self.assertEqual((first["opponent_name"], first["music"], first["music_track"], first["music_sr"], first["music_sr_track"]),
                         ("Royal", 1, "P01", 1, "SR_001"))
        self.assertEqual((second["music"], second["music_track"]), (7, "P07"))
        self.assertNotIn("music_sr", second)

    def test_write(self):
        games, _ = self.games()
        ie1_data.apply_matches(games, [{"id": 1, "music_sr": 1, "level": 30}, {"id": 0, "music": 7, "music_sr": 0}])
        self.assertEqual((games[0x12], games[0x13]), (7, 0))
        self.assertEqual((games[48 + 0x12], games[48 + 0x13], games[48 + 3]), (7, 1, 30))
        for bad in ({"music": 9}, {"music_sr": 9}):  # only in a record without an opponent
            with self.assertRaises(SystemExit, msg=bad):
                ie1_data.apply_matches(games, [{"id": 0, **bad}])

    def test_letters(self):
        self.assertEqual(ie2_data.decode(ie2_data.encode("Mark Evans", 32)), "Mark Evans")


@unittest.skipUnless(PAK.exists(), "build/ie1.pak is missing")
class GameTest(unittest.TestCase):
    def run_tool(self, *args):
        sys.argv = ["ie1_data.py", *map(str, args)]
        self.assertEqual(ie1_data.main(), 0)

    def test_export_and_apply(self):
        with tempfile.TemporaryDirectory() as t:
            t = Path(t)
            self.run_tool("export", PAK, t / "d.json")
            doc = json.loads((t / "d.json").read_text(encoding="utf-8"))
            self.assertEqual(doc["game"], "ie1")
            mark, axel = doc["players"][1], doc["players"][10]
            self.assertEqual((mark["name"], mark["position"], mark["element"]), ("Mark Evans", "GK", "earth"))
            self.assertEqual((axel["name"], axel["position"], axel["element"]), ("Axel Blaze", "FW", "fire"))
            god_hand = next(x for x in doc["techniques"] if x["name"] == "Main céleste")
            self.assertEqual((god_hand["type"], god_hand["element"]), ("catch", "earth"))
            self.assertIn(god_hand["id"], [k for k, _ in mark["techniques"]])
            raimon, royal = doc["teams"][0], doc["teams"][1]
            self.assertEqual((raimon["name"], raimon["captain_name"]), ("Raimon", "Mark Evans"))
            self.assertEqual((royal["name"], royal["captain_name"]), ("Royal Academy", "Jude Sharp"))
            self.assertEqual(len(doc["formations"]), 42)
            first = doc["matches"][0]
            self.assertEqual((first["id"], first["opponent_name"], first["music_track"], first["music_sr_track"]),
                             (1, "Royal Academy", "P01", "SR_001"))
            water = next(x for x in doc["items"] if x["id"] == 1)
            self.assertEqual((water["name"], water["kind"], water["price"]), ("Eau minérale", "drink", 25))
            school = doc["shops"][0]
            self.assertEqual((school["name"], school["items"][0]["name"]), ("Boutique du collège", "Lait"))
            king = next(x for x in doc["players"] if x["name"] == "Joseph King")
            self.assertEqual(doc["transfer_prices"][king["price"] - 1]["id"], king["price"])
            self.run_tool("apply", PAK, t / "d.json", t / "same")
            self.assertFalse((t / "same" / "files").exists())
            (t / "edit.json").write_text(json.dumps({"players": [{"id": 1, "short": "Marco", "kick": [50, 72, 5]}],
                                                     "matches": [{"id": 1, "music": 7, "music_sr": 0}],
                                                     "items": [{"id": 1, "price": 5}]}))
            self.run_tool("apply", PAK, t / "edit.json", t / "mod")
            self.assertIn("game = YEEF", (t / "mod" / "mod.ini").read_text(encoding="utf-8"))
            self.assertEqual(sorted(f.name for f in (t / "mod" / "files" / ie2_data.LOGIC).iterdir()),
                             ["games.dat.bps", "item.dat.bps", "unitbase.dat.bps", "unitstat.dat.bps", "usearch.dat.bps"])
            self.run_tool("export", PAK, t / "e.json", "--mod", t / "mod")
            doc = json.loads((t / "e.json").read_text(encoding="utf-8"))
            self.assertEqual((doc["players"][1]["short"], doc["players"][1]["kick"]), ("Marco", [50, 72, 5]))
            self.assertEqual((doc["matches"][0]["music_track"], "music_sr" in doc["matches"][0]), ("P07", False))
            self.assertEqual(next(x for x in doc["items"] if x["id"] == 1)["price"], 5)


if __name__ == "__main__":
    unittest.main()
