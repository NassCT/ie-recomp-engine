"""The player of a whole story (tools/bot/whole.py): IE2's scripts, and what follows a match, on made-up scripts and logs."""
import struct
import sys
import tempfile
import unittest
from pathlib import Path
from types import SimpleNamespace

try:
    from PIL import Image
except ImportError:  # Pillow is not installed (the GitHub runners): the bot's tools need it
    raise unittest.SkipTest("Pillow (PIL) is not installed")

sys.path[:0] = [str(Path(__file__).resolve().parent), str(Path(__file__).resolve().parents[1]), str(Path(__file__).resolve().parents[1] / "bot")]
import whole  # noqa: E402
from test_ie1_story import MAP, SUBJECT, event  # noqa: E402

FLAG = (5, whole.Script2.FLAG)
SCENE = [(0x2034, [(0, 22040300)])]


def script(*events, texts=None):
    records = dict(SUBJECT)
    for e in events:
        records |= e
    return whole.Script2(records, texts or {})


def at(flag):
    return lambda v: flag if v == whole.Script2.FLAG else 0


class Script2Test(unittest.TestCase):
    def test_the_event_of_this_very_flag_comes_first(self):
        """A side story is there from 40100 on; the story itself asks for one place at 40300."""
        side = event(100, 4119, [MAP, (0x7006, [(0, 40100), FLAG])], SCENE)
        main = event(200, 4119, [MAP, (0x7003, [FLAG, (0, 40300)])], SCENE)
        s = script(side, main, event(300, 4119, [MAP, (0x7003, [FLAG, (0, 40200)])], SCENE),
                   texts={110: "mr04b01", 210: "mr04b02", 310: "mr04b03"})
        self.assertEqual([e["map"] for e in s.active(at(40300))], ["mr04b02", "mr04b01"])

    def test_a_scene_is_told_by_its_number(self):
        self.assertTrue(whole.Script2.plays(0x2034, [22040300]))
        self.assertFalse(whole.Script2.plays(0x2034, [5]))
        self.assertFalse(whole.Script2.plays(0x4047, [2, 92060100]))

    def test_an_exit_only_the_script_knows(self):
        way = (0x4090, [(4, 400), (0, 0), (0, 0), (0, 10), (0, 0), (0, 20)])
        s = script(event(100, 4118, [MAP, (0x7003, [(4, 91), (0, 7)])], [way]), texts={110: "mr01b01"})
        s.records[140] = way
        s.texts[140] = "mr01i50"
        maps = {"mr01b01": {"areas": [{"use": [1, 7, 0, 0], "at": (1, 0, 2), "size": (8, 8, 8)}], "exits": []},
                "mr01i50": {"areas": [], "exits": []}}
        s.doors(maps)
        found = [e for m in maps.values() for e in m["exits"]]
        self.assertEqual([(e["to"], e["at"], e["arrive"]) for e in found], [("mr01i50", (1, 0, 2), [10, 0, 20])])


class CompositionTest(unittest.TestCase):
    def test_who_a_scene_wants(self):
        self.assertEqual(whole.wanted_by([(1, 0x4041, [(5, 15)]), (2, 0x4041, [(1, 10)]), (3, 0x4072, [(1, 14)])]), {10})

    def test_he_takes_the_place_of_one_of_the_four(self):
        """Chapter 3 at the hospital: Axel (10) is the fifth of the second page; then two more, for eleven."""
        mine, others = [1, 11, 8, 2, 9, 4, 6, 7, 12], [5, 3, 1092, 10]
        keys = whole.composition(mine, others, {10})
        self.assertEqual(keys[:9], ["DOWN"] * 2 + ["R", "A"] + ["DOWN"] * 4 + ["A"])
        # Sam (8), who has just left, is the third of the first page; Tod (5) the second of the other
        self.assertEqual(keys[9:], ["L"] + ["UP"] * 2 + ["A", "A"] + ["RIGHT", "R"] + ["UP"] * 6 + ["A", "A"])
        self.assertEqual(whole.composition([1, 11, 10, 2, 9], [3], {10, 3})[:3], ["DOWN"] * 3)  # not Axel's

    def test_on_the_page_of_the_port(self):
        mine = list(range(1, 12))
        self.assertEqual(whole.grid(mine, [20, 30], {30}), ["RIGHT", "RIGHT", "A", "RIGHT", "RIGHT", "DOWN", "A"])
        self.assertEqual(whole.grid(mine, [20], {10}), ["RIGHT", "RIGHT", "A", "DOWN", "DOWN", "LEFT", "A"])
        self.assertEqual(whole.grid(mine, [20], {3}), [])

    def test_the_keyboard_of_the_port_in_any_theme(self):
        image = Image.new("RGB", (1280, 720), (250, 250, 250))
        self.assertFalse(whole.keyboard_shown(image))
        for i in range(9):
            for j in range(4):
                image.paste((210, 218, 228), (176 + 78 * i, 226 + 78 * j, 246 + 78 * i, 296 + 78 * j))
        self.assertTrue(whole.keyboard_shown(image))
        self.assertFalse(whole.keyboard_shown(Image.new("RGB", (256, 384))))

    def test_then_the_team_is_filled(self):
        mine, others = [1, 11, 10, 2, 9, 4, 6, 7, 12], [5, 3, 1092, 8]
        self.assertEqual(whole.composition(mine, others, {10}), ["RIGHT", "R", "DOWN", "A", "A", "RIGHT"] + ["UP"] * 5 + ["A", "A"])
        self.assertEqual(whole.composition(mine + others[:2], others[2:], {10}), [])


class MatchTest(unittest.TestCase):
    def player(self, folder, log, flags):
        """One whose game goes through these story flags, one a read, calm on the field all along."""
        (folder / "log").write_text(log)
        left = list(flags)
        walker = SimpleNamespace(send=lambda c: None, on_field=lambda: True, walking=lambda: True, ram={"flag": 0x1000},
                                 read=lambda at, n: struct.pack("<i", left.pop(0) if len(left) > 1 else left[0]))
        return whole.ie1_story.Player(SimpleNamespace(walker=walker, dir=folder, shot=lambda name: None), script(), 1)

    def test_a_lost_match(self):
        with tempfile.TemporaryDirectory() as d:
            p = self.player(Path(d), "[stats] match over 3-0 (x)\n[stats] match over 0-10 (111 vs 128): x\n", [1060])
            self.assertEqual(p.last_score(), (0, 10))
            self.assertFalse(p.goes_on(1060))  # it had to be won
            p = self.player(Path(d), "", [1060, 1060, 1070])
            self.assertTrue(p.goes_on(1060))  # the story wanted it

    def test_the_formation_page(self):
        with tempfile.TemporaryDirectory() as d:
            p = self.player(Path(d), "", [1])
            (Path(d) / "shots").mkdir()
            image = Image.new("RGB", (256, 384))
            image.save(Path(d) / "shots" / "formation.bmp")
            self.assertEqual(p.formation(), [])
            image.paste((132, 214, 239), (0, 210, 256, 360))
            image.paste((49, 156, 181), (155, 210, 158, 360))
            image.save(Path(d) / "shots" / "formation.bmp")
            image.paste((90, 60, 30), (232, 256, 238, 259))  # somebody on the third place
            image.save(Path(d) / "shots" / "formation.bmp")
            self.assertEqual(p.formation(), [(190, 100), (176, 66), (221, 100), (206, 66)])

    def test_exchange(self):
        """IE2's page "Joueurs": Sue, third of the second page, for the last of the eleven."""
        keys = whole.exchange(list(range(1, 12)), [20, 21, 2450], {2450})
        self.assertEqual(keys, ["R", "DOWN", "DOWN", "A", "L", "RIGHT", "A"])

    def test_those_a_match_wants_go_on_the_field(self):
        team = {1: 1, 2: 2, 3: 3, 5: 10, 6: 11, 11: 12, 2329: 4, 2381: 13}
        self.assertEqual(whole.line_up(team, {11, 2329}), [(12, 11)])  # for the highest place of those not wanted
        self.assertEqual(whole.line_up(team, {11, 6, 5}), [(12, 4)])
        self.assertEqual(whole.line_up(team, {2381, 2329}), [(13, 1)])  # the keeper the scene wants: Mark goes to the bench
        self.assertEqual(whole.line_up(team, {2329, 9999}), [])


if __name__ == "__main__":
    unittest.main()
