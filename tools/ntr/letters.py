"""Letters the games' fonts lack, for a translation: the rest of the Latin alphabets of Europe (Polish, German, Turkish,
Czech, Romanian...).

A letter gets a two-byte code Shift-JIS leaves free, always the same one, so that every tool and the game's own window
(runtime/src/game_text.h, `added_letter`) read it back. Its picture is drawn from the letter of the font under it and
an accent, for each of the game's sizes."""

import unicodedata

from .font import FontError, Nftr, _pack, _unpack

FIRST, ROW = 0x8580, 125  # 85 80 to 85 FC, then 86 80 to 86 FC
EXTRA = "ßẞȘșȚțÅåÞþ«»"  # after U+0100 to U+017F
LATIN = [chr(c) for c in range(0x100, 0x180)] + list(EXTRA)
CODES = {ch: FIRST + (i // ROW << 8) + i % ROW for i, ch in enumerate(LATIN)}
CHARS = {code: ch for ch, code in CODES.items()}

# The accents, for the letters 12 pixels high and for those 8 high; "#" is ink.
MARKS = {
    "\u0301": (("..#", "##."), (".#", "#.")),            # acute
    "\u0300": (("#..", ".##"), ("#.", ".#")),            # grave
    "\u0302": ((".#.", "#.#"), (".#.", "#.#")),          # circumflex
    "\u0303": ((".#.#", "#.#."), (".#.#", "#.#.")),      # tilde
    "\u0304": (("###",), ("##",)),                       # macron
    "\u0306": (("#.#", ".#."), ("#.#", ".#.")),          # breve
    "\u0307": (("#",), ("#",)),                          # dot
    "\u0308": (("#.#",), ("#.#",)),                      # two dots
    "\u030A": ((".#.", "#.#", ".#."), (".#.", "#.#")),   # ring
    "\u030B": ((".#.#", "#.#."), ("#.#",)),              # double acute
    "\u030C": (("#.#", ".#."), ("#.#", ".#.")),          # caron
}
BELOW = {
    "\u0327": (("#.", ".#", "#."), ("#",)),              # cedilla
    "\u0326": ((".#", "#."), ("#",)),                    # comma
    "\u0328": (("#.", ".#"), ("#",)),                    # ogonek
}
DRAWN = {  # whole letters: 8 rows on the line for the big ones, 5 for the small
    "ß": ((".##..", "#..#.", "#..#.", "#.#..", "#..#.", "#...#", "#...#", "#.##."), (".#.", "#.#", "##.", "#.#", "##.")),
    "ẞ": ((".###.", "#...#", "#..#.", "#.#..", "#..#.", "#...#", "#...#", "#.##."), (".##.", "#..#", "#.#.", "#..#", "#.#.")),
    "Þ": (("#....", "#....", "####.", "#...#", "#...#", "####.", "#....", "#...."), ("#..", "##.", "#.#", "##.", "#..")),
    "«": (("..#.#", ".#.#.", "#.#..", ".#.#.", "..#.#", ".....", "....."), (".#.#", "#.#.", ".#.#", "....")),
    "»": (("#.#..", ".#.#.", "..#.#", ".#.#.", "#.#..", ".....", "....."), ("#.#.", ".#.#", "#.#.", "....")),
    "ŋ": (("#.##.", "##..#", "#...#", "#...#", "#...#", "....#", "..##."), ("##.", "#.#", "#.#", "..#")),
    "ĸ": (("#..#", "#.#.", "##..", "#.#.", "#..#"), ("#.#", "##.", "#.#")),
    "Ŋ": (("#...#", "##..#", "#.#.#", "#.#.#", "#..##", "#...#", "#...#", "..##."), ("#..#", "##.#", "#.##", "#..#", ".##.")),
}
PAIRS = {"Ĳ": "IJ", "ĳ": "ij", "ŉ": "'n"}
STROKED = {"Đ": "D", "đ": "d", "Ħ": "H", "ħ": "h", "Ł": "L", "ł": "l", "Ŧ": "T", "ŧ": "t"}
SAME = {"þ": "p", "ſ": "f"}
LIKE = {"ģ": ("g", "\u0301"), "ď": ("d", "'"), "ť": ("t", "'"), "ľ": ("l", "'"), "Ľ": ("L", "'"), "ŀ": ("l", "."), "Ŀ": ("L", ".")}


Ink = set[tuple[int, int]]


def _box(ink: Ink) -> tuple[int, int, int, int]:
    xs, ys = [x for x, _ in ink], [y for _, y in ink]
    return min(xs), min(ys), max(xs), max(ys)


def _picture(rows, left: int, top: int) -> Ink:
    return {(left + x, top + y) for y, row in enumerate(rows) for x, c in enumerate(row) if c == "#"}


def _shorter(ink: Ink) -> Ink:
    """The letter with one row less, to leave room for an accent: a row like the one above it, else one of the middle."""
    _, top, _, bottom = _box(ink)
    row = {y: frozenset(x for x, r in ink if r == y) for y in range(top, bottom + 1)}
    middle = (top + bottom) / 2
    out = min(range(top + 1, bottom), key=lambda y: (row[y] != row[y - 1], abs(y - middle)), default=top)
    return {(x, y if y > out else y + 1) for x, y in ink if y != out}


class _Drawing:
    """The letters of one font, as sets of points of ink."""

    def __init__(self, font: Nftr, code):
        self.font, self.code = font, code
        self.small = font.cell[1] < 10
        self.line = _box(self.letter("H"))[3]

    def letter(self, ch: str) -> Ink:
        code = self.code(ch)
        if code not in self.font.codes:
            raise FontError(f"the font has no {ch}")
        rows = _unpack(self.font.glyphs[self.font.codes[code]], *self.font.cell, self.font.depth)
        return {(x, y) for y, row in enumerate(rows) for x, v in enumerate(row) if v == 1}

    def above(self, ink: Ink, mark: str) -> Ink:
        rows = MARKS[mark][self.small]
        left, top, right, bottom = _box(ink)
        gap = 0 if self.small else 1
        while top - gap - len(rows) < 0 and gap:
            gap -= 1
        while top - gap - len(rows) < 0 and bottom - top > 3:
            ink = _shorter(ink)
            left, top, right, bottom = _box(ink)
        rows = rows[-max(1, top - gap):]
        x = max(0, left + (right - left + 1 - len(rows[0]) + 1) // 2)
        return ink | _picture(rows, x, top - gap - len(rows))

    def draw(self, ch: str) -> Ink:
        if ch in DRAWN:
            rows = DRAWN[ch][self.small]
            top = _box(self.letter("n"))[1] if ch in "ŋ" else self.line + 1 - len(rows)
            return _picture(rows, 0, top)
        if ch in SAME:
            ink = self.letter(SAME[ch])
            if ch == "þ":
                left, top, _, bottom = _box(ink)
                return ink | {(left, y) for y in range(_box(self.letter("d"))[1], bottom + 1)}
            return ink
        if ch in PAIRS:
            first, second = (self.letter(c) for c in PAIRS[ch])
            start = _box(first)[2] + 2 - _box(second)[0]
            return first | {(x + start, y) for x, y in second}
        if ch in STROKED:
            ink = self.letter(STROKED[ch])
            left, top, right, bottom = _box(ink)
            if ch in "Łł":  # a slanting bar across the stem
                middle = (top + bottom + 1) // 2
                stem = left + 1
                return {(x + 1, y) for x, y in ink} | {(stem - 1, middle + (0 if self.small else 1)), (stem + 1, middle - 1)}
            y = {"Đ": (top + bottom) // 2, "Ŧ": (top + bottom + 1) // 2}.get(ch, top + 1)
            x = right if ch == "đ" else (left + right) // 2 if ch in "Ŧŧ" else left
            if x == 0:
                ink, x = {(a + 1, b) for a, b in ink}, 1
            return ink | {(x - 1, y), (x, y), (x + 1, y)}
        if ch in LIKE:
            base, mark = LIKE[ch]
            ink = self.letter(base)
            if mark in MARKS:
                return self.above(ink, mark)
            left, top, right, bottom = _box(ink)
            if mark == ".":
                return ink | {(right + (2 if ch == "ŀ" else 0), (top + bottom) // 2)}
            return ink | {(right + 2, top), (right + 2, top + 1)}
        if ch == "ı":
            dotted = self.letter("i")
            top = _box(self.letter("n"))[1]
            ink = {(x, y) for x, y in dotted if y >= top}
            return ink
        base, *marks = unicodedata.normalize("NFD", ch)
        if not marks or any(m not in MARKS and m not in BELOW for m in marks):
            raise FontError(f"no drawing for {ch}")
        ink = self.letter(base) if base not in "ij" or marks[0] in BELOW else self.draw("ı") if base == "i" else self.dotless_j()
        for mark in marks:
            if mark in BELOW:
                rows = BELOW[mark][self.small]
                left, _, right, bottom = _box(ink)
                x = right - len(rows[0]) + 1 if mark == "\u0328" else left + (right - left + 1 - len(rows[0]) + 1) // 2
                ink = ink | _picture(rows[:self.font.cell[1] - bottom - 1], max(0, x), bottom + 1)
            else:
                ink = self.above(ink, mark)
        return ink

    def dotless_j(self) -> Ink:
        top = _box(self.letter("n"))[1]
        return {(x, y) for x, y in self.letter("j") if y >= top}


def add(font: Nftr, wanted, code) -> list[str]:
    """Adds the letters of `wanted` the font lacks; `code` gives the code of a letter it has. What was added."""
    drawing = _Drawing(font, code)
    like = font.widths[font.codes[code("n")]]
    added = sorted((ch for ch in set(wanted) if ch in CODES and CODES[ch] not in font.codes), key=CODES.get)
    width, height = font.cell
    for ch in added:
        ink = drawing.draw(ch)
        left = min(x for x, _ in ink)
        ink = {(x - left, y) for x, y in ink if x - left < width and 0 <= y < height}
        shadow = {(x + 1, y) for x, y in ink if x + 1 < width} - ink if font.depth == 2 else set()
        rows = [[1 if (x, y) in ink else 2 if (x, y) in shadow else 0 for x in range(width)] for y in range(height)]
        wide = 1 + max(x for x, _ in ink | shadow)
        font.codes[CODES[ch]] = len(font.glyphs)
        font.glyphs.append(_pack(rows, width, font.depth, font.glyph_size))
        # n's own numbers say whether the font spaces its letters by their width or gives all the same room
        font.widths.append((like[0], wide, wide if like[1] == like[2] else like[2]))
    return added
