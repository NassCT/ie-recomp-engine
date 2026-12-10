"""Tests for tools/ntr/font.py (NFTR fonts, sheets, layers) and tools/ntr/png.py. No ROM is
needed."""

import json
import struct
import unittest
import zlib

from ntr.font import FontError, Nftr
from ntr.png import PngError, read_png, write_png


# --- a PNG encoder independent of ntr/png.py -------------------------------------------------

def _paeth(a: int, b: int, c: int) -> int:
    p = a + b - c
    pa, pb, pc = abs(p - a), abs(p - b), abs(p - c)
    return a if pa <= pb and pa <= pc else b if pb <= pc else c


def encode_png(pixels: list[list[tuple]], filters=(0,)) -> bytes:
    """An 8-bit RGB (3-tuples) or RGBA (4-tuples) PNG, as image editors write them. Row y uses
    filter filters[y % len(filters)] (0 none, 1 sub, 2 up, 3 average, 4 paeth)."""
    channels = len(pixels[0][0])
    raw = bytearray()
    prev = bytes(len(pixels[0]) * channels)
    for y, row in enumerate(pixels):
        line = bytes(v for px in row for v in px)
        kind = filters[y % len(filters)]
        out = bytearray()
        for i, v in enumerate(line):
            left = line[i - channels] if i >= channels else 0
            up = prev[i]
            corner = prev[i - channels] if i >= channels else 0
            predictor = (0, left, up, (left + up) // 2, _paeth(left, up, corner))[kind]
            out.append((v - predictor) & 0xFF)
        raw += bytes([kind]) + out
        prev = line

    def chunk(tag: bytes, body: bytes) -> bytes:
        return struct.pack(">I", len(body)) + tag + body + struct.pack(">I", zlib.crc32(tag + body))

    colour = 2 if channels == 3 else 6
    ihdr = struct.pack(">IIBBBBB", len(pixels[0]), len(pixels), 8, colour, 0, 0, 0)
    return b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", ihdr) + chunk(b"IDAT", zlib.compress(bytes(raw))) + chunk(b"IEND", b"")


# --- a small font ----------------------------------------------------------------------------

BOX = [[1, 1, 1, 1, 1]] + [[1, 0, 0, 0, 1]] * 4 + [[1, 1, 1, 1, 1]]
BAR = [[0, 0, 1, 0, 0]] * 6
SLASH = [[1 if x == 4 - y else 0 for x in range(5)] for y in range(5)] + [[0] * 5]


def sample(version: int = 0x0102) -> Nftr:
    """Three 5x6 glyphs at 1 bpp: "0" and "1" in a type-0 block, code 0xC3 in a type-1 block."""
    extra = [6, 5, 5, 0] if version == 0x0102 else []
    f = Nftr(version, [0, 7, 0, 0, 5, 6, 2] + extra, (5, 6), 5, 5, 1, 0)
    f.glyphs = [f.pack(BOX), f.pack(BAR), f.pack(SLASH)]
    f.widths = [(0, 5, 6), (2, 1, 3), (0, 5, 5)]
    f.cmap = [[0x30, 0x31, 0], [0xC0, 0xC8, 1]]
    f.codes = {0x30: 0, 0x31: 1, 0xC3: 2}
    return f


def shaded() -> Nftr:
    """Two 3x2 glyphs at 2 bpp."""
    f = Nftr(0x0101, [0, 3, 0, 0, 3, 4, 2], (3, 2), 2, 3, 2, 0)
    f.glyphs = [f.pack([[0, 1, 2], [3, 2, 1]]), f.pack([[3, 3, 3], [0, 0, 0]])]
    f.widths = [(0, 3, 4), (0, 3, 4)]
    f.cmap = [[0x61, 0x62, 0]]
    f.codes = {0x61: 0, 0x62: 1}
    return f


class NftrBinaryTest(unittest.TestCase):
    def test_round_trip_both_versions(self):
        for version in (0x0101, 0x0102):
            with self.subTest(version=hex(version)):
                f = sample(version)
                data = f.write()
                self.assertEqual(data[:4], b"RTFN")
                self.assertEqual(struct.unpack_from("<H", data, 6)[0], version)
                self.assertEqual(struct.unpack_from("<I", data, 8)[0], len(data))
                back = Nftr.read(data)
                self.assertEqual(back.glyphs, f.glyphs)
                self.assertEqual(back.widths, f.widths)
                self.assertEqual(back.codes, f.codes)
                self.assertEqual(back.cmap, f.cmap)
                self.assertEqual(back.finf, f.finf)
                self.assertEqual(back.write(), data)

    def test_bitmap_and_pack_are_inverse(self):
        f = sample()
        self.assertEqual([f.bitmap(g) for g in range(3)], [BOX, BAR, SLASH])
        g = shaded()
        self.assertEqual(g.bitmap(0), [[0, 1, 2], [3, 2, 1]])

    def test_code_outside_every_block_gets_a_pair_block(self):
        f = sample()
        f.glyphs.append(f.pack(BAR))
        f.widths.append((1, 3, 4))
        f.codes[0x829F] = 3  # a Shift-JIS code no block covers
        back = Nftr.read(f.write())
        self.assertEqual(back.codes[0x829F], 3)
        self.assertEqual(back.cmap[:2], f.cmap)
        self.assertEqual(back.cmap[-1], [0, 0xFFFF, 2])

    def test_unwritable_fonts(self):
        f = sample()
        del f.codes[0x31]  # a type-0 block must map every code of its range
        with self.assertRaises(FontError):
            f.write()
        f = sample()
        f.codes[0x31] = 2  # type-0 glyphs must be consecutive
        with self.assertRaises(FontError):
            f.write()
        f = sample()
        f.widths.pop()
        with self.assertRaises(FontError):
            f.write()

    def test_not_a_font(self):
        with self.assertRaises(FontError):
            Nftr.read(b"NFTR" + bytes(60))


class JsonAndSheetTest(unittest.TestCase):
    def test_json_lists_glyphs_with_their_names(self):
        f = sample()
        doc = json.loads(f.to_json({0x30: "0", 0x31: "1", 0xC3: "é"}))
        self.assertNotIn("layer", doc)
        self.assertEqual(doc["glyphs"][1], {"code": "31", "char": "1", "left": 2, "width": 1, "advance": 3})
        self.assertEqual(doc["glyphs"][2], {"code": "C3", "char": "é", "left": 0, "width": 5, "advance": 5})
        self.assertEqual(doc["cmap"], [["30", "31", 0], ["C0", "C8", 1]])

    def test_json_plus_sheet_rebuild_the_font(self):
        for f in (sample(), sample(0x0101), shaded()):
            back = Nftr.from_json(f.to_json())
            self.assertEqual(len(back.glyphs), len(f.glyphs))
            self.assertFalse(any(any(g) for g in back.glyphs))  # blank until the sheet is read
            back.glyphs = back.read_sheet(f.sheet())
            self.assertEqual(back.write(), f.write())

    def test_sheet_saved_by_an_editor(self):
        """The sheet re-saved as RGB with mixed filters still reads back: dark pixels are ink;
        the paper, the tint and the grid are not."""
        f = sample()
        _, _, pixels = read_png(f.sheet())
        rgb = [[px[:3] for px in row] for row in pixels]
        for filters in ((1,), (2, 3, 4, 0)):
            self.assertEqual(f.read_sheet(encode_png(rgb, filters)), f.glyphs)

    def test_transparent_pixels_are_not_ink(self):
        f = sample()
        _, _, pixels = read_png(f.sheet())
        clear = [[(0, 0, 0, 0) for _ in row] for row in pixels]
        blank = f.read_sheet(encode_png(clear))
        self.assertEqual(blank, [f.pack([[0] * 5] * 6)] * 3)

    def test_sheet_of_the_wrong_size(self):
        with self.assertRaises(FontError):
            sample().read_sheet(encode_png([[(0, 0, 0)] * 4] * 4))

    def test_bad_json(self):
        doc = json.loads(sample().to_json())
        cases = [
            {"code": "xyz", "left": 0, "width": 1, "advance": 1},  # not hexadecimal
            {"code": "30", "left": 0, "width": 1, "advance": 1},  # already glyph 1
            {"code": "D0", "left": 2, "width": 4, "advance": 6},  # 2 + 4 is wider than the cell
            {"code": "D1", "left": 0, "advance": 1},  # no width
        ]
        for bad in cases:
            with self.subTest(glyph=bad), self.assertRaises(FontError):
                Nftr.from_json(json.dumps(doc | {"glyphs": doc["glyphs"] + [bad]}))
        with self.assertRaises(FontError):
            Nftr.from_json("not json")
        with self.assertRaises(FontError):
            Nftr.from_json(json.dumps(doc | {"depth": 3}))


class LayerTest(unittest.TestCase):
    """A translation's letters drawn as a layer over the game's font."""

    def setUp(self):
        self.base = sample(0x0101)
        self.base.finf[2] = 2  # unmapped codes show glyph 2 of the base font
        layer = Nftr(0x0102, [0, 9, 0, 0, 6, 7, 2, 8, 6, 7, 0], (6, 8), 7, 6, 1, 0, layer=True)
        full = [[1] * 6] * 8
        dot = [[0] * 6] * 7 + [[0, 0, 1, 0, 0, 0]]
        layer.glyphs = [layer.pack(dot), layer.pack(full)]
        layer.widths = [(2, 1, 3), (0, 6, 7)]
        layer.codes = {0x2E: 0, 0x31: 1}  # "." is new, "1" is redrawn
        self.layer = layer
        self.merged = Nftr.read(self.base.with_layer(layer).write())

    def test_header_comes_from_the_layer(self):
        m = self.merged
        self.assertEqual((m.version, m.cell, m.baseline, m.finf[1]), (0x0102, (6, 8), 7, 9))
        self.assertEqual(m.finf[7:10], [8, 6, 7])
        self.assertEqual(m.finf[2], self.base.finf[2])

    def test_redrawn_letter_keeps_its_index(self):
        m = self.merged
        self.assertEqual(len(m.glyphs), 4)
        self.assertEqual(m.codes[0x31], 1)
        self.assertEqual(m.bitmap(1), [[1] * 6] * 8)
        self.assertEqual(m.widths[1], (0, 6, 7))

    def test_base_glyphs_are_padded(self):
        bitmap = self.merged.bitmap(0)
        self.assertEqual([row[:5] for row in bitmap[:6]], BOX)
        self.assertTrue(all(row[5] == 0 for row in bitmap))
        self.assertEqual(bitmap[6:], [[0] * 6] * 2)

    def test_new_letter_is_appended(self):
        m = self.merged
        g = m.codes[0x2E]
        self.assertEqual(g, 3)
        self.assertEqual(m.bitmap(g)[7], [0, 0, 1, 0, 0, 0])
        self.assertEqual(m.widths[g], (2, 1, 3))

    def test_depth_must_match(self):
        with self.assertRaises(FontError):
            shaded().with_layer(self.layer)

    def test_subset_is_a_layer(self):
        part = self.merged.subset({0x2E, 0xC3, 0x7E})
        self.assertTrue(part.layer)
        self.assertEqual(part.codes, {0x2E: 0, 0xC3: 1})  # renumbered in code order
        self.assertEqual(part.glyphs, [self.merged.glyphs[3], self.merged.glyphs[2]])
        self.assertIs(json.loads(part.to_json())["layer"], True)


class PngTest(unittest.TestCase):
    def test_indexed(self):
        palette = [(10, 20, 30), (200, 100, 50), (0, 255, 0)]
        rows = [bytes([0, 1, 2, 1]), bytes([2, 2, 0, 0])]
        w, h, pixels = read_png(write_png(4, 2, palette, rows, transparent=False))
        self.assertEqual((w, h), (4, 2))
        self.assertEqual(pixels[0], [(10, 20, 30, 255), (200, 100, 50, 255), (0, 255, 0, 255), (200, 100, 50, 255)])
        _, _, clear = read_png(write_png(4, 2, palette, rows))
        self.assertEqual(clear[0][0], (10, 20, 30, 0))  # index 0 is see-through by default
        self.assertEqual(clear[0][1][3], 255)

    def test_true_colour_with_every_filter(self):
        rgb = [[(x * 37 % 256, y * 91 % 256, (x ^ y) * 13 % 256) for x in range(5)] for y in range(5)]
        for filters in ((0,), (1,), (2,), (3,), (4,), (4, 3, 2, 1, 0)):
            with self.subTest(filters=filters):
                _, _, pixels = read_png(encode_png(rgb, filters))
                self.assertEqual(pixels, [[(*px, 255) for px in row] for row in rgb])
        rgba = [[(1, 2, 3, 4), (250, 251, 252, 253)]]
        self.assertEqual(read_png(encode_png(rgba, (4,)))[2], rgba)

    def test_not_a_png(self):
        with self.assertRaisesRegex(PngError, "not a PNG"):
            read_png(b"\xff\xd8\xff\xe0JFIF")


if __name__ == "__main__":
    unittest.main()
