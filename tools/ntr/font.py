"""NFTR fonts (data_iz/font/*.NFTR): parsed completely, rebuilt with the game's own section
layout, and converted to an editable PNG sheet plus a JSON description of the glyphs, so that a
translation can draw its letters.

File layout. Header: "RTFN", 0xFEFF, u16 version (0x0101 in the retail game, 0x0102 in the fan
translation), u32 file size, u16 header size 0x10, u16 number of sections. Each section is
[magic][u32 size] followed by its body, padded to 4 bytes:

FINF  u8 font type, u8 line height, u16 glyph used for unmapped codes, u8 left / u8 width /
      u8 advance of that glyph, u8 encoding (2 = Shift-JIS), then three u32 pointers (each
      pointing 8 bytes into its section) to CGLP, CWDH and the first CMAP. Version 0x0102 adds
      four bytes: height, width, ascent and one unknown byte.
CGLP  u8 cell width, u8 cell height, u16 bytes per glyph, u8 baseline, u8 widest glyph, u8 bits
      per pixel, u8 rotation, then the glyph bitmaps (rows, most significant bit first).
CWDH  u16 first glyph, u16 last glyph, u32 next pointer (+8), then (left, width, advance) for
      every glyph in the range.
CMAP  a chain of blocks: u16 first code, u16 last code, u16 type, u16 0, u32 next pointer (+8).
      Type 0 holds the glyph of the first code and the rest follow consecutively; type 1 holds
      one u16 glyph per code (0xFFFF = none); type 2 holds a u16 count and (code, glyph) pairs.

The sheet places the glyphs in order, COLUMNS per row, each inside a one-pixel grid. Ink is dark
(black at 1 bpp, shades of grey at 2 bpp); the columns of a cell outside the glyph's width are
tinted.
"""

import json
import struct
from dataclasses import dataclass, field

from .png import read_png, write_png

COLUMNS = 16
GRID, TINT, PAPER = (255, 96, 96), (222, 232, 250), (255, 255, 255)


class FontError(ValueError):
    pass


def _align(n: int) -> int:
    """n rounded up to a multiple of 4."""
    return -(-n // 4) * 4


def _section(magic: bytes, body: bytes) -> bytes:
    """A section: magic, u32 size (header included) and the body, zero-padded to 4 bytes."""
    total = _align(len(body) + 8)
    return b"".join((magic, struct.pack("<I", total), body, bytes(total - 8 - len(body))))


def _pack(rows: list[list[int]], w: int, depth: int, size: int) -> bytes:
    """Pack pixel values into a bitmap of `size` bytes, w pixels per row, MSB first."""
    buf = bytearray(size)
    for y, row in enumerate(rows):
        bit = y * w * depth
        for value in row:
            buf[bit // 8] |= value << (8 - depth - bit % 8)
            bit += depth
    return bytes(buf)


def _unpack(bits: bytes, w: int, h: int, depth: int) -> list[list[int]]:
    """Inverse of _pack for a w x h cell."""
    mask = (1 << depth) - 1
    rows = []
    for y in range(h):
        row = []
        for x in range(w):
            bit = (y * w + x) * depth
            row.append(bits[bit // 8] >> (8 - depth - bit % 8) & mask)
        rows.append(row)
    return rows


def _chain(d: bytes, start: int, fmt: str):
    """Follow a linked list of blocks starting at `start`: yield (offset, unpacked header)."""
    at = start
    while at:
        header = struct.unpack_from(fmt, d, at)
        yield at, header
        at = header[-1]


@dataclass
class Nftr:
    version: int
    finf: list[int]  # type, line height, default glyph, left, width, advance, encoding (+ 4 more in 0x0102)
    cell: tuple[int, int]
    baseline: int
    max_width: int
    depth: int
    rotation: int
    glyphs: list[bytes] = field(default_factory=list)  # packed bitmap per glyph
    widths: list[tuple[int, int, int]] = field(default_factory=list)  # (left, width, advance) per glyph
    cmap: list[list] = field(default_factory=list)  # [first, last, type] per CMAP block, in file order
    codes: dict[int, int] = field(default_factory=dict)  # character code -> glyph index
    layer: bool = False  # a partial font meant to be drawn over a base font (see with_layer)

    @property
    def glyph_size(self) -> int:
        return (self.cell[0] * self.cell[1] * self.depth + 7) // 8

    # --- reading and writing NFTR ---------------------------------------------------------

    @classmethod
    def read(cls, d: bytes) -> "Nftr":
        if d[:4] != b"RTFN":
            raise FontError("not an NFTR font")
        (version,) = struct.unpack_from("<H", d, 6)
        (finf_at,) = struct.unpack_from("<H", d, 0x0C)
        if d[finf_at:finf_at + 4] != b"FNIF":
            raise FontError("no FINF")
        (finf_size,) = struct.unpack_from("<I", d, finf_at + 4)
        head = struct.unpack_from("<BBHBBBBIII", d, finf_at + 8)
        default_metrics = head[3:6]
        cglp, cwdh, cmap = head[7:]
        finf = list(head[:7]) + list(d[finf_at + 0x1C:finf_at + finf_size])

        cell_w, cell_h, per_glyph, baseline, max_w, depth, rotation = struct.unpack_from("<BBHBBBB", d, cglp)
        font = cls(version, finf, (cell_w, cell_h), baseline, max_w, depth, rotation)
        if per_glyph != font.glyph_size:
            raise FontError(f"{per_glyph} bytes per glyph, a {cell_w}x{cell_h} cell of {depth} bpp "
                            f"takes {font.glyph_size}")
        (cglp_size,) = struct.unpack_from("<I", d, cglp - 4)
        count = (cglp_size - 16) // per_glyph

        metrics: dict[int, tuple[int, int, int]] = {}
        for at, (first, last, _) in _chain(d, cwdh, "<HHI"):
            for k in range(last - first + 1):
                pos = at + 8 + 3 * k
                metrics[first + k] = tuple(d[pos:pos + 3])
        count = min(count, max(metrics) + 1)
        start = cglp + 8
        font.glyphs = [d[start + g * per_glyph:start + (g + 1) * per_glyph] for g in range(count)]
        font.widths = [metrics.get(g, default_metrics) for g in range(count)]

        for at, (first, last, kind, _, _) in _chain(d, cmap, "<HHHHI"):
            font.cmap.append([first, last, kind])
            font._read_cmap_block(d, at + 12, first, last, kind)

        unmapped = [code for code, g in font.codes.items() if g >= count]
        if unmapped:
            raise FontError(f"codes without a glyph: {', '.join(f'{code:#x}' for code in unmapped[:5])}")
        return font

    def _read_cmap_block(self, d: bytes, data: int, first: int, last: int, kind: int) -> None:
        if kind == 0:
            (base,) = struct.unpack_from("<H", d, data)
            for offset in range(last - first + 1):
                self.codes[first + offset] = base + offset
        elif kind == 1:
            table = struct.unpack_from(f"<{last - first + 1}H", d, data) if last >= first else ()
            for offset, g in enumerate(table):
                if g != 0xFFFF:
                    self.codes[first + offset] = g
        elif kind == 2:
            (pairs,) = struct.unpack_from("<H", d, data)
            for k in range(pairs):
                code, g = struct.unpack_from("<HH", d, data + 2 + 4 * k)
                self.codes[code] = g
        else:
            raise FontError(f"CMAP of type {kind}")

    def write(self) -> bytes:
        """The NFTR bytes, with sections laid out as in the game's and the fan translation's fonts."""
        count = len(self.glyphs)
        if len(self.widths) != count:
            raise FontError(f"{count} glyphs and {len(self.widths)} widths")
        wrong = next((g for g, bits in enumerate(self.glyphs) if len(bits) != self.glyph_size), None)
        if wrong is not None:
            raise FontError(f"glyph {wrong} is not {self.glyph_size} bytes")
        blocks = self._cmap_blocks()

        finf_len = 8 + 20 + (len(self.finf) - 7)  # header, fixed fields, then the 0x0102 extras
        glyph_header = struct.pack("<BBHBBBB", *self.cell, self.glyph_size, self.baseline,
                                   self.max_width, self.depth, self.rotation)
        cglp = _section(b"PLGC", glyph_header + b"".join(self.glyphs))
        widths = bytes(value for triple in self.widths for value in triple)
        cwdh = _section(b"HDWC", struct.pack("<HHI", 0, count - 1, 0) + widths)

        cglp_at = 0x10 + _align(finf_len)
        cwdh_at = cglp_at + len(cglp)
        cmap_at = cwdh_at + len(cwdh)
        sizes = [_align(20 + len(data)) for *_, data in blocks]
        cmaps = []
        at = cmap_at
        for k, ((first, last, kind, data), size) in enumerate(zip(blocks, sizes)):
            last_block = k == len(blocks) - 1
            nxt = 0 if last_block else at + size + 8
            cmaps.append(_section(b"PAMC", struct.pack("<HHHHI", first, last, kind, 0, nxt) + data))
            at += size

        kind, line, default, left, width, advance, encoding = self.finf[:7]
        finf = _section(b"FNIF", struct.pack("<BBHBBBBIII", kind, line, default, left, width, advance, encoding,
                                             cglp_at + 8, cwdh_at + 8, cmap_at + 8) + bytes(self.finf[7:]))
        body = b"".join([finf, cglp, cwdh, *cmaps])
        header = b"RTFN" + struct.pack("<HHIHH", 0xFEFF, self.version, 0x10 + len(body), 0x10, 3 + len(cmaps))
        return header + body

    def _cmap_blocks(self) -> list[tuple[int, int, int, bytes]]:
        """(first, last, type, data) for every CMAP block: those listed in self.cmap, with every
        code not covered by a type 0 or type 1 block going into a type 2 block (one is appended
        when the font has none and some code is outside every block)."""
        layout = [list(block) for block in self.cmap]
        has_pairs = any(block[2] == 2 for block in layout)

        def inside_some_block(code: int) -> bool:
            return any(block[0] <= code <= block[1] for block in layout)

        if not has_pairs and not all(inside_some_block(code) for code in self.codes):
            layout.append([0, 0xFFFF, 2])

        result: list[tuple[int, int, int, bytes]] = []
        covered: set[int] = set()
        for first, last, kind in layout:
            span = range(first, last + 1)
            if kind == 0:
                absent = next((code for code in span if code not in self.codes), None)
                if absent is not None:
                    raise FontError(f"code {absent:#x} has no glyph, and the block {first:#x}-{last:#x} needs all")
                base = self.codes[first]
                if any(self.codes[code] - base != code - first for code in span):
                    raise FontError(f"the glyphs of the codes {first:#x}-{last:#x} must follow each other")
                result.append((first, last, 0, struct.pack("<H", base)))
                covered.update(span)
            elif kind == 1:
                table = b"".join(struct.pack("<H", self.codes.get(code, 0xFFFF)) for code in span)
                result.append((first, last, 1, table))
                covered.update(span)
        for first, last, kind in layout:
            if kind != 2:
                continue
            pairs = sorted((code, g) for code, g in self.codes.items()
                           if first <= code <= last and code not in covered)
            covered.update(code for code, _ in pairs)
            data = struct.pack("<H", len(pairs)) + b"".join(struct.pack("<HH", *pair) for pair in pairs)
            result.insert(layout.index([first, last, kind]), (first, last, 2, data))
        stray = sorted(set(self.codes) - covered)
        if stray:
            raise FontError(f"code {stray[0]:#x} is in no CMAP block")
        return result

    # --- pixels ------------------------------------------------------------------------------

    def bitmap(self, g: int) -> list[list[int]]:
        """Pixel values of glyph g, one list per row."""
        return _unpack(self.glyphs[g], self.cell[0], self.cell[1], self.depth)

    def pack(self, rows: list[list[int]]) -> bytes:
        """Inverse of bitmap: the packed bytes of a glyph of this font's cell."""
        return _pack(rows, self.cell[0], self.depth, self.glyph_size)

    # --- the PNG sheet --------------------------------------------------------------------------

    def _cell_origin(self, g: int) -> tuple[int, int]:
        """Top left pixel of glyph g on the sheet (inside the grid)."""
        w, h = self.cell
        row, col = divmod(g, COLUMNS)
        return 1 + col * (w + 1), 1 + row * (h + 1)

    def sheet_size(self) -> tuple[int, int]:
        w, h = self.cell
        sheet_rows = -(-len(self.glyphs) // COLUMNS)
        return COLUMNS * (w + 1) + 1, sheet_rows * (h + 1) + 1

    def ink_colours(self) -> list[tuple[int, int, int]]:
        """One grey per ink level, from light to black."""
        levels = (1 << self.depth) - 1
        greys = [255 - 255 * k // levels for k in range(1, levels + 1)]
        return [(v, v, v) for v in greys]

    def sheet(self) -> bytes:
        """The glyphs as an indexed PNG: index 0 paper, 1 tint, 2 grid, 3 and up the inks."""
        w, h = self.cell
        sheet_w, sheet_h = self.sheet_size()
        palette = [PAPER, TINT, GRID, *self.ink_colours()]
        canvas = []
        for y in range(sheet_h):
            if y % (h + 1) == 0:
                canvas.append(bytearray([2]) * sheet_w)
            else:
                canvas.append(bytearray(2 if x % (w + 1) == 0 else 0 for x in range(sheet_w)))
        for g in range(len(self.glyphs)):
            ox, oy = self._cell_origin(g)
            left, width, _ = self.widths[g]
            for y, row in enumerate(self.bitmap(g)):
                line = canvas[oy + y]
                for x, value in enumerate(row):
                    if value:
                        line[ox + x] = 2 + value
                    else:
                        line[ox + x] = 0 if left <= x < left + width else 1
        return write_png(sheet_w, sheet_h, palette, [bytes(line) for line in canvas], transparent=False)

    def read_sheet(self, png: bytes) -> list[bytes]:
        """The glyphs drawn on a sheet (any PNG an image editor saves). Dark pixels are ink,
        light or transparent ones are not; at 2 bpp the darkness selects the ink level."""
        got_w, got_h, pixels = read_png(png)
        want_w, want_h = self.sheet_size()
        if (got_w, got_h) != (want_w, want_h):
            raise FontError(f"the sheet is {got_w}x{got_h}, a font of {len(self.glyphs)} glyphs of {self.cell[0]}x"
                            f"{self.cell[1]} needs {want_w}x{want_h}")
        w, h = self.cell
        levels = (1 << self.depth) - 1

        def level(rgba) -> int:
            r, g, b, a = rgba
            darkness = 0
            if a >= 128:
                darkness = 255 - (r * 299 + g * 587 + b * 114) // 1000
            if levels > 1:
                return min(levels, (darkness * levels + 127) // 255)
            return 1 if darkness >= 128 else 0

        glyphs = []
        for g in range(len(self.glyphs)):
            ox, oy = self._cell_origin(g)
            rows = [[level(pixels[oy + y][ox + x]) for x in range(w)] for y in range(h)]
            glyphs.append(self.pack(rows))
        return glyphs

    # --- layers ---------------------------------------------------------------------------------

    def resized(self, cell: tuple[int, int]) -> list[bytes]:
        """Every glyph copied into a cell at least as large, anchored at the top left corner."""
        w, h = cell
        size = (w * h * self.depth + 7) // 8
        result = []
        for g in range(len(self.glyphs)):
            rows = [row + [0] * (w - len(row)) for row in self.bitmap(g)]
            rows.extend([0] * w for _ in range(h - len(rows)))
            result.append(_pack(rows, w, self.depth, size))
        return result

    def with_layer(self, layer: "Nftr") -> "Nftr":
        """This font (the base font: the game's, for a language on the retail game) with the
        glyphs of a layer replacing or added to its own. The cell grows to fit both; existing
        glyphs keep their indices (so the FINF's glyph for unmapped codes still points at the
        right one); the header values (baseline, line height) come from the layer, since the
        translation's letters were drawn for them."""
        if layer.depth != self.depth:
            raise FontError(f"the layer has {layer.depth} bpp, the font {self.depth}")
        cell = (max(self.cell[0], layer.cell[0]), max(self.cell[1], layer.cell[1]))
        finf = list(layer.finf)
        finf[1] = max(finf[1], self.finf[1])  # line height
        finf[2] = self.finf[2]  # default glyph: an index into this font
        if len(finf) > 7:
            finf[7:10] = [cell[1], cell[0], layer.baseline]
        merged = Nftr(layer.version, finf, cell, layer.baseline, max(self.max_width, layer.max_width),
                      self.depth, layer.rotation)
        merged.glyphs = self.resized(cell)
        merged.widths = list(self.widths)
        merged.cmap = [list(block) for block in self.cmap]
        merged.codes = dict(self.codes)

        redrawn = layer.resized(cell)
        codes_of: dict[int, list[int]] = {}
        for code, g in layer.codes.items():
            codes_of.setdefault(g, []).append(code)
        for g in sorted(codes_of):
            codes = codes_of[g]
            existing = {self.codes[code] for code in codes if code in self.codes}
            if len(existing) == 1:  # a letter this font already has: replace its drawing
                (target,) = existing
            else:
                target = len(merged.glyphs)
                merged.glyphs.append(b"")
                merged.widths.append((0, 0, 0))
            merged.glyphs[target] = redrawn[g]
            merged.widths[target] = layer.widths[g]
            for code in codes:
                merged.codes[code] = target
        return merged

    def subset(self, wanted) -> "Nftr":
        """A layer holding only the glyphs of the codes in `wanted` (with this font's header)."""
        part = Nftr(self.version, list(self.finf), self.cell, self.baseline, self.max_width, self.depth,
                    self.rotation, layer=True)
        renumber: dict[int, int] = {}
        for code in sorted(self.codes):
            if code not in wanted:
                continue
            g = self.codes[code]
            if g not in renumber:
                renumber[g] = len(part.glyphs)
                part.glyphs.append(self.glyphs[g])
                part.widths.append(self.widths[g])
            part.codes[code] = renumber[g]
        return part

    # --- metrics ----------------------------------------------------------------------------------

    def metrics(self) -> dict:
        """Everything text layout depends on, without the pixels: cell, baseline, line height and
        (left, width, advance) per code."""
        glyphs = {}
        for code in sorted(self.codes):
            glyphs[f"{code:X}"] = list(self.widths[self.codes[code]])
        return {"cell": list(self.cell), "baseline": self.baseline, "line": self.finf[1], "glyphs": glyphs}

    # --- JSON -------------------------------------------------------------------------------------

    def to_json(self, names: dict[int, str] | None = None) -> str:
        """The font minus its pixels (those live in the sheet): one glyph per line in sheet order,
        with its character (names: code -> character) when known."""
        names = names or {}
        fields: dict = {"layer": True} if self.layer else {}
        fields.update({
            "version": f"{self.version >> 8}.{self.version & 0xFF}",
            "cell": list(self.cell),
            "depth": self.depth,
            "baseline": self.baseline,
            "max_width": self.max_width,
            "rotation": self.rotation,
            "finf": self.finf,
            "cmap": [[f"{first:X}", f"{last:X}", kind] for first, last, kind in self.cmap],
        })
        codes_of: dict[int, list[int]] = {}
        for code in sorted(self.codes):
            codes_of.setdefault(self.codes[code], []).append(code)
        glyph_lines = []
        for g, (left, width, advance) in enumerate(self.widths):
            mapped = codes_of.get(g, [])
            entry = {"code": " ".join(f"{code:X}" for code in mapped)}
            if len(mapped) == 1 and mapped[0] in names:
                entry["char"] = names[mapped[0]]
            entry.update(left=left, width=width, advance=advance)
            glyph_lines.append("    " + json.dumps(entry, ensure_ascii=False))
        head_lines = [f'  "{key}": {json.dumps(value, ensure_ascii=False)}' for key, value in fields.items()]
        return ("{\n" + ",\n".join(head_lines) + ',\n  "glyphs": [\n' + ",\n".join(glyph_lines)
                + "\n  ]\n}\n")

    @classmethod
    def from_json(cls, text: str) -> "Nftr":
        """A font from its JSON, with blank glyphs (read_sheet fills them in)."""
        try:
            doc = json.loads(text)
            major, minor = (int(part) for part in doc["version"].split("."))
            font = cls(major << 8 | minor, [int(v) for v in doc["finf"]], tuple(doc["cell"]),
                       int(doc["baseline"]), int(doc["max_width"]), int(doc["depth"]), int(doc["rotation"]))
            font.cmap = [[int(first, 16), int(last, 16), int(kind)] for first, last, kind in doc["cmap"]]
            font.layer = bool(doc.get("layer", False))
            entries = doc["glyphs"]
        except (KeyError, ValueError, TypeError, json.JSONDecodeError) as e:
            raise FontError(f"not a font JSON ({e})") from None
        if font.depth not in (1, 2, 4) or len(font.cell) != 2 or len(font.finf) not in (7, 11):
            raise FontError("depth is 1, 2 or 4, cell [width, height], finf 7 or 11 numbers")
        for g, entry in enumerate(entries):
            label = entry.get("char") or entry.get("code") or "no code"
            what = f"glyph {g + 1} ({label})"
            try:
                codes = [int(code, 16) for code in str(entry.get("code", "")).split()]
                metrics = tuple(int(entry[key]) for key in ("left", "width", "advance"))
            except (KeyError, ValueError):
                raise FontError(f"{what}: code is hexadecimal (\"B1\"), left/width/advance numbers") from None
            if not all(0 <= v <= 255 for v in metrics) or metrics[0] + metrics[1] > font.cell[0]:
                raise FontError(f"{what}: left + width is at most the cell width, {font.cell[0]}")
            for code in codes:
                if code in font.codes:
                    raise FontError(f"{what}: code {code:X} is also glyph {font.codes[code] + 1}")
                if not (code < 0x100 or 0x8140 <= code <= 0xFCFC):
                    raise FontError(f"{what}: code {code:X} is not one byte or Shift-JIS")
                font.codes[code] = g
            font.widths.append(metrics)
        font.glyphs = [bytes(font.glyph_size)] * len(font.widths)
        return font
