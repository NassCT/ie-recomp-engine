#!/usr/bin/env python3
"""Turns the launcher's filled icons into polygons for the pause menu.

The launcher (NassCT/ie-recomp, src/icons/paths.ts) draws its icons as SVG shapes in a
24x24 box, in two tones: `currentColor` and `var(--i2)` (the cut-out, painted in the
colour behind the icon). This reads those shapes, flattens every curve and arc into
points, and writes runtime/ui/icons_embedded.h: for each icon, its polygons in drawing
order with their layer (0 the main colour, 1 the cut-out, 2 the white highlight). The
menu fills them with ImDrawList::AddConcavePolyFilled, slanted like the launcher's. The elements' icons are here.

    python3 tools/ui_icons.py ../ie2-launcher/src/icons/paths.ts
"""
import argparse
import math
import re
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
OUT = ROOT / "runtime" / "ui" / "icons_embedded.h"
# The icons the menu uses (the launcher has more).
WANTED = ["monitor", "speaker", "pad", "sliders", "mods", "save", "trophy", "refresh", "check", "folder",
          "globe", "discord", "lock", "info", "trash", "eye"]
# The games' own, that the launcher does not have: the four elements, drawn for the project in the same style (the player's
# cartridge has others, much smaller).
ELEMENTS = {
    "wind": '<path fill="currentColor" d="M2 7.2H14A1.9 1.9 0 1 0 12.1 5.3H9.5A4.5 4.5 0 1 1 14 9.8H2z"/>'
            '<path fill="currentColor" d="M2 12.1H17A4.5 4.5 0 1 1 12.5 16.6H15.1A1.9 1.9 0 1 0 17 14.7H2z"/>'
            '<path fill="currentColor" d="M4.5 17H10V19.6H4.5z"/>',
    "wood": '<path fill="currentColor" d="M21.5 2.5C21.5 13.5 18 20 10.8 20C6.6 20 4 17.2 4 13.4C4 6.6 10.8 3.2 21.5 2.5z"/>'
            '<path fill="var(--i2)" d="M6 18.4C8 13.8 11.4 10.6 16.2 8L17 9.5C12.6 12 9.6 15 7.8 19.3z"/>'
            '<path fill="currentColor" d="M5.9 15.9L8.2 17.6L4.4 22.8L1.9 21z"/>',
    "fire": '<path fill="currentColor" d="M12.8 .8C13.4 5.4 19.6 7.8 19.6 14.6A7.6 7.6 0 0 1 4.4 14.6C4.4 11.4 5.9 9 7.6 7.2'
            'C7.8 8.9 8.5 10 9.6 10.6C9.4 6.8 10.4 3 12.8 .8z"/>'
            '<path fill="var(--i2)" d="M12.4 11.8C12.8 13.9 15.4 14.8 15.4 17.6A3.4 3.4 0 0 1 8.6 17.6C8.6 16 9.4 14.9 10.3 14'
            'C10.5 14.8 10.9 15.3 11.5 15.5C11.4 14.1 11.6 12.8 12.4 11.8z"/>',
    "earth": '<path fill="currentColor" d="M1 20.5L9.2 4.5L17.4 20.5z"/><path fill="var(--i2)" d="M13.8 13.5L17.4 20.5H10.6z"/>'
             '<path fill="currentColor" d="M12.2 20.5L17 10L23 20.5z"/>'
             '<path fill="rgba(255,255,255,.35)" d="M9.2 4.5L12.2 10.4L10.5 12L9.2 10.2L7.9 12L6.2 10.4z"/>',
}
# The games' menus and sheets, drawn for the project too (docs/design/interfaces of the project's repository).
MENUS = {
    "player": '<path fill="currentColor" d="M8 2.8 2.6 5.6.8 11.6l4.4 1.6V21.5h13.6v-8.3l4.4-1.6-1.8-6L16 2.8c-.7 1.7-2.1 2.6-4 2.6S8.7 4.5 8 2.8z"/><path fill="var(--i2)" d="M10.6 9.4h3.2v8.2h-2v-6.2h-1.2z"/>',
    "pitch": '<path fill="currentColor" d="M2 3.5h20v17H2z"/><path fill="var(--i2)" d="M11.3 5h1.4v14h-1.4zM3.5 8.5h3.8v7H3.5v-1.3H6V9.8H3.5zM20.5 8.5h-3.8v7h3.8v-1.3H18V9.8h2.5z"/><circle fill="var(--i2)" cx="12" cy="12" r="3.8"/><circle fill="currentColor" cx="12" cy="12" r="2.4"/><path fill="var(--i2)" d="M11.3 9.4h1.4v5.2h-1.4z"/>',
    "technique": '<path fill="currentColor" d="M10.6 5.6a8.6 8.6 0 1 0 8.2 8.9 8.6 8.6 0 0 0-8.2-8.9z"/><path fill="var(--i2)" d="M10.2 10.6l3.4 2.2-1.1 3.8H8.4L7 12.9z"/><path fill="currentColor" d="M14.2 1l1.4 3.6L19.2 3l-1 3.8 4.6.6-3.6 2.8-5-5.4z"/>',
    "boot": '<path fill="currentColor" d="M1.8 4.6h6.6l1.4 3.6c3 1.8 6.8 2.5 9.8 3.8 2 .9 2.9 2.6 2.6 5.2H1.8z"/><path fill="currentColor" d="M3.4 18.4h3.2V21H3.4zM9 18.4h3.2V21H9zM16.6 18.4h3.2V21h-3.2z"/><path fill="var(--i2)" d="M9.6 10.6l2.6 1.2-1 1.7-2.6-1.3zM13.4 12.2l2.5 1-.9 1.8-2.6-1.1z"/>',
    "bottle": '<path fill="currentColor" d="M9 .9h6v3.6l1.7 2.6c.6 1 .9 1.9.9 3V21c0 1.2-.8 2.1-2 2.1H8.4c-1.2 0-2-.9-2-2.1V10.1c0-1.1.3-2 .9-3L9 4.5z"/><path fill="var(--i2)" d="M6.4 12h11.2v5.6H6.4z"/><path fill="currentColor" d="M12.9 12.6l-3 2.9h1.7l-.7 2 3.1-3h-1.8z"/>',
    "shirt": '<path fill="currentColor" d="M8 2.8 2.6 5.6.8 11.6l4.4 1.6V21.5h13.6v-8.3l4.4-1.6-1.8-6L16 2.8c-.7 1.7-2.1 2.6-4 2.6S8.7 4.5 8 2.8z"/><path fill="var(--i2)" d="M8 8h2v13.5H8zM14 8h2v13.5h-2z"/>',
    "book": '<path fill="currentColor" d="M1.6 3.6h7.6c1.4 0 2.8.7 2.8 2 0-1.3 1.4-2 2.8-2h7.6v15.6h-7.6c-1.4 0-2.8.6-2.8 1.8 0-1.2-1.4-1.8-2.8-1.8H1.6z"/><path fill="var(--i2)" d="M11.3 6h1.4v13h-1.4zM4 7.6h4.8v1.6H4zM4 11h4.8v1.6H4zM15.2 7.6H20v1.6h-4.8zM15.2 11H20v1.6h-4.8z"/>',
    "gear": '<path fill="currentColor" d="M9.87 4.29L10.11 0.96L13.89 0.96L14.13 4.29L15.94 5.04L18.47 2.85L21.15 5.53L18.96 8.06L19.71 9.87L23.04 10.11L23.04 13.89L19.71 14.13L18.96 15.94L21.15 18.47L18.47 21.15L15.94 18.96L14.13 19.71L13.89 23.04L10.11 23.04L9.87 19.71L8.06 18.96L5.53 21.15L2.85 18.47L5.04 15.94L4.29 14.13L0.96 13.89L0.96 10.11L4.29 9.87L5.04 8.06L2.85 5.53L5.53 2.85L8.06 5.04z"/><circle fill="var(--i2)" cx="12" cy="12" r="3.6"/>',
    "blog": '<path fill="currentColor" d="M2 3h20v13.5H11L6 21.5v-5H2z"/><path fill="var(--i2)" d="M5 6.5h14v1.9H5zM5 10.6h10v1.9H5z"/>',
    "help": '<circle fill="currentColor" cx="12" cy="12" r="10.4"/><path fill="var(--i2)" d="M8 9.2C8 6.6 9.8 5 12.2 5s4.2 1.5 4.2 3.8c0 1.9-1.1 2.7-2.1 3.5-.8.6-1.1 1-1.1 1.9h-2.6c0-2 .7-2.8 1.8-3.7.8-.6 1.3-1 1.3-1.7 0-.8-.6-1.3-1.5-1.3-1 0-1.6.6-1.6 1.7zM10.5 16h2.8v2.8h-2.8z"/>',
    "power": '<path fill="currentColor" d="M1.5 8.6h2.8v6.8H1.5zM5.2 5.6h4v12.8h-4zM14.8 5.6h4v12.8h-4zM19.7 8.6h2.8v6.8h-2.8zM9 10.4h6v3.2H9z"/>',
    "target": '<circle fill="currentColor" cx="12" cy="12" r="10.4"/><circle fill="var(--i2)" cx="12" cy="12" r="7.6"/><circle fill="currentColor" cx="12" cy="12" r="4"/><path fill="currentColor" d="M10.8 0h2.4v5h-2.4zM10.8 19h2.4v5h-2.4zM0 10.8h5v2.4H0zM19 10.8h5v2.4h-5z"/>',
    "shield": '<path fill="currentColor" d="M12 1.2 3 4.8v6.6c0 5.4 3.6 9.3 9 11.4 5.4-2.1 9-6 9-11.4V4.8z"/><path fill="var(--i2)" d="M12 4.4v14.8c3.7-1.7 6-4.4 6-8V6.8z"/>',
    "speed": '<path fill="currentColor" d="M9.4 4.6H23l-2.2 3.8H7.2zM4.8 10.2h13.6l-2.2 3.8H2.6zM8 15.8h9.4l-2.2 3.8H5.8z"/>',
    "battery": '<path fill="currentColor" d="M4.2 5.6h13.6a2.6 2.6 0 0 1 2.6 2.6v7.6a2.6 2.6 0 0 1-2.6 2.6H4.2a2.6 2.6 0 0 1-2.6-2.6V8.2a2.6 2.6 0 0 1 2.6-2.6zM21.2 9.4h1.4v5.2h-1.4z"/><path fill="var(--i2)" d="M4 8h14v8H4z"/><path fill="currentColor" d="M5.2 9.2h3v5.6h-3zM9.4 9.2h3v5.6h-3zM13.6 9.2h3v5.6h-3z"/>',
    "fist": '<path fill="currentColor" d="M2.6 6.8a2.2 2.2 0 0 1 4.4 0V12H2.6zM7.4 5.4a2.2 2.2 0 0 1 4.4 0V12H7.4zM12.2 5.4a2.2 2.2 0 0 1 4.4 0V12h-4.4zM17 6.8a2.2 2.2 0 0 1 4.4 0V12H17z"/><path fill="currentColor" d="M2.6 11h18.8v3.2c0 3-1.8 4.8-3.6 5.8v3H7v-2.6c-2.6-1.2-4.4-3.2-4.4-6z"/><path fill="var(--i2)" d="M5 11.85h8.2a2.85 2.85 0 0 1 0 5.7H10v-1.5h3.2a1.35 1.35 0 0 0 0-2.7H5z"/>',
    "glove": '<path fill="currentColor" d="M6.6 22.4h9.8l.9-4.6 3.8-5.4c.9-1.4-.7-2.9-2-1.8l-2.5 2V4.4c0-1.7-2.4-1.7-2.5 0L13.9 10 13 2.4c-.2-1.7-2.6-1.5-2.5.2l.6 7.4-1.9-6.2c-.5-1.6-2.8-1-2.4.6L8.2 11 5.8 6.8C5 5.3 3 6.3 3.7 8L6 14.6z"/><path fill="var(--i2)" d="M6.5 19h10.1v1.3H6.5z"/>',
    "star": '<path fill="currentColor" d="M12 1.2l3.2 7 7.6.9-5.6 5.2 1.5 7.5L12 18l-6.7 3.8 1.5-7.5L1.2 9.1l7.6-.9z"/>',
    "search": '<circle fill="currentColor" cx="10" cy="10" r="8.1"/><circle fill="var(--i2)" cx="10" cy="10" r="5.1"/><path fill="currentColor" d="M14.2 16.4l2.2-2.2 6.3 6.3a1.55 1.55 0 0 1-2.2 2.2z"/>',
    "sort": '<path fill="currentColor" d="M7 21.5 1.5 15H5V3h4v12h3.5zM17 2.5 22.5 9H19v12h-4V9h-3.5z"/>',
    "snack": '<path fill="currentColor" d="M5.2 13.2 13.2 5.2c1-1 2.3-1 3.2-.2a2.6 2.6 0 0 0 2.8 2.9c.9 1 .8 2.1-.2 3.1L10.9 18.9c-1 1-2.5 1-3.5 0l-2.2-2.2c-1-1-1-2.5 0-3.5z"/><path fill="var(--i2)" d="M8.3 12.3 11.9 15.9 10.8 17 7.2 13.4zM11.5 9.1 15.1 12.7 14 13.8 10.4 10.2z"/><path fill="currentColor" d="M1.8 16.4 7.6 22.2 5.2 22.6 1.4 18.8zM16.5 1.8 22.2 7.5 22.6 5.1 18.9 1.4z"/>',
    "pendant": '<path fill="currentColor" d="M3 1.5h2.7C6.3 6.2 8.6 8.8 12 8.8s5.7-2.6 6.3-7.3H21c-.6 6-3.9 9.7-9 9.7S3.6 7.5 3 1.5z"/><path fill="currentColor" d="M12 9.5 17.5 15.2 12 22.5 6.5 15.2z"/><path fill="var(--i2)" d="M12 12.6 14.7 15.4 12 19 9.3 15.4z"/>',
    "bracelet": '<ellipse fill="currentColor" cx="12" cy="12" rx="10.5" ry="8"/><ellipse fill="var(--i2)" cx="12" cy="10.3" rx="7.5" ry="4.7"/><path fill="currentColor" d="M9 14.5h6v6.5H9z"/><path fill="var(--i2)" d="M10.7 16.2h2.6v3h-2.6z"/>',
    "swap": '<path fill="currentColor" d="M7 3.5 1 9l6 5.5V11h9V7H7z"/><path fill="currentColor" d="M17 9.5V13H8v4h9v3.5l6-5.5z"/>',
    "heart": '<path fill="currentColor" d="M12 21.8C4.9 16.6 1.5 12.8 1.5 8.4 1.5 5 4.1 2.6 7.1 2.6c2 0 3.9 1.1 4.9 2.9 1-1.8 2.9-2.9 4.9-2.9 3 0 5.6 2.4 5.6 5.8 0 4.4-3.4 8.2-10.5 13.4z"/>',
    "place": '<path fill="currentColor" d="M12 23.2C6.6 16.6 4 12.4 4 8.8a8 8 0 0 1 16 0c0 3.6-2.6 7.8-8 14.4z"/><circle fill="var(--i2)" cx="12" cy="8.8" r="3.2"/>',
    "map": '<path fill="currentColor" d="M1.5 5 8.5 2 15.5 5 22.5 2V19L15.5 22 8.5 19 1.5 22z"/><path fill="var(--i2)" d="M7.8 4.4H9.2V17.2H7.8zM14.8 6.8H16.2V19.6H14.8z"/>',
    "film": '<path fill="currentColor" d="M2 3.5h20v17H2z"/><path fill="var(--i2)" d="M3.6 5.2h2.2v2.4H3.6zM3.6 10.8h2.2v2.4H3.6zM3.6 16.4h2.2v2.4H3.6zM18.2 5.2h2.2v2.4h-2.2zM18.2 10.8h2.2v2.4h-2.2zM18.2 16.4h2.2v2.4h-2.2zM9.4 7.4l6.6 4.6-6.6 4.6z"/>',
    "note": '<path fill="currentColor" d="M8.4 3.6L20.6 1.4V16.8A3.7 3.4 0 1 1 17.8 13.5V6.6L11.2 7.8V19A3.7 3.4 0 1 1 8.4 15.7z"/>',
    "bus": '<path fill="currentColor" d="M3.4 4.5H18a3 3 0 0 1 2.9 2.3L22.5 13V18.5H1.5V6.4A1.9 1.9 0 0 1 3.4 4.5z"/><path fill="var(--i2)" d="M4 7.2H8.6V11.4H4zM10.2 7.2H14.8V11.4H10.2zM16.4 7.2H18.6L19.7 11.4H16.4z"/><circle fill="currentColor" cx="6.6" cy="18.6" r="3"/><circle fill="currentColor" cx="17.4" cy="18.6" r="3"/><circle fill="var(--i2)" cx="6.6" cy="18.6" r="1.2"/><circle fill="var(--i2)" cx="17.4" cy="18.6" r="1.2"/>',
}
STEPS = 10  # points per curve segment


def parse_icons(text):
    """name -> svg markup, for the `filled` table and the `play` shape."""
    filled = text.split("export const filled", 1)[1].split("export const line", 1)[0]
    icons = {}
    for name, body in re.findall(r'"([a-zA-Z]+)":\s*"((?:[^"\\]|\\.)*)"', filled):
        icons[name] = body.replace('\\"', '"')
    play = re.search(r'export const play = "((?:[^"\\]|\\.)*)"', text)
    icons["play"] = play.group(1).replace('\\"', '"')
    return icons


def layer_of(fill):
    if fill == "currentColor":
        return 0
    if "i2" in fill:
        return 1
    return 2


def tokens(d):
    for t in re.findall(r"[MmLlHhVvCcSsQqTtAaZz]|-?(?:\d+\.?\d*|\.\d+)(?:e-?\d+)?", d):
        yield t


def arc_points(x1, y1, rx, ry, phi, large, sweep, x2, y2):
    """Endpoint arc (SVG) to points, excluding the start."""
    if rx == 0 or ry == 0:
        return [(x2, y2)]
    phi = math.radians(phi)
    cp, sp = math.cos(phi), math.sin(phi)
    dx, dy = (x1 - x2) / 2, (y1 - y2) / 2
    x1p, y1p = cp * dx + sp * dy, -sp * dx + cp * dy
    rx, ry = abs(rx), abs(ry)
    lam = x1p ** 2 / rx ** 2 + y1p ** 2 / ry ** 2
    if lam > 1:
        rx, ry = rx * math.sqrt(lam), ry * math.sqrt(lam)
    num = rx ** 2 * ry ** 2 - rx ** 2 * y1p ** 2 - ry ** 2 * x1p ** 2
    den = rx ** 2 * y1p ** 2 + ry ** 2 * x1p ** 2
    co = math.sqrt(max(0, num / den)) if den else 0
    if large == sweep:
        co = -co
    cxp, cyp = co * rx * y1p / ry, -co * ry * x1p / rx
    cx = cp * cxp - sp * cyp + (x1 + x2) / 2
    cy = sp * cxp + cp * cyp + (y1 + y2) / 2

    def ang(ux, uy, vx, vy):
        a = math.atan2(ux * vy - uy * vx, ux * vx + uy * vy)
        return a

    t1 = ang(1, 0, (x1p - cxp) / rx, (y1p - cyp) / ry)
    dt = ang((x1p - cxp) / rx, (y1p - cyp) / ry, (-x1p - cxp) / rx, (-y1p - cyp) / ry)
    if not sweep and dt > 0:
        dt -= 2 * math.pi
    elif sweep and dt < 0:
        dt += 2 * math.pi
    n = max(4, int(abs(dt) / (math.pi / 12)))
    pts = []
    for i in range(1, n + 1):
        t = t1 + dt * i / n
        x, y = rx * math.cos(t), ry * math.sin(t)
        pts.append((cp * x - sp * y + cx, sp * x + cp * y + cy))
    return pts


def path_polys(d):
    """The closed subpaths of an SVG path, as lists of points."""
    polys, cur = [], []
    x = y = sx = sy = 0.0
    last_c = None  # last control point, for S / T
    cmd = None
    it = list(tokens(d))
    i = 0

    def num():
        nonlocal i
        v = float(it[i])
        i += 1
        return v

    while i < len(it):
        if re.match(r"[A-Za-z]", it[i]):
            cmd = it[i]
            i += 1
            if cmd in "Zz":
                if cur:
                    polys.append(cur)
                cur, x, y = [], sx, sy
                last_c = None
                continue
        rel = cmd.islower()
        c = cmd.upper()
        ox, oy = (x, y) if rel else (0, 0)
        if c == "M":
            if cur:
                polys.append(cur)
            x, y = num() + ox, num() + oy
            sx, sy, cur = x, y, [(x, y)]
            cmd = "l" if rel else "L"
            last_c = None
        elif c == "L":
            x, y = num() + ox, num() + oy
            cur.append((x, y))
            last_c = None
        elif c == "H":
            x = num() + (x if rel else 0)
            cur.append((x, y))
            last_c = None
        elif c == "V":
            y = num() + (y if rel else 0)
            cur.append((x, y))
            last_c = None
        elif c in "CS":
            if c == "C":
                x1, y1 = num() + ox, num() + oy
            else:
                x1, y1 = (2 * x - last_c[0], 2 * y - last_c[1]) if last_c else (x, y)
            x2, y2 = num() + ox, num() + oy
            ex, ey = num() + ox, num() + oy
            for k in range(1, STEPS + 1):
                t = k / STEPS
                mt = 1 - t
                cur.append((mt ** 3 * x + 3 * mt * mt * t * x1 + 3 * mt * t * t * x2 + t ** 3 * ex,
                            mt ** 3 * y + 3 * mt * mt * t * y1 + 3 * mt * t * t * y2 + t ** 3 * ey))
            last_c = (x2, y2)
            x, y = ex, ey
        elif c in "QT":
            if c == "Q":
                x1, y1 = num() + ox, num() + oy
            else:
                x1, y1 = (2 * x - last_c[0], 2 * y - last_c[1]) if last_c else (x, y)
            ex, ey = num() + ox, num() + oy
            for k in range(1, STEPS + 1):
                t = k / STEPS
                mt = 1 - t
                cur.append((mt * mt * x + 2 * mt * t * x1 + t * t * ex, mt * mt * y + 2 * mt * t * y1 + t * t * ey))
            last_c = (x1, y1)
            x, y = ex, ey
        elif c == "A":
            rx, ry, phi, large, sweep = num(), num(), num(), num(), num()
            ex, ey = num() + ox, num() + oy
            cur.extend(arc_points(x, y, rx, ry, phi, int(large), int(sweep), ex, ey))
            x, y = ex, ey
            last_c = None
    if cur:
        polys.append(cur)
    out = []
    for p in polys:
        clean = [p[0]]
        for q in p[1:]:
            if abs(q[0] - clean[-1][0]) > 1e-3 or abs(q[1] - clean[-1][1]) > 1e-3:
                clean.append(q)
        if len(clean) > 1 and abs(clean[0][0] - clean[-1][0]) < 1e-3 and abs(clean[0][1] - clean[-1][1]) < 1e-3:
            clean.pop()
        if len(clean) >= 3:
            out.append(clean)
    return out


def attr(tag, name, default=None):
    m = re.search(rf'\b{name}="([^"]*)"', tag)
    return m.group(1) if m else default


def clockwise(points):
    """The polygon turning the way Dear ImGui expects: the other way, its smoothed edge is drawn outside the
    shape, too thick (the globe's right half looked filled in)."""
    area = sum(a[0] * b[1] - b[0] * a[1] for a, b in zip(points, points[1:] + points[:1]))
    return points if area > 0 else points[::-1]


def shapes(svg):
    """(layer, polygon) in drawing order."""
    out = []
    for tag in re.findall(r"<[a-z][^>]*>", svg):
        layer = layer_of(attr(tag, "fill", "currentColor"))
        if tag.startswith("<path"):
            for p in path_polys(attr(tag, "d")):
                out.append((layer, p))
        elif tag.startswith(("<circle", "<ellipse")):
            r = attr(tag, "r")
            cx, cy, rx, ry = (float(v) for v in (attr(tag, "cx"), attr(tag, "cy"), r or attr(tag, "rx"), r or attr(tag, "ry")))
            n = max(16, int(max(rx, ry) * 6))
            out.append((layer, [(cx + rx * math.cos(2 * math.pi * k / n), cy + ry * math.sin(2 * math.pi * k / n))
                                for k in range(n)]))
        elif not tag.startswith("<rect"):
            raise SystemExit(f"a shape this tool does not draw: {tag}")
        else:
            x, y, w, h = (float(attr(tag, k, 0)) for k in ("x", "y", "width", "height"))
            out.append((layer, [(x, y), (x + w, y), (x + w, y + h), (x, y + h)]))
    return [(layer, clockwise(points)) for layer, points in out]


def main():
    ap = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    ap.add_argument("paths_ts", help="the launcher's src/icons/paths.ts")
    args = ap.parse_args()
    icons = parse_icons(Path(args.paths_ts).read_text(encoding="utf-8")) | ELEMENTS | MENUS
    lines = ["// Generated by tools/ui_icons.py from the launcher's src/icons/paths.ts and its own ELEMENTS and MENUS: do not edit.",
             "// The icons as polygons in a 24x24 box (layer 0 main colour, 1 cut-out, 2 highlight).",
             "#pragma once", "", "#include <cstdint>", "", "namespace ntr::ui::icons {", "",
             "struct Poly {", "    uint8_t layer;", "    uint16_t count;", "    const float* points;  // x, y pairs", "};",
             "struct Icon {", "    const char* name;", "    const Poly* polys;", "    int count;", "};", ""]
    table = []
    for name in WANTED + ["play"] + list(ELEMENTS) + list(MENUS):
        polys = shapes(icons[name])
        cname = "k" + "".join(w.capitalize() for w in name.split("-"))
        for k, (_, pts) in enumerate(polys):
            flat = ", ".join(f"{v:.2f}f" for p in pts for v in p)
            lines.append(f"inline const float {cname}{k}[] = {{{flat}}};")
        lines.append(f"inline const Poly {cname}[] = {{" + ", ".join(
            f"{{{layer}, {len(pts)}, {cname}{k}}}" for k, (layer, pts) in enumerate(polys)) + "};")
        table.append(f'    {{"{name}", {cname}, {len(polys)}}},')
    lines += ["", "inline const Icon kAll[] = {"] + table + ["};", "", "}  // namespace ntr::ui::icons", ""]
    OUT.write_text("\n".join(lines), encoding="utf-8")
    print(f"wrote {OUT.relative_to(ROOT)} ({len(table)} icons)")


if __name__ == "__main__":
    main()
