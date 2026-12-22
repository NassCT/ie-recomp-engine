"""Identify a Nintendo DS dump from its header: title, game code, maker code, size, SHA-1.

  python tools/rom_info.py <rom.nds>

Exit code 0 on success, 2 on error (message on stderr, no traceback).
"""

from __future__ import annotations

import hashlib
import os
import sys
from dataclasses import dataclass

HEADER_SIZE = 0x200
CRC_OFFSET = 0x15E
CHUNK = 1 << 20  # SHA-1 is computed in chunks so a 512 MiB dump never sits in memory


class RomInfoError(Exception):
    pass


@dataclass(frozen=True)
class RomHeader:
    title: str
    game_code: str
    maker_code: str
    header_crc_ok: bool
    size: int
    sha1: str


def _crc16_modbus(data: bytes) -> int:
    crc = 0xFFFF
    for b in data:
        crc ^= b
        for _ in range(8):
            crc = (crc >> 1) ^ 0xA001 if crc & 1 else crc >> 1
    return crc


def _text(raw: bytes) -> str:
    return raw.decode("ascii", errors="replace").rstrip("\x00 ")


def read_header(path: str | os.PathLike) -> RomHeader:
    sha1 = hashlib.sha1(usedforsecurity=False)
    size = 0
    header = b""
    with open(path, "rb") as f:
        while True:
            block = f.read(CHUNK)
            if not block:
                break
            if len(header) < HEADER_SIZE:
                header += block[:HEADER_SIZE - len(header)]
            sha1.update(block)
            size += len(block)

    if size < HEADER_SIZE:
        raise RomInfoError(f"file too short ({size} bytes): a DS header is at least {HEADER_SIZE} bytes")
    expected = int.from_bytes(header[CRC_OFFSET:CRC_OFFSET + 2], "little")
    if _crc16_modbus(header[:CRC_OFFSET]) != expected:
        raise RomInfoError("not a DS ROM (the header CRC does not match)")

    return RomHeader(
        title=_text(header[0x000:0x00C]),
        game_code=_text(header[0x00C:0x010]),
        maker_code=_text(header[0x010:0x012]),
        header_crc_ok=True,
        size=size,
        sha1=sha1.hexdigest(),
    )


def main(argv: list[str]) -> int:
    for stream in (sys.stdout, sys.stderr):
        if hasattr(stream, "reconfigure"):
            stream.reconfigure(encoding="utf-8")
    if len(argv) != 1:
        print("Usage: python tools/rom_info.py <rom.nds>", file=sys.stderr)
        return 2
    try:
        h = read_header(argv[0])
    except FileNotFoundError:
        print(f"Error: file not found: {argv[0]}", file=sys.stderr)
        return 2
    except (RomInfoError, OSError) as e:
        print(f"Error: {e}", file=sys.stderr)
        return 2
    print(f"Title: {h.title}")
    print(f"Game code: {h.game_code}")
    print(f"Maker code: {h.maker_code}")
    print(f"Size: {h.size} bytes")
    print(f"SHA-1: {h.sha1}")
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
