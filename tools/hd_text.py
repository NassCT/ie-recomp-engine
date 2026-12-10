#!/usr/bin/env python3
"""IE2's HD text mod: the game's letters drawn again at the window's resolution (roadmap 3.5).

  python3 tools/hd_text.py build/ie2fr.pak            # writes config/ie2fr/mods/TexteHD
  python3 tools/hd_text.py retail.nds --out <folder>

The HD text engine (runtime/src/text_hd.cpp) draws each letter of the game's fonts with a
TrueType font of a mod, fitted into the game's letter (docs/modding/MODS.md, "HD text"). The mod
says, for each font of the game (FONT8, FONT12, FONT12T), the Unicode character of each of its
glyphs in order: this tool reads the order from the game's fonts (data_iz/font/*.NFTR) and the
characters from their codes: ASCII; IE2's own one-byte letters, A1-DF (config/ie2fr/charset.tsv:
é, à, ç, œ, €...); and Shift-JIS for two bytes (full-width letters and punctuation taken to
their plain form, kana kept: a letter the TrueType font does not have stays as the game draws it).

The mod holds no game data: its fonts.json is a list of Unicode characters, its fonts are under
the SIL Open Font License (Atkinson Hyperlegible, Rubik), with their licences. tools/release.py
puts it in the package as mods/TexteHD (the player turns it on in the launcher's Mods page and
picks the font there or in the pause menu).
"""

import argparse
import json
import shutil
import sys
import unicodedata
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
import mod as modtool  # noqa: E402  (tools/mod.py)
from ntr.font import Nftr  # noqa: E402
from ntr.games import catalog, mod_games  # noqa: E402

ROOT = Path(__file__).resolve().parent.parent
FONTS = ("FONT8", "FONT12", "FONT12T")  # RUBI8 (furigana) has two glyphs in IE2: nothing to draw
# (id, name, file, licence): the choices of the mod's "Police du texte (HD)" option. The fonts
# and their licences are kept in the mod itself (read before it is written again).
FONTS_DIR = ROOT / "config" / "ie2fr" / "mods" / "TexteHD" / "hd"
TTF = [("atkinson-hyperlegible", "Atkinson Hyperlegible", FONTS_DIR / "AtkinsonHyperlegible-Regular.ttf",
        FONTS_DIR / "OFL-atkinson-hyperlegible.txt"),
       ("rubik", "Rubik", FONTS_DIR / "Rubik-Regular.ttf", FONTS_DIR / "OFL-rubik.txt")]


# The mod's name and description, by the game's interface language.
MOD_TEXT = {
    "fr": ("Texte HD", "Les lettres du jeu redessinées en haute résolution (Atkinson Hyperlegible ou Rubik), "
                       "à la même place. Visible avec la 3D au-dessus de 1×."),
    "en": ("HD Text", "The game's letters drawn again at high resolution (Atkinson Hyperlegible or Rubik), "
                      "in the same place. Visible with the 3D resolution above 1×."),
}


def charset(game: str) -> dict[int, str]:
    out = {}
    for line in (ROOT / "config" / game / "charset.tsv").read_text(encoding="utf-8").splitlines():
        if line and not line.startswith("#"):
            code, ch = line.split("\t")
            out[int(code, 16)] = ch
    return out


def character(code: int, one_byte: dict[int, str]) -> int:
    """The Unicode character of a code of the game's font, or 0 (a blank, or no letter)."""
    if code < 0x80:
        ch = chr(code)
    elif code < 0x100:
        ch = one_byte.get(code, "")
    else:
        try:
            ch = bytes((code >> 8, code & 0xFF)).decode("cp932")
        except UnicodeDecodeError:
            ch = ""
    ch = unicodedata.normalize("NFKC", ch)
    return ord(ch) if len(ch) == 1 and ch.isprintable() and not ch.isspace() else 0


def codepoints(f: Nftr, one_byte: dict[int, str]) -> list[int]:
    out = [0] * len(f.glyphs)
    for code, g in sorted(f.codes.items(), reverse=True):  # the lowest code of a glyph wins
        out[g] = character(code, one_byte)
    return out


def files(image: Path, game: str) -> dict[str, bytes]:
    """The mod's files, by path."""
    rom = modtool.load_image(image)
    one_byte = charset(game)
    fonts = {}
    for name in FONTS:
        data = modtool.original(rom, f"files/data_iz/font/{name}.NFTR")
        if data is None:
            sys.exit(f"error: data_iz/font/{name}.NFTR is not in {image}")
        fonts[name] = codepoints(Nftr.read(data), one_byte)
    doc = {}
    out: dict[str, bytes] = {}
    for fid, title, ttf, licence in TTF:
        doc[fid] = {"name": title, "fonts": {n: {"file": f"hd/{ttf.name}", "codepoints": cps} for n, cps in fonts.items()}}
        out[f"hd/{ttf.name}"] = ttf.read_bytes()
        out[f"hd/OFL-{fid}.txt"] = licence.read_bytes()
    out["hd/fonts.json"] = (json.dumps(doc, ensure_ascii=False, separators=(",", ":")) + "\n").encode("utf-8")
    settings = {"settings": [{
        "id": "hd_font",
        "label": {"en": "Text font (HD)", "fr": "Police du texte (HD)"},
        "hint": {"en": "Drawn at the high resolution, with the 3D resolution above 1×. The text stays in the same place.",
                 "fr": "Dessinée en haute résolution, avec la 3D au-dessus de 1×. Le texte reste au même endroit."},
        "default": "default",  # the game's letters stay until the player picks a font (owner's choice)
        "options": [{"id": "default", "label": {"en": "The game's letters", "fr": "Les lettres du jeu"}}]
                   + [{"id": fid, "label": title} for fid, title, _, _ in TTF]}]}
    out["settings.json"] = (json.dumps(settings, ensure_ascii=False, indent=2) + "\n").encode("utf-8")
    # In the language of the game's cartridges (dumps.json ui_language): French for ie2fr,
    # English for the European ones (ie2en).
    name, description = MOD_TEXT.get(catalog(game).get("ui_language", "en"), MOD_TEXT["en"])
    out["mod.ini"] = (
        "; Made by tools/hd_text.py: change it there.\n"
        "[mod]\n"
        f"name = {name}\n"
        "version = 1.0\n"
        "author = ie2-recomp\n"
        f"description = {description}\n"
        f"game = {mod_games(game)}\n").encode("utf-8")
    return out


def main() -> int:
    ap = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    ap.add_argument("image", type=Path, help="the game data package (ie2firestorm.pak, build/ie2fr.pak) or the dump")
    ap.add_argument("--game", default="ie2fr")
    ap.add_argument("--out", type=Path, help="the mod's folder (default config/<game>/mods/TexteHD)")
    args = ap.parse_args()
    out = args.out or ROOT / "config" / args.game / "mods" / "TexteHD"
    made = files(args.image, args.game)
    shutil.rmtree(out, ignore_errors=True)
    for rel, data in made.items():
        (out / rel).parent.mkdir(parents=True, exist_ok=True)
        (out / rel).write_bytes(data)
    print(f"{out}: {len(made)} files")
    return 0


if __name__ == "__main__":
    sys.exit(main())
