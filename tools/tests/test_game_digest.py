"""The digest of the game's data an online server compares (docs/online/FAIR-PLAY.md).

A second implementation, written from the document, must give what the game prints for a made-up
cartridge; an edited file must change it, and the places copying tools fill differently must not.
Skipped without a built game (build/cmake-rel-ie1).
"""
import hashlib
import os
import struct
import subprocess
import tempfile
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
EXE = ROOT / "build" / "cmake-rel-ie1" / "game" / ("ie1.exe" if os.name == "nt" else "ie1")
PAK = EXE.with_name("ie1.pak")
FILES = 0x40000


def u32(b: bytes, at: int) -> int:
    return struct.unpack_from("<I", b, at)[0]


def digest(b: bytes) -> str:
    h = hashlib.sha256()

    def add(offset: int, size: int) -> None:
        h.update(struct.pack("<II", offset, size) + b[offset : offset + size])

    add(0, 0x200)
    for at, size_at in ((0x20, 0x2C), (0x30, 0x3C), (0x40, 0x44), (0x48, 0x4C), (0x50, 0x54), (0x58, 0x5C)):
        offset, size = u32(b, at), u32(b, size_at)
        if offset == 0x4000 and size >= 0x800:
            offset, size = offset + 0x800, size - 0x800
        add(offset, size)
    fat, size = u32(b, 0x48), u32(b, 0x4C)
    for at in range(fat, fat + size, 8):
        begin, end = u32(b, at), u32(b, at + 4)
        if end > begin:
            add(begin, end - begin)
    return h.hexdigest()


def cartridge() -> bytearray:
    """A header, two programs, the tables and two files; no game data."""
    b = bytearray(0x60000)
    b[0:12] = b"INAZUMA11\0\0\0"
    b[0x0C:0x12] = b"YEEF01"
    for at, value in {0x20: 0x4000, 0x2C: 0x2000, 0x30: 0x8000, 0x3C: 0x400, 0x40: 0x9000, 0x44: 0x100,
                      0x48: 0x9200, 0x4C: 16, 0x50: 0x9400, 0x54: 0x20}.items():
        struct.pack_into("<I", b, at, value)
    struct.pack_into("<IIII", b, 0x9200, FILES, FILES + 5000, 0x50000, 0x50010)
    for i in range(0x1000, len(b)):
        if not 0x9200 <= i < 0x9210:
            b[i] = (i * 7) & 0xFF
    return b


@unittest.skipUnless(EXE.is_file(), "no built IE1")
class GameDigest(unittest.TestCase):
    def printed(self, path: Path) -> str:
        out = subprocess.run([str(EXE), "--game-digest", str(path)], capture_output=True, text=True, timeout=300)
        self.assertEqual(out.returncode, 0, out.stdout + out.stderr)
        code, value = out.stdout.strip().splitlines()[-1].split()
        self.assertEqual(code, "YEEF")
        return value

    def test_made_up_cartridge(self):
        with tempfile.TemporaryDirectory() as tmp:
            path = Path(tmp) / "c.nds"
            b = cartridge()
            path.write_bytes(b)
            first = self.printed(path)
            self.assertEqual(first, digest(bytes(b)))
            for at in (0x1000, 0x4010):  # after the header; the secure area
                b[at] ^= 0xFF
            path.write_bytes(b)
            self.assertEqual(self.printed(path), first)
            for at in (0x4900, 0x9004, FILES + 4999):  # program, names, last byte of a file
                edited = bytearray(b)
                edited[at] ^= 1
                path.write_bytes(edited)
                self.assertNotEqual(self.printed(path), first, hex(at))

    @unittest.skipUnless(PAK.is_file(), "no IE1 package")
    def test_package_of_the_known_dump(self):
        known = "1eae6bf255046b591cfa736afbf5eb47d3aecc081cc2905dfaa04781dab49dd3"
        self.assertEqual(self.printed(PAK), known)


if __name__ == "__main__":
    unittest.main()
