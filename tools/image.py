#!/usr/bin/env python3
"""Text drawn on the game's images, for a translation mod (formats in tools/ntr/image.py).

  python3 tools/image.py export build/ie2fr.pak mods/MyLanguage build/images [--only 'pic2d/menu/fr/*'] [--retail]
  python3 tools/image.py check build/ie2fr.pak mods/MyLanguage my-language [--png build/images/check]
  python3 tools/image.py apply build/ie2fr.pak mods/MyLanguage my-language

On IE2 (the French cartridges, BEEF and BEBF, and the European ones, BEEP and BEBP, whose
pictures are under .../en/ instead of .../fr/) the names are in small letters (.spf_, .spl, .spd) and the
text takes the game's letters and fonts (docs/modding/IE2-TEXT.md, "The menus").

export writes each picture of the archives (pic2d .SPF_, pic3d .SPL/.SPD and the hashed .pkb packs,
whose entries are named as tools/ntr/image.py HASHED_NAMES lists them) as an indexed PNG,
<archive>/<entry>.png, to look at; it is game data, so only under build/.

A translation folder (my-language above) keeps its images in images.json: archive -> entry ->
list of edits on the retail picture (pixel coordinates, as export --retail shows it; for a 2D picture,
{"width": cells, "edits": [...]} fixes the width that export guessed):

  "pic2d/menu/fr/MMQuit.SPF_": {"PADN_01.PAC": [
      {"erase": [96, 30, 72, 16], "from": 90},
      {"text": "Quit the game?", "box": [20, 27, 216, 22], "colour": 14, "bold": 1}]}

erase takes out the old text: each pixel of an "ink" colour in the rectangle takes the colour
of the nearest pixel of the row that is not ink; without "ink", the whole row takes the colour
of its pixel in column "from" (by default the one left of the rectangle). With "under"
("archive:entry", a retail picture with the same background and the text elsewhere), an ink
pixel takes that picture's pixel when it is not ink. With "rows": [top, bottom] (a band of
clean rows of the picture, for a background that changes along the row, like upright stripes),
every pixel of the rectangle (only the ink ones, with "ink") takes the pixel of its column in
that band, the band's rows taken in turn from the top of the rectangle. text is drawn with
a font of the mod (FONT12 by default; "font": "FONT8"), centred in box ("align": "left"), one
letter after the other with "gap" pixels between them (1), rows ("\\n") "line" pixels apart
(the font's height), with a shadow to the right and below ("shadow", a colour) or a line
all around ("outline"); "scale": 2 draws each pixel of the font as 2x2 ([1, 2] as 1x2, for
tall narrow letters; gap, line and the
shadow or outline stay in picture pixels), and "colour" may be a list, one colour per row of
the font's cell from the top (the last one goes on below), for letters shaded top to bottom;
"bold": 1 inks each letter once more one pixel to the right (with "gap": 0 the row keeps its
width); "italic": n leans the letters, one pixel to the right for every n rows up from the
bottom of the cell; "outline" may be a list of colours, one ring each from the inside out. The box
centres the font's cells of 12 rows (the capitals fill rows 3-9). Colours are palette
indices, as export shows them (for a 4 bpp 2D picture, within the 16 colours of the cell).
draw puts a small PNG of the translation folder (its path from there) over the picture, its
top left corner "at" [x, y]: each pixel takes the nearest colour of the palette, and the
see-through ones keep the picture (for letters drawn by hand, without copying the game's
art into the folder; keep these PNGs out of images/, the folder of pictures redrawn whole,
<archive>/<entry>.png as export writes them, which replace the retail ones before the edits).
keep puts back the rectangle [x, y, w, h] as the mod the edits are written over has it (the
base, e.g. a picture the base changed in more places than the text, so that the rest of it does
not go back to the retail one); the base's picture must have the same size and palette.
"frames" repeats an edit on frames of a 3D picture, with x, y, "from" counted from each
frame's corner. check lists what does not fit (--png writes the edited pictures to look
at). apply puts the edited pictures in place of the mod's (the rest of each archive stays
as the mod has it) and writes the archives as patches over the retail files; since the
edits start from the retail pictures, apply can run again.
"""

import argparse
import fnmatch
import json
import struct
import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))

import mod as modtool  # noqa: E402
from ntr import bps, lz10  # noqa: E402
from ntr.games import game_codes  # noqa: E402
from ntr.image import (Glyphs, ImageError, Picture, is_hashed, read_hashed, read_spf, read_spl,  # noqa: E402
                       write_hashed, write_spf, write_spl)
from ntr.png import PngError, read_png  # noqa: E402
from ntr.text import codes, encode, fit_font  # noqa: E402

ROOT = Path(__file__).resolve().parent.parent
DATA = "data_iz"
SHADOW = ((1, 0), (0, 1), (1, 1))  # offsets of a drop shadow: right, below, diagonal
OUTLINE = tuple((dx, dy) for dy in (-1, 0, 1) for dx in (-1, 0, 1) if (dx, dy) != (0, 0))
DEFAULT_FONT = "FONT12"
RECT_KEYS = ("erase", "box", "keep")  # edit keys holding an [x, y, w, h] rectangle
IMAGES = "images.json"  # the edits of a translation folder
PICTURES = "images"  # its fully redrawn pictures: <archive>/<entry>.png, as export writes them


class Game:
    """A cartridge's retail files and the same files as a mod changes them."""

    def __init__(self, image: Path, mod: Path):
        self.rom = modtool.load_image(image)
        self.mod = mod

    def retail(self, rel: str) -> bytes:
        data = modtool.original(self.rom, "files/" + rel)
        if data is None:
            raise SystemExit(f"error: {rel} is not a file of the game")
        return data

    def modded(self, rel: str) -> bytes:
        whole = self.mod / "files" / rel
        if whole.exists():
            return whole.read_bytes()
        patch = self.mod / "files" / (rel + modtool.PATCH)
        if patch.exists():
            return bps.apply(patch.read_bytes(), self.retail(rel))
        return self.retail(rel)


def under_build(path: Path):
    """Refuse to write the game's pictures anywhere git would see them."""
    path = path.resolve()
    if path.is_relative_to(ROOT) and not path.is_relative_to(ROOT / "build"):
        sys.exit(f"error: {path} is in the repository; this writes the game's pictures, use build/")


def write_file(mod: Path, game: Game, rel: str, data: bytes) -> bool:
    """A file of the mod written as a patch of the retail file (none when it is the retail file,
    and any whole copy dropped); False when it was already so."""
    dst = mod / "files" / rel
    if data == game.modded(rel) and not dst.exists():
        return False
    retail = game.retail(rel)
    dst.unlink(missing_ok=True)
    if data == retail:
        dst.with_name(dst.name + modtool.PATCH).unlink(missing_ok=True)
    else:
        modtool.write(dst, retail, data, True)
    return True

# Whether the cartridge spells its file extensions in lower case (IE2: .spl, .spd, .nftr);
# set by open_game.
SMALL = [False]


def _data(rel: str) -> str:
    return f"{DATA}/{rel}"


def _compressed(d: bytes) -> bool:
    return d[:1] == b"\x10"


def _unpacked(entries: list[tuple[str, bytes]]) -> list[tuple[str, bytes]]:
    return [(name, lz10.decompress(d) if _compressed(d) else d) for name, d in entries]


def _repacked(stored: dict[str, bytes], new: dict[str, bytes]) -> dict[str, bytes]:
    """New entries compressed again where the stored ones were."""
    return {name: lz10.compress(d) if _compressed(stored[name]) else d for name, d in new.items()}


def archives(game: Game) -> list[str]:
    """Picture archives of the cartridge as paths under data_iz: pic2d .SPF_ files, pic3d
    archives (named without .SPL/.SPD), pic3d .pkb packs with a hashed index, and single
    .pac_ pictures."""
    found = []
    prefix = DATA + "/"
    for path, _ in game.rom.files():
        path = path.lstrip("/")
        if not path.startswith(prefix + "pic"):
            continue
        rel = path[len(prefix):]
        lower = rel.lower()  # IE2 names its files in lower case (.spf_, .spd)
        if lower.endswith((".spf_", ".pac_")):
            found.append(rel)
        elif lower.endswith(".spd"):
            found.append(rel[:-4])
        elif rel.startswith("pic3d/") and rel.endswith(".pkb") and is_hashed(game.retail(_data(rel[:-4] + ".pkh"))):
            found.append(rel)
    found.sort()
    return found


def is_ie2(game: Game) -> bool:
    """IE2, French (BEEF, BEBF), English (BEEP, BEBP), Italian (BEEI, BEBI) or Spanish (BEES, BEBS)."""
    return game.rom.header.game_code in (game_codes("ie2fr") + game_codes("ie2en")
                                         + game_codes("ie2it") + game_codes("ie2es"))


def open_game(image: Path, mod: Path) -> Game:
    game = Game(image, mod)
    SMALL[0] = is_ie2(game)
    return game


def pair(arc: str) -> tuple[str, str]:
    """Paths of the .SPL index and .SPD data of a pic3d archive."""
    index, data = (".spl", ".spd") if SMALL[0] else (".SPL", ".SPD")
    return _data(arc + index), _data(arc + data)


def _entry_name(arc: str) -> str:
    return arc.rsplit("/", 1)[-1]


def load(get, arc: str) -> tuple[str, list[tuple[str, bytes]]]:
    """(kind, [(entry, PAC bytes, decompressed)]) of an archive; get reads a file (retail or modded)."""
    lower = arc.lower()
    if lower.endswith(".pac_"):  # a lone picture: the entry is named after the file
        d = get(_data(arc))
        return arc[3:5], [(_entry_name(arc), lz10.try_decompress(d) or d)]
    if lower.endswith(".spf_"):
        return "2d", read_spf(get(_data(arc)))
    if arc.endswith(".pkb"):
        return "3d", _unpacked(read_hashed(get(_data(arc[:-4] + ".pkh")), get(_data(arc))))
    index, data = pair(arc)
    return "3d", _unpacked(read_spl(get(index), get(data)))


def save(get, arc: str, new: dict[str, bytes]) -> dict[str, bytes]:
    """The files of an archive with some entries replaced, as {path under data_iz: bytes}."""
    lower = arc.lower()
    if lower.endswith(".pac_"):
        return {_data(arc): lz10.compress(new[_entry_name(arc)])}
    if lower.endswith(".spf_"):
        return {_data(arc): write_spf(get(_data(arc)), new)}
    if arc.endswith(".pkb"):
        pkh_path, pkb_path = _data(arc[:-4] + ".pkh"), _data(arc)
        pkh, pkb = get(pkh_path), get(pkb_path)
        pkh, pkb = write_hashed(pkh, pkb, _repacked(dict(read_hashed(pkh, pkb)), new))
        return {pkh_path: pkh, pkb_path: pkb}
    index_path, data_path = pair(arc)
    index, data = get(index_path), get(data_path)
    index, data = write_spl(index, data, _repacked(dict(read_spl(index, data)), new))
    return {index_path: index, data_path: data}


def cmd_export(args) -> int:
    game = open_game(args.image, args.dir)
    get = game.retail if args.retail else game.modded
    under_build(args.out)
    written = 0
    for arc in archives(game):
        if args.only and not fnmatch.fnmatch(arc, args.only):
            continue
        kind, entries = load(get, arc)
        for name, d in entries:
            if ".PAC" not in name.upper():
                continue
            try:
                pic = Picture(d, kind)
            except (ImageError, ValueError, IndexError, struct.error) as e:
                print(f"{arc}:{name}: skipped ({e})")
                continue
            target = args.out / arc / f"{name}.png"
            target.parent.mkdir(parents=True, exist_ok=True)
            target.write_bytes(pic.png(args.scale))
            layout = f"{pic.cols} cells" if kind == "2d" else f"frames {pic.frames}"
            print(f"{arc}:{name}: {pic.w}x{pic.h}, {layout}")
            written += 1
    print(f"{written} pictures in {args.out}")
    return 0


def scales(e: dict) -> tuple[int, int]:
    """(horizontal, vertical) scale of a text edit: "scale" is one number or [across, down]."""
    scale = e.get("scale", 1)
    if isinstance(scale, list):
        return scale[0], scale[1]
    return scale, scale


def _outside(rect, w: int, h: int) -> bool:
    x, y, rw, rh = rect
    return x < 0 or y < 0 or x + rw > w or y + rh > h


class Painter:
    """Applies the edits of images.json to pictures."""

    def __init__(self, game: Game, folder: Path | None = None):
        self.game, self.folder = game, folder
        self.base: Picture | None = None  # the mod's version of the current picture, for "keep"
        self.drawn: dict[str, tuple[int, int, list]] = {}
        self.fonts: dict[str, Glyphs] = {}
        self.others: dict[str, Picture] = {}
        # IE2 has its own letters (tools/ie2_text.py) and its fonts are used unchanged
        self.ie2 = game is not None and is_ie2(game)

    # --- resources

    def other(self, ref: str) -> Picture:
        """The retail picture "archive:entry" (clean pixels for an erase with "under")."""
        if ref not in self.others:
            arc, name = ref.rsplit(":", 1)
            kind, entries = load(self.game.retail, arc)
            self.others[ref] = Picture(dict(entries)[name], kind)
        return self.others[ref]

    def glyphs(self, name: str) -> Glyphs:
        if name not in self.fonts:
            if self.ie2:
                nftr = self.game.modded(_data(f"font/{name.lower()}.nftr"))
            else:
                nftr = fit_font(self.game.modded(_data(f"font/{name}.NFTR")))
            self.fonts[name] = Glyphs(nftr)
        return self.fonts[name]

    def stamp(self, name: str) -> tuple[int, int, list]:
        """(width, height, RGBA rows) of the PNG of a draw edit."""
        if name not in self.drawn:
            self.drawn[name] = read_png((self.folder / name).read_bytes())
        return self.drawn[name]

    def encode(self, s: str) -> bytes:
        if not self.ie2:
            return encode(s)
        import ie2_text
        try:
            return ie2_text.encode(s)
        except ie2_text.TextError as err:
            raise ImageError(str(err)) from None

    # --- text

    def layout(self, e: dict) -> list[tuple[int, int, int]]:
        """(x, y, code) of every character of a text edit."""
        g = self.glyphs(e.get("font", DEFAULT_FONT))
        sx, sy = scales(e)
        gap = e.get("gap", 1)
        line = e.get("line", g.cell_h * sy)
        bx, by, bw, bh = e["box"]
        rows = e["text"].split("\n")
        y = by + (bh - line * len(rows)) // 2
        placed_chars = []
        for row in rows:
            chars = list(codes(self.encode(row)))
            steps = [(g.font.advance(c) - 1) * sx + gap + e.get("bold", 0) for c in chars]
            width = sum(steps) - gap
            x = bx if e.get("align") == "left" else bx + (bw - width) // 2
            for c, step in zip(chars, steps):
                placed_chars.append((x, y, c))
                x += step
            y += line
        return placed_chars

    def ink(self, e: dict) -> list[tuple[int, int, int]]:
        """(x, y, row of the font cell) of every inked pixel of a text edit."""
        g = self.glyphs(e.get("font", DEFAULT_FONT))
        sx, sy = scales(e)
        italic = e.get("italic")
        thickness = sx + e.get("bold", 0)
        pixels = []
        for x, y, c in self.layout(e):
            left = g.left.get(g.font.glyph[c], 0)
            for r, bits in enumerate(g.bitmap(c)):
                for col, value in enumerate(bits):
                    if not value:
                        continue
                    for j in range(sy):
                        lean = (g.cell_h * sy - 1 - r * sy - j) // italic if italic else 0
                        px = x + (left + col) * sx + lean
                        pixels.extend((px + i, y + r * sy + j, r) for i in range(thickness))
        return pixels

    # --- checks

    def problems(self, pic: Picture, e: dict) -> list[str]:
        """What keeps an edit (in picture coordinates) from being drawn."""
        found = []
        if "text" in e:
            font_name = e.get("font", DEFAULT_FONT)
            g = self.glyphs(font_name)
            bx, by, bw, bh = e["box"]
            try:
                missing = [c for _, _, c in self.layout(e) if c not in g.font.glyph]
            except ImageError as err:
                return [*found, str(err)]
            if missing:
                return [*found, *(f"no letter {c:#x} in {font_name}" for c in missing)]
            for px, py, _ in self.ink(e):
                if not (bx <= px < bx + bw and by <= py < by + bh):
                    return [*found, f"{e['text']!r} does not fit in {e['box']}"]
        if "draw" in e:
            try:
                w, h, _ = self.stamp(e["draw"])
            except (OSError, PngError) as err:
                return [*found, f"draw {e['draw']}: {err}"]
            x, y = e["at"]
            if _outside((x, y, w, h), pic.w, pic.h):
                found.append(f"draw {e['draw']} ({w}x{h} at {x}, {y}) outside the {pic.w}x{pic.h} picture")
        for key in RECT_KEYS:
            if key in e and _outside(e[key], pic.w, pic.h):
                found.append(f"{key} {e[key]} outside the {pic.w}x{pic.h} picture")
        if "keep" in e:
            b = self.base
            if b is None or (b.w, b.h, b.bpp, b.pal) != (pic.w, pic.h, pic.bpp, pic.pal):
                found.append("keep: the mod's picture has another size or palette")
        if "rows" in e and not 0 <= e["rows"][0] <= e["rows"][1] < pic.h:
            found.append(f"rows {e['rows']} outside the {pic.w}x{pic.h} picture")
        return found

    # --- drawing

    def paint(self, pic: Picture, e: dict):
        """Apply one edit (in picture coordinates) to the picture's pixels."""
        if "erase" in e:
            self._erase(pic, e)
        if "keep" in e:
            x0, y0, w, h = e["keep"]
            for y in range(y0, y0 + h):
                pic.rows[y][x0:x0 + w] = self.base.rows[y][x0:x0 + w]
        if "draw" in e:
            self._draw_png(pic, e)
        if "text" in e:
            self._draw_text(pic, e)

    def _erase(self, pic: Picture, e: dict) -> None:
        rows = pic.rows
        x0, y0, w, h = e["erase"]
        ink = set(e.get("ink", ()))
        if pic.bpp == 4:
            def is_ink(v: int) -> bool:
                return v % 16 in ink
        else:
            def is_ink(v: int) -> bool:
                return v in ink
        for y in range(y0, y0 + h):
            row = rows[y]
            if "rows" in e:
                # copy from a band of clean rows, cycling through it from the top of the rectangle
                top, bottom = e["rows"]
                band = rows[top + (y - y0) % (bottom - top + 1)]
                for x in range(x0, x0 + w):
                    if not ink or is_ink(row[x]):
                        row[x] = band[x]
                continue
            if not ink:
                row[x0:x0 + w] = [row[e.get("from", x0 - 1)]] * w
                continue
            before = list(row)
            clean = self.other(e["under"]).rows[y] if "under" in e else None
            for x in range(x0, x0 + w):
                if not is_ink(before[x]):
                    continue
                if clean and not is_ink(clean[x]):
                    row[x] = clean[x]
                    continue
                row[x] = self._nearest_clean(before, x, pic.w, is_ink, row[x])

    @staticmethod
    def _nearest_clean(before: list[int], x: int, width: int, is_ink, fallback: int) -> int:
        """The closest pixel of the row (left first) that is not ink; fallback if there is none."""
        for d in range(1, width):
            for k in (x - d, x + d):
                if 0 <= k < width and not is_ink(before[k]):
                    return before[k]
        return fallback

    def _draw_png(self, pic: Picture, e: dict) -> None:
        _, _, stamp = self.stamp(e["draw"])
        x0, y0 = e["at"]
        for dy, line in enumerate(stamp):
            for dx, (r, g, b, a) in enumerate(line):
                if a >= 128:
                    pic.rows[y0 + dy][x0 + dx] = pic.nearest(x0 + dx, y0 + dy, (r, g, b))

    def _draw_text(self, pic: Picture, e: dict) -> None:
        shades = e["colour"] if isinstance(e["colour"], list) else [e["colour"]]
        letters = [(x, y, shades[min(r, len(shades) - 1)]) for x, y, r in self.ink(e)]
        under = []
        if "shadow" in e:
            under = [(x + dx, y + dy, e["shadow"]) for x, y, _ in letters for dx, dy in SHADOW]
        if "outline" in e:
            rings = e["outline"] if isinstance(e["outline"], list) else [e["outline"]]
            filled = {(x, y) for x, y, _ in letters}
            for colour in rings:  # each ring wraps the letters and the rings already drawn
                ring = {(x + dx, y + dy) for x, y in filled for dx, dy in OUTLINE} - filled
                under = [(x, y, colour) for x, y in ring] + under
                filled |= ring
        for x, y, colour in under + letters:
            if 0 <= x < pic.w and 0 <= y < pic.h:
                pic.rows[y][x] = pic.bank(x, y) + colour


def edits_of(folder: Path) -> dict:
    """The images.json of a translation folder ({} without one)."""
    path = folder / IMAGES
    if not path.exists():
        return {}
    try:
        return json.loads(path.read_text(encoding="utf-8"))
    except json.JSONDecodeError as e:
        sys.exit(f"error: {path}: not valid JSON ({e})")


def redrawn_pictures(folder: Path) -> dict[tuple[str, str], Path]:
    """(archive, entry) -> PNG of the pictures a translation folder redraws whole (images/)."""
    pictures_dir = folder / PICTURES
    if not pictures_dir.is_dir():
        return {}
    return {(png.parent.relative_to(pictures_dir).as_posix(), png.stem): png
            for png in sorted(pictures_dir.rglob("*.png"))}


def placed(pic: Picture, e: dict) -> list[dict]:
    """An edit in picture coordinates: one copy per frame it names (or the edit itself)."""
    if "frames" not in e:
        return [e]
    copies = []
    for f in e["frames"]:
        if not 0 <= f < len(pic.frames):
            raise ImageError(f"no frame {f} (the picture has {len(pic.frames)})")
        fx, fy, fw, fh = pic.frames[f]
        copy = {k: v for k, v in e.items() if k != "frames"}
        if "at" in e:
            copy["at"] = [e["at"][0] + fx, e["at"][1] + fy]
        for key in RECT_KEYS:
            if key not in e:
                continue
            x, y, w, h = e[key]
            if x + w > fw or y + h > fh:
                raise ImageError(f"{key} {e[key]} outside frame {f} ({fw}x{fh})")
            copy[key] = [x + fx, y + fy, w, h]
        if "from" in e:
            copy["from"] = e["from"] + fx
        if "rows" in e:
            copy["rows"] = [r + fy for r in e["rows"]]
        copies.append(copy)
    return copies


def _edit_list(spec) -> list:
    """The edits of an entry: a plain list, or {"width": cells, "edits": [...]}."""
    return spec["edits"] if isinstance(spec, dict) else spec


def pictures(game: Game, folder: Path):
    """Yield (archive, {entry: edited Picture}, problems) for each archive a translation touches:
    the retail picture, redrawn from the folder's images/ when it has a PNG for it,
    then with the edits of images.json."""
    painter = Painter(game, folder)
    wanted = edits_of(folder)
    redrawn = redrawn_pictures(folder)
    for arc, name in redrawn:
        wanted.setdefault(arc, {})
    for arc, name in redrawn:
        wanted[arc].setdefault(name, [])
    for arc, entries in wanted.items():
        try:
            kind, stored = load(game.retail, arc)
        except (SystemExit, ImageError) as e:
            yield arc, {}, [f"{arc}: not an archive of pictures ({e})"]
            continue
        stored = dict(stored)
        modded = None  # the mod's entries, loaded once an edit needs "keep"
        done: dict[str, Picture] = {}
        bad: list[str] = []
        for name, spec in entries.items():
            if name not in stored:
                bad.append(f"{arc}: no entry {name}")
                continue
            width = spec.get("width") if isinstance(spec, dict) else None
            pic = Picture(stored[name], kind, width)
            painter.base = None
            if any("keep" in e for e in _edit_list(spec)):
                if modded is None:
                    modded = dict(load(game.modded, arc)[1])
                painter.base = Picture(modded[name], kind, width) if name in modded else None
            if (arc, name) in redrawn:
                try:
                    approximated = pic.draw_png(redrawn[arc, name].read_bytes())
                except (ImageError, PngError) as e:
                    bad.append(f"{arc}:{name}: {e}")
                    continue
                if approximated:
                    print(f"{arc}:{name}: {approximated} pixels of colours not in its palette took the nearest")
            for edit in _edit_list(spec):
                try:
                    copies = placed(pic, edit)
                except ImageError as err:
                    bad.append(f"{arc}:{name}: {err}")
                    continue
                for e in copies:
                    bad.extend(f"{arc}:{name}: {p}" for p in painter.problems(pic, e))
                    if not bad:  # once something is wrong, nothing more is drawn in the archive
                        painter.paint(pic, e)
            done[name] = pic
        yield arc, done, bad


def cmd_check(args) -> int:
    return 1 if check(args.image, args.dir, args.translations, args.png, args.scale) else 0


def check(image: Path, mod: Path, folder: Path, png: Path | None = None, scale: int = 1) -> int:
    """The number of problems in a translation's edited images (png: also write them there)."""
    game = open_game(image, mod)
    if png:
        under_build(png)
    problems = pictures_seen = 0
    for arc, done, bad in pictures(game, folder):
        for line in bad:
            print(line)
        if png:
            for name, pic in done.items():
                target = png / arc / f"{name}.png"
                target.parent.mkdir(parents=True, exist_ok=True)
                target.write_bytes(pic.png(scale))
        problems += len(bad)
        pictures_seen += len(done)
    print(f"{pictures_seen} pictures, {problems} problems")
    return problems


def cmd_apply(args) -> int:
    return apply(args.image, args.dir, args.translations)


def apply(image: Path, mod: Path, folder: Path) -> int:
    """Write a translation's edited images into the mod as patches; 1 when some have problems."""
    game = open_game(image, mod)
    incomplete = False
    for arc, done, bad in pictures(game, folder):
        if bad:
            for line in bad:
                print(line)
            incomplete = True
            continue
        encoded = {name: pic.encode() for name, pic in done.items()}
        for rel, data in save(game.modded, arc, encoded).items():
            if write_file(mod, game, rel, data):
                print(f"{rel}: changed")
    if incomplete:
        print("some archives were not written: fix the problems first")
        return 1
    print(f"{mod}: done; raise the version in mod.ini and check with tools/mod.py check")
    return 0


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0],
                                     formatter_class=argparse.RawDescriptionHelpFormatter, epilog=__doc__)
    commands = parser.add_subparsers(dest="command", required=True)

    export = commands.add_parser("export", help="the pictures as PNG, to look at (writes under build/)")
    export.add_argument("image", type=Path, help="the game data package (build/ie2fr.pak) or the retail .nds")
    export.add_argument("dir", type=Path, help="the mod folder")
    export.add_argument("out", type=Path, help="a folder under build/")
    export.add_argument("--only", help="archives, e.g. 'pic2d/menu/MMSlot*' or 'pic3d/menu_MovieView'")
    export.add_argument("--retail", action="store_true", help="the retail pictures, not the mod's")
    export.add_argument("--scale", type=int, default=1)
    export.set_defaults(fn=cmd_export)

    check_cmd = commands.add_parser("check", help="what in the translated images does not fit")
    apply_cmd = commands.add_parser("apply", help="write the translated images into the mod, as patches")
    for sub, fn in ((check_cmd, cmd_check), (apply_cmd, cmd_apply)):
        sub.add_argument("image", type=Path)
        sub.add_argument("dir", type=Path)
        sub.add_argument("translations", type=Path)
        if sub is check_cmd:
            sub.add_argument("--png", type=Path, help="write the edited pictures here (under build/)")
            sub.add_argument("--scale", type=int, default=1)
        sub.set_defaults(fn=fn)

    args = parser.parse_args()
    return args.fn(args)


if __name__ == "__main__":
    sys.exit(main())
