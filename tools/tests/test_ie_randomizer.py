"""The randomizer (tools/ie_randomizer.py, roadmap 4.3) on made-up tables: nothing of the game.

The document has the shape of ie2_data/ie1_data `export`: a few players of each position, techniques of
each kind and tier, a technique of two players and one another technique needs on a partner, Raimon and
two opponents, formations, shops and recruitment prices. The tests check that a seed gives the same mod
every time, that the rules that keep the game finishable hold, and that the chaos options are off by default.
"""
import copy
import sys
import unittest
from collections import Counter
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
import ie_randomizer as rz  # noqa: E402

STATS = rz.STATS


def make_doc() -> dict:
    techs = []
    tid = 100
    for kind in ("shoot", "block", "dribble", "catch"):
        for power in (20, 40, 60, 80, 100, 120):
            for element in ("wind", "wood", "fire"):
                techs.append({"id": tid, "name": f"{kind}{power}{element}", "type": kind, "tp": power // 2,
                              "power": power, "element": element, "players": 1})
                tid += 1
    for k in range(4):
        techs.append({"id": tid, "name": f"skill{k}", "type": "skill", "tp": 0, "power": 9000 + k, "element": "", "players": 1})
        tid += 1
    techs.append({"id": 900, "name": "duo", "type": "shoot", "tp": 40, "power": 90, "element": "fire", "players": 2,
                  "partner": {"technique": 901}})
    techs.append({"id": 901, "name": "needed", "type": "shoot", "tp": 20, "power": 40, "element": "fire", "players": 1})
    by_kind = {k: [t["id"] for t in techs if t["type"] == k and t["id"] < 900] for k in ("shoot", "block", "dribble", "catch", "skill")}

    players = []
    pid = 1
    for team in (1, 2, 3, 4):
        for pos in ("GK", "DF", "DF", "MF", "MF", "FW", "FW"):
            main = {"GK": "catch", "DF": "block", "MF": "dribble", "FW": "shoot"}[pos]
            i = pid % 6
            moves = [[by_kind[main][i * 3], 1], [by_kind[main][i * 3 + 1], 10], [by_kind["skill"][pid % 4], 20],
                     [by_kind[main][min(17, i * 3 + 5)], 100]]
            p = {"id": pid, "uid": 1000 + pid, "name": f"P{pid}", "team": team, "position": pos,
                 "element": ("wind", "wood", "fire", "earth")[pid % 4], "fp": [30 + pid, 150, 2], "tp": [30, 140, 2],
                 "techniques": moves, "price": 255 if team == 1 else 10 + pid}
            for k, s in enumerate(STATS):
                p[s] = [10, 40 + (pid * 7 + k) % 40, 2]
            players.append(p)
            pid += 1
    players[3]["techniques"][1] = [901, 12]  # a technique another needs on a partner
    players[4]["techniques"][2] = [900, 30]  # a technique of two players
    players.append({"id": 99, "uid": 1099, "name": "NPC", "team": 0, "position": "", "element": "", "fp": [0, 0, 0],
                    "tp": [0, 0, 0], "techniques": [[0, 0]] * 4, **{s: [0, 0, 0] for s in STATS}})

    def team(rec, number, team_no, kit, formation):
        members = [{"uid": p["uid"], "number": n + 1, "player": p["name"]}
                   for n, p in enumerate(q for q in players if q["team"] == team_no)]
        return {"id": rec, "name": f"T{number}", "number": number, "formation": formation, "kit": kit,
                "equipment": [0, 0, 0], "captain": members[0]["uid"], "captain_name": members[0]["player"], "members": members}
    teams = [team(0, 1, 1, 1, 1), team(5, 20, 2, 5, 1), team(6, 21, 3, 9, 2), team(7, 22, 4, 13, 1)]
    formations = [{"id": 1, "name": "4-4-2", "roles": ["GK"] + ["DF"] * 4 + ["MF"] * 4 + ["FW"] * 2, "places": []},
                  {"id": 2, "name": "3-5-2", "roles": ["GK"] + ["DF"] * 3 + ["MF"] * 5 + ["FW"] * 2, "places": []},
                  {"id": 3, "name": "ミニゲーム(1-1-1)", "roles": ["GK", "DF", "MF", "FW"], "places": []},
                  {"id": 4, "name": "3-5-2", "roles": ["GK"] + ["DF"] * 1 + ["MF"] * 7 + ["FW"] * 2, "places": []}]
    matches = [{"id": 1, "number": 1, "opponent": 20, "opponent_name": "T20", "level": 5, "rule": 4},
               {"id": 2, "number": 2, "opponent": 21, "opponent_name": "T21", "level": 30, "rule": 104},
               {"id": 3, "number": 3, "opponent": 22, "opponent_name": "T22", "level": 60, "rule": 4}]
    items = [{"id": i, "name": f"I{i}", "kind": k, "value": 0, "price": 10}
             for i, k in enumerate(["boots"] * 6 + ["gloves"] * 6 + ["technique manual"] * 6 + ["key"] * 2, start=1)]
    shops = [{"id": 1, "name": "S1", "items": [{"id": i, "name": ""} for i in (1, 2, 7, 13, 19)]},
             {"id": 2, "name": "S2", "items": [{"id": i, "name": ""} for i in (3, 4, 8, 9, 14, 20)]},
             {"id": 3, "name": "S3", "items": [{"id": i, "name": ""} for i in (5, 6, 10, 11, 12, 15, 16, 17, 18)]}]
    return {"players": players, "techniques": techs, "teams": teams, "formations": formations, "matches": matches,
            "items": items, "shops": shops,
            "transfer_prices": [{"id": k, "level": k, "cost": 10 * k} for k in range(1, 30)],
            "search_prices": [{"id": k, "level": k, "cost": 10 * k} for k in range(1, 30)] + [{"id": 30, "level": 1, "cost": 1}]}


def applied(doc: dict, edits: dict) -> dict:
    """The document with the edits applied the way ie2_data's apply reads them."""
    out = copy.deepcopy(doc)
    players = {p["id"]: p for p in out["players"]}
    for e in edits.get("players", []):
        players[e["id"]].update({k: v for k, v in e.items() if k != "id"})
    teams = {t["id"]: t for t in out["teams"]}
    for e in edits.get("teams", []):
        teams[e["id"]].update({k: v for k, v in e.items() if k != "id"})
    shops = {s["id"]: s for s in out["shops"]}
    for e in edits.get("shops", []):
        shops[e["id"]]["items"] = [{"id": i, "name": ""} for i in e["items"]]
    for key in ("transfer_prices", "search_prices", "matches"):
        lines = {x["id"]: x for x in out[key]}
        for e in edits.get(key, []):
            lines[e["id"]].update(e)
    return out


class RandomizerTest(unittest.TestCase):
    def setUp(self):
        self.doc = make_doc()
        self.edits, self.log = rz.randomize(self.doc, "seed")
        self.after = applied(self.doc, self.edits)
        self.techs = {t["id"]: t for t in self.doc["techniques"]}

    def test_same_seed_same_result(self):
        again, _ = rz.randomize(make_doc(), "seed")
        self.assertEqual(again, self.edits)
        other, _ = rz.randomize(make_doc(), "another")
        self.assertNotEqual(other, self.edits)

    def test_sections_are_independent(self):
        """Turning the shops off leaves the techniques and the teams as they were with the same seed."""
        no_shops, _ = rz.randomize(make_doc(), "seed", {"shops": False})
        self.assertNotIn("shops", no_shops)
        self.assertEqual(no_shops["teams"], self.edits["teams"])
        self.assertEqual(no_shops["players"], self.edits["players"])

    def test_shops_that_sell_almost_the_same(self):
        """Items sold in most shops: every seed still moves some, and no shop sells one twice."""
        doc = make_doc()
        doc["items"] = [{"id": i, "name": f"i{i}", "kind": "boots"} for i in range(1, 13)]
        lists = [(1, 2, 3, 4, 5, 6), (1, 2, 3, 4, 7, 8), (1, 2, 3, 5, 9, 10), (2, 3, 4, 5, 11, 12), (1, 3, 6, 8, 10, 12)]
        doc["shops"] = [{"id": k, "name": f"S{k}", "items": [{"id": i, "name": ""} for i in ids]} for k, ids in enumerate(lists)]
        for seed in range(40):
            edits, _ = rz.randomize(doc, str(seed))
            sold = [set(e["items"]) for e in edits["shops"]]
            self.assertEqual([len(s) for s in sold], [6] * len(sold))
            self.assertTrue(any(set(lists[e["id"]]) != set(e["items"]) for e in edits["shops"]), f"seed {seed}")

    def test_techniques_keep_kind_tier_level(self):
        tier = rz.tiers(list(rz.movable_techniques(self.doc).values()))
        moved = 0
        for p, q in zip(self.doc["players"], self.after["players"]):
            for (t1, l1), (t2, l2) in zip(p["techniques"], q["techniques"]):
                self.assertEqual(l1, l2, "the learning level stays")
                if t1 != t2:
                    moved += 1
                    self.assertEqual(self.techs[t1]["type"], self.techs[t2]["type"])
                    self.assertEqual(tier[t1], tier[t2])
            ids = [t for t, _ in q["techniques"] if t]
            self.assertEqual(len(ids), len(set(ids)), f"{q['name']} learns a technique twice")
        self.assertGreater(moved, 20)
        before = Counter(t for p in self.doc["players"] for t, _ in p["techniques"])
        after = Counter(t for p in self.after["players"] for t, _ in p["techniques"])
        self.assertEqual(before, after, "the game keeps the same techniques, only their owners change")

    def test_pinned_techniques(self):
        for p, q in zip(self.doc["players"], self.after["players"]):
            for (t1, l1), (t2, _) in zip(p["techniques"], q["techniques"]):
                if l1 == rz.EVENT_LEVEL or t1 in (900, 901) or (p["team"] == rz.RAIMON and l1 <= 1):
                    self.assertEqual(t1, t2, f"{p['name']} keeps {t1}")

    def test_same_element(self):
        edits, _ = rz.randomize(make_doc(), "seed", {"same_element": True})
        after = applied(self.doc, edits)
        for p, q in zip(self.doc["players"], after["players"]):
            for (t1, _), (t2, _) in zip(p["techniques"], q["techniques"]):
                self.assertEqual(self.techs[t1]["element"] if t1 else "", self.techs[t2]["element"] if t2 else "")

    def test_raimon_untouched(self):
        raimon = [p for p in self.after["players"] if p["team"] == rz.RAIMON]
        for p in raimon:
            orig = next(q for q in self.doc["players"] if q["id"] == p["id"])
            self.assertEqual([p[s] for s in STATS], [orig[s] for s in STATS])
            self.assertEqual(p["element"], orig["element"])
        self.assertEqual(self.after["teams"][0], self.doc["teams"][0])
        edits, _ = rz.randomize(make_doc(), "seed", {"raimon_techniques": False})
        changed = {e["id"] for e in edits.get("players", []) if "techniques" in e}
        self.assertFalse(changed & {p["id"] for p in raimon})

    def test_opponents(self):
        by_uid = {p["uid"]: p for p in self.doc["players"]}
        raimon = {m["uid"] for m in self.doc["teams"][0]["members"]}
        changed = 0
        for t, u in zip(self.doc["teams"][1:], self.after["teams"][1:]):
            self.assertEqual(len(t["members"]), len(u["members"]))
            self.assertEqual(u["members"][0]["uid"], t["captain"], "the captain stays")
            self.assertEqual(len({m["uid"] for m in u["members"]}), len(u["members"]), "no player twice")
            for a, b in zip(t["members"], u["members"]):
                self.assertEqual(by_uid[a["uid"]]["position"], by_uid[b["uid"]]["position"])
                self.assertEqual(a["number"], b["number"], "the shirt number stays")
                self.assertNotIn(b["uid"], raimon)
                changed += a["uid"] != b["uid"]
        self.assertGreater(changed, 3)

    def test_replaced_captain(self):
        """Without keep_captains, who takes the captain's place leads the team."""
        edits, _ = rz.randomize(make_doc(), "seed", {"keep_captains": False, "chaos_opponents": True})
        after = applied(self.doc, edits)
        for t, u in zip(self.doc["teams"][1:], after["teams"][1:]):
            self.assertEqual(u["captain"], u["members"][0]["uid"])
        self.assertNotEqual([t["captain"] for t in after["teams"]], [t["captain"] for t in self.doc["teams"]])

    def test_formations_kits(self):
        allowed = rz.eleven_a_side(self.doc)
        self.assertEqual(allowed, [1, 2], "the minigame and the odd 3-5-2 are left out")
        for t in self.after["teams"]:
            self.assertIn(t["formation"], allowed)
            self.assertNotEqual(t["kit"], 1 if t["number"] != rz.RAIMON else None, "only Raimon wears Raimon's kit")
        t21 = next(t for t in self.after["teams"] if t["number"] == 21)
        self.assertEqual(t21["formation"], 2, "a team of 4 against 4 matches keeps its formation")

    def test_formations_keep_positions(self):
        doc = make_doc()
        roles = {f["id"]: f["roles"] for f in doc["formations"]}
        position = {p["uid"]: p["position"] for p in rz.field_players(doc)}
        for n in range(30):
            edits, _ = rz.randomize(doc, f"s{n}")
            for e in edits.get("teams", []):
                if "formation" in e:
                    t = next(t for t in doc["teams"] if t["id"] == e["id"])
                    self.assertGreaterEqual(rz.in_position(t, roles[e["formation"]], position),
                                            rz.in_position(t, roles[t["formation"]], position) - 1)

    def test_shops(self):
        kinds = {i["id"]: i["kind"] for i in self.doc["items"]}
        for s, t in zip(self.doc["shops"], self.after["shops"]):
            a, b = [i["id"] for i in s["items"]], [i["id"] for i in t["items"]]
            self.assertEqual([kinds[x] for x in a], [kinds[x] for x in b], "an item takes the place of one of its kind")
            self.assertEqual(len(set(b)), len(b))
            for x, y in zip(a, b):
                if kinds[x] == "key":
                    self.assertEqual(x, y)
        self.assertEqual(sorted(i["id"] for s in self.doc["shops"] for i in s["items"]),
                         sorted(i["id"] for s in self.after["shops"] for i in s["items"]))

    def test_recruits(self):
        for p, q in zip(self.doc["players"], self.after["players"]):
            if p["team"] == rz.RAIMON or p.get("price") in (None, rz.NOT_RECRUITABLE):
                self.assertEqual([p[s] for s in STATS], [q[s] for s in STATS])
        for pos in rz.POSITIONS:
            group = [p for p in self.doc["players"] if p["team"] != rz.RAIMON and p["position"] == pos]
            after = [p for p in self.after["players"] if p["team"] != rz.RAIMON and p["position"] == pos]
            self.assertEqual(sorted(str([p[s] for s in STATS]) for p in group), sorted(str([p[s] for s in STATS]) for p in after))
        for key in ("transfer_prices", "search_prices"):
            for a, b in zip(self.doc[key], self.after[key]):
                self.assertEqual(a["level"], b["level"])
                if a["cost"] <= 1:
                    self.assertEqual(b["cost"], a["cost"])
                else:
                    self.assertTrue(a["cost"] * 0.5 - 5 <= b["cost"] <= a["cost"] * 1.5 + 5)

    def test_chaos_is_off_by_default(self):
        self.assertNotIn("matches", self.edits)
        self.assertFalse(any("element" in e for e in self.edits.get("players", [])))
        edits, _ = rz.randomize(make_doc(), "seed", {"chaos_levels": True, "chaos_elements": True, "chaos_techniques": True})
        self.assertIn("matches", edits)
        self.assertTrue(all(1 <= m["level"] <= 99 for m in edits["matches"]))
        after = applied(self.doc, edits)
        for p, q in zip(self.doc["players"], after["players"]):
            for (t1, _), (t2, _) in zip(p["techniques"], q["techniques"]):
                if t1 and self.techs[t1]["type"] == "catch":
                    self.assertEqual(self.techs[t2]["type"], "catch", "catches stay with the goalkeepers")

    def test_unknown_option(self):
        with self.assertRaises(SystemExit):
            rz.randomize(make_doc(), "seed", {"nope": True})


if __name__ == "__main__":
    unittest.main()
