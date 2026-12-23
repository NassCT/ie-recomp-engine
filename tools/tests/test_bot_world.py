"""The bot's walker (tools/bot/world.py) on a made-up game: the way through the exits, the doors, the characters."""
import struct
import sys
import unittest
from pathlib import Path
from types import SimpleNamespace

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
            elif word == "k" and self.map == "mr01b02" and args[0] == "LEFT" and self.pos[0] > 3:
                self.map = "mr01b03"
        return out


class WalkerTest(unittest.TestCase):
    def setUp(self):
        self.game = FakeGame()
        self.walker = walk.Walker("/nonexistent", SimpleNamespace(game="ie2", code="BEEF", maps=MAPS), self.game.send)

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

    def test_the_leader_is_the_object_the_camera_looks_at(self):
        ram, sent = walk.RAM["ie1"], []
        there = ram["pos"] + 3 * walk.OBJECT

        def send(command):
            sent.append(command)
            address = int(command.split()[1], 16)
            return struct.pack("<3i", 4096 * (address in (ram["target"], there)), 0, 0).hex()

        walker = walk.Walker("/nonexistent", SimpleNamespace(game="ie1", code="YEEF", maps=MAPS), send)
        self.assertEqual(walker.place(), (1, 0, 0))
        walker.put(2, 0)
        self.assertTrue(sent[-1].startswith(f"poke {there:x} "))

    def test_no_such_chest(self):
        self.game.map = "mr01b03"
        self.assertIsNone(self.walker.chest(9))


if __name__ == "__main__":
    unittest.main()
