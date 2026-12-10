"""Tests for tools/ntr/bps.py: encoding, applying and validating BPS patches."""

import os
import struct
import unittest
import zlib

from ntr import bps


def number(n: int) -> bytes:
    """A BPS variable-length number, written independently of the module under test."""
    out = bytearray()
    while True:
        low = n & 0x7F
        n >>= 7
        if n == 0:
            out.append(0x80 | low)
            return bytes(out)
        out.append(low)
        n -= 1


def handmade_patch(source: bytes, target: bytes, body: bytes) -> bytes:
    """Wrap a list of raw commands in a valid BPS container."""
    out = b"BPS1" + number(len(source)) + number(len(target)) + number(0) + body
    out += struct.pack("<II", zlib.crc32(source), zlib.crc32(target))
    return out + struct.pack("<I", zlib.crc32(out))


class EncodeApplyTest(unittest.TestCase):
    def setUp(self):
        # Deterministic pseudo-random bytes, so copies cannot be found by accident.
        self.base = bytes((i * 2654435761 >> 13) & 0xFF for i in range(16384))

    def check(self, source: bytes, target: bytes) -> bytes:
        patch = bps.encode(source, target)
        self.assertEqual(patch[:4], b"BPS1")
        self.assertEqual(bps.header(patch), (len(source), len(target)))
        self.assertEqual(bps.apply(patch, source), target)
        return patch

    def test_identical_file(self):
        self.check(self.base, self.base)

    def test_emptied_file(self):
        self.check(self.base, b"")

    def test_file_made_from_nothing(self):
        self.check(b"", b"brand new content")

    def test_overwrite_without_resizing(self):
        target = bytearray(self.base)
        target[7000:7004] = b"\x00\x11\x22\x33"
        self.check(self.base, bytes(target))

    def test_inserted_text_is_cheap(self):
        """A longer string in the middle shifts the rest: the patch copies it, not stores it."""
        target = self.base[:4096] + b"a longer translated sentence goes here" + self.base[4100:] + b"tail"
        patch = self.check(self.base, target)
        self.assertLess(len(patch), 200)

    def test_rotated_file(self):
        self.check(self.base, self.base[6000:] + self.base[:6000])

    def test_large_sizes_use_multibyte_numbers(self):
        source = os.urandom(300)
        patch = self.check(source, source + b"!")
        self.assertEqual(patch[4:6], number(300))

    def test_metadata_is_skipped(self):
        source, target = b"0123456789" * 3, b"0123456789" * 2 + b"abcdefghij"
        patch = bps.encode(source, target, metadata=b"note")
        self.assertIn(b"note", patch)
        self.assertEqual(bps.apply(patch, source), target)


class RejectTest(unittest.TestCase):
    def setUp(self):
        self.source = b"=" * 64 + b"before"
        self.target = b"=" * 64 + b"afterwards"
        self.patch = bps.encode(self.source, self.target)

    def test_wrong_source(self):
        other = self.source[:-1] + b"?"
        with self.assertRaisesRegex(bps.BpsError, "another version"):
            bps.apply(self.patch, other)
        with self.assertRaisesRegex(bps.BpsError, "another version"):
            bps.apply(self.patch, self.source + b"x")

    def test_corrupted_patch(self):
        broken = bytearray(self.patch)
        broken[5] ^= 0x40
        with self.assertRaisesRegex(bps.BpsError, "damaged"):
            bps.apply(bytes(broken), self.source)

    def test_patch_checksum_alone_is_checked(self):
        broken = bytearray(self.patch)
        broken[-1] ^= 0x01  # the commands are intact, only the patch's own checksum is off
        with self.assertRaisesRegex(bps.BpsError, "damaged"):
            bps.apply(bytes(broken), self.source)

    def test_not_a_bps_file(self):
        with self.assertRaises(bps.BpsError):
            bps.apply(b"PATCH\x00\x00\x00", self.source)
        with self.assertRaises(bps.BpsError):
            bps.header(b"UPS1\x80\x80")

    def test_bad_target_checksum(self):
        body = number(0 << 2 | 1) + b"z"  # TargetRead "z", but the trailer promises "y"
        out = b"BPS1" + number(0) + number(1) + number(0) + body
        out += struct.pack("<II", zlib.crc32(b""), zlib.crc32(b"y"))
        out += struct.pack("<I", zlib.crc32(out))
        with self.assertRaisesRegex(bps.BpsError, "damaged"):
            bps.apply(out, b"")


class ForeignPatchTest(unittest.TestCase):
    """Commands the encoder never emits but other BPS tools do."""

    def test_target_copy_repeats_output(self):
        # TargetRead "xy", then TargetCopy of 6 bytes from output offset 0 (overlapping).
        body = number(1 << 2 | 1) + b"xy" + number(5 << 2 | 3) + number(0)
        patch = handmade_patch(b"", b"xyxyxyxy", body)
        self.assertEqual(bps.apply(patch, b""), b"xyxyxyxy")

    def test_source_copy_backwards(self):
        source = b"ABCDEFGH"
        # SourceCopy 2 from +6 ("GH"), then SourceCopy 3 from -8 relative to cursor 8 ("ABC").
        body = number(1 << 2 | 2) + number(6 << 1) + number(2 << 2 | 2) + number(8 << 1 | 1)
        patch = handmade_patch(source, b"GHABC", body)
        self.assertEqual(bps.apply(patch, source), b"GHABC")


if __name__ == "__main__":
    unittest.main()
