"""Minimal PNG support in pure Python.

Writing produces 8-bit indexed images (the game's graphics and fonts) or 8-bit RGBA.
Reading accepts any non-interlaced PNG that common editors save - greyscale, RGB,
indexed, with or without alpha, 1 to 16 bits per sample - and returns RGBA pixels.
"""

import struct
import zlib

SIGNATURE = b"\x89PNG\r\n\x1a\n"

_IHDR = struct.Struct(">IIBBBBB")
_GREY, _RGB, _INDEXED, _GREY_ALPHA, _RGBA = 0, 2, 3, 4, 6
_SAMPLES = {_GREY: 1, _RGB: 3, _INDEXED: 1, _GREY_ALPHA: 2, _RGBA: 4}
_DEPTHS = {_GREY: (1, 2, 4, 8, 16), _RGB: (8, 16), _INDEXED: (1, 2, 4, 8), _GREY_ALPHA: (8, 16), _RGBA: (8, 16)}


class PngError(ValueError):
    pass


def _chunk(kind: bytes, payload: bytes) -> bytes:
    return struct.pack(">I", len(payload)) + kind + payload + struct.pack(">I", zlib.crc32(kind + payload))


def _image_data(rows: list[bytes]) -> bytes:
    # Every scanline goes out unfiltered (filter type 0).
    return _chunk(b"IDAT", zlib.compress(b"".join(b"\x00" + row for row in rows)))


def _header(w: int, h: int, colour_type: int) -> bytes:
    return _chunk(b"IHDR", _IHDR.pack(w, h, 8, colour_type, 0, 0, 0))


def write_png(w: int, h: int, pal: list[tuple[int, int, int]], rows: list[bytes],
              transparent: bool = True) -> bytes:
    """Encode an 8-bit indexed image; when transparent, palette entry 0 is fully clear."""
    parts = [SIGNATURE, _header(w, h, _INDEXED), _chunk(b"PLTE", bytes(v for rgb in pal for v in rgb))]
    if transparent:
        parts.append(_chunk(b"tRNS", b"\x00"))
    parts += [_image_data(rows), _chunk(b"IEND", b"")]
    return b"".join(parts)


def write_png_rgba(w: int, h: int, rows: list[bytes]) -> bytes:
    """Encode an 8-bit RGBA image from rows of w * 4 bytes."""
    return b"".join((SIGNATURE, _header(w, h, _RGBA), _image_data(rows), _chunk(b"IEND", b"")))


def _paeth(a: int, b: int, c: int) -> int:
    guess = a + b - c
    da, db, dc = abs(guess - a), abs(guess - b), abs(guess - c)
    if da <= db and da <= dc:
        return a
    return b if db <= dc else c


def _chunks(data: bytes):
    """(type, payload) of each chunk up to IEND; checksums are not verified."""
    at = len(SIGNATURE)
    while at + 8 <= len(data):
        length, kind = struct.unpack_from(">I4s", data, at)
        yield kind, data[at + 8:at + 8 + length]
        if kind == b"IEND":
            return
        at += length + 12


# Filter predictors, indexed by filter type: (left, up, upper-left) -> predicted value.
_PREDICTORS = (
    lambda a, b, c: 0,
    lambda a, b, c: a,
    lambda a, b, c: b,
    lambda a, b, c: (a + b) >> 1,
    _paeth,
)


def _unfilter(raw: bytes, height: int, stride: int, step: int) -> list[bytes]:
    lines = []
    above = bytes(stride)
    for y in range(height):
        start = y * (stride + 1)
        predict = _PREDICTORS[raw[start]]
        line = bytearray(raw[start + 1:start + 1 + stride])
        if len(line) < stride:
            raise IndexError("PNG image data ends inside a scanline")
        if predict is not _PREDICTORS[0]:
            for i in range(stride):
                left = line[i - step] if i >= step else 0
                corner = above[i - step] if i >= step else 0
                line[i] = (line[i] + predict(left, above[i], corner)) & 0xFF
        lines.append(bytes(line))
        above = line
    return lines


def _samples(line: bytes, width: int, depth: int) -> list[int]:
    """The samples of one scanline; 16-bit samples are cut to their high byte."""
    if depth == 8:
        return list(line)
    if depth == 16:
        return list(line[0::2])
    per_byte = 8 // depth
    mask = (1 << depth) - 1
    return [line[k // per_byte] >> (8 - depth * (k % per_byte + 1)) & mask for k in range(width)]


def read_png(data: bytes) -> tuple[int, int, list[list[tuple[int, int, int, int]]]]:
    """Decode to (width, height, rows of (r, g, b, a) tuples with 0-255 components)."""
    if data[:len(SIGNATURE)] != SIGNATURE:
        raise PngError("not a PNG file")
    ihdr = None
    palette: list[tuple[int, ...]] = []
    alpha_info = b""
    compressed = bytearray()
    for kind, payload in _chunks(data):
        if kind == b"IHDR":
            ihdr = _IHDR.unpack(payload)
        elif kind == b"PLTE":
            palette = [tuple(payload[i:i + 3]) for i in range(0, len(payload) - 2, 3)]
        elif kind == b"tRNS":
            alpha_info = payload
        elif kind == b"IDAT":
            compressed += payload
    if ihdr is None:
        raise PngError("no IHDR")
    width, height, depth, colour, _, _, interlace = ihdr
    if interlace:
        raise PngError("interlaced PNG: save it without interlacing")
    if colour not in _SAMPLES or depth not in _DEPTHS[colour]:
        raise PngError(f"unsupported PNG (colour type {colour}, {depth} bits)")

    channels = _SAMPLES[colour]
    stride = (width * channels * depth + 7) // 8
    step = max(1, channels * depth // 8)  # filter distance: bytes per complete pixel
    lines = _unfilter(zlib.decompress(bytes(compressed)), height, stride, step)
    full = (1 << depth) - 1

    pixels = []
    for line in lines:
        s = _samples(line, width, depth)
        if colour == _INDEXED:
            row = []
            for x in range(width):
                index = s[x]
                if index >= len(palette):
                    raise PngError(f"colour {index} is not in the palette")
                row.append((*palette[index], alpha_info[index] if index < len(alpha_info) else 255))
        elif colour in (_GREY, _GREY_ALPHA):
            row = []
            for x in range(width):
                level = s[x * channels]
                if depth < 8:
                    level = level * 255 // full
                if colour == _GREY_ALPHA:
                    alpha = s[x * 2 + 1]
                elif alpha_info and depth == 8 and level == alpha_info[1]:
                    alpha = 0  # the grey level tRNS marks as transparent
                else:
                    alpha = 255
                row.append((level, level, level, alpha))
        else:
            row = [(*s[x * channels:x * channels + 3], s[x * 4 + 3] if colour == _RGBA else 255)
                   for x in range(width)]
        pixels.append(row)
    return width, height, pixels
