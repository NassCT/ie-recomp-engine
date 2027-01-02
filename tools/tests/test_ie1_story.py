"""The player of IE1's story (tools/bot/ie1_story.py): which event of a chapter's script comes next, on a made-up script."""
import struct
import sys
import unittest
from pathlib import Path
from types import SimpleNamespace

try:
    import PIL  # noqa: F401
except ImportError:  # Pillow is not installed (the GitHub runners): the bot's tools need it
    raise unittest.SkipTest("Pillow (PIL) is not installed")

sys.path[:0] = [str(Path(__file__).resolve().parents[1]), str(Path(__file__).resolve().parents[1] / "bot")]
import ie1_story as story  # noqa: E402

FLAG = (5, story.FLAG)


def event(first, kind, conditions, body):
    """Records from number `first`: the head, its conditions (each a record on the ones before it), the body."""
    out = {first: (0x3001, [(0, 1), (0, kind)]), first + 1: (0x6012, [(4, first + 10 + i) for i in range(len(conditions))])}
    for i, (op, args) in enumerate(conditions):
        out[first + 10 + i] = (op, args)
    for i, record in enumerate(body):
        out[first + 30 + i] = record
    return out


SUBJECT = {90: (0x4027, []), 91: (0x401D, []), 92: (0x4015, [])}
SCENE = [(0x4047, [(0, 2), (0, 92060100)])]
AT = lambda flag: (0x7003, [FLAG, (0, flag)])  # noqa: E731
MAP = (0x7011, [(4, 90)])


def script(*events, texts=None):
    records = dict(SUBJECT)
    for e in events:
        records |= e
    return story.Script(records, texts or {})


def variables(flag, **others):
    return lambda v: {story.FLAG: flag, **{int(k[1:]): x for k, x in others.items()}}.get(v, 0)


class ScriptTest(unittest.TestCase):
    def test_the_event_whose_flag_it_is(self):
        s = script(event(100, 4119, [MAP, AT(6010)], SCENE),
                   event(200, 4116, [MAP, AT(6020), (0x7003, [(4, 92), (0, 14)])], SCENE), texts={110: "mr01b04", 210: "mr01i01"})
        self.assertEqual(s.active(variables(6010)), [{"kind": "enter", "runs": [92060100], "map": "mr01b04"}])
        self.assertEqual(s.active(variables(6020)), [{"kind": "talk", "runs": [92060100], "map": "mr01i01", "talk": 14}])
        self.assertEqual(s.active(variables(6015)), [])

    def test_a_range_of_areas(self):
        s = script(event(100, 4118, [MAP, AT(3050), (0x7006, [(0, 10), (4, 91)]), (0x7006, [(4, 91), (0, 12)])], SCENE))
        found, = s.active(variables(3050))
        self.assertEqual((found["lo"], found["hi"]), (10, 12))
        self.assertTrue(story.in_area(found, [11, 0]))
        self.assertFalse(story.in_area(found, [13, 0]))
        self.assertTrue(story.in_area({"area": (8, 126)}, [8, 126, 0, 1]))

    def test_any_of_several_who_stand_together(self):
        """The four men at the tower (6155): one scene, asked from the first to the last of their numbers."""
        s = script(event(100, 4116, [MAP, AT(6155), (0x7006, [(0, 1159), (4, 92)]), (0x7006, [(4, 92), (0, 1162)])], SCENE))
        self.assertEqual(s.active(variables(6155))[0]["talk"], 1159)
        s = script(event(100, 4116, [MAP, AT(50500), (0x700E, [(4, 120), (4, 121)])], SCENE)
                   | {120: (0x7003, [(4, 92), (0, 1718)]), 121: (0x7003, [(4, 92), (0, 2288)])})
        found = s.active(variables(50500))[0]
        self.assertEqual((found["others"], found["talk"]), ([1718], 2288))
        s = script(event(100, 4116, [MAP, AT(51200), (0x7003, [(4, 93), (0, 28)])], SCENE) | {93: (0x405F, [])})
        self.assertEqual(s.active(variables(51200))[0]["group"], 28)

    def test_only_the_block_that_would_be_played_counts(self):
        """if variable 65546 == 1 { a scene } else { another }, and a text alone moves nothing on."""
        body = [(0x6008, [(0, 140)]), (0x6001, [(0, 1)]), (0x4047, [(0, 2), (0, 92000001)]), (0x6002, [(0, 1)]),
                (0x600C, [(0, 1)]), (0x6001, [(0, 1)]), (0x4047, [(0, 2), (0, 92000002)]), (0x6002, [(0, 1)])]
        s = script(event(100, 4119, [MAP, AT(7050)], body), event(200, 4119, [MAP, AT(7050)], [(0x301D, [(0, 5)])]),
                   {140: (0x7003, [(5, 65546), (0, 1)])})
        self.assertEqual(s.active(variables(7050, v65546=1))[0]["runs"], [92000001])
        self.assertEqual(s.active(variables(7050))[0]["runs"], [92000002])
        self.assertEqual(len(s.active(variables(7050))), 1)

    def test_any_and_not_and_masks(self):
        s = script({1: AT(5), 2: AT(6), 3: (0x700E, [(4, 1), (4, 2)]), 4: (0x7002, [(4, 3)]), 5: (0x700F, [(5, 65549), (0, 64)])})
        self.assertIs(s.value((4, 3), variables(6), {}), True)
        self.assertIs(s.value((4, 4), variables(6), {}), False)
        self.assertIs(s.value((4, 5), variables(6, v65549=65), {}), True)
        self.assertIs(s.value((4, 5), variables(6, v65549=1), {}), False)

    def test_the_ticket_on_the_day_of_the_match(self):
        s = script()
        self.assertEqual(s.active(variables(8159)), [])
        self.assertEqual(s.active(variables(8160))[0]["area"], story.TICKET_AREA)
        self.assertEqual(s.active(variables(9000)), [])
        self.assertEqual(s.active(variables(4060))[0]["area"], (8, 126))

    def test_a_scene_that_leads_nowhere_comes_last(self):
        """As at the school of Wild: one area turns the team back, the other one starts the match."""
        s = story.Script({}, {}, idle=lambda scene: scene == 92031610)
        s.events = lambda: [(4118, [], [(0x4047, [(0, 2), (0, n)])]) for n in (92031610, 92031700)]
        self.assertEqual([e["runs"] for e in s.active(variables(3130))], [[92031700], [92031610]])

    def test_an_else_belongs_to_its_own_if(self):
        s = story.Script({1: (0x7003, [(0, 1), (0, 1)]), 2: (0x7003, [(0, 1), (0, 2)])}, {})
        words = ((0x6001, 0), (0x6008, 1), (0x6001, 1), (0x6008, 2), (0x6001, 2), (0x6002, 2), (0x6002, 1),
                 (0x600C, 1), (0x6001, 1), (0x4047, 2, 92000001), (0x6002, 1), (0x4047, 2, 92000002), (0x6002, 0))
        body = [(op, [(0, v) for v in values]) for op, *values in words]
        self.assertEqual(s.runs(body, variables(6000)), ([92000002], False))

    def test_the_names_come_from_the_script_or_its_texts(self):
        """As in the cartridge: the French texts hold the names of the maps."""
        records = b"SSD\0".ljust(0x20, b"\0")
        texts = b"SSD\0" + b"".join(struct.pack("<4H", r, 0, 8 + len(t), 0) + t for r, t in ((7, b"mr01b04\0"), (9, b"mr02i05\0")))
        self.assertEqual(story.Script.strings(records, texts), {7: "mr01b04", 9: "mr02i05"})


class PlayerTest(unittest.TestCase):
    def player(self, flag, name="mr01i27"):
        sent = []
        walker = SimpleNamespace(send=sent.append, map=lambda: name, ram={"flag": 0x1000},
                                 read=lambda at, n: struct.pack("<i", flag))
        return story.Player(SimpleNamespace(walker=walker, shot=lambda name: None), script(), flag // 1000), sent

    def test_the_game_asks_for_somebody(self):
        player, sent = self.player(8140)
        self.assertTrue(player.team())
        self.assertEqual(sent[0].count("k DOWN 4 60"), 7)
        player, sent = self.player(3125, "mr02b04")  # and two more for the empty places
        self.assertTrue(player.team())
        self.assertEqual(len(sent), 5)
        self.assertEqual(sent[2].count("k UP 4 60"), 4)
        player, sent = self.player(9180)
        self.assertFalse(player.team())  # (the page is left like the others, once the substitute is in)
        self.assertIn("k LEFT 4 60", sent[0])
        player, sent = self.player(8150)
        self.assertFalse(player.team())
        self.assertEqual(sent, [])


if __name__ == "__main__":
    unittest.main()
