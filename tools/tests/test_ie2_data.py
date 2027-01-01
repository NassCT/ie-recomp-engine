"""IE2's players and techniques as JSON and back into a mod (tools/ie2_data.py, roadmap 4.1.b/c).

Without the game: the fields are read from and written to made-up records. With the game's data
package (build/ie2fr.pak, made from the player's own dump): export finds Mark Evans (goalkeeper,
earth, God Hand "Main céleste" from level 1), Axel Blaze and Royal Academy (Joseph King in goal and
captain, through the players' uids of unitno.dat); applying the JSON unchanged makes no
patch; an edited name and an edited technique come back through export --mod. With the build: the
first match of the story (games.dat record 35) is played against Zeus when the mod says so (the top
screen shows "Zeus" where it says "???" at frame 62 350 of the route of test_ie2_match1.py). Nothing
of the game is kept: the files are in a temporary folder.
"""
import json
import os
import shutil
import struct
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
import ie2_data  # noqa: E402

from .test_ie2_newgame import EXE, GAME, read_bmp  # noqa: E402

ROOT = Path(__file__).resolve().parents[2]
PAK = ROOT / "build" / "ie2fr.pak"


def unit_record(name: bytes, short: bytes, position: int, element: int) -> bytes:
    r = bytearray(ie2_data.UNIT_SIZE)
    r[0:len(name)] = name
    r[0x20:0x20 + len(short)] = short
    r[0x40], r[0x41], r[0x52], r[0x55], r[0x5A] = 1, 3, 1, position << 4, element
    struct.pack_into("<H", r, 0x5E, 7)
    return bytes(r)


class FieldsTest(unittest.TestCase):
    def setUp(self):
        self.unit = bytes(ie2_data.UNIT_SIZE) + unit_record(b"Jean \xba", b"Jean", 4, 3)  # 0xBA: é
        s = bytearray(ie2_data.STAT_SIZE * 2)
        struct.pack_into("<HHH", s, 80, 30, 150, 2)
        struct.pack_into("<HHH", s, 88, 40, 160, 1)
        s[80 + 0x10:80 + 0x13] = bytes((10, 70, 3))
        struct.pack_into("<HH", s, 80 + 0x2C, 162, 1)
        self.stat = bytes(s)

    def test_read(self):
        (p,) = ie2_data.players(self.unit, self.stat)
        self.assertEqual((p["id"], p["name"], p["short"], p["team"]), (1, "Jean é", "Jean", 3))
        self.assertEqual((p["position"], p["element"], p["sex"], p["number"]), ("DF", "fire", "male", 7))
        self.assertEqual((p["fp"], p["tp"], p["kick"]), ([30, 150, 2], [40, 160, 1], [10, 70, 3]))
        self.assertEqual(p["techniques"], [[162, 1], [0, 0], [0, 0], [0, 0]])

    def test_write(self):
        unit, stat = bytearray(self.unit), bytearray(self.stat)
        ie2_data.apply_players(unit, stat, [{"id": 1, "name": "Zoé", "position": "FW", "element": "wind",
                                             "kick": [20, 90, 1], "techniques": [[5, 2], [6, 9], [0, 0], [0, 0]]}])
        (p,) = ie2_data.players(bytes(unit), bytes(stat))
        self.assertEqual((p["name"], p["short"], p["position"], p["element"]), ("Zoé", "Jean", "FW", "wind"))
        self.assertEqual((p["kick"], p["techniques"][:2]), ([20, 90, 1], [[5, 2], [6, 9]]))
        self.assertEqual(unit[96 + 0x40:96 + 0x55], self.unit[96 + 0x40:96 + 0x55])  # the rest is kept
        with self.assertRaises(SystemExit):
            ie2_data.apply_players(unit, stat, [{"id": 1, "position": "striker"}])
        with self.assertRaises(SystemExit):
            ie2_data.apply_players(unit, stat, [{"id": 1, "name": "x" * 32}])

    def test_search(self):
        """usearch.dat, the game's player search, follows the player: name, short name, element, position."""
        uids = struct.pack("<HH", 0, 7)
        search = bytearray(ie2_data.SEARCH_SIZE * 3)
        for k in (0, 2):  # two records for uid 7, one for uid 9
            r = k * ie2_data.SEARCH_SIZE
            search[r:r + 5], search[r + 0x10:r + 0x16] = b"Eager", b"Jean \xba"
            search[r + 0x28], search[r + 0x2D] = 3, 2
            struct.pack_into("<H", search, r + 0x2A, 7)
        struct.pack_into("<H", search, ie2_data.SEARCH_SIZE + 0x2A, 9)
        (p,) = ie2_data.players(self.unit, self.stat, uids, bytes(search))
        self.assertEqual(p["nickname"], "Eager")
        unit, stat = bytearray(self.unit), bytearray(self.stat)
        edit = [{"id": 1, "name": "Zoé", "short": "Rapide", "position": "FW", "element": "wind"}]
        ie2_data.apply_players(unit, stat, edit)
        ie2_data.apply_search(search, bytes(unit), uids, edit)
        for k in (0, 2):
            r = search[k * ie2_data.SEARCH_SIZE:(k + 1) * ie2_data.SEARCH_SIZE]
            self.assertEqual((ie2_data.decode(r[:16]), ie2_data.decode(r[0x10:0x28]), r[0x28], r[0x2D]), ("Rapide", "Zoé", 1, 4))
        self.assertEqual(bytes(search[ie2_data.SEARCH_SIZE:ie2_data.SEARCH_SIZE + 0x28]), bytes(0x28))
        edit = [{"id": 1, "short": "x" * 20}]  # cut to what the search holds
        ie2_data.apply_players(unit, stat, edit)
        ie2_data.apply_search(search, bytes(unit), uids, edit)
        self.assertEqual(bytes(search[:16]), b"x" * 15 + b"\0")

    def test_teams(self):
        unit = bytes(ie2_data.UNIT_SIZE) + unit_record(b"Jean", b"Jean", 4, 3)
        uids = struct.pack("<HH", 0, 7)  # record 1 is uid 7
        team = bytearray(ie2_data.TEAM_SIZE)
        team[0:6] = b"Raimon"
        struct.pack_into("<H", team, 0x2E, 7)
        struct.pack_into("<HBB", team, 0x40, 7, 10, 1)
        (t,) = ie2_data.teams(bytes(team), unit, uids)
        self.assertEqual(t, {"id": 0, "name": "Raimon", "number": 0, "formation": 0, "kit": 0, "equipment": [0, 0, 0], "captain": 7, "captain_name": "Jean",
                             "members": [{"uid": 7, "number": 10, "player": "Jean"}]})
        ie2_data.apply_teams(team, [{"id": 0, "formation": 6, "kit": 37, "equipment": [151, 151, 201], "members": [{"uid": 9, "number": 4}, {"uid": 7}]}])
        (t,) = ie2_data.teams(bytes(team), unit, uids)
        self.assertEqual([(m["uid"], m["number"]) for m in t["members"]], [(9, 4), (7, 0)])
        self.assertEqual((t["formation"], t["kit"], t["equipment"]), (6, 37, [151, 151, 201]))
        # An empty place between two players stays empty when they are as many.
        struct.pack_into("<HB", team, 0x48, 0, 3)
        struct.pack_into("<HB", team, 0x50, 7, 5)
        ie2_data.apply_teams(team, [{"id": 0, "members": [{"uid": 9}, {"uid": 8}]}])
        self.assertEqual([struct.unpack_from("<HB", team, 0x40 + 8 * i) for i in range(3)], [(9, 4), (0, 3), (8, 5)])

    def test_techniques(self):
        cmd = bytearray(ie2_data.COMMAND_SIZE * 2)
        cmd[28], cmd[28 + 8] = 7, 3
        struct.pack_into("<HBB", cmd, 28 + 4, 30, 55, 3)
        struct.pack_into("<HH", cmd, 28 + 0x14, 1, 2)
        strs = bytes(32) + b"Tir \xbapique".ljust(32, b"\0")
        (t,) = ie2_data.techniques(bytes(cmd), strs)
        self.assertEqual(t, {"id": 1, "name": "Tir épique", "type": "shoot", "tp": 30, "power": 55, "element": "fire",
                             "players": 1})
        ie2_data.apply_techniques(cmd, [{"id": 1, "power": 99, "element": "earth"}])
        (t,) = ie2_data.techniques(bytes(cmd), strs)
        self.assertEqual((t["tp"], t["power"], t["element"], cmd[28 + 7]), (30, 99, "earth", 3))
        ie2_data.apply_techniques(cmd, [{"id": 1, "players": 2}])  # with anyone: the game's "no condition"
        self.assertEqual((cmd[28 + 0x0A], cmd[28 + 0x0B], cmd[28 + 0x0C]), (1, 0x17, 1))
        self.assertNotIn("partner", ie2_data.techniques(bytes(cmd), strs)[0])
        ie2_data.apply_techniques(cmd, [{"id": 1, "partner": {"technique": 0x105}}, {"id": 1, "players": 2}])
        self.assertEqual(ie2_data.techniques(bytes(cmd), strs)[0]["partner"], {"technique": 0x105})
        ie2_data.apply_techniques(cmd, [{"id": 1, "partner": {"element": "wind"}}])
        self.assertEqual(ie2_data.techniques(bytes(cmd), strs)[0]["partner"], {"element": "wind"})
        ie2_data.apply_techniques(cmd, [{"id": 1, "partner": {"list": 27}}])  # partners from cmd_cond.dat 27
        self.assertEqual((cmd[28 + 0x0B], cmd[28 + 0x0C]), (0x51, 27))
        self.assertEqual(ie2_data.techniques(bytes(cmd), strs)[0]["partner"], {"list": 27})

    def test_partner_lists(self):
        unit = bytearray(ie2_data.UNIT_SIZE * 3)
        unit[96:96 + 4], unit[192:192 + 4] = b"Jean", b"Paul"
        uids = struct.pack("<3H", 0, 1, 10)
        cond = bytearray(ie2_data.COND_SIZE * 3)
        cond[12:16] = bytes((4, 0x42, 1, 1)); struct.pack_into("<4H", cond, 16, 1, 10, 0, 0)
        cond[24:28] = bytes((7, 0x21, 1, 0)); struct.pack_into("<4H", cond, 28, 10, 1, 0, 0)  # one uid counts
        self.assertEqual(ie2_data.partner_lists(bytes(cond), bytes(unit), uids), [
            {"id": 1, "players": [{"uid": 1, "player": "Jean"}, {"uid": 10, "player": "Paul"}]},
            {"id": 2, "players": [{"uid": 10, "player": "Paul"}]}])

    def test_matches(self):
        """games.dat 0x0A (the rule: gamerule.dat record 4 times the byte), 0x0C (the half the match starts in),
        0x12 (the music, sequence P<n>) and
        0x14 (the script): each takes only a value that the game has (a rule record that is not empty; music and
        script of another match)."""
        games = bytearray(ie2_data.MATCH_SIZE * 3)
        for k, (opponent, rule, music, script) in enumerate([(0, 0, 0, 0), (35, 1, 11, 0x016E5D4F), (36, 2, 18, 0x016E5D51)]):
            o = k * ie2_data.MATCH_SIZE
            struct.pack_into("<H", games, o, opponent)
            games[o + 0x0A], games[o + 0x0C], games[o + 0x10] = rule, 1, 0x80
            struct.pack_into("<HI", games, o + 0x12, music, script)
        gamerule = bytearray(ie2_data.RULE_SIZE * 12)
        gamerule[4 * ie2_data.RULE_SIZE] = gamerule[8 * ie2_data.RULE_SIZE] = 1
        team = bytearray(ie2_data.TEAM_SIZE)
        team[0:4] = b"Spy\0"
        struct.pack_into("<H", team, 0x20, 35)
        m = ie2_data.matches(bytes(games), bytes(team))[0]
        self.assertEqual((m["id"], m["opponent_name"], m["rule"], m["start_half"], m["vs_screen"], m["music"], m["music_track"],
                          m["script"]), (1, "Spy", 4, 1, True, 11, "P11", 0x016E5D4F))
        ie2_data.apply_matches(games, [{"id": 1, "rule": 8, "start_half": 2, "vs_screen": False, "music": 18,
                                        "script": 0x016E5D51}], gamerule)
        self.assertEqual((games[48 + 0x0A], games[48 + 0x0C], games[48 + 0x10]), (2, 2, 0x81))
        self.assertFalse(ie2_data.matches(bytes(games), bytes(team))[0]["vs_screen"])
        ie2_data.apply_matches(games, [{"id": 1, "vs_screen": True}])
        self.assertEqual(games[48 + 0x10], 0x80)
        self.assertTrue(ie2_data.matches(bytes(games), bytes(team))[0]["opponent_filter"])  # 0x0D = 0: a story match
        ie2_data.apply_matches(games, [{"id": 1, "opponent_filter": False}])
        self.assertEqual(games[48 + 0x0D], 1)
        self.assertFalse(ie2_data.matches(bytes(games), bytes(team))[0]["opponent_filter"])
        self.assertEqual(struct.unpack_from("<HI", games, 48 + 0x12), (18, 0x016E5D51))
        for bad in ({"rule": 6}, {"rule": 0}, {"rule": 48}, {"start_half": 3}, {"vs_screen": 0}, {"opponent_filter": 1},
                    {"music": 15}, {"script": 5}):
            with self.assertRaises(SystemExit, msg=bad):
                ie2_data.apply_matches(games, [{"id": 1, **bad}], gamerule)
        ie2_data.apply_matches(games, [{"id": 1, "rule": 8, "music": 18}], b"")  # unchanged: nothing to check

    def test_rules(self):
        """gamerule.dat: the objectives of each side (0x00-0x03, kind and signed count), the flags (0x06) and the
        text (0x20) are exported; apply changes the objectives, refusing an unknown kind, a count out of 0-99
        and an empty rule."""
        gamerule = bytearray(ie2_data.RULE_SIZE * 2)
        gamerule[0:4] = bytes([6, 1, 7, 0])
        struct.pack_into("<HHH", gamerule, 6, 0x73A1, 900, 900)
        gamerule[0x20:0x26] = b"Score!"
        r = ie2_data.rules(bytes(gamerule))
        self.assertEqual(len(r), 1)  # the empty record 1 is left out
        self.assertEqual((r[0]["objectives"], r[0]["flags"], r[0]["first_half"], r[0]["text"]),
                         ([{"kind": "lead", "count": 1}, {"kind": "hold", "count": 0}], 0x73A1, 900, "Score!"))
        ie2_data.apply_rules(gamerule, [{"id": 0, "objectives": [{"kind": "steal", "count": 3}, {"kind": 1, "count": 1}]}])
        self.assertEqual(bytes(gamerule[0:4]), bytes([8, 3, 1, 1]))
        self.assertEqual(ie2_data.rules(bytes(gamerule))[0]["objectives"][1], {"kind": "goals", "count": 1})
        for bad in ([{"kind": "win"}, {"kind": "hold"}], [{"kind": 5}, {"kind": "hold"}], [{"kind": "lead", "count": 100}, {"kind": "hold"}],
                    [{"kind": "lead", "count": -1}, {"kind": "hold"}], [{"kind": "lead"}]):
            with self.assertRaises(SystemExit, msg=bad):
                ie2_data.apply_rules(gamerule, [{"id": 0, "objectives": bad}])
        with self.assertRaises(SystemExit):
            ie2_data.apply_rules(gamerule, [{"id": 1, "objectives": [{"kind": "lead"}, {"kind": "hold"}]}])
        with self.assertRaises(SystemExit):
            ie2_data.apply_rules(gamerule, [{"id": 2, "first_half": 600}])
        self.assertEqual(bytes(gamerule[0:4]), bytes([8, 3, 1, 1]))  # the refused edits changed nothing
        for hold_ends, flags in ((True, 0x23), (False, 0x3F)):  # a side that holds: no extra time nor shoot-out, but in IE1
            gamerule[6] = 0x3F
            ie2_data.apply_rules(gamerule, [{"id": 0, "objectives": [{"kind": "hold", "count": 0}, {"kind": "lead", "count": 9}]}], hold_ends)
            self.assertEqual(gamerule[6], flags)

    def test_formations(self):
        """fmt.pkb: each place's role and its 14 (x, y) points are exported; apply moves the points of the places
        it names, in the export's order, and refuses a point off the field or a wrong count."""
        fmt = bytearray(ie2_data.FORMATION_SIZE)
        fmt[5:5 + 10] = "４－４－２".encode("cp932")
        for i, role in enumerate([1, 2, 3, 4]):
            at = ie2_data.FORMATION_PLAYERS + i * ie2_data.FORMATION_PLAYER
            fmt[at] = role
            for j in range(16):
                struct.pack_into("<ii", fmt, at + 8 + 8 * j, 100 * i + j, 4000 - j)
        f = ie2_data.formations(bytes(fmt))[0]
        self.assertEqual((f["id"], f["name"], f["roles"]), (1, "4-4-2", ["GK", "DF", "MF", "FW"]))
        self.assertEqual([len(p["points"]) for p in f["places"]], [14] * 4)
        self.assertEqual((f["places"][2]["role"], f["places"][2]["points"][1]), ("MF", [201, 3999]))
        moved = [[x, min(4095, y + 1300)] for x, y in f["places"][3]["points"]]
        ie2_data.apply_formations(fmt, [{"id": 1, "places": [{}, {}, {}, {"points": moved}]}])
        self.assertEqual(ie2_data.formations(bytes(fmt))[0]["places"][3]["points"], moved)
        self.assertEqual(ie2_data.formations(bytes(fmt))[0]["places"][1:3], f["places"][1:3])
        self.assertEqual(struct.unpack_from("<ii", fmt, ie2_data.FORMATION_PLAYERS + 3 * ie2_data.FORMATION_PLAYER + 8 + 8 * 15),
                         (315, 3985))  # the last two points are kept
        ie2_data.apply_formations(fmt, [{"id": 1, "places": [{"points": [[-1000, 5000]] * 14}]}])  # a little off the field
        for bad in ([{"points": [[0, 5120]] * 14}], [{"points": [[0, 0]] * 13}], [{"points": [[-1025, 0]] * 14}], [{}] * 5):
            with self.assertRaises(SystemExit, msg=bad):
                ie2_data.apply_formations(fmt, [{"id": 1, "places": bad}])
        with self.assertRaises(SystemExit):
            ie2_data.apply_formations(fmt, [{"id": 2, "places": []}])


@unittest.skipUnless(PAK.exists(), "build/ie2fr.pak is missing")
class GameTest(unittest.TestCase):
    def run_tool(self, *args):
        sys.argv = ["ie2_data.py", *map(str, args)]
        self.assertEqual(ie2_data.main(), 0)

    def test_export_and_apply(self):
        with tempfile.TemporaryDirectory() as t:
            t = Path(t)
            self.run_tool("export", PAK, t / "d.json")
            doc = json.loads((t / "d.json").read_text(encoding="utf-8"))
            mark, axel = doc["players"][1], doc["players"][10]
            self.assertEqual((mark["name"], mark["position"], mark["element"]), ("Mark Evans", "GK", "earth"))
            self.assertEqual((axel["name"], axel["position"], axel["element"]), ("Axel Blaze", "FW", "fire"))
            god_hand = next(x for x in doc["techniques"] if x["name"] == "Main céleste")
            self.assertEqual((god_hand["type"], god_hand["element"]), ("catch", "earth"))
            self.assertIn([god_hand["id"], 1], mark["techniques"])
            royal = doc["teams"][1]
            self.assertEqual((royal["name"], royal["captain_name"]), ("Royal Academy", "Joseph King"))
            self.assertEqual(royal["members"][0], {"uid": doc["players"][20]["uid"], "number": 1, "player": "Joseph King"})
            self.assertEqual(len(doc["formations"]), 42)
            self.assertEqual(doc["formations"][0]["roles"], ["GK"] + ["DF"] * 4 + ["MF"] * 4 + ["FW"] * 2)  # 4-4-2
            self.assertEqual(doc["formations"][0]["places"][0]["points"][:2], [[2048, 3985], [2027, 3930]])  # its goalkeeper
            for f in doc["formations"][:20]:  # "3-5-2": 3 DF, 5 MF, 2 FW
                parts = f["name"].split("-")
                if len(parts) == 3:
                    self.assertEqual([f["roles"].count(r) for r in ("DF", "MF", "FW")], [int(x) for x in parts], f["name"])
            first = next(m for m in doc["matches"] if m["id"] == 35)  # the first match of the story
            self.assertEqual((first["number"], first["opponent_name"]), (37, "???"))
            secrets = next(m for m in doc["matches"] if m["id"] == 63)  # friendly vs Services secrets
            self.assertEqual((secrets["level"], secrets["field"]), (6, 0x45))
            self.assertEqual((secrets["rule"], secrets["start_half"], secrets["vs_screen"], secrets["music_track"], secrets["script"]),
                             (4, 1, True, "P11", 0x016E5D4F))
            self.assertFalse(next(m for m in doc["matches"] if m["id"] == 101)["vs_screen"])  # a 4 against 4 match
            self.assertEqual((first["opponent_filter"], secrets["opponent_filter"]), (True, False))  # story, friendly
            ursus = next(x for x in doc["players"] if x["name"] == "Martin Ursus")
            self.assertEqual((ursus["price"], doc["transfer_prices"][ursus["price"] - 1]), (20, {"id": 20, "level": 8, "cost": 90}))
            pourer = next(x for x in doc["players"] if x["name"] == "Gerald Pourer")
            self.assertEqual(doc["search_prices"][pourer["price"] - 1], {"id": 222, "level": 14, "cost": 50})
            self.assertEqual(next(r for r in doc["rules"] if r["id"] == 4),
                             {"id": 4, "objectives": [{"kind": "goals", "count": 1}] * 2, "flags": 0x23, "first_half": 1800,
                              "time_0a": 900, "bytes_0c": [11, 11], "text": ""})
            first_goal = next(r for r in doc["rules"] if r["id"] == 104)  # the most used 4 against 4 rule
            self.assertEqual((first_goal["objectives"], first_goal["text"]),
                             ([{"kind": "lead", "count": 1}] * 2, "Marquez 1 but en premier!"))
            defend = next(r for r in doc["rules"] if r["id"] == 88)
            self.assertEqual(defend["objectives"], [{"kind": "hold", "count": 0}, {"kind": "lead", "count": 1}])
            self.assertEqual(doc["formations"][doc["teams"][0]["formation"] - 1]["name"], "4-4-2")  # Raimon
            self.assertEqual((doc["teams"][0]["kit"], doc["teams"][9]["kit"]), (1, 37))  # Raimon, Zeus
            names = {x["id"]: x["name"] for x in doc["items"]}
            self.assertEqual([names[i] for i in doc["teams"][0]["equipment"]], ["Crampons Raimon", "Crampons Raimon", "Gants Raimon"])
            water = next(x for x in doc["items"] if x["id"] == 1)
            self.assertEqual((water["name"], water["kind"], water["value"], water["price"]), ("Eau minérale", "drink", 25, 25))
            manual = next(x for x in doc["items"] if x["name"] == "Tornade noire" and x["kind"] == "technique manual")
            self.assertEqual(next(x for x in doc["techniques"] if x["id"] == manual["value"])["name"], "Tornade noire")
            mart = next(x for x in doc["shops"] if x["id"] == 3)
            self.assertEqual((mart["name"], mart["items"][1]), ("Goal-Marché - Inazuma", {"id": 1, "name": "Eau minérale"}))
            self.run_tool("apply", PAK, t / "d.json", t / "same")
            self.assertFalse((t / "same" / "files").exists())
            (t / "edit.json").write_text(json.dumps({"players": [{"id": 1, "short": "Marco"}],
                                                     "techniques": [{"id": god_hand["id"], "power": 99}],
                                                     "matches": [{"id": 35, "opponent": 10},
                                                                 {"id": 63, "level": 60, "field": 0x78, "rule": 8, "start_half": 2,
                                                                  "music": 18, "script": 0x016E5D51}],
                                                     "rules": [{"id": 4, "first_half": 600},
                                                               {"id": 104, "objectives": [{"kind": "lead", "count": 2}, {"kind": "hold"}]}],
                                                     "transfer_prices": [{"id": 20, "cost": 11}],
                                                     "formations": [{"id": 24, "places": [{}, {"points": [[2048, 3000]] * 14}]}],
                                                     "items": [{"id": 1, "price": 5}],
                                                     "shops": [{"id": 3, "items": [1, 3]}]}))
            self.run_tool("apply", PAK, t / "edit.json", t / "mod")
            self.assertEqual(sorted(f.name for f in (t / "mod" / "files" / ie2_data.LOGIC).iterdir()),
                             ["command.dat.bps", "gamerule.dat.bps", "item.dat.bps", "shop.dat.bps", "unitbase.dat.bps",
                              "usearch.dat.bps"])
            self.assertEqual(sorted(f.name for f in (t / "mod" / "files" / ie2_data.COMMON).glob("*.bps")), ["HeadhuntData.dat.bps", "fmt.pkb.bps", "games.dat.bps"])
            self.run_tool("export", PAK, t / "e.json", "--mod", t / "mod")
            doc = json.loads((t / "e.json").read_text(encoding="utf-8"))
            self.assertEqual(doc["players"][1]["short"], "Marco")
            self.assertEqual(next(m for m in doc["matches"] if m["id"] == 35)["opponent_name"], "Zeus")
            self.assertEqual(next(m for m in doc["matches"] if m["id"] == 63)["level"], 60)
            self.assertEqual(next(m for m in doc["matches"] if m["id"] == 63)["field"], 0x78)
            edited = next(m for m in doc["matches"] if m["id"] == 63)
            self.assertEqual((edited["rule"], edited["start_half"], edited["music"], edited["script"]), (8, 2, 18, 0x016E5D51))
            self.assertEqual(next(r for r in doc["rules"] if r["id"] == 4)["first_half"], 600)
            self.assertEqual(next(r for r in doc["rules"] if r["id"] == 104)["objectives"],
                             [{"kind": "lead", "count": 2}, {"kind": "hold", "count": 1}])
            self.assertEqual(doc["transfer_prices"][19], {"id": 20, "level": 8, "cost": 11})
            emperors = doc["formations"][23]  # the Empereurs noirs' (team.pkb 0x22: 24)
            self.assertEqual((len(emperors["places"]), emperors["places"][1]["points"][0]), (11, [2048, 3000]))
            self.assertEqual(next(x for x in doc["techniques"] if x["id"] == god_hand["id"])["power"], 99)
            self.assertEqual(next(x for x in doc["items"] if x["id"] == 1)["price"], 5)
            self.assertEqual([i["name"] for i in next(x for x in doc["shops"] if x["id"] == 3)["items"]], ["Eau minérale", "Cocktail vitaminé"])



@unittest.skipUnless(PAK.exists() and EXE.exists() and (GAME / "ie2firestorm.pak").exists(), "the IE2 build or ie2firestorm.pak is missing")
class InGameTest(unittest.TestCase):
    FRAME = 62350  # the match's start: the bottom screen names the two teams

    def test_opponent_of_the_first_match(self):
        from .test_ie2_match1 import route
        with tempfile.TemporaryDirectory() as t:
            t = Path(t)
            (t / "edit.json").write_text(json.dumps({"matches": [{"id": 35, "opponent": 10}]}))
            sys.argv = ["ie2_data.py", "apply", str(PAK), str(t / "edit.json"), str(t / "mods" / "Zeus")]
            self.assertEqual(ie2_data.main(), 0)
            shutil.copy2(EXE, t / EXE.name)
            (t / "ie2firestorm.pak").symlink_to(GAME / "ie2firestorm.pak")
            procs = {}
            for name, mods in (("game", ""), ("zeus", "Zeus")):
                env = dict(os.environ, NTR_HEADLESS="1", NTR_FAST="1", NTR_MUTE="1", NTR_EXIT_FRAME=str(self.FRAME + 1),
                           NTR_INPUT=route(), NTR_SCREENSHOT_FRAMES=str(self.FRAME), NTR_MODS=mods,
                           NTR_SCREENSHOT=str(t / f"{name}-%d.bmp"), NTR_SAVE=str(t / f"{name}.sav"))
                procs[name] = subprocess.Popen([str(t / EXE.name)], env=env, cwd=t, stdout=subprocess.PIPE,
                                               stderr=subprocess.STDOUT, text=True, errors="replace")
            logs = {name: p.communicate(timeout=1500)[0] for name, p in procs.items()}
            self.assertIn("[mods] Zeus", logs["zeus"])
            w, h, game = read_bmp(t / f"game-{self.FRAME}.bmp")
            _, _, zeus = read_bmp(t / f"zeus-{self.FRAME}.bmp")
            label = range(92, 108)  # the teams' names, under the goal of the match
            self.assertTrue(any(game[y][3 * w // 2:] != zeus[y][3 * w // 2:] for y in label), "the opponent's name")


    def test_kit_of_the_first_opponent(self):
        """team.pkb 0x26: the opponent of the first match (team 70) in Zeus's kit (37). In the duel of frame
        64 400, the shirt of the opponent's portrait (top screen, right) changes, and so do the players on the field."""
        from .test_ie2_match1 import route
        frame = 64400
        with tempfile.TemporaryDirectory() as t:
            t = Path(t)
            (t / "edit.json").write_text(json.dumps({"teams": [{"id": 34, "kit": 37}]}))
            sys.argv = ["ie2_data.py", "apply", str(PAK), str(t / "edit.json"), str(t / "mods" / "Kit")]
            self.assertEqual(ie2_data.main(), 0)
            shutil.copy2(EXE, t / EXE.name)
            (t / "ie2firestorm.pak").symlink_to(GAME / "ie2firestorm.pak")
            procs = {}
            for name, mods in (("game", ""), ("kit", "Kit")):
                env = dict(os.environ, NTR_HEADLESS="1", NTR_FAST="1", NTR_MUTE="1", NTR_EXIT_FRAME=str(frame + 1),
                           NTR_INPUT=route(), NTR_SCREENSHOT_FRAMES=str(frame), NTR_MODS=mods,
                           NTR_SCREENSHOT=str(t / f"{name}-%d.bmp"), NTR_SAVE=str(t / f"{name}.sav"))
                procs[name] = subprocess.Popen([str(t / EXE.name)], env=env, cwd=t, stdout=subprocess.PIPE,
                                               stderr=subprocess.STDOUT, text=True, errors="replace")
            logs = {name: p.communicate(timeout=1500)[0] for name, p in procs.items()}
            self.assertIn("[mods] Kit", logs["kit"])
            w, h, game = read_bmp(t / f"game-{frame}.bmp")
            _, _, kit = read_bmp(t / f"kit-{frame}.bmp")
            portrait = range(100, 130)  # the shirt of the opponent's portrait, top screen
            self.assertTrue(any(game[y][3 * w * 3 // 4:] != kit[y][3 * w * 3 // 4:] for y in portrait), "the portrait")
            self.assertTrue(any(game[y] != kit[y] for y in range(h // 2, h)), "the players on the field")


if __name__ == "__main__":
    unittest.main()
