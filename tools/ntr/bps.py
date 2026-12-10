"""BPS ("beat") patches: describe a modified file as operations over the original one.

Patch layout:
  "BPS1", then numbers: source size, target size, metadata length, the metadata bytes
  a list of commands, each a number ((length - 1) << 2) | command:
    0 SourceRead   copy source bytes found at the current output position
    1 TargetRead   copy `length` bytes stored inline right after the command
    2 SourceCopy   copy from the source; a signed number moves the source cursor first
    3 TargetCopy   copy from the output already produced; same signed cursor move
  little-endian CRC-32 of the source, of the target, then of all the patch bytes before it

Numbers use the BPS variable-length encoding (7 bits per byte, last byte flagged with
0x80, each continuation adding one so no value has two encodings). Signed numbers carry
their sign in the lowest bit.

The game reads these patches in runtime/src/mods.cpp (files/<path>.bps and
overlays/ovNNN.bin.bps). The encoder below works greedily: it prefers keeping bytes in
place, then looks for copies through a table of the source's aligned 8-byte blocks,
which handles translated files well (text that stays or moves by a constant amount).
"""

import struct
import zlib

MAGIC = b"BPS1"
BLOCK = 8
CANDIDATES = 8  # source positions remembered per block value (a large zero-filled file has thousands)
MIN_SOURCE_READ = 4

_SOURCE_READ, _TARGET_READ, _SOURCE_COPY, _TARGET_COPY = range(4)
_TRAILER = struct.Struct("<III")
_SMALLEST = len(MAGIC) + 3 + _TRAILER.size  # magic, three one-byte numbers, three checksums


class BpsError(ValueError):
    pass


def _varint(n: int, out: bytearray):
    """Append n in the BPS variable-length number encoding."""
    while n > 0x7F:
        out.append(n & 0x7F)
        n = (n >> 7) - 1
    out.append(0x80 | n)


def _signed(n: int, out: bytearray):
    """Append a signed number: magnitude shifted left, sign in bit 0."""
    _varint(abs(n) << 1 | (1 if n < 0 else 0), out)


def _read_varint(data: bytes, at: int) -> tuple[int, int]:
    """Decode the number at data[at]; returns (value, position after it)."""
    value = 0
    weight = 1
    while at < len(data):
        byte = data[at]
        at += 1
        value += (byte & 0x7F) * weight
        if byte & 0x80:
            return value, at
        weight <<= 7
        value += weight
    raise BpsError("patch is cut short")


def _common_prefix(a: bytes, i: int, b: bytes, j: int) -> int:
    """Length of the longest common prefix of a[i:] and b[j:]."""
    room = min(len(a) - i, len(b) - j)
    done = 0
    width = 32
    # Gallop over equal stretches, then binary-search the chunk holding the first difference.
    while done < room:
        width = min(width, room - done)
        if a[i + done:i + done + width] == b[j + done:j + done + width]:
            done += width
            width = min(width * 4, 1 << 14)
            continue
        lo, hi = 0, width - 1  # some byte in [lo, hi] of this chunk differs
        while lo < hi:
            mid = (lo + hi) // 2
            if a[i + done:i + done + mid + 1] == b[j + done:j + done + mid + 1]:
                lo = mid + 1
            else:
                hi = mid
        return done + lo
    return done


class _Encoder:
    def __init__(self, source: bytes, target: bytes, metadata: bytes):
        self.source = source
        self.target = target
        self.out = bytearray(MAGIC)
        for n in (len(source), len(target), len(metadata)):
            _varint(n, self.out)
        self.out += metadata
        self.blocks: dict[bytes, list[int]] = {}
        for at in range(0, len(source) - BLOCK + 1, BLOCK):
            slots = self.blocks.setdefault(source[at:at + BLOCK], [])
            if len(slots) < CANDIDATES:
                slots.append(at)
        self.pending = 0  # first target byte not yet covered by a command
        self.source_cursor = 0  # where the previous SourceCopy ended
        self.shift = 0  # source offset minus target offset of the previous SourceCopy

    def command(self, kind: int, length: int):
        _varint((length - 1) << 2 | kind, self.out)

    def literals_until(self, end: int):
        if end > self.pending:
            self.command(_TARGET_READ, end - self.pending)
            self.out += self.target[self.pending:end]

    def in_place(self, t: int) -> int:
        """Length of the unchanged run at t, or 0."""
        if t < len(self.source) and self.source[t] == self.target[t]:
            return _common_prefix(self.source, t, self.target, t)
        return 0

    def best_copy(self, t: int) -> tuple[int, int]:
        """(source offset, length) of the longest copy found for target[t:], length 0 if none."""
        key = self.target[t:t + BLOCK]
        if len(key) < BLOCK:
            return 0, 0
        guesses = list(self.blocks.get(key, ()))
        guess = t + self.shift  # text that moved tends to keep moving by the same amount
        if 0 <= guess <= len(self.source) - BLOCK and self.source[guess:guess + BLOCK] == key:
            guesses.insert(0, guess)
        where = length = 0
        for s in guesses:
            n = _common_prefix(self.source, s, self.target, t)
            if n > length:
                where, length = s, n
        return where, length

    def run(self) -> bytes:
        source, target = self.source, self.target
        t = 0
        while t < len(target):
            same = self.in_place(t)
            if same >= MIN_SOURCE_READ:
                self.literals_until(t)
                self.command(_SOURCE_READ, same)
                t += same
                self.pending = t
                continue
            where, length = self.best_copy(t)
            if length < BLOCK:
                t += 1
                continue
            # Take in the literal bytes just before the match when they match too.
            while t > self.pending and where > 0 and source[where - 1] == target[t - 1]:
                t, where, length = t - 1, where - 1, length + 1
            self.literals_until(t)
            self.command(_SOURCE_COPY, length)
            _signed(where - self.source_cursor, self.out)
            self.source_cursor = where + length
            self.shift = where - t
            t += length
            self.pending = t
        self.literals_until(len(target))
        self.out += struct.pack("<II", zlib.crc32(source), zlib.crc32(target))
        self.out += struct.pack("<I", zlib.crc32(self.out))
        return bytes(self.out)


def encode(source: bytes, target: bytes, metadata: bytes = b"") -> bytes:
    """A patch that turns source into target."""
    return _Encoder(source, target, metadata).run()


def header(patch: bytes) -> tuple[int, int]:
    """(source size, target size) declared by a patch."""
    if patch[:len(MAGIC)] != MAGIC:
        raise BpsError("not a BPS patch")
    source_size, at = _read_varint(patch, len(MAGIC))
    target_size, _ = _read_varint(patch, at)
    return source_size, target_size


def apply(patch: bytes, source: bytes) -> bytes:
    """The target file a patch produces from source."""
    if len(patch) < _SMALLEST or patch[:len(MAGIC)] != MAGIC:
        raise BpsError("not a BPS patch")
    body_end = len(patch) - _TRAILER.size
    source_crc, target_crc, patch_crc = _TRAILER.unpack_from(patch, body_end)
    if zlib.crc32(patch[:-4]) != patch_crc:
        raise BpsError("the patch is damaged")

    source_size, at = _read_varint(patch, len(MAGIC))
    target_size, at = _read_varint(patch, at)
    metadata_size, at = _read_varint(patch, at)
    at += metadata_size
    if len(source) != source_size or zlib.crc32(source) != source_crc:
        raise BpsError("the patch is for another version of this file")

    out = bytearray()
    source_cursor = target_cursor = 0
    while at < body_end:
        word, at = _read_varint(patch, at)
        kind, length = word & 3, (word >> 2) + 1
        if kind == _SOURCE_READ:
            here = len(out)
            out += source[here:here + length]
        elif kind == _TARGET_READ:
            out += patch[at:at + length]
            at += length
        else:
            offset, at = _read_varint(patch, at)
            step = offset >> 1
            if offset & 1:
                step = -step
            if kind == _SOURCE_COPY:
                source_cursor += step
                out += source[source_cursor:source_cursor + length]
                source_cursor += length
            else:
                target_cursor += step
                for _ in range(length):  # one byte at a time: the copy may read what it writes
                    out.append(out[target_cursor])
                    target_cursor += 1

    if len(out) != target_size or zlib.crc32(out) != target_crc:
        raise BpsError("the patch is damaged")
    return bytes(out)
