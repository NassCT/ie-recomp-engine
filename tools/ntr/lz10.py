"""The DS BIOS LZ77 format ("LZ10"): used by the .pac_/*_ files and the entries of eve.pkb.

Stream layout: one byte 0x10, the decoded size on 24 bits, then groups of one flag byte
and eight items. Flags are read from the top bit down; a clear bit means one literal
byte, a set bit means a two-byte back reference, big-endian, holding
(length - 3) in the high 4 bits and (distance - 1) in the low 12 bits.
"""

import struct


class Lz10Error(ValueError):
    pass


_TAG = 0x10
_MIN_RUN = 3
_MAX_RUN = _MIN_RUN + 0xF
_WINDOW = 0x1000
_NEAREST = 2  # shortest distance the encoder emits; see compress()
_CHAIN_DEPTH = 64  # most recent earlier positions tried per 3-byte prefix


def decompress(data: bytes) -> bytes:
    if len(data) < 4 or data[0] != _TAG:
        raise Lz10Error("not LZ10")
    wanted = int.from_bytes(data[1:4], "little")
    out = bytearray()
    pos = 4
    try:
        while len(out) < wanted:
            flags = data[pos]
            pos += 1
            for bit in range(7, -1, -1):
                if len(out) >= wanted:
                    break
                if (flags >> bit) & 1 == 0:
                    out.append(data[pos])
                    pos += 1
                    continue
                hi, lo = data[pos], data[pos + 1]
                pos += 2
                run = (hi >> 4) + _MIN_RUN
                back = ((hi & 0x0F) << 8 | lo) + 1
                if back > len(out):
                    raise Lz10Error("copy before the start")
                origin = len(out) - back
                for k in range(run):  # byte by byte: the source may overlap the output
                    out.append(out[origin + k])
    except IndexError:
        raise Lz10Error("truncated") from None
    del out[wanted:]
    return bytes(out)


def try_decompress(data: bytes) -> bytes | None:
    """decompress(), or None when the data is not a valid LZ10 stream."""
    try:
        return decompress(data)
    except Lz10Error:
        return None


def _longest(data: bytes, at: int, earlier: list[int]) -> tuple[int, int]:
    """(length, distance) of the longest usable match for data[at:] among earlier positions
    sharing its first three bytes; length 0 when there is none."""
    best_run = best_distance = 0
    cap = min(_MAX_RUN, len(data) - at)
    for prev in earlier[:-_CHAIN_DEPTH - 1:-1]:  # newest first
        distance = at - prev
        if distance > _WINDOW:
            break
        if distance < _NEAREST:
            continue
        run = _MIN_RUN
        while run < cap and data[prev + run] == data[at + run]:
            run += 1
        if run > best_run:
            best_run, best_distance = run, distance
            if run == _MAX_RUN:
                break
    return best_run, best_distance


def _tokens(data: bytes):
    """Greedy parse of data: yields an int for a literal byte, (length, distance) for a copy."""
    size = len(data)
    last_prefix = size - _MIN_RUN  # last position that starts a full 3-byte prefix
    chains: dict[bytes, list[int]] = {}
    at = 0
    while at < size:
        run = 0
        if at <= last_prefix:
            earlier = chains.get(data[at:at + _MIN_RUN])
            if earlier:
                run, distance = _longest(data, at, earlier)
        if run >= _MIN_RUN:
            yield run, distance
        else:
            yield data[at]
            run = 1
        for k in range(at, min(at + run, last_prefix + 1)):
            chains.setdefault(data[k:k + _MIN_RUN], []).append(k)
        at += run


def compress(data: bytes) -> bytes:
    """Encode data as LZ10 with a greedy longest-match search, padded to a multiple of 4 bytes.

    Back references never use distance 1, because some decoders write VRAM 16 bits at a
    time and would read a byte they have not stored yet.
    """
    out = bytearray(struct.pack("<I", _TAG | len(data) << 8))
    group = bytearray()
    flags = count = 0
    for token in _tokens(data):
        flags <<= 1
        if isinstance(token, int):
            group.append(token)
        else:
            run, distance = token
            flags |= 1
            word = (run - _MIN_RUN) << 12 | (distance - 1)
            group += word.to_bytes(2, "big")
        count += 1
        if count == 8:
            out.append(flags)
            out += group
            group.clear()
            flags = count = 0
    if count:
        out.append(flags << (8 - count))
        out += group
    out += bytes(-len(out) % 4)
    return bytes(out)
