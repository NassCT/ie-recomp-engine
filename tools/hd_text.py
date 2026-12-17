#!/usr/bin/env python3
"""IE2's HD text mod: the game's letters drawn again at the window's resolution (roadmap 3.5).

  python3 tools/hd_text.py build/ie2fr.pak            # writes config/ie2fr/mods/TexteHD (MOD_IDS)
  python3 tools/hd_text.py retail.nds --out <folder>
  python3 tools/hd_text.py --text-only --game ie2en    # only mod.ini and settings.json again

The HD text engine (runtime/src/text_hd.cpp) draws each letter of the game's fonts with a
TrueType font of a mod, fitted into the game's letter (docs/modding/MODS.md, "HD text"). The mod
says, for each font of the game (FONT8, FONT12, FONT12T), the Unicode character of each of its
glyphs in order: this tool reads the order from the game's fonts (data_iz/font/*.NFTR) and the
characters from their codes: ASCII; IE2's own one-byte letters, A1-DF (config/ie2fr/charset.tsv:
é, à, ç, œ, €...); and Shift-JIS for two bytes (full-width letters and punctuation taken to
their plain form, kana kept: a letter the TrueType font does not have stays as the game draws it).

The mod holds no game data: its fonts.json is a list of Unicode characters, its fonts are under
the SIL Open Font License (Atkinson Hyperlegible, Rubik), with their licences. tools/release.py
puts it in the package as mods/TexteHD (the launcher turns it on the first time it sees it; the
player picks the font in the pause menu's Mods page).

What the mod does by default: nothing visible. Its "hd_font" option starts on "default", « the
game's letters », which loads no TrueType font (runtime/src/mods.cpp, mods_apply_settings): the
text stays exactly as the DS draws it, pixels included. Only a font picked in the options
(Atkinson Hyperlegible or Rubik) redraws the text, with that font's letters (owner's choice: the
game's font is not replaced by default). The name and description say so.

The folder name, TexteHD (TexteHD-en for the European cartridges, MOD_IDS), is the mod's id
(launcher: enabled list, "comes with the game"; regress.py cases) and the key of the player's choices in <stem>.ini ("TexteHD / hd_font"): keep
it. Engines before 0.1.32 keyed them by the [mod] name ("Texte HD / hd_font"); the runtime still
reads those and moves them under the id, for the current name and every name in FORMER_NAMES.
When the name changes, add the old one there. The ids differ from game to game because the
launcher puts the mods of every game of the kit in one mods/ folder (shared by all versions):
tools/release.py refuses two games with a mod of the same id.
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


# The mod's id (its folder) for each game: unique across the kit's games.
MOD_IDS = {"ie2fr": "TexteHD", "ie2en": "TexteHD-en", "ie2it": "TexteHD-it", "ie2es": "TexteHD-es"}


def mod_id(game: str) -> str:
    return MOD_IDS.get(game, f"TexteHD-{game}")


# Names the mod had before, in every language (mod.ini former_names): a choice stored under one
# of them is kept (runtime/src/mod_settings.cpp, mod_settings_migrate).
FORMER_NAMES = ["Texte HD", "HD Text"]

# The mod's name and description, by the game's interface language. mod.ini has one name and
# one description (no per-language keys in the runtime or the launcher): they are written in the
# language of the game's cartridges.
MOD_TEXT = {
    "fr": ("Texte HD (police au choix)",
           "Redessine le texte du jeu en haute résolution, à la même place, avec la police choisie dans "
           "les options du mod (Atkinson Hyperlegible ou Rubik). Par défaut, « Les lettres du jeu » : "
           "rien n'est remplacé, le texte reste celui de la DS. Visible avec la 3D au-dessus de ×1."),
    "en": ("HD text (choose a font)",
           "Draws the game's text again at high resolution, in the same place, with the font chosen in "
           "the mod's options (Atkinson Hyperlegible or Rubik). By default, \"The game's letters\": "
           "nothing is replaced, the text stays the DS's. Visible with the 3D resolution above ×1."),
    "it": ("Testo HD (carattere a scelta)",
           "Ridisegna il testo del gioco ad alta risoluzione, allo stesso posto, con il carattere scelto "
           "nelle opzioni della mod (Atkinson Hyperlegible o Rubik). Di base, «Le lettere del gioco»: "
           "non si sostituisce niente, il testo resta quello del DS. Visibile con il 3D sopra ×1."),
    "ja": ("HD テキスト（フォントを選択）",
           "MOD のオプションで選んだフォント（Atkinson Hyperlegible または Rubik）で、ゲームの文字を"
           "同じ位置に高解像度で描き直します。標準は「ゲームの文字」で、何も置き換えず、DS のままの"
           "文字です。3D 解像度が ×1 より上のときに見えます。"),
    "es": ("Texto HD (elige una fuente)",
           "Vuelve a dibujar el texto del juego en alta resolución, en el mismo sitio, con la fuente "
           "elegida en las opciones del mod (Atkinson Hyperlegible o Rubik). De forma predeterminada, "
           "«Las letras del juego»: no se sustituye nada y el texto sigue siendo el de la DS. Visible "
           "con la resolución 3D por encima de ×1."),
    "de": ("HD-Text (Schriftart wählen)",
           "Zeichnet den Spieltext in hoher Auflösung an derselben Stelle mit der in den Mod-Optionen "
           "gewählten Schriftart neu (Atkinson Hyperlegible oder Rubik). Standardmäßig „Die Buchstaben "
           "des Spiels“: Nichts wird ersetzt, der Text bleibt der des DS. Sichtbar ab 3D-Auflösung über ×1."),
}

# The mod's option, in every language of the interface.
SETTINGS_TEXT = {
    "label": {"en": "Text font (HD)", "fr": "Police du texte (HD)", "it": "Carattere del testo (HD)",
              "ja": "テキストのフォント（HD）", "es": "Fuente del texto (HD)", "de": "Textschriftart (HD)"},
    "hint": {"en": "\"The game's letters\" keeps the DS's text as it is. A font draws the text again at high "
                   "resolution, with the 3D resolution above ×1, in the same place.",
             "fr": "« Les lettres du jeu » garde le texte de la DS tel quel. Une police redessine le texte en "
                   "haute résolution, avec la 3D au-dessus de ×1, à la même place.",
             "it": "«Le lettere del gioco» lascia il testo del DS com’è. Un carattere ridisegna il testo ad "
                   "alta risoluzione, con il 3D sopra ×1, allo stesso posto.",
             "ja": "「ゲームの文字」は DS の文字をそのまま使います。フォントを選ぶと、3D 解像度が ×1 より上の"
                   "とき、同じ位置に高解像度で描き直します。",
             "es": "«Las letras del juego» deja el texto de la DS tal cual. Una fuente redibuja el texto en "
                   "alta resolución, con la resolución 3D por encima de ×1, en el mismo sitio.",
             "de": "„Die Buchstaben des Spiels“ behält den DS-Text unverändert bei. Eine Schriftart zeichnet "
                   "den Text ab 3D-Auflösung über ×1 an derselben Stelle in hoher Auflösung neu."},
    "default": {"en": "The game's letters (unchanged)", "fr": "Les lettres du jeu (inchangées)",
                "it": "Le lettere del gioco (invariate)", "ja": "ゲームの文字（そのまま）",
                "es": "Las letras del juego (sin cambios)", "de": "Die Buchstaben des Spiels (unverändert)"},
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
    out.update(text_files(game))
    return out


def text_files(game: str) -> dict[str, bytes]:
    """mod.ini and settings.json: they hold no game data, so they can be written again without
    the game (--text-only)."""
    out: dict[str, bytes] = {}
    settings = {"settings": [{
        "id": "hd_font",
        "label": SETTINGS_TEXT["label"],
        "hint": SETTINGS_TEXT["hint"],
        "default": "default",  # the game's letters stay until the player picks a font (owner's choice)
        "options": [{"id": "default", "label": SETTINGS_TEXT["default"]}]
                   + [{"id": fid, "label": title} for fid, title, _, _ in TTF]}]}
    out["settings.json"] = (json.dumps(settings, ensure_ascii=False, indent=2) + "\n").encode("utf-8")
    # In the language of the game's cartridges (dumps.json ui_language): French for ie2fr,
    # English for the European ones (ie2en).
    name, description = MOD_TEXT.get(catalog(game).get("ui_language", "en"), MOD_TEXT["en"])
    out["mod.ini"] = (
        "; Made by tools/hd_text.py: change it there.\n"
        "[mod]\n"
        f"name = {name}\n"
        f"former_names = {' | '.join(FORMER_NAMES)}\n"
        "version = 1.1\n"
        "author = ie2-recomp\n"
        f"description = {description}\n"
        f"game = {mod_games(game)}\n").encode("utf-8")
    return out


def main() -> int:
    ap = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    ap.add_argument("image", type=Path, nargs="?", help="the game data package (ie2firestorm.pak, build/ie2fr.pak) or the dump")
    ap.add_argument("--game", default="ie2fr")
    ap.add_argument("--out", type=Path, help="the mod's folder (default config/<game>/mods/<MOD_IDS[game]>)")
    ap.add_argument("--text-only", action="store_true",
                    help="write only mod.ini and settings.json into the existing mod (no game needed)")
    args = ap.parse_args()
    out = args.out or ROOT / "config" / args.game / "mods" / mod_id(args.game)
    if args.text_only:
        if not (out / "hd" / "fonts.json").is_file():
            sys.exit(f"error: {out} has no hd/fonts.json: make the mod from the game first")
        made = text_files(args.game)
    elif args.image is None:
        sys.exit("error: give the game data package or the dump (or --text-only)")
    else:
        made = files(args.image, args.game)
        shutil.rmtree(out, ignore_errors=True)
    for rel, data in made.items():
        (out / rel).parent.mkdir(parents=True, exist_ok=True)
        (out / rel).write_bytes(data)
    print(f"{out}: {len(made)} files")
    return 0


if __name__ == "__main__":
    sys.exit(main())
