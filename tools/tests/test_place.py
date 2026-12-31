"""tools/place.py and tools/ntr/cut3d.py: what stands on an area goes, the rest stays (made-up maps, no game)."""
import json
import struct
import sys
import tempfile
import unittest
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
import event_script  # noqa: E402
import ie_world  # noqa: E402
import place  # noqa: E402
from ntr import cut3d, nitro3d, nsbmd  # noqa: E402

WHITE = (255, 255, 255)


def square(x0, x1, z0, z1, y=0.0):
    a, b, c, d = (x0, y, z1), (x1, y, z1), (x1, y, z0), (x0, y, z0)
    return [(a, b, c), (a, c, d)]


def part(name, triangles):
    return nsbmd.Part(name, [tuple((at, (at[0] / 8, at[2] / 8), WHITE) for at in t) for t in triangles])


def surface(triangles):
    """The size of the triangles seen from above."""
    return sum(abs((b[0] - a[0]) * (c[2] - a[2]) - (c[0] - a[0]) * (b[2] - a[2])) / 2 for a, b, c in triangles)


class CutTest(unittest.TestCase):
    AREA = cut3d.Area(((-1, -1), (1, -1), (1, 1), (-1, 1)))

    def test_area(self):
        for t in square(-4, 4, -4, 4, 1):
            left = cut3d.cut(list(t), self.AREA)
            self.assertAlmostEqual(surface(left), 32 - 2, 3)
            for p in left:  # nothing is left inside
                x, z = (sum(c[k] for c in p) / 3 for k in (0, 2))
                self.assertFalse(abs(x) < 1 and abs(z) < 1)
        self.assertEqual(cut3d.cut(list(square(-.5, .5, -.5, .5, 1)[0]), self.AREA), [])

    def test_what_stays(self):
        self.assertIsNone(cut3d.cut(list(square(-4, 4, -4, 4, 0)[0]), self.AREA))  # the ground
        self.assertIsNone(cut3d.cut(list(square(2, 4, 2, 4, 1)[0]), self.AREA))  # beside
        low = cut3d.Area(self.AREA.corners, 0.1, 0.5)
        self.assertIsNone(cut3d.cut(list(square(-.5, .5, -.5, .5, 1)[0]), low))  # over it

    def test_either_way_around(self):
        back = cut3d.Area(self.AREA.corners[::-1])
        self.assertEqual(cut3d.cut(list(square(-.5, .5, -.5, .5, 1)[0]), back), [])

    def test_refused(self):
        with self.assertRaises(nitro3d.Nitro3dError):
            cut3d.Area(((0, 0), (4, 0), (1, 1), (0, 4))).sides()
        with self.assertRaises(nitro3d.Nitro3dError):
            cut3d.Area(((0, 0), (4, 0))).sides()

    def test_wall(self):
        wall = place.wall_faces([[-4, 0], [4, 0]])
        left = [q for t in wall for q in cut3d.without(list(t), [self.AREA])]
        self.assertTrue(all(max(p[0] for p in q) <= -1 + 1e-6 or min(p[0] for p in q) >= 1 - 1e-6 for q in left))
        self.assertAlmostEqual(min(p[0] for q in left for p in q), -4)


class ModelTest(unittest.TestCase):
    def setUp(self):
        self.pictures = [nsbmd.Picture(n, 8, 8, [(8 * i, 80, 160, 255) for i in range(8)] * 8) for n in ("ground", "house")]
        self.ground, self.house, self.far = square(-20, 20, -20, 20), square(-3, 3, -3, 3, 2), square(8, 12, 8, 12, 2)
        self.model = nsbmd.write_model("map", [part("ground", self.ground), part("house", self.house + self.far)], self.pictures)

    def test_house_away(self):
        made, count = cut3d.MapModel(self.model).without([cut3d.Area(((-5, -5), (5, -5), (5, 5), (-5, 5)))])
        self.assertEqual(count, 2)
        left = [t for _, t in cut3d.MapModel(made).triangles()]
        self.assertEqual(len(left), 4)
        self.assertAlmostEqual(surface(left), 1600 + 16, 1)
        self.assertEqual(struct.unpack_from("<I", made, 8)[0], len(made))

    def test_halves_put_together(self):
        flat = part("grass", square(-4, 4, -4, 4))
        self.assertEqual([len(f) for f in nsbmd._faces(flat)], [1, 0])
        bent = part("grass", square(-4, 4, -4, 4))
        (x, y, z), *rest = bent.triangles[1][2]
        bent.triangles[1] = (*bent.triangles[1][:2], ((x, y + 1, z), *rest))
        self.assertEqual([len(f) for f in nsbmd._faces(bent)], [0, 2])
        model = cut3d.MapModel(nsbmd.write_model("m", [part("ground", square(-4, 4, -4, 4))], self.pictures))
        self.assertAlmostEqual(surface([t for _, t in model.triangles()]), 64, 2)

    def test_nothing_there(self):
        made, count = cut3d.MapModel(self.model).without([cut3d.Area(((-15, -15), (-14, -15), (-14, -14)))])
        self.assertEqual((made, count), (self.model, 0))

    def test_runs_written_again(self):
        model = cut3d.MapModel(self.model)
        lists = {}
        for n, shape in enumerate(model.shapes):
            bare = [(k, [c | {"steps": None} for c in run]) for k, run in model._blocks(shape)]
            lists[n] = model._list(bare)
        self.assertEqual(cut3d.MapModel(model._with_lists(lists)).triangles(), model.triangles())

    def test_textures(self):
        before = nsbmd.write_textures(self.pictures[:1])
        more = nsbmd.Picture("more", 16, 8, [(200, 8 * (i % 16), 40, 255) for i in range(128)])
        made = cut3d.with_textures(before, [self.pictures[1], more])
        self.assertEqual(struct.unpack_from("<I", made, 8)[0], len(made))
        found = {t.name: nitro3d.texture_pixels(made, t) for t in nitro3d.textures(made)}
        alone = {t.name: nitro3d.texture_pixels(b, t) for b in (before, nsbmd.write_textures([self.pictures[1]]), nsbmd.write_textures([more]))
                 for t in nitro3d.textures(b)}
        self.assertEqual(found, alone)

    def test_collisions(self):
        walls, floor = place.wall_faces([[0, 0], [4, 0], [4, -4]]), [tuple(t) for t in square(-4, 4, -4, 4)]
        self.assertEqual(cut3d.read_collisions(nsbmd.write_collisions(walls, floor)), [(nsbmd.WALL, walls), (nsbmd.FLOOR, floor)])


class TopScreenTest(unittest.TestCase):
    """A made-up picture: 32 x 32 times the same tile of colour 1; colour 2 is the ground's, 3 the roof's, 4 the line's."""
    COLOURS = [0, 31, 31 << 5, 31 << 10, 0]

    def setUp(self):
        palette = [31 << 5 | 31] * 16
        palette[1:5] = 31, 31 << 5, 31 << 10, 0  # red, green, blue, black
        self.before = struct.pack("<8I", 3, 32, 32, 64, 2048, 2112, 32, 2112) + struct.pack("<16H", *palette) + bytes(2048) + b"\x11" * 32
        # The middle of the place at (128, 128), 4 pixels a step; the ground of the whole place is green, a blue house on it.
        ground = [((0, 255, 0), list(t)) for t in square(-20, 20, -20, 20)]
        house = [((0, 0, 255), list(t)) for t in square(-4, 4, -4, 4, 2)]
        self.after = place.top_screen(self.before, (128, 128, 4.0, 4.0), [[(100, 100), (156, 100), (156, 156), (100, 156)]], ground, house)

    def pixel(self, x, y):
        d = self.after
        cell, = struct.unpack_from("<H", d, 64 + 2 * (y // 8 * 32 + x // 8))
        at = 2112 + 32 * (cell & 1023) + (y % 8 * 8 + x % 8) // 2
        return d[at] >> 4 * (x % 2) & 15

    def test_colours(self):
        self.assertEqual([self.pixel(*p) for p in ((40, 40), (98, 128), (104, 104), (128, 128))], [1, 1, 2, 3])
        self.assertEqual(self.pixel(112, 128), 4)  # the house's outline
        self.assertEqual(struct.unpack_from("<2I", self.after, 24)[0], len(self.after) - 2112)


class AgainTest(unittest.TestCase):
    def test_one_place_in_a_mod(self):
        with tempfile.TemporaryDirectory() as d:
            mod = Path(d)
            data = {"packs": {"data_iz/script/@/eve": {"1": {"copy": 1, "patch": "data/mr02b05-events1.bps"}}},
                    "tables": {"data_iz/logic/@/shop.dat": {"rows": {"40": {}}}}}
            (mod / "data.json").write_text(json.dumps(data), encoding="utf-8")
            with self.assertRaises(place.MapError):
                place.start_again(mod, "mr02b07", "names.dat")
            place.start_again(mod, "mr02b05", "names.dat")  # its shops go, to be written again
            self.assertEqual(json.loads((mod / "data.json").read_text(encoding="utf-8"))["tables"], {})


class ShopTest(unittest.TestCase):
    def test_counter(self):
        code = struct.pack("<4sHHIHHIIII", b"SSD", 1, 3, 0x20, 0, 0, 0, 0, 0, 0)
        script = event_script.Script(code, struct.pack("<I", 0))
        event_script.write_talk(script, (1731, 45), [{"shop": 36}, {"shop": 36, "sell": True, "style": 2}], 1, str.encode)
        steps = [(op, [v for _, v in a]) for _, op, a in ie_world.records(script.files()[0])]
        self.assertEqual(steps, [(0x301E, []), (0x4058, [0]), (0x4089, [0, 36]), (0x307E, [10, 36]), (0x3004, [0]),
                                 (0x301E, []), (0x4058, [0]), (0x4089, [2, 36]), (0x307E, [16, 36]), (0x3004, [0])])

    def test_turned(self):
        x, y, z = place.turned((0, 1, 1), {"turn": 90, "at": [10, 0, 5]})
        self.assertAlmostEqual(x, 11)
        self.assertAlmostEqual(y, 1)
        self.assertAlmostEqual(z, 5)


if __name__ == "__main__":
    unittest.main()
