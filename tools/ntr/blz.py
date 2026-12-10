"""Decoder for the "bottom-up" LZ variant NitroSDK applies to the ARM9 binary and overlays.

A compressed image is decoded in place, walking from its end towards its start, so the
output can grow past the input without a second buffer. The image ends with an 8-byte
trailer:

    word 0: low 24 bits = number of bytes (from the end) that take part in the scheme,
            high 8 bits = trailer length to skip before the first flag byte
    word 1: how many bytes longer the decoded image is than the encoded one

Everything before the encoded part is stored verbatim and is left untouched.
"""

import struct


class BlzError(ValueError):
    pass


_TRAILER = struct.Struct("<II")


def _read_trailer(data: bytes) -> tuple[int, int, int]:
    """(bytes covered by the encoding, trailer length, growth of the output)."""
    if len(data) < _TRAILER.size:
        raise BlzError("buffer too small for BLZ footer")
    info, growth = _TRAILER.unpack_from(data, len(data) - _TRAILER.size)
    covered, skip = info & 0xFFFFFF, info >> 24
    if covered > len(data) or skip > covered:
        raise BlzError(f"invalid footer: enc_len={covered:#x} footer_len={skip:#x}")
    return covered, skip, growth


def decompress(data: bytes) -> bytes:
    covered, skip, growth = _read_trailer(data)

    buf = bytearray(data)
    buf.extend(bytes(growth))
    floor = len(data) - covered  # the reader never goes below this offset
    rd = len(data) - skip
    wr = len(buf)

    while rd > floor:
        rd -= 1
        tags = buf[rd]
        for bit in range(7, -1, -1):
            if rd <= floor:
                break
            if not (tags >> bit) & 1:
                rd -= 1
                wr -= 1
                buf[wr] = buf[rd]
                continue
            rd -= 2
            token = buf[rd] | buf[rd + 1] << 8
            count = 3 + (token >> 12)
            back = 3 + (token & 0x0FFF)
            if wr - count < rd:
                raise BlzError("output overran input")
            # Copies run downwards and may overlap the bytes they produce.
            for _ in range(count):
                wr -= 1
                buf[wr] = buf[wr + back]

    return bytes(buf)
