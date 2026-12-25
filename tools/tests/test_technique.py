"""New special techniques (tools/technique.py, tools/ntr/nitro3d.py, docs/modding/TECHNIQUES.md).

Without the game: made-up containers, animations and textures, read, changed and read again. With the game's data
package (build/ie2fr.pak, from the player's own dump): an exported technique built again only changes its script and
its number, and an edited one holds the edit and none of the game's files."""

import json
import math
import struct
import sys
import tempfile
import unittest
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
import technique  # noqa: E402
from ntr import bps, nitro3d  # noqa: E402

PAK = Path(__file__).resolve().parents[2] / "build" / "ie2fr.pak"


def animation(frames: int = 8) -> bytes:
    """A BCA0 of 3 bones: one still, one that moves along x and does not turn, one that turns and has a fixed place."""
    one = 4096
    count, table = 3, 0x14 + 6 + 2
    first = struct.pack("<I", 0x3B7B)
    second_size, third_size = 4 + 8 + 4 + 4, 4 + 12 + 8
    bases_at = table + len(first) + second_size + third_size
    turns = [nitro3d._basis((math.cos(a), math.sin(a), 0, -math.sin(a), math.cos(a), 0)) for a in (f * .3 for f in range(frames))]
    bases = b"".join(turns)
    bases += bytes(-len(bases) % 4)
    curve_x = bases_at + len(bases)
    curve_turn = curve_x + 4 * frames
    info = frames << 16
    second = struct.pack("<I", 1 << 24 | 0x3A00 | 0x40 | 0x30) + struct.pack("<II", info, curve_x) + struct.pack("<2i", 5 * one, 0)
    third = struct.pack("<I", 2 << 24 | 0x3A00 | 0x38) + struct.pack("<3i", one, 2 * one, 3 * one) + struct.pack("<II", info, curve_turn)
    body = struct.pack("<4sHHIII", b"J\0AC", frames, count, 3, bases_at, bases_at)
    body += struct.pack("<3H", table, table + 4, table + 4 + second_size) + bytes(2) + first + second + third + bases
    body += struct.pack(f"<{frames}i", *(f * one for f in range(frames))) + struct.pack(f"<{frames}H", *range(frames))
    names = bytes([0, 1]) + struct.pack("<H", 0) + struct.pack("<HH", 0, 8) + struct.pack("<HH", 4, 8) + struct.pack("<I", 8 + 32) + b"wave".ljust(16, b"\0")
    jnt = b"JNT0" + struct.pack("<I", 8 + len(names) + len(body)) + names + body
    return b"BCA0" + struct.pack("<HHIHHI", 0xFEFF, 1, 0x14 + len(jnt), 16, 1, 0x14) + jnt


class FormatsTest(unittest.TestCase):
    def test_pac(self):
        for parts in ([b"abc", b"", bytes(40)], [b"x" * 33], [b""] * 6):
            self.assertEqual(nitro3d.read_pac(nitro3d.write_pac(parts)), parts)
        with self.assertRaises(nitro3d.Nitro3dError):
            nitro3d.read_pac(struct.pack("<I", 900) + bytes(60))

    def test_animation(self):
        raw = animation()
        anim = nitro3d.read_animation(raw)
        self.assertEqual((anim.name, anim.frames, len(anim.bones)), ("wave", 8, 3))
        still, slides, turns = anim.bones
        self.assertEqual((still.move, still.turn, still.scale), (None, None, None))
        self.assertEqual(slides.move[3], (3.0, 5.0, 0.0))
        self.assertIsNone(slides.turn)
        self.assertEqual(turns.move, [(1.0, 2.0, 3.0)])
        self.assertAlmostEqual(turns.turn[2][1], math.sin(.6), places=3)
        self.assertEqual(nitro3d.edit_animation(raw, anim), raw)

    def test_edit_animation(self):
        raw = animation()
        anim = nitro3d.read_animation(raw)
        anim.bones[0].move = [(0, f, 0) for f in range(8)]                     # a bone that did nothing
        anim.bones[1].turn = [(0, 1, 0, -1, 0, 0, 0, 0, 1)]
        anim.bones[1].move = [(f / 2, 5, 100.5) for f in range(8)]
        anim.bones[2].scale = [(1 + f, 1, 1) for f in range(8)]
        after = nitro3d.read_animation(nitro3d.edit_animation(raw, anim))
        self.assertEqual(after.bones[0].move[7], (0, 7, 0))
        self.assertIsNone(after.bones[0].turn)
        for a, b in zip(after.bones[1].turn[0], (0, 1, 0, -1, 0, 0, 0, 0, 1)):
            self.assertAlmostEqual(a, b, delta=.001)
        self.assertEqual(after.bones[1].move[3], (1.5, 5.0, 100.5))
        self.assertEqual(after.bones[2].scale[4], (5.0, 1.0, 1.0))
        self.assertEqual(after.bones[2].move, [(1.0, 2.0, 3.0)])
        self.assertAlmostEqual(after.bones[2].turn[2][1], math.sin(.6), places=3)
        anim.frames = 9
        with self.assertRaises(nitro3d.Nitro3dError):
            nitro3d.edit_animation(raw, anim)

    def test_turns(self):
        for q in ([1, 0, 0, 0], [.5, .5, -.5, .5], [0, 1, 0, 0], [0, 1, -1, 0], [0, 0, 1, -1], [.1, -.7, .2, .68]):
            m = technique._turn(q)
            again = technique._turn(technique._turn_json(m))
            for a, b in zip(m, again):
                self.assertAlmostEqual(a, b, places=4)
        with self.assertRaises(technique.TechniqueError):
            technique._turn([0, 0, 0, 0])

    def test_colours(self):
        self.assertEqual(sorted(nitro3d.few_colours([(0, 0, 0), (255, 0, 0), (0, 0, 0)], 8)), [(0, 0, 0), (255, 0, 0)])
        self.assertEqual(len(nitro3d.few_colours([(v, v, 0) for v in range(200)], 16)), 16)

    def test_script(self):
        code = struct.pack("<HHHBB", 1, 16, 0x6014, 1, 0) + b"\x01\0\0\0" + struct.pack("<i", 20)
        code += struct.pack("<HHHBB", 2, 24, 0x3026, 3, 0) + b"\x25\x03\0\0" + struct.pack("<3i", 1, 6144, 0)
        text = struct.pack("<HHHH", 2, 3, 20, 0) + b"00_at_s0".ljust(12, b"\0")
        d = b"SSD\0" + struct.pack("<7I", 0x30100, 0x20 + len(code) + len(text), 0, len(code), len(text), 0, 0) + code + text
        shown = technique.script_text(d)
        self.assertEqual(shown.splitlines()[1].split(None, 2), ["2", "3026", '$1 1.5f "00_at_s0"'])
        self.assertEqual(technique.script_edit(d, shown), d)
        new = technique.script_edit(d, shown.replace(" 20", " 35").replace("1.5f", "2f").replace("00_at_s0", "a longer name of it"))
        self.assertEqual(technique.script_text(new), shown.replace(" 20", " 35").replace("1.5f", "2f").replace("00_at_s0", "a longer name of it"))
        self.assertEqual(struct.unpack_from("<I", new, 8)[0], len(new))
        for bad in (shown.replace("6014", "6015"), shown.replace(" 20", ""), shown.replace("$1", "1"), shown.splitlines()[0]):
            with self.assertRaises(technique.TechniqueError):
                technique.script_edit(d, bad)

    def test_title(self):
        rows = [[(255, 255, 255, 255) if x == y else (0, 0, 0, 0) for x in range(100)] for y in range(32)]
        self.assertEqual(technique.title_pixels(technique.title_pac(rows)), rows)
        with self.assertRaises(technique.TechniqueError):
            technique.title_pac([[(0, 0, 0, 0)] * 161] * 32)


@unittest.skipUnless(PAK.exists(), "no game data (build/ie2fr.pak)")
class GameTest(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.source = technique.Source(PAK)

    def export(self, tmp: str, number: int) -> Path:
        folder = Path(tmp) / str(number)
        self.assertEqual(technique.main(["export", str(PAK), str(number), str(folder)]), 0)
        return folder

    def test_unchanged(self):
        with tempfile.TemporaryDirectory() as tmp:
            for number in (143, 162, 207, 104, 120):
                data, files = technique.make(self.source, self.export(tmp, number))
                self.assertEqual([f.split("-", 1)[1] for f in files], ["script.bps", "title.pac"], number)
                self.assertLess(len(files[next(iter(files))]), 80)
                self.assertEqual(len(data["packs"]["data_iz/model/char/pcm"]) % 3, 0)

    def test_edited(self):
        with tempfile.TemporaryDirectory() as tmp:
            folder = self.export(tmp, 143)
            motion = json.loads((folder / "motion" / "body0.json").read_text(encoding="utf-8"))
            motion["bones"][2]["move"][10] = [1, 2, 3]
            (folder / "motion" / "body0.json").write_text(json.dumps(motion), encoding="utf-8")
            data, files = technique.make(self.source, folder)
            name = next(f for f in files if "body0" in f)
            self.assertLess(len(files[name]), 2000)
            before = self.source.entry(technique.MOTIONS, 10002000)
            pac = nitro3d.read_pac(bps.apply(files[name], before))
            self.assertEqual(nitro3d.read_animation(pac[2]).bones[2].move[10], (1, 2, 3))
            about = json.loads((folder / "technique.json").read_text(encoding="utf-8"))
            for bad in ({"row": 143}, {"animation": 100020}, {"type": "x"}, {"power": 999}, {"name": "x" * 40}):
                (folder / "technique.json").write_text(json.dumps(about | bad), encoding="utf-8")
                with self.assertRaises(technique.TechniqueError):
                    technique.make(self.source, folder)


if __name__ == "__main__":
    unittest.main()
