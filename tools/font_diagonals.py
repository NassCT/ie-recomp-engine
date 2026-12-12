#!/usr/bin/env python3
"""Adds the diagonal arrows (U+2196 to U+2199) to the Kanit fonts of runtime/ui/fonts/.

Kanit has only the four straight arrows, and the pause menu's "Small screen" choice shows the
eight directions. Each diagonal is Kanit's own up arrow (U+2191) turned about its centre, so it
matches the others. Run once after a new subset of Kanit, then tools/embed_font.py:

  python3 tools/font_diagonals.py   # needs fontTools
"""

import math
from pathlib import Path

from fontTools.pens.recordingPen import DecomposingRecordingPen
from fontTools.pens.transformPen import TransformPen
from fontTools.pens.ttGlyphPen import TTGlyphPen
from fontTools.ttLib import TTFont

FONTS = Path(__file__).resolve().parent.parent / "runtime" / "ui" / "fonts"
# Code point: clockwise turn of the up arrow, in degrees.
DIAGONALS = {0x2196: -45, 0x2197: 45, 0x2198: 135, 0x2199: -135}


def add_diagonals(path: Path) -> None:
    font = TTFont(path)
    cmap = font.getBestCmap()
    up = cmap[0x2191]
    glyphs = font.getGlyphSet()
    record = DecomposingRecordingPen(glyphs)
    glyphs[up].draw(record)
    advance, lsb = font["hmtx"][up]
    box = font["glyf"][up]
    cx, cy = (box.xMin + box.xMax) / 2, (box.yMin + box.yMax) / 2
    for code, degrees in DIAGONALS.items():
        name = f"uni{code:04X}"
        a = math.radians(-degrees)  # clockwise on screen, font y points up
        c, s = math.cos(a), math.sin(a)
        pen = TTGlyphPen(None)
        record.replay(TransformPen(pen, (c, s, -s, c, cx - c * cx + s * cy, cy - s * cx - c * cy)))
        glyph = pen.glyph()
        glyph.recalcBounds(font["glyf"])
        if name not in font["glyf"].glyphs:
            font.setGlyphOrder(font.getGlyphOrder() + [name])
        font["glyf"][name] = glyph
        font["hmtx"][name] = (advance, glyph.xMin)
        for table in font["cmap"].tables:
            if table.isUnicode():
                table.cmap[code] = name
    font["maxp"].numGlyphs = len(font.getGlyphOrder())
    font.save(path)


if __name__ == "__main__":
    for name in ("Kanit-BlackItalic.ttf", "Kanit-SemiBoldItalic.ttf"):
        add_diagonals(FONTS / name)
        print("diagonal arrows added to", name)
