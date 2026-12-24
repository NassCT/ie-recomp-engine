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
          "globe", "discord", "lock", "info", "trash"]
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
    icons = parse_icons(Path(args.paths_ts).read_text(encoding="utf-8")) | ELEMENTS
    lines = ["// Generated by tools/ui_icons.py from the launcher's src/icons/paths.ts and its own ELEMENTS: do not edit.",
             "// The icons as polygons in a 24x24 box (layer 0 main colour, 1 cut-out, 2 highlight).",
             "#pragma once", "", "#include <cstdint>", "", "namespace ntr::ui::icons {", "",
             "struct Poly {", "    uint8_t layer;", "    uint16_t count;", "    const float* points;  // x, y pairs", "};",
             "struct Icon {", "    const char* name;", "    const Poly* polys;", "    int count;", "};", ""]
    table = []
    for name in WANTED + ["play"] + list(ELEMENTS):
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
