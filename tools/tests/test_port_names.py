"""Tests for tools/port_names.py: carry function names from one game to another by runs of
function sizes (the same NitroSDK library code sits at other addresses)."""

import unittest

import port_names
from port_names import Sym


def syms(start: int, sizes: list[int], names: dict[int, str] | None = None) -> list[Sym]:
    out, addr = [], start
    for i, size in enumerate(sizes):
        out.append(Sym((names or {}).get(i, f"func_{addr:08x}"), addr, size, "function"))
        addr += size
    return out


class MatchTest(unittest.TestCase):
    SIZES = [0x58, 0x160, 0x2C, 0xD0, 0x14, 0xC0, 0xD4]

    def test_unique_size_run_maps_address(self):
        src = syms(0x02000000, self.SIZES)
        dst = syms(0x02100000, [0x8, 0x44] + self.SIZES + [0x10])
        # src[3] (0x020001e4) is dst[5]
        self.assertEqual(port_names.match(src, dst, src[3].addr, window=3), dst[5].addr)

    def test_first_function_uses_the_neighbours_it_has(self):
        src = syms(0x01FF8000, self.SIZES)
        dst = syms(0x01FF8000, self.SIZES + [0x20])
        self.assertEqual(port_names.match(src, dst, 0x01FF8000, window=3), 0x01FF8000)

    def test_ambiguous_run_is_not_mapped(self):
        src = syms(0x02000000, self.SIZES)
        dst = syms(0x02100000, self.SIZES + [0x10] + self.SIZES)
        self.assertIsNone(port_names.match(src, dst, src[3].addr, window=3))

    def test_changed_neighbours_on_both_sides_are_not_mapped(self):
        src = syms(0x02000000, self.SIZES)
        changed = list(self.SIZES)
        changed[1] += 4
        changed[5] += 4
        dst = syms(0x02100000, changed)
        self.assertIsNone(port_names.match(src, dst, src[3].addr, window=3))

    def test_one_changed_side_maps_by_the_other_side(self):
        # The target game has an extra function after the named one: the left side still matches.
        src = syms(0x02000000, self.SIZES)
        dst = syms(0x02100000, self.SIZES[:4] + [0x84] + self.SIZES[4:])
        self.assertEqual(port_names.match(src, dst, src[3].addr, window=3), dst[3].addr)

    def test_label_follows_its_function(self):
        src = syms(0x02000000, self.SIZES) + [Sym("_ll_sdiv", 0x020001F4, 0, "label")]
        dst = syms(0x02100000, [0x8] + self.SIZES) + [Sym("func_021001fc", 0x021001FC, 0, "label")]
        self.assertEqual(port_names.match(src, dst, 0x020001F4, window=3), 0x021001FC)

    def test_label_missing_in_target_is_not_mapped(self):
        src = syms(0x02000000, self.SIZES) + [Sym("_ll_sdiv", 0x020001F4, 0, "label")]
        dst = syms(0x02100000, [0x8] + self.SIZES)
        self.assertIsNone(port_names.match(src, dst, 0x020001F4, window=3))


class PortTest(unittest.TestCase):
    def test_two_names_on_one_address_are_dropped(self):
        rows, unmatched = port_names.port_rows(
            [("main", 0x10, "A", ""), ("main", 0x20, "B", "")],
            match=lambda module, addr: 0x99)
        self.assertEqual(rows, [])
        self.assertEqual(sorted(unmatched), ["A", "B"])

    def test_overlays_are_not_ported(self):
        rows, unmatched = port_names.port_rows([("ov016", 0x10, "func_ov016_x", "")],
                                               match=lambda module, addr: 0x10)
        self.assertEqual(rows, [])
        self.assertEqual(unmatched, ["func_ov016_x"])


class Ie2NamesTest(unittest.TestCase):
    """config/ie2fr/names.tsv, ported from IE3's config (since removed). The expected addresses
    were found separately from instruction signatures in the IE2 code (CP15 cache/halt opcodes,
    ROMDATA register, the thread scheduler calling OS_SaveContext/OS_LoadContext)."""

    @classmethod
    def setUpClass(cls):
        cls.names = {name: (module, addr) for module, addr, name, _ in port_names.read_names("ie2fr")}

    def test_sdk_functions(self):
        expected = {
            "OS_IrqHandler": ("itcm", 0x01FF8000),
            "OS_InitContext": ("main", 0x02006468),
            "OS_SaveContext": ("main", 0x020064D4),
            "OS_LoadContext": ("main", 0x02006520),
            "DC_FlushAll": ("main", 0x02006CBC),
            "DC_InvalidateRange": ("main", 0x02006CF0),
            "IC_InvalidateRange": ("main", 0x02006D64),
            "OS_Halt": ("main", 0x02008794),
            "CARDi_ReadRomWithCPU": ("main", 0x02011D10),
            "CARDi_TryReadCardDma": ("main", 0x02011F78),
        }
        for name, where in expected.items():
            with self.subTest(name=name):
                self.assertEqual(self.names.get(name), where)


if __name__ == "__main__":
    unittest.main()
