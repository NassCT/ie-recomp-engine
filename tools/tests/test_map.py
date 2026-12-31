"""New maps (tools/map.py, tools/ntr/nsbmd.py, tools/ntr/ssd.py, docs/modding/MAPS.md).

Without the game: scripts, collisions, textures and models written and read again, and what is wrong in a folder said.
With the game's data package (build/ie2fr.pak, from the player's own dump): its scripts and collisions written back as
they are, and the example map built."""

import json
import struct
import sys
import tempfile
import unittest
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
import ie_world  # noqa: E402
import map as maps  # noqa: E402
from ie2_text import unpacked  # noqa: E402
from ntr import bps, nitro3d, nsbmd, ssd  # noqa: E402

PAK = Path(__file__).resolve().parents[2] / "build" / "ie2fr.pak"
SQUARE = [((0, 0, 0), (0, 0, 4), (4, 0, 4)), ((0, 0, 0), (4, 0, 4), (4, 0, 0))]


def meshes(bcd: bytes) -> tuple[int, list[tuple[int, list, list]]]:
    """(scale, [(kind, vertices, triangles)]) of collisions."""
    count, scale = struct.unpack_from("<I12xI", bcd, 12)
    at, out = 0x20, []
    for _ in range(count):
        kind, _, _, _, vertices, faces, v, t = struct.unpack_from("<8I", bcd, at + 24)
        out.append((kind, [struct.unpack_from("<3h", bcd, at + v + 6 * i) for i in range(vertices)],
                    [struct.unpack_from("<6hI", bcd, at + t + 16 * i) for i in range(faces)]))
        at = (at + t + 16 * faces + 15) & ~15
    return scale, out


class WritersTest(unittest.TestCase):
    def test_script(self):
        script = ssd.write([(0x400A, 0, 1.5, "mr12b07"), (0x4027, *range(9), "mr12b05")])
        self.assertEqual([op for _, op, _ in ie_world.records(script)], [0x400A, 0x4027])
        self.assertEqual(ie_world.strings(script), {(1, 3): "mr12b07", (2, 11): "mr12b05"})
        self.assertEqual(maps.commands(script), [(0x400A, 0, 1.5, "mr12b07"), (0x4027, *range(9), "mr12b05")])
        code, texts = ssd.write_event([(0x6008, ssd.Result(2)), (0x700F, ssd.Variable(65592), 64), (0x4037, 1, "a")])
        self.assertEqual([[kind for kind, _ in a] for _, _, a in ie_world.records(code)], [[4], [5, 1], [1, 3]])
        self.assertEqual(struct.unpack_from("<I4H", texts), (len(texts) - 4, 3, 2, 12, 0))

    def test_names(self):
        """Every name of a dictionary is found by walking its tree, as the console does."""
        names = [f"mr12b07t{i:02d}" for i in range(40)] + ["a", "b", "polygon1", "polygon10"]
        d = nsbmd.dictionary([(n, struct.pack("<I", i)) for i, n in enumerate(names)])
        nodes = [struct.unpack_from("<4B", d, 8 + 4 * i) for i in range(len(names) + 1)]
        for i, name in enumerate(names):
            key = name.encode().ljust(16, b"\0")
            last, at = 0, nodes[0][1]
            while nodes[last][0] > nodes[at][0]:
                last, at = at, nodes[at][1 + (key[nodes[at][0] >> 3] >> (nodes[at][0] & 7) & 1)]
            self.assertEqual(nodes[at][3], i, name)
        with self.assertRaises(nitro3d.Nitro3dError):
            nsbmd.dictionary([("a", b"1234"), ("a", b"1234")])

    def test_collisions(self):
        walls = maps.walls_around(SQUARE)
        self.assertEqual(len(walls), 8)  # four sides; none between the two halves
        for a, b, c in walls:  # seen from the middle
            u, v = [q - p for p, q in zip(a, b)], [q - p for p, q in zip(a, c)]
            normal = u[1] * v[2] - u[2] * v[1], u[0] * v[1] - u[1] * v[0]
            middle = 2 - (a[0] + b[0] + c[0]) / 3, 2 - (a[2] + b[2] + c[2]) / 3
            self.assertGreater(normal[0] * middle[0] + normal[1] * middle[1], 0)
        scale, found = meshes(nsbmd.write_collisions(walls, SQUARE))
        self.assertEqual((scale, [kind for kind, _, _ in found]), (1, [nsbmd.WALL, nsbmd.FLOOR]))
        _, vertices, triangles = found[1]
        self.assertEqual(len(vertices), 4)
        self.assertEqual([t[3:6] for t in triangles], [(-1, -1, 1), (0, -1, -1)])
        far = [tuple((x * 10, y, z * 10) for x, y, z in t) for t in SQUARE]
        self.assertEqual(meshes(nsbmd.write_collisions([], far))[0], 8)
        with self.assertRaises(nitro3d.Nitro3dError):
            nsbmd.write_collisions([], [((0, 0, 0), (0, 0, 900), (900, 0, 900))])

    def test_textures(self):
        few = nsbmd.Picture("few", 8, 8, [(8 * (i % 4), 0, 0, 0 if i == 9 else 255) for i in range(64)])
        many = nsbmd.Picture("many", 16, 8, [(8 * (i % 32), 8 * (i // 32), 0, 255) for i in range(128)])
        btx = nsbmd.write_textures([few, many])
        self.assertEqual(struct.unpack_from("<I", btx, 8)[0], len(btx))
        tex = btx[0x14:]
        self.assertEqual(struct.unpack_from("<I", tex, 4)[0], len(tex))
        entries = [struct.unpack_from("<II", tex, 0x3C + 8 + 12 + 4 + 8 * i) for i in range(2)]
        self.assertEqual([e[0] >> 26 & 7 for e in entries], [3, 4])  # 16 colours, 256 colours
        self.assertEqual([e[0] >> 29 & 1 for e in entries], [1, 0])  # a hole or none
        with self.assertRaises(nitro3d.Nitro3dError):
            nsbmd.write_textures([nsbmd.Picture("odd", 10, 8, [(0, 0, 0, 255)] * 80)])

    def test_partly_seen(self):
        shade = nsbmd.Picture("shade", 8, 8, [(16, 24, 16, 255 * (i % 8) // 7) for i in range(64)])
        btx = nsbmd.write_textures([shade, nsbmd.Picture("full", 8, 8, [(248, 0, 0, 255)] * 64)])
        found = {t.name: t for t in nitro3d.textures(btx)}
        self.assertEqual([found["shade"].format, found["full"].format], [1, 3])
        self.assertEqual(nitro3d.texture_pixels(btx, found["shade"])[1:8], [(*(v | v >> 5 for v in (16, 24, 16)), 255 * i // 7) for i in range(1, 8)])
        self.assertEqual(nitro3d.texture_pixels(btx, found["full"])[0][1:], (0, 0, 255))

    def test_model(self):
        corner = lambda at: (at, (at[0] / 4, 20 + at[2] / 4), (255, 128, 0))  # noqa: E731
        part = nsbmd.Part("few", [tuple(corner(at) for at in t) for t in SQUARE])
        picture = nsbmd.Picture("few", 8, 8, [(0, 0, 0, 255)] * 64)
        bmd = nsbmd.write_model("mr12b07m01", [part], [picture])
        self.assertEqual(struct.unpack_from("<I", bmd, 8)[0], len(bmd))
        model = 0x14 + 8 + nsbmd.dictionary_size(1, 4)
        size, _, _, shapes, _ = struct.unpack_from("<5I", bmd, model)
        self.assertEqual(model + size, len(bmd))
        shape = model + shapes + nsbmd.dictionary_size(1, 4)
        _, _, _, first, length = struct.unpack_from("<HHIII", bmd, shape)
        self.assertEqual(shape + first + length, len(bmd))
        self.assertEqual(bmd[shape + first], 0x40)  # begins with triangles
        with self.assertRaises(nitro3d.Nitro3dError):
            nsbmd.write_model("m", [], [picture])

    def test_top_screen(self):
        rows = [[(8 * (x // 32), 0, 0) for x in range(256)] for _ in range(256)]
        d = maps.top_screen(rows)
        self.assertEqual(struct.unpack_from("<6I", d), (3, 32, 32, 64, 2048, 2112))
        self.assertEqual(len(d), 2112 + 8 * 32)  # eight colours: eight tiles
        self.assertEqual(struct.unpack_from("<I", d, 28)[0], len(d) - 32)


class FolderTest(unittest.TestCase):
    def folder(self, obj: str, mtl: str = "newmtl grass\nmap_Kd grass.png\n") -> Path:
        tmp = tempfile.TemporaryDirectory()
        self.addCleanup(tmp.cleanup)
        (Path(tmp.name) / "map.obj").write_text(obj, encoding="utf-8")
        (Path(tmp.name) / "map.mtl").write_text(mtl, encoding="utf-8")
        return Path(tmp.name) / "map.obj"

    def test_obj(self):
        path = self.folder("mtllib map.mtl\nv 0 0 0 1 0 0\nv 0 0 4\nv 4 0 4\nv 4 0 0\nvt 0 0\no ground\nusemtl grass\n"
                           "f 1/1 2/1 3/1 4/1\no Floor.001\nf -4 -1 -2\n")
        objects, pictures = maps.read_obj(path)
        self.assertEqual({n: len(f) for n, f in objects.items()}, {"ground": 2, "Floor.001": 1})
        self.assertEqual(objects["ground"][0][1][0], ((0, 0, 0), (0, 1), (255, 0, 0)))
        self.assertEqual(pictures["grass"].name, "grass.png")
        drawn, walls, floor = maps.split(objects)
        self.assertEqual((len(drawn), len(walls), len(floor)), (2, 6, 1))
        self.assertGreater(maps._up(floor[0])[0], .99)  # turned to the sky

    def test_what_is_wrong(self):
        for obj, said in (("v 0 0 0\n", "no faces"), ("v 0 0 x\n", "line 1"), ("f 1 2 3\n", "line 1"),
                          ("mtllib no.mtl\n", "missing")):
            with self.assertRaisesRegex(maps.MapError, said):
                maps.read_obj(self.folder(obj))
        with self.assertRaisesRegex(maps.MapError, "floor"):
            maps.split({"ground": [("m", tuple((at, (0, 0), None) for at in SQUARE[0]))]})
        with self.assertRaisesRegex(maps.MapError, "steep"):
            maps.split({"floor": [("m", tuple((at, (0, 0), None) for at in ((0, 0, 0), (0, 4, 0), (4, 0, 0))))]})
        for name in ("mr12b60", "mr50b01"):
            with self.assertRaises(maps.MapError):
                maps.events_number(maps.number_of(name))
        for name in ("mr1b2", "mr12c05", ""):
            with self.assertRaises(maps.MapError):
                maps.number_of(name)
        with self.assertRaisesRegex(maps.MapError, "three numbers"):
            maps.exit_command({"at": [1, 2], "size": [1, 1, 1], "arrive": [0, 0, 0]}, "mr12b05")

    def test_numbers(self):
        self.assertEqual((maps.number_of("mr12b05"), maps.number_of("mr02i01")), (44305, 9001))
        for n in (8302, 9001, 44305):
            self.assertEqual(maps.number_of(ie_world.map_name(n)), n)
        numbers = {maps.events_number(maps.number_of(f"mr{r:02d}{k}{i:02d}")) for r in range(50) for k in "bi" for i in range(60)}
        self.assertEqual((len(numbers), min(numbers), max(numbers)), (6000, 4000, 9999))


@unittest.skipUnless(PAK.exists(), "no game data (build/ie2fr.pak)")
class GameTest(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.source = maps.Source(PAK)

    def test_scripts_of_the_game(self):
        for pack in (maps.PLACES, maps.SCENERY):
            for key, entry in self.source.pack(pack).items():
                if key != 0xFFFFFFFF:
                    script = unpacked(entry)
                    self.assertEqual(ssd.write(maps.commands(script)), script, (pack, key))

    def test_collisions_of_the_game(self):
        same = 0
        for key, entry in self.source.pack(maps.COLLISIONS).items():
            if key == 0xFFFFFFFF:
                continue
            bcd = unpacked(entry)
            scale, found = meshes(bcd)
            if [kind for kind, _, _ in found] != [nsbmd.WALL, nsbmd.FLOOR]:
                continue
            walls, floor = ([tuple(tuple(v * scale / 4096 for v in vertices[i]) for i in t[:3]) for t in triangles]
                            for _, vertices, triangles in found)
            same += nsbmd.write_collisions(walls, floor) == bcd
        self.assertGreaterEqual(same, 190)

    def test_example(self):
        data, files, about = maps.make(self.source, maps.EXAMPLE)
        self.assertEqual(about["map"], "mr12b07")
        self.assertEqual({f["file"] for pack in data["packs"].values() for f in pack.values() if "file" in f} | {
            f["patch"] for pack in data["packs"].values() for f in pack.values() if "patch" in f}, set(files))
        there = unpacked(self.source.pack(maps.PLACES)[44305])
        opened = bps.apply(files["data/from-mr12b05.bps"], there)
        self.assertEqual([e["to"] for e in ie_world.read_map(opened)[1]["exits"]], ["mr12b02", "mr12b07"])
        name, places = ie_world.read_map(files["data/mr12b07-places.bin"])
        self.assertEqual((name, [e["to"] for e in places["exits"]]), ("mr12b07", ["mr12b05"]))

    def test_two_maps_and_again(self):
        """Two maps of a mod with the same origin keep both ways in; a way in that moves leaves nothing behind."""
        with tempfile.TemporaryDirectory() as tmp:
            mod = Path(tmp) / "mod"
            def ways(origin):
                before = unpacked(self.source.pack(maps.PLACES)[maps.number_of(origin)])
                script = bps.apply((mod / f"data/from-{origin}.bps").read_bytes(), before)
                return [e["to"] for e in ie_world.read_map(script)[1]["exits"] if e["to"] in ("mr12b01", "mr12i50")]
            for name in ("mr12b01", "mr12i50", "mr12b01"):
                folder = Path(tmp) / name
                if not folder.exists():
                    maps.main(["new", str(PAK), str(folder), "--from", "mr12b05", "--name", name])
                about = json.loads((folder / "map.json").read_text(encoding="utf-8")) | {"title": "Le terrain caché"}
                (folder / "map.json").write_text(json.dumps(about), encoding="utf-8")
                self.assertEqual(maps.main(["build", str(PAK), str(folder), str(mod)]), 0)
            self.assertEqual(sorted(ways("mr12b05")), ["mr12b01", "mr12i50"])
            about["entrances"][0]["from"] = "mr12b02"
            (folder / "map.json").write_text(json.dumps(about), encoding="utf-8")
            maps.main(["build", str(PAK), str(folder), str(mod)])
            self.assertEqual((ways("mr12b05"), ways("mr12b02")), (["mr12i50"], ["mr12b01"]))
            data = json.loads((mod / "data.json").read_text(encoding="utf-8"))
            self.assertEqual(len(data["tables"][maps.INDEX]["rows"]), 2)
            named = {v for p in data["packs"].values() for e in p.values() for k, v in e.items() if k != "copy"}
            self.assertEqual(named, {f"data/{f.name}" for f in (mod / "data").iterdir()})
            about["title"] = "Łódź"
            (folder / "map.json").write_text(json.dumps(about), encoding="utf-8")
            with self.assertRaisesRegex(SystemExit, "title"):
                maps.main(["build", str(PAK), str(folder), str(mod)])

    def test_new(self):
        with tempfile.TemporaryDirectory() as tmp:
            folder = Path(tmp) / "mine"
            self.assertEqual(maps.main(["new", str(PAK), str(folder), "--from", "mr12b05"]), 0)
            about = json.loads((folder / "map.json").read_text(encoding="utf-8"))
            self.assertEqual(about["map"], "mr12b01")
            self.assertEqual(maps.main(["build", str(PAK), str(folder), str(Path(tmp) / "mod")]), 0)
            about["map"] = "mr12b05"
            (folder / "map.json").write_text(json.dumps(about), encoding="utf-8")
            with self.assertRaises(SystemExit) as stop:
                maps.main(["build", str(PAK), str(folder), str(Path(tmp) / "mod")])
            self.assertIn("a map of the game", str(stop.exception))


if __name__ == "__main__":
    unittest.main()
