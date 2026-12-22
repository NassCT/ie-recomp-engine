"""Tests for tools/mod.py (making, patching, checking and packing mods) on synthetic images."""

import argparse
import contextlib
import io
import tempfile
import unittest
import zipfile
from pathlib import Path
from unittest import mock

import mod
from ntr.rom import Overlay
from tests.test_ntr import build_rom

RETAIL_FILES = {"data/one.bin": b"first file", "data/two.bin": b"second file", "map/area.dat": bytes(64)}
OVERLAY = bytes(range(32))


def image(changes: dict[str, bytes] = None, overlay: bytes = OVERLAY) -> bytes:
    return build_rom({**RETAIL_FILES, **(changes or {})}, overlays=[overlay])


def ns(**kw) -> argparse.Namespace:
    base = {"name": None, "author": None, "description": None, "patch": False}
    return argparse.Namespace(**{**base, **kw})


class ModTest(unittest.TestCase):
    def setUp(self):
        tmp = tempfile.TemporaryDirectory()
        self.addCleanup(tmp.cleanup)
        self.root = Path(tmp.name)
        self.retail = self.root / "retail.nds"
        self.retail.write_bytes(image())
        quiet = contextlib.redirect_stdout(io.StringIO())
        quiet.__enter__()
        self.addCleanup(quiet.__exit__, None, None, None)

    def dump(self, name: str, **kw) -> Path:
        path = self.root / name
        path.write_bytes(image(**kw))
        return path

    def rom(self):
        return mod.load_image(self.retail)

    def files_in(self, folder: Path) -> list[str]:
        return sorted(p.relative_to(folder).as_posix() for p in folder.rglob("*") if p.is_file())


class FromDumpTest(ModTest):
    def test_only_changed_files_are_kept(self):
        hacked = self.dump("hacked.nds", changes={"data/two.bin": b"edited file"})
        out = self.root / "mods" / "edit"
        mod.cmd_from_dump(ns(retail=self.retail, modified=hacked, out=out))
        self.assertEqual(self.files_in(out), ["files/data/two.bin", "mod.ini"])
        self.assertEqual((out / "files" / "data" / "two.bin").read_bytes(), b"edited file")
        ini = mod.ini((out / "mod.ini").read_text(encoding="utf-8"))
        self.assertEqual((ini["game"], ini["name"]), ("BOEJ", "edit"))
        self.assertEqual(mod.check(out, self.rom()), ([], []))

    def test_patch_mode_and_expand(self):
        hacked = self.dump("hacked.nds", changes={"map/area.dat": b"\1" * 64})
        out, whole = self.root / "mods" / "edit", self.root / "whole"
        mod.cmd_from_dump(ns(retail=self.retail, modified=hacked, out=out, patch=True))
        self.assertEqual(self.files_in(out), ["files/map/area.dat.bps", "mod.ini"])
        self.assertEqual(mod.check(out, self.rom()), ([], []))
        mod.cmd_expand(argparse.Namespace(dir=out, image=self.retail, out=whole))
        self.assertEqual(self.files_in(whole), ["files/map/area.dat", "mod.ini"])
        self.assertEqual((whole / "files" / "map" / "area.dat").read_bytes(), b"\1" * 64)

    def test_overlay_data_change(self):
        changed = bytearray(OVERLAY)
        changed[20] = 0xEE
        hacked = self.dump("hacked.nds", overlay=bytes(changed))
        out = self.root / "mods" / "ov"
        with mock.patch.object(mod, "code_ranges", return_value=[]):
            mod.cmd_from_dump(ns(retail=self.retail, modified=hacked, out=out))
            self.assertEqual((out / "overlays" / "ov000.bin").read_bytes(), bytes(changed))
            self.assertEqual(mod.check(out, self.rom()), ([], []))

    def test_overlay_code_change_is_refused(self):
        changed = bytearray(OVERLAY)
        changed[2] = 0xEE
        hacked = self.dump("hacked.nds", overlay=bytes(changed))
        ram = self.rom().overlays9()[0].ram_address
        with mock.patch.object(mod, "code_ranges", return_value=[(ram, ram + 8)]):
            with self.assertRaises(SystemExit) as raised:
                mod.cmd_from_dump(ns(retail=self.retail, modified=hacked, out=self.root / "x"))
        self.assertIn("changes code", str(raised.exception.code))


class PatchCommandTest(ModTest):
    def setUp(self):
        super().setUp()
        hacked = self.dump("hacked.nds", changes={"data/one.bin": b"patched!!!"})
        self.mod = self.root / "mods" / "p"
        mod.cmd_from_dump(ns(retail=self.retail, modified=hacked, out=self.mod, patch=True))
        self.folder = self.mod / "files" / "data"

    def expanded(self, name: str) -> bytes:
        out = self.root / name
        mod.cmd_expand(argparse.Namespace(dir=self.mod, image=self.retail, out=out))
        return (out / "files" / "data" / "one.bin").read_bytes()

    def test_whole_file_next_to_its_patch_is_an_error(self):
        (self.folder / "one.bin").write_bytes(b"newer")
        errors, _ = mod.check(self.mod, self.rom())
        self.assertEqual(len(errors), 1)
        self.assertIn("change the same file", errors[0])

    def test_whole_file_replaces_the_patch(self):
        (self.folder / "one.bin").write_bytes(b"newer")
        mod.cmd_patch(argparse.Namespace(dir=self.mod, image=self.retail))
        self.assertEqual(sorted(p.name for p in self.folder.iterdir()), ["one.bin.bps"])
        self.assertEqual(self.expanded("again"), b"newer")

    def test_original_file_removes_the_patch(self):
        (self.folder / "one.bin").write_bytes(mod.original(self.rom(), "files/data/one.bin"))
        mod.cmd_patch(argparse.Namespace(dir=self.mod, image=self.retail))
        self.assertEqual(list(self.folder.iterdir()), [])

    def test_patch_for_another_version_is_an_error(self):
        other = self.dump("other.nds", changes={"data/one.bin": b"different base"})
        errors, _ = mod.check(self.mod, mod.load_image(other))
        self.assertTrue(any("another version" in e for e in errors), errors)


class CheckTest(ModTest):
    def test_unknown_file_and_missing_ini(self):
        folder = self.root / "bare"
        (folder / "files" / "data").mkdir(parents=True)
        (folder / "files" / "data" / "three.bin").write_bytes(b"?")
        errors, warnings = mod.check(folder, self.rom())
        self.assertEqual(errors, ["missing mod.ini"])
        self.assertEqual(len(warnings), 1)
        self.assertIn("three.bin", warnings[0])

    def test_mod_without_files(self):
        folder = self.root / "nothing"
        mod.cmd_new(ns(dir=folder))
        errors, warnings = mod.check(folder, self.rom())
        self.assertEqual(errors, [])
        self.assertEqual(len(warnings), 1)
        self.assertIn("changes nothing", warnings[0])

    def test_empty_file_and_unknown_overlay(self):
        folder = self.root / "bad"
        mod.cmd_new(ns(dir=folder))
        (folder / "files" / "data").mkdir()
        (folder / "files" / "data" / "one.bin").write_bytes(b"")
        (folder / "overlays" / "ov007.bin").write_bytes(b"x")
        errors, _ = mod.check(folder, self.rom())
        self.assertEqual(len(errors), 2, errors)
        self.assertTrue(any("empty" in e for e in errors))
        self.assertTrue(any("overlay 7" in e for e in errors))

    def test_package_is_read_like_a_dump(self):
        from ntr.pak import write_pak
        from ntr.rom import Rom
        pak = self.root / "game.pak"
        write_pak(Rom(image()), "00" * 20, pak)
        rom = mod.load_image(pak)
        self.assertEqual(sorted(p for p, _ in rom.files()), sorted(RETAIL_FILES))
        self.assertEqual(mod.original(rom, "files/DATA/two.bin"), b"second file")


class Arm9Test(ModTest):
    """arm9.bin.bps: the data of the main program, only as a patch."""
    def setUp(self):
        super().setUp()
        self.folder = self.root / "arm9"
        mod.cmd_new(ns(dir=self.folder))
        self.original = self.rom().arm9_decompressed()
        patcher = mock.patch.object(mod, "_START_AREA", 16)  # the synthetic program is tiny
        patcher.start()
        self.addCleanup(patcher.stop)

    def changed(self, at: int) -> bytes:
        data = bytearray(self.original)
        data[at] ^= 0xFF
        return bytes(data)

    def check(self, data: bytes) -> list[str]:
        (self.folder / "arm9.bin").write_bytes(data)
        mod.cmd_patch(ns(dir=self.folder, image=self.retail))
        errors, _ = mod.check(self.folder, self.rom())
        return errors

    def test_a_whole_arm9_is_refused(self):
        for rel in ("arm9.bin", "ARM9.BIN", "extra/arm9.bin", "files/arm9.bin"):
            whole = self.folder / rel
            whole.parent.mkdir(exist_ok=True)
            whole.write_bytes(self.changed(-1))
            with self.assertRaises(ValueError):
                mod.pack(self.folder, self.root / "arm9.zip")
            self.assertFalse((self.root / "arm9.zip").exists())
            if not rel.startswith("extra"):
                errors, _ = mod.check(self.folder, self.rom())
                self.assertEqual(errors, [f"{rel} {mod.WHOLE_ARM9}"])
            whole.unlink()

    def test_data_change_as_a_patch_and_back(self):
        self.assertEqual(self.check(self.changed(-1)), [])
        self.assertIn("arm9.bin.bps", self.files_in(self.folder))
        self.assertNotIn("arm9.bin", self.files_in(self.folder))
        mod.pack(self.folder, self.root / "arm9.zip")
        mod.cmd_expand(ns(dir=self.folder, image=self.retail, out=self.root / "whole"))
        self.assertEqual((self.root / "whole" / "arm9.bin").read_bytes(), self.changed(-1))

    def test_unpack_gives_the_main_program(self):
        mod.cmd_unpack(ns(image=self.retail, out=self.root / "original", only=["none"], overlays=False, arm9=True))
        self.assertEqual((self.root / "original" / "arm9.bin").read_bytes(), self.original)

    def test_code_change_and_other_size_are_refused(self):
        errors = self.check(self.changed(4))
        self.assertEqual(errors, ["arm9.bin.bps changes code at 0x02000004"])
        errors = self.check(self.original + b"\0")
        self.assertEqual(errors, ["arm9.bin.bps: the main program must keep its size"])

    def test_functions_and_their_addresses_are_refused(self):
        original = bytearray(0x3000)
        original[0x2000:0x2004] = (0x02001101).to_bytes(4, "little")
        config = self.root / "config" / "ie2fr"
        (config / "dsd" / "arm9").mkdir(parents=True)
        (config / "dsd" / "arm9" / "symbols.txt").write_text(
            "f kind:function(thumb,size=0x10) addr:0x02001100\n")
        (config / "code_blobs.tsv").write_text("# module\taddress\nmain\t0x02001200\t0x10\tarm\tblob\tx\n"
                                               "ov001\t0x02001300\t0x10\tarm\tblob\tx\n")
        rom = mock.Mock()
        rom.header.game_code, rom.header.arm9_ram = "BEEF", 0x02000000
        rom.module_params.return_value.autoload_start = 0x02002C00
        with mock.patch.object(mod, "ROOT", self.root):
            for at, refused in ((0x10FF, False), (0x1100, True), (0x110F, True), (0x1110, False), (0x120F, True),
                                (0x1300, False), (0x2001, True), (0x2004, False), (0x2BFF, False), (0x2C00, True)):
                image = bytearray(original)
                image[at] ^= 0x10
                found = mod.arm9_change(rom, bytes(original), bytes(image))
                self.assertEqual(found, 0x02000000 + (at & ~3 if at == 0x2001 else at) if refused else None, hex(at))

    def test_patch_for_another_version_is_refused(self):
        self.check(self.changed(-1))
        other = mod.load_image(self.retail)
        with mock.patch.object(type(other), "arm9_decompressed", return_value=self.changed(0)):
            errors, _ = mod.check(self.folder, other)
        self.assertTrue(len(errors) == 1 and "another version" in errors[0], errors)


class CodeChangeTest(unittest.TestCase):
    def setUp(self):
        self.ov = Overlay(id=3, ram_address=0x02200000, ram_size=16, bss_size=0, sinit_start=0, sinit_end=0,
                          file_id=0, compressed_size=0, flags=0)
        self.retail = bytes(range(0x40, 0x50))
        patcher = mock.patch.object(mod, "code_ranges", return_value=[(0x02200008, 0x0220000C)])
        patcher.start()
        self.addCleanup(patcher.stop)

    def test_data_outside_functions(self):
        edited = b"\0" * 8 + self.retail[8:12] + b"\0" * 4
        self.assertIsNone(mod.code_change(self.ov, self.retail, edited))

    def test_first_changed_code_byte(self):
        edited = bytearray(self.retail)
        edited[10] = edited[11] = 0
        self.assertEqual(mod.code_change(self.ov, self.retail, bytes(edited)), 0x0220000A)

    def test_short_image_keeps_the_retail_tail(self):
        self.assertIsNone(mod.code_change(self.ov, self.retail, self.retail[:6]))


class NewAndPackTest(ModTest):
    def new_mod(self) -> Path:
        folder = self.root / "my-mod"
        mod.cmd_new(ns(dir=folder, name="My mod", author="Tester"))
        (folder / "files" / "data").mkdir()
        (folder / "files" / "data" / "two.bin").write_bytes(b"replaced")
        return folder

    def test_new_writes_the_ini(self):
        ini = mod.ini((self.new_mod() / "mod.ini").read_text(encoding="utf-8"))
        # A new mod is for both versions of IE2 (Tempête de Feu and Tempête de Glace).
        self.assertEqual((ini["name"], ini["author"], ini["game"]), ("My mod", "Tester", "BEEF, BEBF"))

    def test_new_refuses_commas_and_used_folders(self):
        with self.assertRaises(SystemExit):
            mod.cmd_new(ns(dir=self.root / "a,b"))
        with self.assertRaises(SystemExit):
            mod.cmd_new(ns(dir=self.new_mod()))

    def test_zip_has_one_top_folder(self):
        folder = self.new_mod()
        archive = self.root / "my-mod.zip"
        mod.cmd_pack(argparse.Namespace(dir=folder, out=archive))
        with zipfile.ZipFile(archive) as z:
            names = z.namelist()
            self.assertIn("my-mod/mod.ini", names)
            self.assertTrue(all(n.startswith("my-mod/") for n in names))
            self.assertEqual(z.read("my-mod/files/data/two.bin"), b"replaced")

    def test_check_accepts_the_zip(self):
        folder = self.new_mod()
        archive = self.root / "my-mod.zip"
        mod.cmd_pack(argparse.Namespace(dir=folder, out=archive))
        self.assertEqual(mod.cmd_check(argparse.Namespace(dir=archive, image=self.retail)), 0)
        (folder / "files" / "data" / "two.bin").write_bytes(b"")
        self.assertEqual(mod.cmd_check(argparse.Namespace(dir=folder, image=self.retail)), 1)


if __name__ == "__main__":
    unittest.main()
