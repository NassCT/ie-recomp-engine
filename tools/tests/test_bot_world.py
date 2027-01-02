"""The bot's walker (tools/bot/world.py) on a made-up game: the way through the exits, the doors, the characters."""
import struct
import sys
import tempfile
import unittest
from pathlib import Path
from types import SimpleNamespace
from unittest import mock

try:
    from PIL import Image
except ImportError:  # Pillow is not installed (the GitHub runners): the bot's tools need it
    raise unittest.SkipTest("Pillow (PIL) is not installed")

sys.path[:0] = [str(Path(__file__).resolve().parents[1]), str(Path(__file__).resolve().parents[1] / "bot")]
import world as walk  # noqa: E402

RAM = walk.RAM["ie2"]
MAPS = {
    "mr01b01": {"exits": [{"to": "mr01b02", "at": [0, 0, -10], "size": [4, 2, 1]},
                          {"to": "mr01b04", "at": [5, 0, 5], "size": [1.5, 1.5, 1.5]}], "areas": []},
    "mr01b02": {"exits": [{"to": "mr01b03", "at": [3, 0, 4], "size": [2, 4, 2], "door": True}], "areas": []},
    "mr01b03": {"exits": [], "areas": [{"use": [4, 2, 0, 1], "at": [1, 0, 1], "size": [1, 1, 1]}]},
    "mr01b04": {"exits": [], "areas": []},
}


class FakeGame:
    """Answers the driver's commands: walking the right way next to an exit goes through it."""

    def __init__(self):
        self.map, self.pos, self.log = "mr01b01", [0, 0, 0], []
        self.door = "LEFT"  # the way to walk to go through the door of mr01b02

    def send(self, commands: str) -> str:
        out = ""
        for c in commands.split(";"):
            word, *args = c.split()
            self.log.append(c)
            if word == "r":
                out = {RAM["map"]: self.map.encode().ljust(8, b"\0"), RAM["area"]: RAM["field"],
                       RAM["pos"]: struct.pack("<3i", *(int(v * 4096) for v in self.pos)),
                       RAM["flag"]: struct.pack("<i", 110200)}[int(args[0], 16)].hex()
            elif word == "poke" and int(args[0], 16) == RAM["pos"]:
                self.pos = [v / 4096 for v in struct.unpack("<3i", bytes.fromhex(args[1]))]
            elif word == "k" and self.map == "mr01b01" and args[0] == "UP" and self.pos[2] > -10:
                self.map = "mr01b02"
            elif word == "k" and self.map == "mr01b02" and args[0] == self.door and self.pos[0] > 3:
                self.map = "mr01b03"
        return out


class WalkerTest(unittest.TestCase):
    def setUp(self):
        self.game = FakeGame()
        self.walker = walk.Walker("/nonexistent", SimpleNamespace(game="ie2", code="BEEF", maps=MAPS), self.game.send)
        self.walker.walking = lambda: True  # (the real one takes a picture of the screen)

    def test_way_skips_the_placeholder_exits(self):
        self.assertEqual(walk.way(MAPS, "mr01b01", "mr01b03"), ["mr01b01", "mr01b02", "mr01b03"])
        self.assertEqual(walk.way(MAPS, "mr01b01", "mr01b04"), [])

    def test_goto_through_an_exit_and_a_door(self):
        self.assertTrue(self.walker.goto("mr01b03"))
        self.assertEqual(self.walker.flag(), 110200)
        self.assertFalse(self.walker.goto("mr01b01"))  # no way back on foot

    def test_an_exit_is_first_taken_from_the_middle_of_the_map(self):
        self.assertEqual(walk.approaches(MAPS["mr01b01"]["exits"][0])[0], (0, -8, "UP"))

    def test_talk_presses_a_twice_from_each_side(self):
        answers = iter([False, True])
        self.walker.dialogue = lambda: next(answers)
        self.assertTrue(self.walker.talk(10, 0))
        self.assertAlmostEqual(self.game.pos[0], 7.6, 2)
        self.assertEqual(self.game.log.count("k A 5 40"), 2)

    def test_a_door_on_a_slant_is_taken_from_its_corner(self):
        self.game.map, self.game.door = "mr01b02", "UP+LEFT"
        self.assertTrue(self.walker.goto("mr01b03"))
        self.assertGreater(self.game.pos[2], 4)

    def test_a_ladder_is_taken_from_its_foot_and_from_its_top(self):
        """The tower of Raimon: the exit is 5 above the ground, and only A next to the ladder climbs."""
        top = {"to": "mr02b13", "at": [6, 8, -4], "size": [2.5, 1, 2]}
        down = {"to": "mr02b02", "at": [0, 8, 3], "size": [1.5, 1, 1]}
        self.walker.world.maps = {"mr02b02": {"exits": [top], "areas": [{"use": [2, 110, 0, 1], "at": [6, 3, -4], "size": [2.5, 4, 2]}]},
                                  "mr02b13": {"exits": [down, {"to": "mr99b01", "at": [9, 8, 0], "size": [1, 1, 1]}], "areas": []}}
        self.game.map = "mr02b02"
        self.assertEqual(self.walker.ladder(top), (6, 3.6, -2.5, "UP"))
        self.assertFalse(self.walker.cross(top))  # (this game has no ladder: the usual ways are tried after it)
        self.assertIn("k UP 60 10", self.game.log)
        self.game.map = "mr02b13"
        self.assertEqual(self.walker.ladder(down), (0, 8.1, 2, "DOWN"))
        self.assertIsNone(self.walker.ladder(self.walker.world.maps["mr02b13"]["exits"][1]))

    def test_the_way_to_the_town_map_from_its_sides(self):
        """Somebody stands in the middle of the way out: the question only comes from a side of the area."""
        self.walker.world.maps = {"mr02b91": {"exits": [], "areas": [{"use": [walk.ie_world.TRAVEL, 3], "at": [-24, 0, 11], "size": [2, 4, 15]}]}}
        self.walker.world.game, self.game.map = "ie1", "mr02b91"
        self.walker.on_field = lambda: True
        self.walker.dialogue = lambda: self.game.pos[2] > 12
        self.walker.travel_scene = lambda: 0x021988C0 if self.game.pos[2] > 12 else 0
        self.assertTrue(self.walker.travel_map())
        self.assertEqual([c for c in self.game.log if c.startswith("k A")][-2:], ["k A 4 120"] * 2)  # the end of the question, then "Oui"

    def test_talk_to_somebody_on_a_ledge(self):
        self.walker.dialogue = lambda: self.game.pos[1] > 1
        self.walker.characters = lambda: {1: (10, 0, 0), 1347: (10, 3, 0)}
        self.assertFalse(self.walker.talk(20, 0))  # nobody there
        self.walker.characters = lambda: {1347: (10, 3, 0)}
        self.assertTrue(self.walker.talk(10, 0))
        self.assertAlmostEqual(self.game.pos[1], 3.2, 2)

    def test_visit_by_the_travel_map(self):
        maps = {"mr02b07": {"exits": [], "areas": [{"use": [walk.ie_world.TRAVEL, 0]}]}, "mr10b03": {"exits": [], "areas": []}}
        self.walker.world.maps, self.game.map, taken = maps, "mr02b07", []

        def travel(region, x, y):
            taken.append(region)
            self.game.map = "mr10b03"
            return True

        self.walker.travel = travel
        self.assertTrue(self.walker.visit("mr10b03"))
        self.assertEqual(taken, ["hokkaido"])
        self.assertFalse(self.walker.visit("mr99b99"))

    def memory(self, at: dict[int, bytes]):
        """An IE1 walker on a memory made of these bytes, zero elsewhere, and the commands it sent."""
        sent = []

        def send(command):
            sent.append(command)
            word, address, *rest = command.split()
            return at.get(int(address, 16), b"").ljust(int(rest[0]), b"\0")[:int(rest[0])].hex() if word == "r" else ""

        return walk.Walker("/nonexistent", SimpleNamespace(game="ie1", code="YEEF", maps=MAPS), send), sent

    def test_the_leader_is_the_object_that_stands_where_he_does(self):
        ram = walk.RAM["ie1"]
        pointer, first, party = ram["characters"]
        manager, stranger, leader = 0x02200000, 2, 3
        here, there = struct.pack("<3i", 4096, 0, 0), struct.pack("<3i", 8192, 0, 0)
        slot = lambda i: manager + first + i * 0xD4 + 0x5C  # noqa: E731
        at = {pointer: struct.pack("<I", manager), manager + party: struct.pack("<I", 0x100),
              slot(0): struct.pack("<I", 1755 << 8).ljust(0x28, b"\0") + there,
              slot(1): struct.pack("<I", 1755 << 8 | 1).ljust(0x28, b"\0") + here,
              slot(9): struct.pack("<I", 0x100).ljust(0x28, b"\0") + here,
              ram["target"]: there,  # the camera looks at somebody else during a dialogue
              ram["pos"] + stranger * walk.OBJECT: there, ram["pos"] + leader * walk.OBJECT: here}
        walker, sent = self.memory(at)
        self.assertEqual(walker.place(), (1, 0, 0))
        self.assertEqual(walker.characters(), {1755: (2, 0, 0), 1: (1, 0, 0)})
        walker.put(3, 0)
        self.assertTrue(sent[-1].startswith(f"poke {ram['pos'] + leader * walk.OBJECT:x} "))
        at[slot(9)] = b""  # not among the characters: what the camera looks at
        self.assertEqual(walker.place(), (2, 0, 0))

    def test_a_scripted_way_is_its_real_door(self):
        def leave(to, size, arrive):
            return {"to": to, "at": [20, 0, -30], "size": size, "arrive": arrive}

        maps = {"hall": {"exits": [leave("yard", [1.0, 1.0, 1.0], [0, 0, 0]), leave("attic", [1.5, 1.5, 1.5], [0, 0, 0])]},
                "yard": {"exits": [leave("hall", [4, 4, 1], [4.5, 0, 11])]}, "attic": {"exits": []}}
        self.assertEqual(walk.way(maps, "hall", "yard"), ["hall", "yard"])
        self.assertEqual(walk.doors(maps, "hall", maps["hall"]["exits"][0]), [[4.5, 0, 11]])
        self.assertEqual(walk.way(maps, "hall", "attic"), [])  # nobody comes back from there: a placeholder

    def test_way_to_the_nearest_and_around_what_is_closed(self):
        self.assertEqual(walk.way(MAPS, "mr01b01", {"mr01b03", "mr01b02"}), ["mr01b01", "mr01b02"])
        self.assertEqual(walk.way(MAPS, "mr01b01", "mr01b03", {("mr01b02", "mr01b03")}), [])

    def test_no_such_chest(self):
        self.game.map = "mr01b03"
        self.assertIsNone(self.walker.chest(9))


class PixelTest(unittest.TestCase):
    def test_a_wide_picture_is_read_at_the_same_place(self):
        """In a window, the picture has as many columns more on each side of the DS's 256."""
        for width in (256, 340):
            with tempfile.TemporaryDirectory() as folder:
                (Path(folder) / "shots").mkdir()
                picture = Image.new("RGB", (width, 384))
                picture.putpixel((10 + (width - 256) // 2, 200), (1, 2, 3))
                picture.save(Path(folder) / "shots" / "_walk.bmp")
                walker = mock.Mock(dir=folder)
                self.assertEqual(walk.Walker.pixel(walker, (10, 200)), [(1, 2, 3)])


class FriendlyPageTest(unittest.TestCase):
    def test_the_objective_is_known_by_its_sprites(self):
        walker = walk.Walker("/nonexistent", SimpleNamespace(game="ie1", code="YEEF", maps=MAPS), lambda c: "")
        hidden, label, person = (0x200, 0, 0, 0), (165, 0, 1 << 10, 0), (165, 0, 2 << 10, 0)
        fade = [b"\0\0"]
        for shown, light, want in ((label, b"\0\0", True), (person, b"\0\0", False), (label, b"\x07\x80", False)):
            fade[0], sprites = light, b"".join(struct.pack("<4H", *s) for s in [hidden] * 127 + [shown])
            walker.read = lambda at, n: sprites if at == 0x07000400 else fade[0]
            self.assertEqual(walker.objective_shown(), want)

    def test_the_open_matches_of_ie1_are_read_in_memory(self):
        ram, manager, tree = walk.RAM["ie1"], 0x02300000, 0x02310000
        words = {ram["scenes"]: manager, manager + 0x80: tree, tree: ram["tree"], tree + 0x60: 5}
        walker = walk.Walker("/nonexistent", SimpleNamespace(game="ie1", code="YEEF", maps=MAPS), lambda c: "")
        walker.read = lambda at, n: struct.pack("<I", words.get(at, 0))
        self.assertTrue(walker.route_page())
        words[tree + 0x60] = 6  # it closes
        self.assertFalse(walker.route_page())
        words[ram["scenes"]] = 0
        self.assertFalse(walker.route_page())
        walker.read = lambda at, n: struct.pack("<2Q", 0b0111, 0b1011) if at == ram["routes"] + 0x54 + 0x44 else b""
        self.assertEqual(walker.open_matches("PracticeGame1"), {0, 1})  # known and open

    def test_a_place_to_travel_to_is_chosen_on_the_page_and_on_the_ds(self):
        ram, manager, scene, where = walk.RAM["ie2"], 0x02300000, 0x02310000, 0x02320000
        words = {ram["scenes"]: manager, manager + 0x80: scene, scene: ram["travel"], scene + 4: 5, scene + 0x158: where}
        rows = {where: (9, 2, 16, 9), where + 0x18: (17, 14, 8, 6), where + 0x30: (0, 0, 32, 24)}  # tiles
        sent = []
        walker = walk.Walker("/nonexistent", SimpleNamespace(game="ie2", code="BEBF", maps=MAPS), lambda c: sent.append(c) or "")
        walker.read = lambda at, n: (bytes([0, 1, 1] + [0] * 9) if at == scene + 0x54 else bytes(rows[at]) if at in rows
                                     else struct.pack("<I", words.get(at, 0)))
        walker.touch_place(133, 77, 100)  # inside the first one, far from its middle
        self.assertEqual(sent, ["k PAGE@17 1 60", "t 133 77 6 40;t 133 77 6 100"])
        sent.clear()
        walker.send = lambda c: (sent.append(c), words.update({scene + 4: 6}))  # the page hears the click
        walker.touch_place(133, 77, 100)
        self.assertEqual(sent, ["k PAGE@17 1 60", "w 100"])
        walker.send, words[scene + 4] = lambda c: sent.append(c), 5
        sent.clear()
        walker.touch_place(30, 30, 100)  # the third one is shut
        self.assertEqual(len(sent), 1)
        words[scene + 4] = 6  # the map closes
        self.assertFalse(walker.travel_scene())

    def test_b_closes_a_region_while_there_is_no_map_of_japan(self):
        for japan, keys in ((0, 0), (1, 1)):
            with self.subTest(japan=japan):
                sent, touched, scene = [], [], 0x02310000
                walker = walk.Walker("/nonexistent", SimpleNamespace(game="ie2", code="BEBF", maps=MAPS), lambda c: sent.append(c) or "")
                walker.travel_map, walker.travel_scene, walker.flee = lambda: True, lambda: scene, lambda: None
                walker.map, walker.place = lambda: "mr02b04", lambda: (0, 0, 0)
                walker.touch_place = lambda x, y, wait: touched.append((x, y))
                walker.read = lambda at, n: bytes([{scene + 0x2C: 7, scene + 0x54 + walk.TRAVEL_JAPAN: japan}[at]])
                walker.travel("tokyo", 27, 179)
                self.assertEqual(sent.count("k B 4 90"), keys)
                self.assertEqual(touched, [walk.REGIONS["tokyo"]] * japan + [(27, 179)])

    def test_the_other_cartridges_memory(self):
        for code, (game, shift) in walk.SHIFTS.items():
            with self.subTest(code=code):
                french, ram = walk.RAM[game], walk.memory(code)
                self.assertEqual(set(ram), set(french))
                for name, value in french.items():
                    if isinstance(value, int):
                        self.assertEqual(ram[name], value - shift if value >= walk.MOVED_FROM else value, name)
                for old, new in zip(struct.unpack("<4I", french["field"]), struct.unpack("<4I", ram["field"])):
                    # a call from the moved overlay still lands on the same address
                    self.assertEqual(new - old, shift // 4 if old >> 24 == 0xEB else 0)
        self.assertIs(walk.memory("BEEF"), walk.RAM["ie2"])


if __name__ == "__main__":
    unittest.main()
