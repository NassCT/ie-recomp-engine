"""Pictures of the game (data_iz/pic2d, pic3d), their archives, and the fonts used to letter them
(tools/image.py edits them for a translation; docs/modding/IE2-TEXT.md, "The menus").

SFP archives
    Header "SFP\\0", u32 0, u32 5, u32 0x20, and the archive size as a u32 at 0x10. From 0x20 the
    index lists 16-byte entries (u32 offset of the name, u32 size, u32 data offset / 0x20, u32 0),
    followed by the NUL-terminated names. The data lives in a second SFP block with the same kind
    of header (its own size at 0x10); entries start at 0x400 in that block, each aligned to 0x20.
    pic3d stores the index as a .SPL and the data block as a .SPD. pic2d stores both in a single
    LZ10-compressed .SPF_, the data block directly after the index (whose size is the u32 at 0x10).

PAC containers
    u32 section count (3), then (u32 offset, u32 size) per section, then a u32 end marker;
    sections are aligned to 0x20.
    - 2D pictures (pic2d .PAC): BGR555 palette, tile map (one u16 per 8x8 cell: tile number, h/v
      flip in bits 10/11, palette bank in bits 12-15), and the tiles (4 bpp, or 8 bpp when the
      palette has more than 128 colours). The map does not record its width; guess_width infers
      it from how well neighbouring cells line up.
    - 3D textures (pic3d .PAC_, LZ10): linear texels (4 bpp), palette, then parameters: u16
      frame count, u8 log2(width) - 3, u8 log2(height) - 3, u32, and (x, y, w, h) as u16 for each
      frame (the pieces a menu displays).

Fonts (data_iz/font/*.NFTR)
    CGLP holds the glyph bitmaps (cell width, height, bytes per glyph, bits per pixel, rows MSB
    first); CWDH holds (left, glyph width, advance) for each glyph.
"""

import struct
import zlib

from . import lz10
from .png import read_png, write_png  # noqa: F401 (write_png is re-exported for other tools)
from .text import Font


class ImageError(ValueError):
    pass


def _align(n: int, a: int = 0x20) -> int:
    """n rounded up to a multiple of a."""
    return (n + a - 1) // a * a


def _padding(n: int, a: int = 0x20) -> bytes:
    return bytes(_align(n, a) - n)


# --- SFP archives -----------------------------------------------------------------------------

def _entries(index: bytes, data: bytes, base: int) -> list[tuple[str, bytes]]:
    """(name, bytes) of each entry of an SFP index whose data block starts at `base` in `data`."""
    if index[:4] != b"SFP\0":
        raise ImageError("not an SFP archive")
    (names_at,) = struct.unpack_from("<I", index, 0x20)  # the first name comes right after the entries
    found = []
    for pos in range(0x20, names_at, 16):
        name_at, size, block, _ = struct.unpack_from("<4I", index, pos)
        name = index[name_at:index.index(b"\0", name_at)].decode("ascii")
        start = base + block * 0x20
        found.append((name, data[start:][:size]))
    return found


def _rebuild(index: bytes, data: bytes, base: int, new: dict[str, bytes]) -> tuple[bytearray, bytearray]:
    """New index and data block in which the entries named in `new` are replaced; every entry is
    laid out again in index order."""
    entries = _entries(index, data, base)
    new_index = bytearray(index)
    block = bytearray(data[base:base + 0x400])
    for slot, (name, payload) in enumerate(entries):
        payload = new.get(name, payload)
        struct.pack_into("<II", new_index, 0x24 + 16 * slot, len(payload), len(block) // 0x20)
        block += payload
        block += _padding(len(payload))
    struct.pack_into("<I", block, 0x10, len(block))
    return new_index, block


def _plain_spf(spf: bytes) -> bytes:
    return spf if spf[:4] == b"SFP\0" else lz10.decompress(spf)


def read_spf(spf: bytes) -> list[tuple[str, bytes]]:
    """The entries of a pic2d .SPF_ (LZ10-compressed, except for a few)."""
    d = _plain_spf(spf)
    (base,) = struct.unpack_from("<I", d, 0x10)
    return _entries(d, d, base)


def write_spf(spf: bytes, new: dict[str, bytes]) -> bytes:
    """The .SPF_ with some entries replaced, compressed again if it was compressed."""
    compressed = spf[:4] != b"SFP\0"
    d = _plain_spf(spf)
    (base,) = struct.unpack_from("<I", d, 0x10)
    index, block = _rebuild(d[:base], d, base, new)
    whole = bytes(index + block)
    return lz10.compress(whole) if compressed else whole


def read_spl(spl: bytes, spd: bytes) -> list[tuple[str, bytes]]:
    """The entries of a pic3d .SPL/.SPD pair, as stored (a .PAC_ entry is LZ10)."""
    return _entries(spl, spd, 0)


def write_spl(spl: bytes, spd: bytes, new: dict[str, bytes]) -> tuple[bytes, bytes]:
    """The .SPL/.SPD pair with some entries replaced."""
    index, block = _rebuild(spl, spd, 0, new)
    return bytes(index), bytes(block)


# --- packs indexed by name hash -----------------------------------------------------------------

# Entry names of the hashed pic3d packs, recognised by their CRC32. Most are built at run time with
# sprintf, so not all of them appear as strings in the game; an entry missing from this list is
# named after its hash.
_COMMON_NAMES = (
    "arrow gmdn_c01 gmdn_c02 gmdn_c03 gmdn_r00 gmdn_u00 gmdn_w00 mbd_g00 mbd_g01 mbd_g02 mbd_g03 mbd_g04 "
    "mbd_n00 mbd_p01 mbd_w00 mbd_w01 mln_door mln_i00 mln_i01 mln_p00 mln_p01 mln_p02 mln_parts mln_w00 "
    "mln_w01 mln_w02 mln_w03 partsimg ply_bkr01 ply_name ply_num ply_s00 tcd_n00 tcd_n01 tcd_w00 tcd_w01 "
    "yddn_w00"
)
_REPLACEUNIT_NAMES = (
    "ccdn_b00 ccdn_b01 ccdn_b02 ccdn_b03 ccdn_b04 ccdn_bg00 ccdn_c00 ccdn_c10 ccdn_f00 ccdn_f01 ccdn_f02 "
    "ccdn_f03 ccdn_f10 ccdn_f11 ccdn_f12 ccdn_i00 ccdn_i01 ccdn_i02 ccdn_i03 ccdn_t00 ccdn_w00 ccdn_w10 "
    "ccdn_w11 ccdn_w12 ccdn_w13 ccdn_w20 ccdn_w21"
)
# script/mbv_c<n>: n is the technique's number in command.dat (409 of the 411 entries);
# script/tcv_c<n>: n runs from 1 to 22
_NUMBERED_NAMES = [f"{prefix}{number:03d}" for prefix in ("mbv_c", "tcv_c") for number in range(1000)]
HASHED_NAMES = _COMMON_NAMES.split() + _REPLACEUNIT_NAMES.split() + _NUMBERED_NAMES
_BY_HASH = {zlib.crc32(f"{name}.pac_".encode()): f"{name}.pac_" for name in HASHED_NAMES}


def is_hashed(pkh: bytes) -> bool:
    """True for a .pkh made of 16-byte records (u32 CRC32 of the lower-case file name, u32
    offset, u32 size, u32 first word of the entry) sorted by hash, as used by pic3d common, mbd_s,
    mf, replaceunit, script/mbv_c and tcv_c. The other kind of .pkh starts with "PackNum"."""
    return len(pkh) % 16 == 0 and pkh[:7] != b"PackNum"


def read_hashed(pkh: bytes, pkb: bytes) -> list[tuple[str, bytes]]:
    """The entries of a hashed .pkh/.pkb pair, as stored (LZ10), named from HASHED_NAMES or as
    "<hash>.pac_"."""
    found = []
    for pos in range(0, len(pkh), 16):
        key, start, size, _ = struct.unpack_from("<4I", pkh, pos)
        found.append((_BY_HASH.get(key, f"{key:08x}.pac_"), pkb[start:start + size]))
    return found


def write_hashed(pkh: bytes, pkb: bytes, new: dict[str, bytes]) -> tuple[bytes, bytes]:
    """The pair with some entries replaced; every entry is laid out again in order, 16-byte aligned."""
    index, body = bytearray(pkh), bytearray()
    for slot, (name, payload) in enumerate(read_hashed(pkh, pkb)):
        payload = new.get(name, payload)
        (first_word,) = struct.unpack_from("<I", payload + bytes(4))
        struct.pack_into("<III", index, 16 * slot + 4, len(body), len(payload), first_word)
        body += payload
        body += _padding(len(payload), 16)
    return bytes(index), bytes(body)


# --- PAC containers ------------------------------------------------------------------------------

def sections(pac: bytes) -> list[bytes]:
    """The sections of a PAC."""
    (count,) = struct.unpack_from("<I", pac, 0)
    table = [struct.unpack_from("<II", pac, 4 + 8 * k) for k in range(count)]
    return [pac[start:start + size] for start, size in table]


def join_sections(pac: bytes, parts: list[bytes]) -> bytes:
    """A PAC shaped like `pac` holding other sections; its closing word keeps the same distance
    from the end of the last section as in `pac`."""
    (count,) = struct.unpack_from("<I", pac, 0)
    last_at, last_size = struct.unpack_from("<II", pac, 4 + 8 * (count - 1))
    (old_end,) = struct.unpack_from("<I", pac, 4 + 8 * count)
    slack = last_at + last_size - old_end
    first = _align(8 + 8 * count)
    header = bytearray(struct.pack("<I", count))
    body = bytearray()
    for part in parts:
        header += struct.pack("<II", first + len(body), len(part))
        body += part
        body += _padding(len(part))
    end = first + len(body) - len(_padding(len(parts[-1]))) - slack
    header += struct.pack("<I", end)
    return bytes(header) + bytes(first - len(header)) + bytes(body)


def _bgr555_to_rgb(c: int) -> tuple[int, int, int]:
    return tuple((c >> shift & 31) * 255 // 31 for shift in (0, 5, 10))


def colours(pal: bytes) -> list[tuple[int, int, int]]:
    """RGB of each BGR555 palette entry."""
    return [_bgr555_to_rgb(c) for c in struct.unpack_from(f"<{len(pal) // 2}H", pal)]


class Picture:
    """A picture as rows of palette indices, read from a 2D or 3D PAC and encoded back."""

    def __init__(self, pac: bytes, kind: str, width: int | None = None):
        self.pac, self.kind = pac, kind
        parts = sections(pac)
        if kind == "3d":
            texels, pal, params = parts
            self._init_texture(texels, pal, params)
        else:
            self._init_tiled(parts, width)

    # --- 3D textures

    def _init_texture(self, texels: bytes, pal: bytes, params: bytes) -> None:
        self.pal, self.params = pal, params
        self.w, self.h = 8 << params[2], 8 << params[3]
        bits = 8 * len(texels)
        area = self.w * self.h
        if bits in (2 * area, 4 * area, 8 * area):
            self.bpp = bits // area
        else:
            # fewer rows than declared (IE2's 256x192 story pictures sit in 256x256 textures)
            colours_count = len(pal) // 2
            if colours_count > 16:
                self.bpp = 8
            elif colours_count > 4:
                self.bpp = 4
            else:
                self.bpp = 2
            row_bits = self.bpp * self.w
            if bits % row_bits or not 0 < bits // row_bits <= self.h:
                raise ImageError(f"{len(texels)} bytes for a {self.w}x{self.h} texture")
            self.h = bits // row_bits
        per_byte, mask = 8 // self.bpp, (1 << self.bpp) - 1
        self.rows = []
        for y in range(self.h):
            base = y * self.w
            self.rows.append([texels[(base + x) // per_byte] >> (self.bpp * (x % per_byte)) & mask
                              for x in range(self.w)])
        (frame_count,) = struct.unpack_from("<H", params)
        self.frames = [struct.unpack_from("<4H", params, 8 + 8 * k) for k in range(frame_count)]

    # --- 2D tiled pictures

    def _init_tiled(self, parts: list[bytes], width: int | None) -> None:
        self.pal, tile_map, self.tiles = parts[:3]
        self.bpp = 8 if len(self.pal) > 0x100 else 4
        self.map = list(struct.unpack_from(f"<{len(tile_map) // 2}H", tile_map))
        self.cols = width or guess_width(self)
        self.w = self.cols * 8
        self.h = -(-len(self.map) // self.cols) * 8
        self.rows = self._render(self.cols)
        self.frames = [(0, 0, self.w, self.h)]

    def _tile(self, t: int) -> list[list[int]]:
        """The 8x8 pixels of tile t (zeros when the tile data is missing)."""
        size = 8 * self.bpp
        data = self.tiles[t * size:(t + 1) * size]
        if len(data) < size:
            return [[0] * 8 for _ in range(8)]
        if self.bpp == 8:
            return [list(data[8 * y:8 * y + 8]) for y in range(8)]
        out = []
        for y in range(8):
            line = data[4 * y:4 * y + 4]
            out.append([v for byte in line for v in (byte & 15, byte >> 4)])
        return out

    def _render(self, cols: int) -> list[list[int]]:
        """The pixels of the tile map laid out `cols` cells wide."""
        height = -(-len(self.map) // cols) * 8
        canvas = [[0] * (8 * cols) for _ in range(height)]
        for cell, entry in enumerate(self.map):
            tile = self._tile(entry & 0x3FF)
            if entry >> 10 & 1:
                tile = [line[::-1] for line in tile]
            if entry >> 11 & 1:
                tile = tile[::-1]
            offset = 0 if self.bpp == 8 else (entry >> 12) * 16
            top, left = cell // cols * 8, cell % cols * 8
            for y in range(8):
                canvas[top + y][left:left + 8] = [v + offset for v in tile[y]]
        return canvas

    def bank(self, x: int, y: int) -> int:
        """First palette index of the 16 colours available to a pixel (0 at 8 bpp and in 3D)."""
        if self.kind == "3d" or self.bpp == 8:
            return 0
        return (self.map[y // 8 * self.cols + x // 8] >> 12) * 16

    def _span(self) -> int:
        """How many palette entries a pixel may choose from, starting at its bank."""
        if self.kind == "3d":
            return 1 << self.bpp
        return 256 if self.bpp == 8 else 16

    # --- encoding

    def encode(self) -> bytes:
        """The PAC bytes of the current pixels."""
        if self.kind == "3d":
            return self._encode_texture()
        return self._encode_tiled()

    def _encode_texture(self) -> bytes:
        per_byte, mask = 8 // self.bpp, (1 << self.bpp) - 1
        texels = bytearray(self.w * self.h // per_byte)
        for y, row in enumerate(self.rows):
            for x, c in enumerate(row):
                texels[(y * self.w + x) // per_byte] |= (c & mask) << (self.bpp * (x % per_byte))
        return join_sections(self.pac, [bytes(texels), self.pal, self.params])

    def _encode_tiled(self) -> bytes:
        known: dict[bytes, int] = {}
        tile_data = bytearray()
        entries = []
        for cell, entry in enumerate(self.map):
            top, left = cell // self.cols * 8, cell % self.cols * 8
            pixels = [self.rows[top + y][left:left + 8] for y in range(8)]
            if self.bpp == 4:
                pixels = [[c & 15 for c in line] for line in pixels]
            ref = None
            for hflip in (0, 1):
                for vflip in (0, 1):
                    view = pixels[::-1] if vflip else pixels
                    if hflip:
                        view = [line[::-1] for line in view]
                    key = self._pack(view)
                    if ref is None and key in known:
                        ref = known[key] | hflip << 10 | vflip << 11
            if ref is None:
                key = self._pack(pixels)
                ref = known[key] = len(known)
                tile_data += key
            entries.append(ref | (entry & 0xF000))
        if len(known) > 0x400:
            raise ImageError("more than 1024 tiles")
        tile_map = struct.pack(f"<{len(entries)}H", *entries)
        return join_sections(self.pac, [self.pal, tile_map, bytes(tile_data)])

    def _pack(self, cell: list[list[int]]) -> bytes:
        if self.bpp == 8:
            return bytes(c for line in cell for c in line)
        return bytes(line[x] | line[x + 1] << 4 for line in cell for x in (0, 2, 4, 6))

    # --- drawing

    def draw_png(self, png: bytes) -> int:
        """Replace the pixels with those of a PNG of the same size (an edited export, or any PNG
        an editor saves). Each pixel takes the palette index of its colour among the colours it
        may use (its bank): the index it already had when the colour matches, 0 when the PNG pixel
        is transparent. Returns how many pixels had a colour missing from the palette (they take
        the nearest one)."""
        w, h, pixels = read_png(png)
        if (w, h) != (self.w, self.h):
            raise ImageError(f"the PNG is {w}x{h}, the picture {self.w}x{self.h}")
        pal = colours(self.pal)
        span = self._span()
        approximated = 0
        for y in range(h):
            row = self.rows[y]
            for x in range(w):
                r, g, b, a = pixels[y][x]
                if a < 128:
                    row[x] = self.bank(x, y)
                    continue
                current = row[x]
                if current < len(pal) and pal[current] == (r, g, b):
                    continue
                best = self.nearest(x, y, (r, g, b), pal, span)
                if pal[best] != (r, g, b):
                    approximated += 1
                row[x] = best
        return approximated

    def nearest(self, x: int, y: int, rgb: tuple[int, int, int], pal=None, span: int | None = None) -> int:
        """Among the colours the pixel may take (excluding the transparent index 0 of its bank),
        the palette index closest to rgb."""
        pal = pal or colours(self.pal)
        span = span or self._span()
        first = self.bank(x, y)
        r, g, b = rgb

        def distance(i: int) -> int:
            pr, pg, pb = pal[i]
            return (pr - r) ** 2 + (pg - g) ** 2 + (pb - b) ** 2

        return min(range(first + 1, min(first + span, len(pal))), key=distance, default=first)

    def png(self, scale: int = 1) -> bytes:
        """An indexed PNG (index 0 transparent), every pixel drawn scale x scale."""
        pal = colours(self.pal)
        rows = []
        for row in self.rows:
            line = bytes(c for c in row for _ in range(scale))
            rows.extend([line] * scale)
        return write_png(self.w * scale, self.h * scale, pal, rows)


def guess_width(p: Picture) -> int:
    """The number of cells per row of a 2D map whose cell borders show the fewest colour changes."""
    n = len(p.map)
    best = None
    for cols in range(2, min(n, 64) + 1):
        if n % cols:
            continue
        canvas = p._render(cols)
        changes = compared = 0
        for y, row in enumerate(canvas):
            for x in range(8, len(row), 8):
                changes += row[x] != row[x - 1]
                compared += 1
            if y and y % 8 == 0:
                above = canvas[y - 1]
                changes += sum(a != b for a, b in zip(row, above))
                compared += len(row)
        if compared:
            score = changes / compared
            if best is None or score < best[0]:
                best = (score, cols)
    return n if best is None else best[1]


# --- fonts ----------------------------------------------------------------------------------------

class Glyphs:
    """The bitmaps of an NFTR font, looked up by character code (Shift-JIS as the game writes it)."""

    def __init__(self, nftr: bytes):
        self.font = Font(nftr)
        (finf,) = struct.unpack_from("<H", nftr, 0x0C)
        cglp, cwdh, _ = struct.unpack_from("<III", nftr, finf + 0x10)
        self.cell_w, self.cell_h = nftr[cglp], nftr[cglp + 1]
        (self.size,) = struct.unpack_from("<H", nftr, cglp + 2)
        self.depth = nftr[cglp + 6]
        self.data = nftr[cglp + 8:]
        self.left: dict[int, int] = {}
        block = cwdh - 8
        while block:
            first, last, nxt = struct.unpack_from("<HHI", nftr, block + 8)
            for k in range(last - first + 1):
                self.left[first + k] = nftr[block + 0x10 + 3 * k]
            block = nxt - 8 if nxt else 0

    def bitmap(self, code: int) -> list[list[int]]:
        """The rows of a character's glyph: 0 is no ink, anything above is ink (1-3 at 2 bpp)."""
        g = self.font.glyph.get(code)
        if g is None:
            raise ImageError(f"no glyph for {code:#x}")
        bits = self.data[g * self.size:(g + 1) * self.size]
        mask = (1 << self.depth) - 1
        rows = []
        for y in range(self.cell_h):
            row = []
            for x in range(self.cell_w):
                k = (y * self.cell_w + x) * self.depth
                row.append(bits[k // 8] >> (8 - self.depth - k % 8) & mask)
            rows.append(row)
        return rows
