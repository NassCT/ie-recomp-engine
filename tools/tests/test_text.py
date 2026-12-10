"""Tests for tools/ntr/lz10.py and tools/ntr/text.py. Game files are replaced by small synthetic
ones."""

import os
import struct
import unittest

from ntr import lz10
from ntr import text as ntrtext
from ntr.text import (BLOG, BOX_ROWS, DEBUG_PRINT, PAIRED, SPACER, SUBTITLED, WIDE, Font, TextError,
                      decode, encode, lines, objective_cost, objective_fit, objective_layout, paired, problems,
                      read_pack, scramble, ssd_objectives, ssd_opcodes, ssd_records, ssd_refs, ssd_rewrite,
                      ssd_string, str_strings, subtitle_file, subtitle_records, subtitled, table_bytes, unscramble,
                      wide, write_pack)

LOGIC = "data_iz/logic/"


def sjis(s: str) -> bytes:
    return s.encode("cp932")


def full(s: str) -> bytes:
    """Full-width bytes of ASCII text."""
    return sjis(wide(s))


class FlatFont(Font):
    """A font where every character is 6 pixels wide, plus the gap the caller asks for."""

    def __init__(self):
        pass

    def measure(self, s: str, gap: int = 1) -> int:
        return (6 + gap) * len(s)


# --- LZ10 ---------------------------------------------------------------------------------------

class Lz10Test(unittest.TestCase):
    def test_round_trip(self):
        samples = [b"", b"z", b"\x00\x01" * 700, os.urandom(2048), bytes(i % 7 for i in range(3000)),
                   b"the quick brown fox " * 30]
        for data in samples:
            with self.subTest(size=len(data)):
                packed = lz10.compress(data)
                self.assertEqual(packed[0], 0x10)
                self.assertEqual(int.from_bytes(packed[1:4], "little"), len(data))
                self.assertEqual(len(packed) % 4, 0)
                self.assertEqual(lz10.decompress(packed), data)

    def test_repetitive_data_shrinks(self):
        self.assertLess(len(lz10.compress(b"\xaa" * 8192)), 1100)

    def test_handmade_stream(self):
        # "abc" as literals, then a 6-byte copy from 3 back (overlapping its own output).
        stream = bytes([0x10, 9, 0, 0, 0b00010000]) + b"abc" + bytes([(6 - 3) << 4, 3 - 1])
        self.assertEqual(lz10.decompress(stream), b"abcabcabc")

    def test_invalid_streams(self):
        self.assertIsNone(lz10.try_decompress(b"\x24\x08\x00\x00"))  # not the LZ10 tag
        self.assertIsNone(lz10.try_decompress(bytes([0x10, 4, 0, 0, 0x80, 0x00, 0x05])))  # copy before the start
        self.assertIsNone(lz10.try_decompress(bytes([0x10, 9, 0, 0, 0x00]) + b"ab"))  # cut short
        self.assertEqual(lz10.try_decompress(lz10.compress(b"fine")), b"fine")


# --- encoding -----------------------------------------------------------------------------------

class EncodingTest(unittest.TestCase):
    def test_accented_letters_take_one_byte(self):
        s = "Até já, irmão! Óculos à venda."
        data = encode(s)
        self.assertEqual(len(data), len(s))
        self.assertEqual(decode(data), s)

    def test_typography_is_simplified(self):
        self.assertEqual(encode("Espera…"), b"Espera...")
        self.assertEqual(encode("“sim” — ‘não’"), b'"sim" - \'' + encode("não") + b"'")

    def test_japanese_stays_shift_jis(self):
        self.assertEqual(encode("円堂"), sjis("円堂"))
        self.assertEqual(decode(sjis("円堂") + b"!"), "円堂!")

    def test_unknown_characters(self):
        with self.assertRaises(TextError):
            encode("Straße")
        self.assertEqual(decode(b"a\xa5b"), "a<a5>b")
        self.assertEqual(decode(b"a\xcfb"), "a b")  # the 4 px space reads as a space


# --- text lists, packs and scripts ----------------------------------------------------------------

def text_record(body: bytes, size: int) -> bytes:
    payload = body + b"\0"
    return struct.pack(">I", size) + payload + bytes(size - 4 - len(payload))


def build_ssd(code: bytes, records: list[tuple[int, int, bytes]]) -> bytes:
    """An SSD script: 8-word header, code section, then records [u16 id][u8 index][u8 size][text]."""
    data = b""
    for ident, index, body in records:
        payload = body + b"\0"
        size = (4 + len(payload) + 3) & ~3
        data += struct.pack("<HBB", ident, index, size) + payload + bytes(size - 4 - len(payload))
    head = struct.pack("<8I", int.from_bytes(b"SSD\0", "little"), 0x20001, 0x20 + len(code) + len(data), 9,
                       len(code), len(data), 0, 0)
    return head + code + data


def instruction(ident: int, opcode: int, size: int = 8) -> bytes:
    return struct.pack("<HHH", ident, size, opcode) + bytes(size - 6)


class TextListTest(unittest.TestCase):
    def test_furigana_records_belong_to_their_line(self):
        first = b"%1F" + sjis("雷") + b"%1F" + sjis("門です")
        d = (text_record(first, 24) + text_record(sjis("らい"), 12) + text_record(sjis("もん"), 12)
             + text_record(b"second", 12))
        self.assertEqual(lines(d), [(4, 48, first), (52, 60, b"second")])

    def test_pack_round_trip(self):
        pkh = bytearray(b"PackNum 20090101".ljust(0x30, b"\0") + bytes(36))
        struct.pack_into("<I", pkh, 0x1C, 8)
        entries = [(3, b""), (5, b"0123456789abcdefX"), (11, b"Q")]
        index, body = write_pack(bytes(pkh), entries)
        self.assertEqual(read_pack(index, body), entries)
        self.assertEqual([struct.unpack_from("<III", index, 0x30 + 12 * k) for k in range(3)],
                         [(3, 0, 0), (5, 0, 17), (11, 32, 1)])
        self.assertEqual(struct.unpack_from("<I", index, 0x1C)[0], 32)  # largest entry, rounded to 16
        self.assertEqual(len(body) % 16, 0)

    def test_pack_needs_its_magic(self):
        with self.assertRaises(TextError):
            read_pack(bytes(0x3C), b"")

    def test_subtitle_records(self):
        def rec(first: int, last: int, body: bytes) -> bytes:
            return struct.pack("<III", first, last, len(body)) + body
        d = rec(10, 40, b"Hey\0") + rec(50, 90, b"there!!\0") + b"\xff" * 4 + b"tail"
        self.assertEqual(subtitle_records(d), [(0, 16, 12), (16, 20, 28)])
        new = subtitle_file(d, {0: b"Hello"})
        self.assertEqual(new, rec(10, 40, b"Hello\0\0\0") + d[16:])
        self.assertEqual(subtitle_file(d, {}), d)
        with self.assertRaises(TextError):
            subtitle_records(struct.pack("<III", 1, 2, 64) + b"abcd" + b"\xff" * 4)  # runs past the file


class ScriptTest(unittest.TestCase):
    CODE = instruction(1, 0x4001) + instruction(2, 0x2019, 12) + instruction(1, 0x5555)

    def test_pointer_records(self):
        d = build_ssd(self.CODE, [(1, 0, b"@120,8"), (1, 1, b"plain"), (2, 0, b"@4,300"), (2, 1, b"@x,1")])
        self.assertEqual(ssd_refs(d), {120: 8, 4: 300})

    def test_opcodes_by_instruction_id(self):
        code = instruction(1, DEBUG_PRINT) + instruction(7, 0x3019, 12) + instruction(1, 0x1234)
        d = build_ssd(code, [])
        self.assertEqual(ssd_opcodes(d), {b"\x01\x00": DEBUG_PRINT, b"\x07\x00": 0x3019})
        self.assertEqual(ssd_opcodes(b"XYZ\0" + bytes(60)), {})

    def test_objective_records(self):
        d = build_ssd(self.CODE, [(2, 3, b"goal"), (2, 2, b"other"), (1, 3, b"not an objective")])
        (first, _), *_ = ssd_records(d)
        self.assertEqual(ssd_objectives(d), {first})

    def test_records_and_strings(self):
        d = build_ssd(self.CODE, [(1, 0, b"abc"), (2, 5, b"defgh")])
        recs = ssd_records(d)
        self.assertEqual(recs, [(0x20 + len(self.CODE), 8), (0x20 + len(self.CODE) + 8, 12)])
        self.assertEqual([ssd_string(d, *r) for r in recs], [b"abc", b"defgh"])
        self.assertEqual(ssd_records(b"not a script"), [])

    def test_growing_string_moves_the_rest(self):
        d = build_ssd(self.CODE, [(1, 0, b"hi"), (1, 1, b"@0,64"), (2, 0, b"tail")])
        recs = ssd_records(d)
        new = ssd_rewrite(d, {recs[0][0]: b"Welcome to the station"})
        words = struct.unpack_from("<8I", new)
        self.assertEqual(words[2], len(new))
        self.assertEqual((words[1], words[3], words[4]), (0x20001, 9, len(self.CODE)))
        self.assertEqual(words[5], len(new) - 0x20 - words[4])
        self.assertEqual([ssd_string(new, *r) for r in ssd_records(new)], [b"Welcome to the station", b"@0,64", b"tail"])
        self.assertEqual(ssd_records(new)[0][1], 28)
        self.assertEqual(ssd_refs(new), ssd_refs(d))
        self.assertEqual(new[0x20:0x20 + len(self.CODE)], self.CODE)

    def test_string_that_fits_moves_nothing(self):
        d = build_ssd(self.CODE, [(1, 0, b"hello"), (2, 0, b"tail")])
        recs = ssd_records(d)
        same = ssd_rewrite(d, {recs[1][0]: b"TAIL!"})
        self.assertEqual(len(same), len(d))
        self.assertEqual(ssd_records(same), recs)
        with self.assertRaises(TextError):
            ssd_rewrite(d, {recs[0][0]: b"y" * 249})


# --- checks of translated lines -----------------------------------------------------------------

class ProblemsTest(unittest.TestCase):
    def setUp(self):
        self.font = FlatFont()

    def test_good_line(self):
        self.assertEqual(problems(b"%s pts", "%s pontos", 20, self.font), [])

    def test_placeholders_must_match(self):
        self.assertIn("%s missing or extra", problems(b"%s", "nada", 20, self.font))
        self.assertIn("%s missing or extra", problems(b"", "%s", 20, self.font))

    def test_byte_room(self):
        self.assertIn("25 bytes, room for 24", problems(b"", "y" * 25, 24, self.font))

    def test_rows_in_a_box(self):
        long = " ".join(["abcdefgh"] * 30)
        self.assertTrue(any("rows in a box" in p for p in problems(b"", long, 10000, self.font)))
        self.assertEqual(problems(b"", "a\\nb\\nc\\fd\\ne\\nf", 100, self.font), [])  # a new page
        self.assertEqual(len(problems(b"", "a\\nb\\nc\\nd", 100, self.font)), 1)
        self.assertEqual(BOX_ROWS, 3)

    def test_wrap(self):
        self.assertEqual(self.font.wrap("aa bb"), ["aa bb"])
        rows = self.font.wrap(" ".join(["word"] * 20))
        self.assertGreater(len(rows), 1)
        self.assertTrue(all(r.startswith(" ") for r in rows[1:]))  # a moved word keeps its space

    def test_japanese_and_unknown_letters(self):
        self.assertIn("still has Japanese", problems(b"", "雷門", 20, self.font))
        self.assertTrue(problems(b"", "Straße", 20, self.font))

    def test_table_strings(self):
        rule = (2, 140)
        self.assertEqual(problems(b"", "Agua\\nRecupera GP.", 40, self.font, rule), [])
        self.assertTrue(any("3 rows" in p for p in problems(b"", "a\\nb\\nc", 40, self.font, rule)))
        self.assertTrue(any("147 px" in p for p in problems(b"", "x" * 21, 40, self.font, rule)))  # tables never wrap
        self.assertTrue(problems(b"", "[ab/cd]", 40, self.font, rule))
        self.assertTrue(problems(b"", "a\\fb", 40, self.font, rule))

    def test_paired_table_has_no_gap(self):
        # PAIRED doubles the bytes, and its letters are drawn with no gap between them.
        self.assertEqual(problems(b"x", "abc", 6, self.font, (1, 18, PAIRED)), [])
        self.assertEqual(len(problems(b"x", "abcd", 6, self.font, (1, 18, PAIRED))), 2)
        self.assertEqual(problems(b"x", "abc", 6, self.font, (1, 18, PAIRED, 1)), ["row of 21 px (the table's widest is 18): abc"])


# --- tables ------------------------------------------------------------------------------------

class TableBytesTest(unittest.TestCase):
    def test_item_scrambling(self):
        for seed in range(12):
            rec = bytes((seed * 31 + 7 * i * i) & 0xFF for i in range(0x2C))
            self.assertEqual(unscramble(scramble(rec)), rec)
            self.assertEqual(scramble(unscramble(rec)), rec)
        self.assertEqual(scramble(bytes(0x2C)), b"\xad" * 0x2C)
        self.assertNotEqual(scramble(bytes(range(0x2C))), bytes(range(0x2C)))

    def test_str_strings(self):
        d = bytearray(32 * 10)
        d[0:4], d[32:40], d[64:66], d[160:165] = b"zero", b"one\0tail", b"go", b"later"
        # "tail" belongs to "one"; "later" may use everything up to the end, at most 0x80 bytes
        self.assertEqual(str_strings(bytes(d)), [(0, 32), (32, 32), (64, 96), (160, 128)])

    def test_plain_and_wide(self):
        self.assertEqual(table_bytes("up\\ndown"), b"up\ndown")
        self.assertEqual(wide("Go 2!"), "Ｇｏ　２！")
        self.assertEqual(wide("é"), "é")
        self.assertEqual(table_bytes("OK", WIDE), full("OK"))

    def test_paired(self):
        sp = encode(SPACER)
        self.assertEqual(paired(b"Hi"), sp + b"H" + sp + b"i")
        self.assertEqual(paired(encode("çã")), encode("çã"))  # an accent pairs with what follows
        self.assertEqual(paired(encode("o ú")), sp + b"o" + sp + b" " + encode("ú") + sp)
        self.assertEqual(paired(b"%d%s."), b"%d%s" + sp + b".")  # sprintf sees its placeholders whole
        self.assertEqual(paired(b"5%"), sp + b"5" + sp + b"%")
        self.assertEqual(paired(sjis("雷") + b"\n" + encode("éx")), sjis("雷") + b"\n" + encode("éx"))
        self.assertEqual(table_bytes("x y", PAIRED), sp + b"x" + sp + b" " + sp + b"y")

    def test_subtitles(self):
        sp = encode(SPACER)
        self.assertEqual(subtitled("Ok go"), full("Ok") + b"\xcfg" + full("o"))  # the space pairs with "g"
        self.assertEqual(subtitled("çã?"), encode("çã") + full("?"))
        self.assertEqual(subtitled("ú"), encode("ú") + sp)  # nothing left to pair with
        self.assertEqual(subtitled("a "), full("a") + b"\xcf" + sp)
        self.assertEqual(subtitled("ê x"), encode("ê ") + full("x"))  # a plain 0x20 after an accent
        self.assertEqual(table_bytes("Z", SUBTITLED), full("Z"))
        self.assertEqual(subtitled("%s"), full("%s"))  # subtitles have no placeholder
        with self.assertRaises(TextError):
            subtitled("x\ny")  # a subtitle is one row

    def test_blog(self):
        sp = encode(SPACER)
        self.assertEqual(table_bytes("ó y\\nz", BLOG), encode("ó ") + full("y") + b"\n" + full("z"))
        self.assertEqual(subtitled("p q", True), subtitled("p q"))
        self.assertEqual(subtitled("í\nb", True), encode("í") + sp + b"\n" + full("b"))
        self.assertEqual(subtitled("%s?", True), b"%s" + full("?"))
        self.assertEqual(subtitled("z %s", True), full("z") + b"\xcf" + sp + b"%s")
        self.assertEqual(subtitled("ô%s", True), encode("ô") + sp + b"%s")


# --- objectives ----------------------------------------------------------------------------------

class SpriteFont(Font):
    """Widths for objective layout: "a" 5 px, "i" 2, the space 3, SPACER 0 (each plus 1)."""

    def __init__(self):
        pass

    def measure(self, s: str, gap: int = 1) -> int:
        return sum({"i": 3, " ": 4, SPACER: 1}.get(ch, 6) for ch in s)


class ObjectiveTest(unittest.TestCase):
    """An objective is drawn on four 64 px sprites placed 60 px apart."""

    def screen(self, text: str) -> list[int]:
        """Screen x of each visible character."""
        return [sprite * 60 + x for ch, (sprite, x, _) in zip(text, objective_layout(text, SpriteFont()))
                if ch not in (" ", SPACER)]

    def test_one_pixel_between_glyphs(self):
        self.assertEqual(self.screen("aaaa"), [0, 6, 12, 18])
        self.assertEqual(self.screen("aia"), [0, 6, 9])

    def test_spacer_adds_one_pixel(self):
        self.assertEqual(self.screen("a" + SPACER * 2 + "a"), [0, 8])

    def test_overflow_opens_the_next_sprite(self):
        self.assertEqual(self.screen("a" * 11 + "i"), list(range(0, 60, 6)) + [60, 66])
        layout = objective_layout("a" * 11, SpriteFont())
        self.assertEqual(layout[-1], (1, 0, 5))
        edge = objective_layout("a" * 9 + " a" + SPACER, SpriteFont())
        self.assertEqual(edge[-1], (0, 64, 0))  # ending exactly at the edge still fits

    def test_cost_and_fit(self):
        font = SpriteFont()
        bad = "aaaaaaaaa aa"  # the last "a" opens sprite 1 at x = 60, over the previous one (58-63)
        self.assertIsNone(objective_cost(bad, font))
        fixed = objective_fit(bad, font)
        self.assertIsNotNone(fixed)
        self.assertIsNotNone(objective_cost(fixed, font))
        self.assertEqual(fixed.replace(SPACER, ""), bad)
        self.assertEqual(objective_fit("aa ii", font), "aa ii")
        self.assertEqual(objective_cost("aa ii", font), 0)
        self.assertIsNone(objective_cost("", font))


# --- character sets ------------------------------------------------------------------------------

class CharsetTest(unittest.TestCase):
    def setUp(self):
        self.addCleanup(ntrtext.set_charset, ntrtext.LETTERS)  # the default letters for the other tests

    def test_another_language(self):
        ntrtext.set_charset({"ø": 0xA5, "Ø": 0xA6})
        self.assertEqual(encode("Søster"), b"S\xa5ster")
        self.assertEqual(decode(b"\xa6l\xcf"), "Øl ")
        with self.assertRaises(TextError):
            encode("ç")  # the default letters are gone

    def test_bad_charsets(self):
        for bad in ({"ø": 0x41}, {"ø": 0xE0}, {"ø": 0xA5, "Ø": 0xA5}, {"o": 0xA5}, {"øø": 0xA5},
                    {"ø": 0xDF}, {"ø": 0xCF}):
            with self.subTest(charset=bad), self.assertRaises(TextError):
                ntrtext.set_charset(bad)
        with self.assertRaises(TextError):
            ntrtext.set_charset({}, spacer=0xC0, space=0xC0)


if __name__ == "__main__":
    unittest.main()
