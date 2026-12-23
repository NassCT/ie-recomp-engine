"""The world reader (tools/ie_world.py): maps, exits, chests, routes, and the way from a map to another.

Without the game: made-up scripts, object files and route files. With the player's own data packages
(build/ie2fr.pak, build/ie1.pak): the way through the forest maze after the credits, the chests of its last
map, the routes' last teams, IE1's 94 maps. Nothing of the game is kept.
"""
import struct
import sys
import unittest
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
import ie_world as w  # noqa: E402

BUILD = Path(__file__).resolve().parents[2] / "build"


def record(index: int, op: int, args: list) -> bytes:
    """One script record; a float is a fixed point number."""
    nib = bytearray((len(args) + 1) // 2)
    for j, a in enumerate(args):
        nib[j // 2] |= (w.FIXED if isinstance(a, float) else 1) << (4 * (j % 2))
    nib += bytes(-len(nib) % 4)
    body = bytes(nib) + b"".join(struct.pack("<i", int(a * 4096) if isinstance(a, float) else a) for a in args)
    return struct.pack("<HHHBB", index, 8 + len(body), op, len(args), 1) + body


def script(recs: list[bytes], texts: dict[tuple[int, int], str], short: bool = False) -> bytes:
    body, tail = b"".join(recs), b""
    for (index, arg), text in texts.items():
        raw = text.encode() + b"\0"
        raw += bytes(-len(raw) % 4)
        tail += (struct.pack("<HBB", index, arg, 4 + len(raw)) if short
                 else struct.pack("<HHHH", index, arg, 8 + len(raw), 0)) + raw
    return b"SSD\0" + bytes(12) + struct.pack("<I", len(body)) + bytes(12) + body + tail


class ReaderTest(unittest.TestCase):
    def test_map(self):
        out = [10.0, 0.0, -4.0, 1.5, 5.0, 6.0, 0.0, 0, 0, 0, 0, 24.0, 6.5, -3.0]
        d = script([record(1, w.MAP_NAME, [0]), record(2, w.EXIT, out),
                    record(3, w.AREA, [7, 14.0, 0.0, 7.5, 1.5, 1.0, 2.5]), record(4, w.AREA_USE, [w.CHEST, 2, 0, 1])],
                   {(1, 5): "mr16b01", (2, 12): "mr16b02"})
        name, m = w.read_map(d)
        self.assertEqual(name, "mr16b01")
        self.assertEqual(m["exits"], [{"to": "mr16b02", "at": [10, 0, -4], "size": [1.5, 5, 6], "arrive": [24, 6.5, -3]}])
        self.assertEqual(m["areas"], [{"use": [4, 2, 0, 1], "at": [14, 0, 7.5], "size": [1.5, 1, 2.5]}])

    def test_door(self):
        """A door is an area (use 6) with the map behind it as its string: listed with the exits."""
        d = script([record(1, w.MAP_NAME, [0]), record(2, w.AREA, [2, -19.5, 1.0, -25.5, 2.0, 4.0, 3.0]),
                    record(3, w.AREA_USE, [w.DOOR, 5, 8, 0, 6, 0, 0, -3.5, 0.0, 7.5])], {(1, 5): "mr02b07", (3, 8): "mr02i13"})
        self.assertEqual(w.read_map(d)[1]["exits"], [{"to": "mr02i13", "at": [-19.5, 1, -25.5], "size": [2, 4, 3],
                                                      "arrive": [-3.5, 0, 7.5], "door": True}])

    def test_short_strings(self):
        """The Japanese IE1 (2008) has a header of 4 bytes before each string."""
        texts = {(1, 5): "mr01b01", (1, 6): "mr01b02", (300, 12): "mr01i01"}
        for short in (False, True):
            self.assertEqual(w.strings(script([record(1, w.MAP_NAME, [0])], texts, short)), texts)

    def test_bad_script(self):
        with self.assertRaises(ValueError):
            list(w.records(b"LZ77" + bytes(40)))

    def test_map_name(self):
        self.assertEqual([w.map_name(n) for n in (4707, 5401, 8302, 9010)], ["mr01b07", "mr01i01", "mr02b02", "mr02i10"])

    def test_chests(self):
        table = bytes(16 * 3) + struct.pack("<2H", 21, 3) + bytes(12)
        chest = bytes([1, 3]) + bytes(38) + struct.pack("<I", 3) + bytes(12)
        door = bytes([2, 4]) + bytes(54)
        self.assertEqual(w.chests(struct.pack("<I", 2) + bytes(12) + chest + door, table),
                         [{"n": 1, "id": 3, "item": 21, "count": 3}])

    def test_route(self):
        def node(kind, ref, match, links, condition=0):
            return struct.pack("<6h", kind, 0, 0, 0, 0, ref) + bytes(48) + struct.pack("<5h", match, *links) + bytes([0, condition])
        d = node(0, 0, 0, (1, -1, -1, -1)) + node(257, 47, 73, (0, 2, -1, -1), 8) + node(258, 913, 0, (1, -1, -1, -1)) \
            + node(-1, 0, -1, (-1,) * 4)
        start, match, chest = w.route(d, 72)
        self.assertEqual(start["links"], [1])
        self.assertEqual((match["team"], match["match"], match["condition"], match["links"]), (47, 73, 8, [0, 2]))
        self.assertEqual((chest["kind"], chest["reward"]), ("chest", 913))


@unittest.skipUnless((BUILD / "ie2fr.pak").exists(), "needs build/ie2fr.pak")
class Ie2Test(unittest.TestCase):
    def test_world(self):
        world = w.World(BUILD / "ie2fr.pak")
        self.assertEqual(len(world.maps), 210)
        way = world.path("mr16b01", "mr16b40")
        self.assertEqual((way[0], way[-1], len(way)), ("mr16b01", "mr16b40", 15))
        self.assertEqual(world.path("mr16b01", "nowhere"), [])
        table = world.get("data_iz/script/treasurebox.dat")
        self.assertEqual([c["item"] for c in w.chests(world.objects()["mr16b40"], table)], [738, 685, 259])
        routes = world.routes()
        self.assertEqual([n["team"] for n in routes["PracticeGame3F"] if n["n"] in (20, 21)], [47, 49])
        self.assertEqual([n["team"] for n in routes["PracticeGame3B"] if n["n"] in (20, 21)], [48, 49])


@unittest.skipUnless((BUILD / "ie1.pak").exists(), "needs build/ie1.pak")
class Ie1Test(unittest.TestCase):
    def test_world(self):
        world = w.World(BUILD / "ie1.pak")
        self.assertEqual(len(world.maps), 94)
        routes = world.routes()
        self.assertEqual([n["team"] for n in routes["PracticeGame1"] if n["n"] == 19], [42])
        self.assertTrue(world.characters())


if __name__ == "__main__":
    unittest.main()
