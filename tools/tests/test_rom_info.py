"""Tests for tools/rom_info.py (identify a Nintendo DS dump from its header).

Only synthetic headers are used: no game data is ever needed or committed.
"""

import hashlib
import os
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path
from unittest import mock

import rom_info
from rom_info import RomInfoError, read_header

TOOL = Path(__file__).resolve().parents[1] / "rom_info.py"


def crc16_modbus(data: bytes) -> int:
    crc = 0xFFFF
    for b in data:
        crc ^= b
        for _ in range(8):
            crc = (crc >> 1) ^ 0xA001 if crc & 1 else crc >> 1
    return crc


def make_header(title=b"INAZUMA2", game_code=b"TEST", maker=b"HF", pad_to=0x200) -> bytes:
    """Build a minimal DS header with a valid header CRC16, padded to pad_to bytes."""
    h = bytearray(max(pad_to, 0x200))
    h[0x000:0x00C] = title.ljust(12, b"\x00")[:12]
    h[0x00C:0x010] = game_code
    h[0x010:0x012] = maker
    h[0x15E:0x160] = crc16_modbus(bytes(h[:0x15E])).to_bytes(2, "little")
    return bytes(h)


class RomInfoTest(unittest.TestCase):
    def setUp(self):
        self.tmp = tempfile.TemporaryDirectory()
        self.dir = Path(self.tmp.name)

    def tearDown(self):
        self.tmp.cleanup()

    def write(self, data: bytes, name="rom.nds") -> Path:
        p = self.dir / name
        p.parent.mkdir(parents=True, exist_ok=True)
        p.write_bytes(data)
        return p

    def test_reads_fields(self):
        h = read_header(self.write(make_header()))
        self.assertEqual((h.title, h.game_code, h.maker_code), ("INAZUMA2", "TEST", "HF"))
        self.assertTrue(h.header_crc_ok)
        self.assertEqual(h.size, 0x200)

    def test_title_padding_stripped(self):
        h = read_header(self.write(make_header(title=b"IE2\x00\x00 ")))
        self.assertEqual(h.title, "IE2")

    def test_too_short(self):
        with self.assertRaises(RomInfoError) as ctx:
            read_header(self.write(b"\x00" * 0x100))
        self.assertIn("too short", str(ctx.exception))

    def test_bad_header_crc(self):
        data = bytearray(make_header())
        data[0x20] ^= 0xFF
        with self.assertRaises(RomInfoError) as ctx:
            read_header(self.write(bytes(data)))
        self.assertIn("not a DS ROM", str(ctx.exception))

    def test_sha1_matches_hashlib(self):
        data = make_header(pad_to=0x1000)
        h = read_header(self.write(data))
        self.assertEqual(h.sha1, hashlib.sha1(data).hexdigest())

    def test_sha1_streamed(self):
        data = make_header(pad_to=3 * (1 << 20))
        path = self.write(data)
        real_open = open
        reads = []

        def tracking_open(*args, **kwargs):
            f = real_open(*args, **kwargs)
            real_read = f.read

            def read(n=-1):
                reads.append(n)
                return real_read(n)

            f.read = read
            return f

        with mock.patch.object(rom_info, "CHUNK", 1 << 20), \
                mock.patch("builtins.open", tracking_open):
            h = read_header(path)
        self.assertEqual(h.sha1, hashlib.sha1(data).hexdigest())
        self.assertNotIn(-1, reads)
        self.assertGreaterEqual(sum(1 for n in reads if n == 1 << 20), 3)

    def test_path_with_spaces_and_accents(self):
        p = self.write(make_header(), name="folder with é and spaces/rom test.nds")
        self.assertEqual(read_header(p).game_code, "TEST")

    def test_cli_exit_codes(self):
        ok = subprocess.run([sys.executable, str(TOOL), str(self.write(make_header()))],
                            capture_output=True, text=True, encoding="utf-8")
        self.assertEqual(ok.returncode, 0, ok.stderr)
        self.assertIn("Game code: TEST", ok.stdout)
        bad = subprocess.run([sys.executable, str(TOOL), str(self.write(b"x" * 10, "court.nds"))],
                             capture_output=True, text=True, encoding="utf-8")
        self.assertEqual(bad.returncode, 2)
        self.assertNotIn("Traceback", bad.stderr)
        self.assertIn("Error", bad.stderr)


if __name__ == "__main__":
    unittest.main()
