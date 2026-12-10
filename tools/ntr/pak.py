"""Game data package: the readable parts of a cartridge image, addressed by ROM offset.

The executable reads cartridge data by ROM offset (boot code, overlays, NitroFS), so the
package keeps those offsets. It stores a list of ROM ranges and their contents, leaving
out the padding between them; anything outside the ranges reads back as 0xFF, the value
of unused cartridge space.

File format (little endian):
  0x00  magic "NTRPAK\\0\\0"
  0x08  u32 format version (1)
  0x0C  4-byte game code
  0x10  SHA-1 of the dump the package came from (20 bytes)
  0x24  u32, zero
  0x28  u64 size of that dump
  0x30  u32 number of ranges, u32 zero
  0x38  one entry per range: u64 ROM offset, u64 length, u64 position in the package
  then  the contents of each range, every one starting on a 4 KiB boundary
"""

import struct
from pathlib import Path

from .rom import Rom

MAGIC = b"NTRPAK\0\0"
VERSION = 1

_PREAMBLE = struct.Struct("<8sI4s20sIQII")
_ENTRY = struct.Struct("<QQQ")
_PAGE = 0x1000
_JOIN_DISTANCE = 0x1000  # ranges this close together are stored as a single range
_HEADER_AND_SECURE_AREA = 0x4000
_BANNER_POINTER = 0x68
_BANNER_MAX_SIZE = 0x1240  # size of the largest banner revision


class PakError(ValueError):
    pass


def _round_up(n: int) -> int:
    return -(-n // _PAGE) * _PAGE


def _regions(rom: Rom):
    """Every (start, end) span of the image that the game may read, unsorted."""
    hdr = rom.header
    yield 0, _HEADER_AND_SECURE_AREA
    for start, length in ((hdr.arm9_offset, hdr.arm9_size), (hdr.arm7_offset, hdr.arm7_size),
                          (hdr.fnt_offset, hdr.fnt_size), (hdr.fat_offset, hdr.fat_size),
                          (hdr.ovt9_offset, hdr.ovt9_size), (hdr.ovt7_offset, hdr.ovt7_size)):
        if length:
            yield start, start + length
    (banner,) = struct.unpack_from("<I", rom.data, _BANNER_POINTER)
    if banner:
        yield banner, banner + _BANNER_MAX_SIZE
    for start, end in rom.fat:
        if end > start:
            yield start, end


def rom_ranges(rom: Rom) -> list[tuple[int, int]]:
    """The readable spans of the image as sorted (start, end) pairs, with near neighbours joined."""
    limit = len(rom.data)
    joined: list[list[int]] = []
    for start, end in sorted(_regions(rom)):
        end = min(end, limit)
        if end <= start:
            continue
        if joined and start - joined[-1][1] <= _JOIN_DISTANCE:
            joined[-1][1] = max(joined[-1][1], end)
        else:
            joined.append([start, end])
    return [(start, end) for start, end in joined]


def write_pak(rom: Rom, source_sha1: str, path: Path) -> int:
    """Write the package for rom to path and return the package size in bytes."""
    spans = rom_ranges(rom)
    placed = []  # (rom offset, length, position in the package)
    cursor = _round_up(_PREAMBLE.size + _ENTRY.size * len(spans))
    for start, end in spans:
        placed.append((start, end - start, cursor))
        cursor = _round_up(cursor + end - start)
    total = cursor

    preamble = _PREAMBLE.pack(MAGIC, VERSION, rom.header.game_code.encode("ascii"), bytes.fromhex(source_sha1),
                              0, len(rom.data), len(placed), 0)
    table = b"".join(_ENTRY.pack(*entry) for entry in placed)

    path.parent.mkdir(parents=True, exist_ok=True)
    partial = path.with_suffix(path.suffix + ".tmp")
    with open(partial, "wb") as out:
        written = out.write(preamble + table)
        for start, length, at in placed:
            out.write(bytes(at - written))
            written = at + out.write(rom.data[start:start + length])
        out.write(bytes(total - written))
    partial.replace(path)
    return total


class PakReader:
    """Random access to a package by ROM offset (for the tests and the mod tools)."""

    def __init__(self, data: bytes):
        magic, version, code, digest, _, rom_size, count, _ = _PREAMBLE.unpack_from(data, 0)
        if magic != MAGIC or version != VERSION:
            raise PakError("not a version 1 game data package")
        self.data = data
        self.game_code = code.decode("ascii")
        self.source_sha1 = digest.hex()
        self.rom_size = rom_size
        self.ranges = [_ENTRY.unpack_from(data, _PREAMBLE.size + n * _ENTRY.size) for n in range(count)]

    def read(self, offset: int, size: int) -> bytes:
        result = bytearray(b"\xff") * size
        stop = offset + size
        for start, length, at in self.ranges:
            lo = max(offset, start)
            hi = min(stop, start + length)
            if lo < hi:
                result[lo - offset:hi - offset] = self.data[at + (lo - start):at + (hi - start)]
        return bytes(result)
