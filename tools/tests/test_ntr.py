"""Tests for the cartridge readers in tools/ntr (BLZ, ROM, package) and for the generated
known-dump headers. Everything is built in memory: no game data is needed.

Run from tools/: python3 -m unittest tests.test_ntr
"""

import json
import re
import struct
import tempfile
import unittest
from pathlib import Path

from ntr import blz
from ntr.pak import PakReader, rom_ranges, write_pak
from ntr.rom import NITROCODE, Rom

ROOT = Path(__file__).resolve().parents[2]


# --- BLZ ------------------------------------------------------------------------------

def blz_trailer(covered: int, skip: int, growth: int) -> bytes:
    return struct.pack("<II", skip << 24 | covered, growth)


def blz_stream(ops: list) -> bytes:
    """Encode decoder operations (a 1-byte literal, or (count, distance) for a copy) into
    the backwards BLZ layout, flag byte first in reading order."""
    read_order = []
    for at in range(0, len(ops), 8):
        group = ops[at:at + 8]
        flags = sum(0x80 >> i for i, op in enumerate(group) if isinstance(op, tuple))
        read_order.append(flags)
        for op in group:
            if isinstance(op, tuple):
                count, distance = op
                token = (count - 3) << 12 | (distance - 3)
                read_order += [token >> 8, token & 0xFF]  # high byte sits at the higher address
            else:
                read_order.append(op)
    return bytes(reversed(read_order))


class BlzTest(unittest.TestCase):
    def test_literals_then_copies(self):
        # Decoding writes downwards: "cde", copied once, a literal "x", then two
        # overlapping copies that repeat what was just written.
        ops = [ord("e"), ord("d"), ord("c"), (3, 3), ord("x"), (4, 4), (18, 5)]
        enc = blz_stream(ops)
        produced = 3 + 3 + 1 + 4 + 18
        covered = len(enc) + 8
        prefix = b"KEEP"
        out = blz.decompress(prefix + enc + blz_trailer(covered, 8, produced - covered))
        self.assertEqual(out[:len(prefix)], prefix)  # bytes before the encoded part stay
        self.assertEqual(out[len(prefix):], b"dex" + b"xcdex" * 3 + b"xcdexcdecde")

    def test_growth_extends_the_output(self):
        data = b"\x5a" * 12 + blz_trailer(8, 8, 20)  # covers only the trailer: nothing to decode
        out = blz.decompress(data)
        self.assertEqual(len(out), len(data) + 20)
        self.assertEqual(out[:12], b"\x5a" * 12)

    def test_bad_trailers(self):
        with self.assertRaises(blz.BlzError):
            blz.decompress(b"\0" * 8 + blz_trailer(0x800000, 8, 0))  # covers more than the file
        with self.assertRaises(blz.BlzError):
            blz.decompress(blz_trailer(8, 9, 0))  # skips more than it covers
        with self.assertRaises(blz.BlzError):
            blz.decompress(b"\0\0\0")

    def test_copy_overrunning_input(self):
        # A copy that would write over encoded bytes not read yet.
        enc = blz_stream([(18, 3)]) + b""
        with self.assertRaises(blz.BlzError):
            blz.decompress(b"\0" * 4 + enc + blz_trailer(len(enc) + 8, 8, 0))


# --- ROM ------------------------------------------------------------------------------

SDK_5_4 = 0x05047531


def _align(buf: bytearray, n: int = 0x20) -> int:
    buf += bytes(-len(buf) % n)
    return len(buf)


def build_rom(files: dict[str, bytes], game_code: str = "BOEJ", overlays: list[bytes] = (),
              ram: int = 0x02000000, sdk: int = SDK_5_4, pad: int = 0) -> bytes:
    """A minimal cartridge image: header, ARM9 with module parameters, NitroFS holding
    `files` (paths with "/" create directories), uncompressed ARM9 overlays at file ids
    0..n-1, then `pad` bytes of 0xFF."""
    # Directory tree: id 0 is the root; directories are numbered in creation order.
    dirs = [{"name": "", "files": [], "subdirs": []}]
    index = {"": 0}
    for path in files:
        *parts, leaf = path.split("/")
        parent = ""
        for part in parts:
            here = f"{parent}{part}/"
            if here not in index:
                index[here] = len(dirs)
                dirs[index[parent]]["subdirs"].append((part, len(dirs)))
                dirs.append({"name": part, "files": [], "subdirs": [], "parent": index[parent]})
            parent = here
        dirs[index[parent]]["files"].append((leaf, path))

    file_ids, next_id = {}, len(overlays)
    for d in dirs:
        d["first"] = next_id
        for _, path in d["files"]:
            file_ids[path] = next_id
            next_id += 1

    main = bytearray()
    subs = bytearray()
    sub_at = 8 * len(dirs)
    for n, d in enumerate(dirs):
        parent = len(dirs) if n == 0 else 0xF000 | d["parent"]
        main += struct.pack("<IHH", sub_at + len(subs), d["first"], parent)
        for leaf, _ in d["files"]:
            subs += bytes([len(leaf)]) + leaf.encode("ascii")
        for name, child in d["subdirs"]:
            subs += bytes([0x80 | len(name)]) + name.encode("ascii") + struct.pack("<H", 0xF000 | child)
        subs.append(0)
    fnt = bytes(main + subs)

    arm9 = b"\x1e\xff\x2f\xe1" * 4 + struct.pack("<7I", 0, 0, 0, 0, 0, 0, sdk) + NITROCODE + b"\0" * 8

    rom = bytearray(0x200)
    title = b"SYNTHETIC"
    rom[0:len(title)] = title
    rom[0x0C:0x10] = game_code.encode("ascii")
    rom[0x10:0x12] = b"01"

    arm9_at = _align(rom, 0x200)
    rom += arm9
    ovt_at = _align(rom)
    for k, blob in enumerate(overlays):
        rom += struct.pack("<8I", k, ram + 0x100000 + 0x10000 * k, len(blob), 0, 0, 0, k, 0)
    fnt_at = _align(rom)
    rom += fnt
    fat_at = _align(rom)
    rom += bytes(8 * next_id)
    blobs = list(overlays) + [files[p] for p in sorted(file_ids, key=file_ids.get)]
    for fid, blob in enumerate(blobs):
        start = _align(rom)
        rom += blob
        struct.pack_into("<II", rom, fat_at + 8 * fid, start, start + len(blob))
    _align(rom)
    rom += b"\xff" * pad
    struct.pack_into("<16I", rom, 0x20,
                     arm9_at, ram + 0x800, ram, len(arm9), 0, 0, 0x02380000, 0,
                     fnt_at, len(fnt), fat_at, 8 * next_id, ovt_at, 32 * len(overlays), 0, 0)
    struct.pack_into("<I", rom, 0x80, len(rom))
    return bytes(rom)


def make_rom() -> bytes:
    """A small BOEJ image with one data file, files/dir/a.bin = b"DATA"."""
    return build_rom({"dir/a.bin": b"DATA"})


class RomTest(unittest.TestCase):
    def setUp(self):
        self.files = {"top.txt": b"root level", "snd/bgm/title.sdat": b"\x01\x02\x03",
                      "snd/se.bin": b"effects", "snd/voice.bin": b"voices", "logic/item.dat": bytes(range(40))}
        self.rom = Rom(build_rom(self.files, game_code="BEEF", overlays=[b"OVL0" * 4], sdk=0x05020101))

    def test_header(self):
        hdr = self.rom.header
        self.assertEqual((hdr.title, hdr.game_code, hdr.maker_code), ("SYNTHETIC", "BEEF", "01"))
        self.assertEqual(hdr.rom_size, len(self.rom.data))

    def test_module_params(self):
        self.assertEqual(self.rom.module_params().sdk_version_str, "5.2 (relstep 257)")
        self.assertEqual(Rom(make_rom()).module_params().sdk_version_str, "5.4 (relstep 30001)")
        self.assertEqual(self.rom.arm9_decompressed(), self.rom.arm9)  # not compressed

    def test_name_table(self):
        listing = self.rom.files()
        self.assertEqual(sorted(p for p, _ in listing), sorted(self.files))
        for path, fid in listing:
            self.assertEqual(self.rom.file_data(fid), self.files[path], path)

    def test_overlays(self):
        (ov,) = self.rom.overlays9()
        self.assertEqual((ov.id, ov.file_id, ov.ram_size, ov.compressed), (0, 0, 16, False))
        self.assertEqual(self.rom.overlay_decompressed(ov), b"OVL0" * 4)

    def test_default_image(self):
        rom = Rom(make_rom())
        self.assertEqual(rom.header.game_code, "BOEJ")
        self.assertEqual(rom.files(), [("dir/a.bin", 0)])
        self.assertEqual(rom.file_data(0), b"DATA")
        self.assertEqual(rom.overlays9(), [])


class PakTest(unittest.TestCase):
    def test_package_reads_back_by_rom_offset(self):
        image = build_rom({"a/b/c.bin": b"PAYLOAD!", "z.bin": b"zz"}, pad=0x20000)
        rom = Rom(image)
        ranges = rom_ranges(rom)
        self.assertEqual(ranges[0][0], 0)
        self.assertLess(ranges[-1][1], len(image))  # the padding is left out
        digest = "0123456789abcdef0123456789abcdef01234567"
        with tempfile.TemporaryDirectory() as tmp:
            path = Path(tmp) / "game.pak"
            size = write_pak(rom, digest, path)
            raw = path.read_bytes()
        self.assertEqual(size, len(raw))
        pak = PakReader(raw)
        self.assertEqual((pak.game_code, pak.rom_size, pak.source_sha1), ("BOEJ", len(image), digest))
        end = ranges[-1][1]
        self.assertEqual(pak.read(0, end), image[:end])
        fid = dict(rom.files())["a/b/c.bin"]
        start, _ = rom.fat[fid]
        self.assertEqual(pak.read(start, 8), b"PAYLOAD!")
        self.assertEqual(pak.read(len(image) - 0x100, 16), b"\xff" * 16)  # in no range


# --- known dumps -----------------------------------------------------------------------

GAMES = ("ie2fr",)


def catalog(game: str) -> dict:
    return json.loads((ROOT / "config" / game / "dumps.json").read_text(encoding="utf-8"))


class KnownDumpsTest(unittest.TestCase):
    """runtime/src/known_dumps_<game>.h, written by tools/gen_known_dumps.py from
    config/<game>/dumps.json, lets the executable recognise a dump by itself."""

    def test_render_lists_every_dump(self):
        from gen_known_dumps import render_known_dumps
        for game in GAMES:
            with self.subTest(game=game):
                cat = catalog(game)
                text = render_known_dumps(cat, title="Some Title")
                self.assertTrue(cat["dumps"])
                for dump in cat["dumps"]:
                    supported = "true" if dump.get("supported", dump["variant"] == cat["canonical"]) else "false"
                    code = dump.get("game_code", cat["game_code"])
                    self.assertIn('{"%s", "%s", %s, "%s"}' % (dump["sha1"], dump["variant"], supported, code), text)
                self.assertIn('#define NTR_GAME_CODE "%s"' % cat["game_code"], text)
                self.assertIn('#define NTR_GAME_TITLE "Some Title"', text)
                self.assertRegex(text, r"#define NTR_GAME_PAK_MB \d+")

    def test_render_escapes_strings(self):
        from gen_known_dumps import render_known_dumps
        cat = {"game_code": "TEST", "canonical": "a", "dumps": [{"sha1": "0" * 40, "variant": "b"}]}
        text = render_known_dumps(cat, title='Say "hi" \\o/')
        self.assertIn(r'#define NTR_GAME_TITLE "Say \"hi\" \\o/"', text)
        self.assertIn('{"%s", "b", false, "TEST"}' % ("0" * 40), text)
        self.assertIn('{"TEST", "", "Say \\"hi\\" \\\\o/", "", "", "", "en"}', text)  # its only version

    def test_identity(self):
        from gen_known_dumps import identity_of
        # A game without the optional keys gets neutral values, its config name as short name.
        bare = identity_of("xyz", {"game_code": "TEST", "canonical": "a", "dumps": []})
        self.assertEqual((bare["short_name"], bare["update_repo"], bare["discord_app_id"]), ("xyz", "", ""))
        ie2 = identity_of("ie2fr", catalog("ie2fr"))
        self.assertEqual([ie2[k] for k in ("short_name", "number", "subtitle")], ["ie2", "2", "Tempête de Feu"])

    def test_versions(self):
        """IE2 has two versions, the same executable (ie2): Tempête de Feu (BEEF, ie2firestorm.*,
        ie2.* before) and Tempête de Glace (BEBF, ie2blizzard.*, ie2glace.* before); each needs
        its own file stem."""
        from gen_known_dumps import identity_of, render_known_dumps, title_of, versions_of
        cat = catalog("ie2fr")
        versions = versions_of(cat, title_of("ie2fr", cat), identity_of("ie2fr", cat))
        self.assertEqual([(v["game_code"], v["stem"], v["old_stem"], v["subtitle"]) for v in versions],
                         [("BEEF", "ie2firestorm", "ie2", "Tempête de Feu"),
                          ("BEBF", "ie2blizzard", "ie2glace", "Tempête de Glace")])
        text = render_known_dumps(cat, title_of("ie2fr", cat), identity_of("ie2fr", cat))
        self.assertIn('#define NTR_FILE_STEM "ie2"', text)  # the executable keeps its name
        self.assertIn('{"BEEF", "ie2firestorm", "Inazuma Eleven 2 - Tempete de Feu", "Tempête de Feu", ', text)
        self.assertIn('{"BEBF", "ie2blizzard", "Inazuma Eleven 2 - Tempete de Glace", "Tempête de Glace", ', text)
        self.assertRegex(text, r'"ie2blizzard", .*, "ie2glace", "fr"\}')
        clash = {"game_code": "AAAA", "canonical": "a", "short_name": "x",
                 "dumps": [{"sha1": "0" * 40, "variant": "a"}, {"sha1": "1" * 40, "variant": "b", "game_code": "BBBB"}]}
        with self.assertRaises(ValueError):
            versions_of(clash, "T", identity_of("x", clash))
        # An old stem may not be another version's current one.
        taken = {"game_code": "AAAA", "canonical": "a", "short_name": "x",
                 "dumps": [{"sha1": "0" * 40, "variant": "a", "stem": "xa"},
                           {"sha1": "1" * 40, "variant": "b", "game_code": "BBBB", "stem": "xb", "old_stem": "xa"}]}
        with self.assertRaises(ValueError):
            versions_of(taken, "T", identity_of("x", taken))

    def test_mod_games(self):
        from ntr.games import game_codes, game_of_code, mod_games
        self.assertEqual(game_codes("ie2fr"), ["BEEF", "BEBF"])
        self.assertEqual(mod_games("ie2fr"), "BEEF, BEBF")
        self.assertEqual((game_of_code("BEBF"), game_of_code("BOEJ")), ("ie2fr", None))

    def test_committed_headers_up_to_date(self):
        from gen_known_dumps import header_path, identity_of, render_known_dumps, title_of
        for game in GAMES:
            with self.subTest(game=game):
                cat = catalog(game)
                fresh = render_known_dumps(cat, title_of(game, cat), identity_of(game, cat))
                committed = header_path(game).read_text(encoding="utf-8")
                self.assertEqual(committed, fresh, f"regenerate: python tools/gen_known_dumps.py --game {game}")

    def test_setup_cpp_has_no_hardcoded_sha1(self):
        source = (ROOT / "runtime" / "src" / "setup.cpp").read_text(encoding="utf-8")
        self.assertEqual(re.findall(r"\b[0-9a-f]{40}\b", source), [])


if __name__ == "__main__":
    unittest.main()
