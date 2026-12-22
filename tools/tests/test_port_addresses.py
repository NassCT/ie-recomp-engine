"""Tests for tools/port_addresses.py (addresses carried through the code that uses them), and the
committed result: the English and Italian Inazuma Eleven 1 configs agree with the French one.

No game data: made-up dsd symbols and relocations, and the committed configs (addresses only).
"""

import json
import re
import tempfile
import unittest
from collections import Counter
from pathlib import Path

import port_addresses
from port_addresses import Func, Module

ROOT = Path(__file__).resolve().parents[2]
REGIONS = {"ie1en": ("YEEP", "EUR", ["en"], 0x560), "ie1it": ("YEEI", "ITA", ["it"], 0x200),
           "ie1es": ("YEES", "ESP", ["es"], 0x120)}


def porter(src: dict[str, Module], dst: dict[str, Module]) -> port_addresses.Porter:
    p = port_addresses.Porter.__new__(port_addresses.Porter)
    p.src, p.dst = src, dst
    p.maps = {n: port_addresses.function_map(m.funcs, dst[n].funcs) for n, m in src.items()}
    return p


class PorterTest(unittest.TestCase):
    def setUp(self):
        funcs = [Func(0x02000000, 0x20, "arm"), Func(0x02000020, 0x40, "arm"), Func(0x02000060, 0x10, "thumb")]
        # The target has one more function first: the others are 0x30 bytes further.
        moved = [Func(0x02000000, 0x30, "arm")] + [Func(f.addr + 0x30, f.size, f.mode) for f in funcs]
        self.src = {"main": Module(funcs, {0x02000018: 0x020C4B98, 0x02000050: 0x020C4B98,
                                           0x02000058: 0x02000060})}
        self.dst = {"main": Module(moved, {0x02000048: 0x020C4638, 0x02000080: 0x020C4638,
                                           0x02000088: 0x02000090})}

    def test_data_address_from_every_reference(self):
        self.assertEqual(porter(self.src, self.dst).votes(0x020C4B98), Counter({0x020C4638: 2}))

    def test_function_address(self):
        # Its own place and the call to it agree.
        self.assertEqual(porter(self.src, self.dst).votes(0x02000060), Counter({0x02000090: 2}))

    def test_unknown_address(self):
        self.assertEqual(porter(self.src, self.dst).votes(0x020FFFF0), Counter())

    def test_disagreement_is_shown(self):
        self.dst["main"].relocs[0x02000080] = 0x020C4640
        text = port_addresses.describe(porter(self.src, self.dst).votes(0x020C4B98))
        self.assertIn("others", text)

    def test_header_addresses_skip_sizes_and_lists(self):
        with tempfile.TemporaryDirectory() as tmp:
            h = Path(tmp) / "game_x.h"
            h.write_text("#define NTR_A 0x020FCCB0u\n#define NTR_FONT_NO_LEFT 0x21\n"
                         "#define NTR_CHARSET_HIGH {\"Í\", \"ì\"}\n"
                         "#define NTR_FONT_OFFSETS {0x4C, 0x74}\n#define NTR_B 0x0217A534u  // blob\n",
                         encoding="utf-8")
            self.assertEqual(port_addresses.header_addresses(h), [("NTR_A", 0x020FCCB0), ("NTR_B", 0x0217A534)])


def defines(game: str) -> dict[str, str]:
    text = (ROOT / "runtime" / "src" / f"game_{game}.h").read_text(encoding="utf-8")
    return dict(re.findall(r"^#define (NTR_\w+) (.+?)(?:\s*//.*)?$", text, re.M))


class Ie1RegionConfigTest(unittest.TestCase):
    """config/ie1en and config/ie1it: the French cartridge's config (config/ie1), moved."""

    def test_same_macros_as_the_french_header(self):
        fr = defines("ie1")
        for game in REGIONS:
            self.assertEqual(set(defines(game)), set(fr), game)

    def test_header_addresses_are_the_ported_ones(self):
        # BSS struct-member macros whose ARM code loads the owning struct base from the literal pool
        # and adds a constant offset: verify the owning base's unanimous relocation votes AND the
        # exact BSS shift (-delta) of the field address itself.
        struct_fields = {
            "NTR_PLACE_MAP": 0x020D4280,     # FieldPlace + 0x588
            "NTR_PLACE_LABEL": 0x020D46E4,   # PlaceBannerBase + 0x4
            "NTR_PLACE_NAME": 0x020D46E4,    # PlaceBannerBase + 0x44
            "NTR_MATCH_GOALS": 0x020E8E00,   # MatchObj + 0x1188C
            "NTR_MATCH_TEAMS": 0x020E8E00,   # MatchObj + 0x17C
        }
        # Heap addresses no code names (the match's scene manager): moved by the same shift, as the
        # match bot does (tools/bot/ie1_match.py).
        heap = {"NTR_MATCH_PLAY_MANAGER"}
        for game, (*_, delta) in REGIONS.items():
            p = port_addresses.Porter("ie1", game)
            ours = defines(game)
            for name, addr in port_addresses.header_addresses(ROOT / "runtime" / "src" / "game_ie1.h"):
                if name in heap:
                    self.assertEqual(int(ours[name].rstrip("u"), 16), addr - delta, f"{game} {name}")
                elif name in struct_fields:
                    base = struct_fields[name]
                    base_votes = p.votes(base)
                    self.assertEqual(len(base_votes), 1, f"{game} {name} base {base:#x}: {base_votes}")
                    self.assertEqual(next(iter(base_votes)), base - delta, f"{game} {name} base shift")
                    self.assertEqual(int(ours[name].rstrip("u"), 16), addr - delta, f"{game} {name}")
                else:
                    votes = p.votes(addr)
                    self.assertEqual(len(votes), 1, f"{game} {name}: {votes}")
                    self.assertEqual(int(ours[name].rstrip("u"), 16), next(iter(votes)), f"{game} {name}")

    def test_dumps_identity(self):
        for game, (code, region, langs, _) in REGIONS.items():
            catalog = json.loads((ROOT / "config" / game / "dumps.json").read_text(encoding="utf-8"))
            self.assertEqual(catalog["game_code"], code)
            self.assertEqual(catalog["short_name"], game)
            (dump,) = catalog["dumps"]
            self.assertEqual((dump["region"], dump["languages"], dump["stem"]), (region, langs, game))

    def test_overlay_tables_moved_by_one_offset(self):
        fr = json.loads((ROOT / "config" / "ie1" / "layout" / "retail.json").read_text(encoding="utf-8"))
        for game, (*_, delta) in REGIONS.items():
            ours = json.loads((ROOT / "config" / game / "layout" / "retail.json").read_text(encoding="utf-8"))
            self.assertEqual(len(ours["overlays"]), len(fr["overlays"]))
            for a, b in zip(fr["overlays"], ours["overlays"]):
                self.assertEqual(int(a["ram_address"], 16) - delta, int(b["ram_address"], 16), f"{game} ov{a['id']}")

    def test_dsprot_and_blobs_moved(self):
        def rows(game, name):
            lines = (ROOT / "config" / game / name).read_text(encoding="utf-8").splitlines()
            return [line.split("\t") for line in lines if line and not line.startswith(("#", "version"))]
        for game, (*_, delta) in REGIONS.items():
            for a, b in zip(rows("ie1", "dsprot.tsv"), rows(game, "dsprot.tsv"), strict=True):
                self.assertEqual(int(a[1], 16) - delta, int(b[1], 16))
                self.assertEqual(a[2:], b[2:])
            blobs = {r[0]: int(r[1], 16) for r in rows(game, "code_blobs.tsv")}
            self.assertEqual(blobs["ov088"], 0x0217A534 - delta)
            self.assertIn(f"blob_ov088_{blobs['ov088']:08x}\tmobiclip_decode",
                          (ROOT / "config" / game / "hle.tsv").read_text(encoding="utf-8"))


if __name__ == "__main__":
    unittest.main()
