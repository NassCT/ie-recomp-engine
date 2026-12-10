"""Tests for tools/ntr/image.py (PAC pictures, SFP archives, hashed packs) and for the edits
applied by tools/image.py. All pictures are synthetic."""

import struct
import tempfile
import unittest
import zlib
from pathlib import Path

import image as imagetool
from ntr import lz10
from ntr.image import (Glyphs, ImageError, Picture, colours, guess_width, is_hashed, read_hashed, read_spf,
                       read_spl, sections, write_hashed, write_spf, write_spl)
from ntr.png import read_png
from tests.test_font import encode_png, sample

CLEAR = (0, 0, 0, 0)


# --- fixtures --------------------------------------------------------------------------------

def make_pac(parts: list[bytes]) -> bytes:
    """A PAC: count, (offset, size) per section, end word, sections aligned to 0x20. The end word
    is the end of the last section."""
    first = -(-(8 + 8 * len(parts)) // 0x20) * 0x20
    table, body = b"", b""
    for part in parts:
        table += struct.pack("<II", first + len(body), len(part))
        body += part + bytes(-len(part) % 0x20)
    end = first + len(body) - (-len(parts[-1]) % 0x20)
    head = struct.pack("<I", len(parts)) + table + struct.pack("<I", end)
    return head + bytes(first - len(head)) + body


def bgr555(count: int) -> bytes:
    """`count` distinct colours."""
    return b"".join(struct.pack("<H", (k * 3 % 32) | (31 - k % 32) << 5 | (k * 7 % 32) << 10) for k in range(count))


def make_texture(w: int, h: int, frames, pixel=lambda x, y: (3 * x + y) % 16) -> bytes:
    """A 4 bpp 3D texture with a 16-colour palette."""
    values = [pixel(x, y) for y in range(h) for x in range(w)]
    texels = bytes(values[i] | values[i + 1] << 4 for i in range(0, len(values), 2))
    params = struct.pack("<HBBI", len(frames), w.bit_length() - 4, h.bit_length() - 4, 0)
    params += b"".join(struct.pack("<4H", *f) for f in frames)
    return make_pac([texels, bgr555(16), params])


def tile4(pixel) -> bytes:
    """One 8x8 tile at 4 bpp."""
    return bytes(pixel(x, y) | pixel(x + 1, y) << 4 for y in range(8) for x in range(0, 8, 2))


# A tile that differs under either flip, and a plain one.
STEP = tile4(lambda x, y: 1 + x // 2 + (4 if y >= 4 else 0))
FLAT = tile4(lambda x, y: 9)
H_FLIP, V_FLIP, BANK1 = 1 << 10, 1 << 11, 1 << 12


def make_tiled(cells: list[int], tiles: bytes = STEP + FLAT) -> bytes:
    """A 2D picture with a 32-colour palette (4 bpp, two banks)."""
    return make_pac([bgr555(32), struct.pack(f"<{len(cells)}H", *cells), tiles])


def make_sfp(entries: list[tuple[str, bytes]]) -> tuple[bytes, bytes]:
    """The index (.SPL) and data block (.SPD) of an SFP archive; the index is 0x20-aligned."""
    header = b"SFP\0" + struct.pack("<III", 0, 5, 0x20)
    names_at = 0x20 + 16 * len(entries)
    names, rows = b"", b""
    block = bytearray(header + bytes(0x400 - len(header)))
    for name, payload in entries:
        rows += struct.pack("<4I", names_at + len(names), len(payload), len(block) // 0x20, 0)
        names += name.encode("ascii") + b"\0"
        block += payload + bytes(-len(payload) % 0x20)
    index = bytearray(header + bytes(0x10) + rows + names)
    index += bytes(-len(index) % 0x20)
    struct.pack_into("<I", index, 0x10, len(index))
    struct.pack_into("<I", block, 0x10, len(block))
    return bytes(index), bytes(block)


def make_hashed(entries: list[tuple[int, bytes]]) -> tuple[bytes, bytes]:
    """A .pkh/.pkb pair: records sorted by hash, entries 16-byte aligned."""
    pkh, pkb = b"", b""
    for key, payload in sorted(entries):
        pkh += struct.pack("<4I", key, len(pkb), len(payload), struct.unpack_from("<I", payload)[0])
        pkb += payload + bytes(-len(payload) % 16)
    return pkh, pkb


def rgba(pic: Picture, index: int, alpha: int = 255) -> tuple:
    return (*colours(pic.pal)[index], alpha)


# --- PAC pictures ----------------------------------------------------------------------------

class TextureTest(unittest.TestCase):
    def test_reads_size_frames_and_pixels(self):
        data = make_texture(16, 8, [(0, 0, 8, 8), (8, 0, 8, 8)])
        p = Picture(data, "3d")
        self.assertEqual((p.w, p.h, p.bpp), (16, 8, 4))
        self.assertEqual(p.frames, [(0, 0, 8, 8), (8, 0, 8, 8)])
        self.assertEqual(p.rows[0][:6], [0, 3, 6, 9, 12, 15])
        self.assertEqual(p.rows[2][5], (15 + 2) % 16)

    def test_round_trip(self):
        data = make_texture(32, 16, [(0, 0, 32, 16)])
        p = Picture(data, "3d")
        self.assertEqual(p.encode(), data)
        p.rows[7][31] = 4
        q = Picture(p.encode(), "3d")
        self.assertEqual(q.rows[7][31], 4)
        self.assertEqual(q.rows, p.rows)

    def test_sections(self):
        data = make_texture(16, 8, [(0, 0, 16, 8)])
        texels, pal, params = sections(data)
        self.assertEqual((len(texels), pal), (64, bgr555(16)))
        self.assertEqual(struct.unpack_from("<H", params)[0], 1)


class TiledTest(unittest.TestCase):
    CELLS = [BANK1, BANK1 | H_FLIP, BANK1 | V_FLIP, BANK1 | 1] * 2

    def test_cells_flips_and_bank(self):
        p = Picture(make_tiled(self.CELLS), "2d", 4)
        self.assertEqual((p.w, p.h), (32, 16))
        self.assertEqual(p.rows[0][:8], [17, 17, 18, 18, 19, 19, 20, 20])  # bank 1 adds 16
        self.assertEqual(p.rows[0][8:16], [20, 20, 19, 19, 18, 18, 17, 17])  # mirrored
        self.assertEqual(p.rows[0][16:24], [21, 21, 22, 22, 23, 23, 24, 24])  # upside down
        self.assertEqual(p.rows[7][24:32], [25] * 8)
        self.assertEqual(p.bank(30, 15), 16)

    def test_round_trip_reuses_flipped_tiles(self):
        p = Picture(make_tiled(self.CELLS), "2d", 4)
        out = p.encode()
        self.assertEqual(len(sections(out)[2]), 2 * 32)
        self.assertEqual(Picture(out, "2d", 4).rows, p.rows)

    def test_new_tile_keeps_its_bank(self):
        p = Picture(make_tiled(self.CELLS), "2d", 4)
        p.rows[9][3] = 16 + 12
        out = p.encode()
        self.assertEqual(len(sections(out)[2]), 3 * 32)
        q = Picture(out, "2d", 4)
        self.assertEqual(q.rows, p.rows)
        self.assertEqual(q.bank(3, 9), 16)

    def test_guess_width(self):
        tiles = tile4(lambda x, y: 1) + tile4(lambda x, y: 2) + tile4(lambda x, y: 3)
        # Laid out 4 cells wide: two rows of "1 1 2 2" over a row of "3 3 3 3".
        data = make_tiled([0, 0, 1, 1, 0, 0, 1, 1, 2, 2, 2, 2], tiles)
        self.assertEqual(guess_width(Picture(data, "2d", 4)), 4)
        self.assertEqual(Picture(data, "2d").cols, 4)


class DrawPngTest(unittest.TestCase):
    def test_own_export_changes_nothing(self):
        p = Picture(make_texture(16, 8, [(0, 0, 16, 8)]), "3d")
        before = [row[:] for row in p.rows]
        self.assertEqual(p.draw_png(p.png()), 0)
        self.assertEqual(p.rows, before)

    def test_exact_near_and_clear_pixels(self):
        p = Picture(make_texture(16, 8, [(0, 0, 16, 8)]), "3d")
        _, _, pixels = read_png(p.png())
        pixels[1][2] = rgba(p, 11)
        r, g, b, _ = rgba(p, 6)
        pixels[3][4] = (r, g, max(b - 3, 0), 255)  # not in the palette: the nearest colour
        pixels[6][9] = CLEAR
        self.assertEqual(p.draw_png(encode_png(pixels)), 1)
        self.assertEqual((p.rows[1][2], p.rows[3][4], p.rows[6][9]), (11, 6, 0))
        self.assertEqual(Picture(p.encode(), "3d").rows, p.rows)

    def test_size_must_match(self):
        p = Picture(make_texture(16, 8, [(0, 0, 16, 8)]), "3d")
        with self.assertRaises(ImageError):
            p.draw_png(encode_png([[CLEAR] * 8] * 8))

    def test_tiled_pixels_stay_in_their_bank(self):
        p = Picture(make_tiled([BANK1, BANK1 | 1] * 2), "2d", 2)
        _, _, pixels = read_png(p.png())
        pixels[2][3] = rgba(p, 27)  # a bank 1 colour: taken as is
        pixels[2][4] = rgba(p, 5)  # a bank 0 colour: the nearest of bank 1, never its clear 16
        pixels[2][5] = CLEAR  # clear: the bank's index 0
        p.draw_png(encode_png(pixels))
        pal = colours(p.pal)
        nearest = min(range(17, 32), key=lambda i: sum((a - b) ** 2 for a, b in zip(pal[i], pal[5])))
        self.assertEqual((p.rows[2][3], p.rows[2][4], p.rows[2][5]), (27, nearest, 16))
        self.assertEqual(Picture(p.encode(), "2d", 2).rows, p.rows)


# --- archives --------------------------------------------------------------------------------

class SfpTest(unittest.TestCase):
    def setUp(self):
        self.small = make_texture(16, 8, [(0, 0, 16, 8)])
        self.other = make_tiled([0, 1])
        self.spl, self.spd = make_sfp([("FIRST.PAC_", lz10.compress(self.small)), ("SECOND.PAC", self.other)])

    def test_read_pair(self):
        entries = read_spl(self.spl, self.spd)
        self.assertEqual([name for name, _ in entries], ["FIRST.PAC_", "SECOND.PAC"])
        self.assertEqual(lz10.decompress(entries[0][1]), self.small)
        self.assertEqual(entries[1][1], self.other)

    def test_growing_entry_moves_the_next(self):
        bigger = lz10.compress(make_texture(64, 32, [(0, 0, 64, 32)], lambda x, y: (x * y) % 16))
        spl, spd = write_spl(self.spl, self.spd, {"FIRST.PAC_": bigger})
        self.assertEqual(read_spl(spl, spd), [("FIRST.PAC_", bigger), ("SECOND.PAC", self.other)])
        self.assertEqual(struct.unpack_from("<I", spd, 0x10)[0], len(spd))
        self.assertEqual(len(spl), len(self.spl))

    def test_no_change_is_identical(self):
        self.assertEqual(write_spl(self.spl, self.spd, {}), (self.spl, self.spd))

    def test_not_an_archive(self):
        with self.assertRaises(ImageError):
            read_spl(b"PKH\0" + bytes(60), self.spd)

    def test_spf_holds_index_and_data(self):
        whole = self.spl + self.spd
        for spf, compressed in ((lz10.compress(whole), True), (whole, False)):
            with self.subTest(compressed=compressed):
                self.assertEqual(read_spf(spf), read_spl(self.spl, self.spd))
                replaced = make_tiled([1, 0, 0, 1])
                new = write_spf(spf, {"SECOND.PAC": replaced})
                self.assertEqual(new[:4] != b"SFP\0", compressed)
                self.assertEqual(dict(read_spf(new))["SECOND.PAC"], replaced)
                self.assertEqual(dict(read_spf(new))["FIRST.PAC_"], lz10.compress(self.small))


class HashedPackTest(unittest.TestCase):
    def setUp(self):
        self.known = zlib.crc32(b"mbv_c007.pac_")
        self.unknown = 0x0BADF00D
        self.a = lz10.compress(make_texture(16, 8, [(0, 0, 16, 8)]))
        self.b = lz10.compress(make_texture(8, 8, [(0, 0, 8, 8)], lambda x, y: x))
        self.pkh, self.pkb = make_hashed([(self.known, self.a), (self.unknown, self.b)])
        self.first_key = min(self.known, self.unknown)

    def name(self, key: int) -> str:
        return "mbv_c007.pac_" if key == self.known else "0badf00d.pac_"

    def test_detection(self):
        self.assertTrue(is_hashed(self.pkh))
        self.assertFalse(is_hashed(b"PackNum 20090101" + bytes(16)))
        self.assertFalse(is_hashed(self.pkh + b"\0"))

    def test_names_and_order(self):
        by_key = {self.known: self.a, self.unknown: self.b}
        keys = sorted(by_key)
        self.assertEqual(read_hashed(self.pkh, self.pkb), [(self.name(k), by_key[k]) for k in keys])

    def test_no_change_keeps_the_pack(self):
        pkh, pkb = write_hashed(self.pkh, self.pkb, {})
        self.assertEqual(pkh, self.pkh)
        self.assertEqual(pkb, self.pkb + bytes(-len(self.pkb) % 16))

    def test_replacing_the_first_entry(self):
        bigger = lz10.compress(make_texture(32, 32, [(0, 0, 32, 32)], lambda x, y: (x + 2 * y) % 16))
        first, second = read_hashed(self.pkh, self.pkb)
        pkh, pkb = write_hashed(self.pkh, self.pkb, {first[0]: bigger})
        self.assertEqual(read_hashed(pkh, pkb), [(first[0], bigger), second])
        key, offset, size, word = struct.unpack_from("<4I", pkh, 0)
        self.assertEqual((key, offset, size, word), (self.first_key, 0, len(bigger), struct.unpack_from("<I", bigger)[0]))
        self.assertEqual(struct.unpack_from("<I", pkh, 16 + 4)[0] % 16, 0)


# --- edits of tools/image.py ----------------------------------------------------------------

def two_frames() -> Picture:
    """A 16x8 texture split in a top and a bottom frame, every pixel 9."""
    p = Picture(make_texture(16, 8, [(0, 0, 16, 4), (0, 4, 16, 4)]), "3d")
    p.rows = [[9] * 16 for _ in range(8)]
    return p


class PlacedTest(unittest.TestCase):
    def test_without_frames(self):
        e = {"erase": [0, 0, 1, 1]}
        self.assertEqual(imagetool.placed(two_frames(), e), [e])

    def test_frame_relative_coordinates(self):
        p = two_frames()
        out = imagetool.placed(p, {"frames": [1], "erase": [1, 2, 3, 1], "from": 6, "rows": [0, 1]})
        self.assertEqual(out, [{"erase": [1, 6, 3, 1], "from": 6, "rows": [4, 5]}])
        both = imagetool.placed(p, {"frames": [0, 1], "draw": "x.png", "at": [3, 1]})
        self.assertEqual([e["at"] for e in both], [[3, 1], [3, 5]])

    def test_outside_the_frame(self):
        p = two_frames()
        with self.assertRaises(imagetool.ImageError):
            imagetool.placed(p, {"frames": [1], "box": [0, 0, 16, 5]})
        with self.assertRaises(imagetool.ImageError):
            imagetool.placed(p, {"frames": [2], "erase": [0, 0, 1, 1]})


class PaintTest(unittest.TestCase):
    def setUp(self):
        self.painter = imagetool.Painter(None)

    def test_keep_restores_the_mod_pixels(self):
        p = two_frames()
        base = two_frames()
        base.rows = [[3] * 16 for _ in range(8)]
        self.painter.base = base
        for e in imagetool.placed(p, {"frames": [1], "keep": [4, 1, 2, 2]}):
            self.assertEqual(self.painter.problems(p, e), [])
            self.painter.paint(p, e)
        self.assertEqual([row[3:7] for row in p.rows[4:8]], [[9] * 4, [9, 3, 3, 9], [9, 3, 3, 9], [9] * 4])
        self.painter.base = Picture(make_texture(16, 16, [(0, 0, 16, 16)]), "3d")
        found = self.painter.problems(p, {"keep": [0, 0, 2, 2]})
        self.assertEqual(len(found), 1)
        self.assertIn("keep", found[0])
        self.painter.base = None
        self.assertIn("keep", self.painter.problems(p, {"keep": [0, 0, 2, 2]})[0])

    def test_erase_ink_takes_the_nearest_clean_pixel(self):
        p = two_frames()
        p.rows[1] = list(range(16))
        p.rows[1][6:8] = [14, 14]
        self.painter.paint(p, {"erase": [5, 1, 4, 1], "ink": [14]})
        self.assertEqual(p.rows[1][4:10], [4, 5, 5, 8, 8, 9])  # left first, then right
        p.rows[2] = [3, 3, 3, 14, 5, 5] + [5] * 10
        self.painter.paint(p, {"erase": [3, 2, 1, 1], "ink": [14]})
        self.assertEqual(p.rows[2][3], 3)  # both neighbours are clean: the left one wins

    def test_erase_fills_from_one_column(self):
        p = two_frames()
        p.rows[3] = list(range(16))
        self.painter.paint(p, {"erase": [2, 3, 3, 1], "from": 12})
        self.assertEqual(p.rows[3][:6], [0, 1, 12, 12, 12, 5])
        p.rows[2] = list(range(16))
        self.painter.paint(p, {"erase": [7, 2, 2, 1]})  # default: the column left of the rectangle
        self.assertEqual(p.rows[2][6:10], [6, 6, 6, 9])

    def test_erase_from_clean_rows(self):
        p = two_frames()
        p.rows = [[(x + y) % 4 for x in range(16)] for y in range(8)]  # diagonal stripes
        p.rows[5][1:7] = [13] * 6
        p.rows[6][2:4] = [13] * 2
        self.painter.paint(p, {"erase": [0, 5, 16, 2], "ink": [13], "rows": [1, 2]})
        self.assertEqual(p.rows[5], [(x + 1) % 4 if 1 <= x < 7 else (x + 5) % 4 for x in range(16)])
        self.assertEqual(p.rows[6], [(x + 2) % 4 if 2 <= x < 4 else (x + 6) % 4 for x in range(16)])
        found = self.painter.problems(p, {"erase": [0, 0, 1, 1], "rows": [5, 8]})
        self.assertIn("rows", found[0])

    def test_rectangles_outside_the_picture(self):
        p = two_frames()
        found = self.painter.problems(p, {"erase": [10, 0, 7, 1]})
        self.assertEqual(len(found), 1)
        self.assertIn("erase", found[0])

    def test_draw_a_png(self):
        p = two_frames()
        r, g, b = colours(p.pal)[2]
        stamp = [[rgba(p, 12), CLEAR, (min(r + 2, 255), g, b, 255)]]
        with tempfile.TemporaryDirectory() as folder:
            (Path(folder) / "mark.png").write_bytes(encode_png(stamp))
            painter = imagetool.Painter(None, Path(folder))
            for e in imagetool.placed(p, {"frames": [1], "draw": "mark.png", "at": [5, 2]}):
                self.assertEqual(painter.problems(p, e), [])
                painter.paint(p, e)
            self.assertEqual(p.rows[6][4:9], [9, 12, 9, 2, 9])
            self.assertIn("outside", painter.problems(p, {"draw": "mark.png", "at": [14, 7]})[0])
            self.assertIn("draw gone.png", painter.problems(p, {"draw": "gone.png", "at": [0, 0]})[0])


class StubGlyphs:
    """One character, "T": a 3-pixel bar over a 1-pixel stem, in a 3-row cell; advance 4."""
    cell_h = 3
    left = {}

    class font:
        glyph = {ord("T"): 0}

        @staticmethod
        def advance(code):
            return 4

    @staticmethod
    def bitmap(code):
        return [[1, 1, 1], [0, 1, 0], [0, 0, 0]]


class TextTest(unittest.TestCase):
    def setUp(self):
        self.painter = imagetool.Painter(None)
        self.painter.fonts[imagetool.DEFAULT_FONT] = StubGlyphs

    def ink(self, **extra):
        return sorted(set(self.painter.ink({"text": "T", "box": [0, 0, 10, 9], "align": "left", **extra})))

    def test_plain(self):
        # Centred vertically: (9 - 3) // 2 = 3.
        self.assertEqual(self.ink(), [(0, 3, 0), (1, 3, 0), (1, 4, 1), (2, 3, 0)])

    def test_scale(self):
        top = {(x, y, 0) for x in range(6) for y in (1, 2)}
        stem = {(x, y, 1) for x in (2, 3) for y in (3, 4)}
        self.assertEqual(self.ink(scale=2), sorted(top | stem))
        self.assertEqual(self.ink(scale=[1, 2]),
                         [(0, 1, 0), (0, 2, 0), (1, 1, 0), (1, 2, 0), (1, 3, 1), (1, 4, 1), (2, 1, 0), (2, 2, 0)])

    def test_bold(self):
        self.assertEqual(self.ink(bold=1), [(0, 3, 0), (1, 3, 0), (1, 4, 1), (2, 3, 0), (2, 4, 1), (3, 3, 0)])

    def test_italic_leans_right_going_up(self):
        self.assertEqual(self.ink(italic=2), [(1, 3, 0), (1, 4, 1), (2, 3, 0), (3, 3, 0)])

    def test_two_colours_and_two_outline_rings(self):
        p = Picture(make_texture(16, 8, [(0, 0, 16, 8)]), "3d")
        p.rows = [[0] * 16 for _ in range(8)]
        self.painter.paint(p, {"text": "T", "box": [5, 1, 6, 6], "align": "left", "colour": [7, 8],
                               "outline": [1, 2]})
        self.assertEqual([row[6] for row in p.rows], [2, 1, 7, 8, 1, 2, 0, 0])
        self.assertEqual(p.rows[2][2:11], [0, 2, 1, 7, 7, 7, 1, 2, 0])
        self.assertEqual(p.rows[3][2:11], [0, 2, 1, 1, 8, 1, 1, 2, 0])

    def test_shadow_goes_under_the_letters(self):
        p = Picture(make_texture(16, 8, [(0, 0, 16, 8)]), "3d")
        p.rows = [[0] * 16 for _ in range(8)]
        self.painter.paint(p, {"text": "T", "box": [5, 1, 6, 6], "align": "left", "colour": 7, "shadow": 4})
        self.assertEqual(p.rows[2][4:10], [0, 7, 7, 7, 4, 0])
        self.assertEqual(p.rows[3][4:10], [0, 4, 7, 4, 4, 0])
        self.assertEqual(p.rows[4][4:10], [0, 0, 4, 4, 0, 0])

    def test_text_that_does_not_fit(self):
        p = two_frames()
        found = self.painter.problems(p, {"text": "TT", "box": [0, 0, 5, 4]})
        self.assertIn("does not fit", found[0])
        self.assertEqual(self.painter.problems(p, {"text": "T", "box": [0, 0, 5, 4]}), [])


class GlyphsTest(unittest.TestCase):
    def test_reads_an_nftr(self):
        g = Glyphs(sample().write())
        self.assertEqual(g.cell_h, 6)
        self.assertEqual(g.left, {0: 0, 1: 2, 2: 0})
        self.assertEqual(g.bitmap(0x31), [[0, 0, 1, 0, 0]] * 6)
        with self.assertRaises(ImageError):
            g.bitmap(0x41)


if __name__ == "__main__":
    unittest.main()
