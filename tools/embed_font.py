#!/usr/bin/env python3
"""The fonts of ntr-ui (the launcher and the pause menu) as a C++ header.

Usage:

  python3 tools/embed_font.py     # runtime/ui/fonts/*.ttf -> runtime/ui/fonts_embedded.h

The generated header is committed: players compile runtime/ui from the SDK (sdk/ui/) on
their own machine, where no generation step runs.

The fonts match the IE Recomp launcher (ie-recomp, src/assets/fonts) so that the pause menu
looks the same: Kanit Black Italic for titles, Kanit SemiBold Italic for buttons and menus,
Barlow Semi Condensed Medium for text and its Bold, all under the SIL OFL 1.1
(runtime/ui/fonts/OFL-*.txt). They are reduced to Latin with fontTools, for example:

  pyftsubset Kanit-BlackItalic.ttf --layout-features=kern,liga --output-file=Kanit-BlackItalic.ttf \\
      --unicodes=U+0020-007E,U+00A0-024F,U+2000-206F,U+20AC,U+2122,U+2190-21FF,U+2212,U+25A0-25FF

and likewise for the other three files.

Japanese (the interface's ja catalogue, runtime/ui/lang/ja.tsv) comes from Noto Sans JP Regular
(SIL OFL 1.1, runtime/ui/fonts/OFL-NotoSansJP.txt), merged into each of the four fonts by
runtime/ui/ui.cpp. It is reduced to the kana, the Japanese punctuation, the full-width forms and
the characters the catalogue and the achievements use (JAPANESE_RANGES and japanese_text()); after
a change of ja.tsv or of an achievements.json:

  python3 tools/embed_font.py --japanese path/to/NotoSansJP-Regular.ttf   # needs fontTools
  # or, from a file of the npm package @fontsource/noto-sans-jp (fontTools and brotli):
  python3 tools/embed_font.py --add-japanese .../noto-sans-jp-japanese-400-normal.woff2
  python3 tools/embed_font.py
"""

import argparse
import sys

from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
FONTS = ROOT / "runtime" / "ui" / "fonts"
OUT = ROOT / "runtime" / "ui" / "fonts_embedded.h"

# (C++ array name, font file name without .ttf), in header order.
EMBEDDED = (
    ("kTextFont", "BarlowSemiCondensed-Medium"),
    ("kBoldFont", "BarlowSemiCondensed-Bold"),
    ("kTitleFont", "Kanit-BlackItalic"),
    ("kLabelFont", "Kanit-SemiBoldItalic"),
    ("kJapaneseFont", "NotoSansJP-Subset"),
)
# Always kept in the Japanese font, whatever the catalogue uses: Japanese punctuation, hiragana,
# katakana and the full-width forms.
JAPANESE_RANGES = ((0x3000, 0x30FF), (0xFF00, 0xFFEF))
BYTES_PER_LINE = 24
HEADER = ("// Made by tools/embed_font.py from runtime/ui/fonts/ (Kanit, Barlow Semi Condensed, Noto Sans JP; "
          "SIL OFL 1.1). "
          "Do not edit.\n#pragma once\n\n")


def cpp_array(name: str, data: bytes) -> str:
    """An inline C++ byte array definition, BYTES_PER_LINE decimal values per line."""
    lines = []
    for start in range(0, len(data), BYTES_PER_LINE):
        chunk = data[start:start + BYTES_PER_LINE]
        lines.append("    " + ",".join(map(str, chunk)) + ",\n")
    body = "".join(lines) or "\n"  # an empty array keeps one blank line
    return f"inline const unsigned char {name}[{len(data)}] = {{\n" + body + "};\n"


def mod_settings_paths(root: Path = ROOT) -> list[Path]:
    """All mod settings.json files under mods/ and config/*/mods/."""
    found = set((root / "mods").glob("*/settings.json")) | set((root / "config").glob("*/mods/*/settings.json"))
    return sorted(found)


def japanese_text(root: Path = ROOT) -> str:
    """The characters of the ja catalogue, achievements and mod settings outside Latin (with 日本語)."""
    sys.path.insert(0, str(ROOT / "tools"))
    import ui_lang  # noqa: E402
    chars = set("日本語")
    ja_cat = root / "runtime" / "ui" / "lang" / "ja.tsv"
    if ja_cat.is_file():
        for text in ui_lang.read_catalogue(ja_cat).values():
            chars |= set(text)
    # The achievements' Japanese names and descriptions, drawn with the same fonts.
    import json  # noqa: E402
    for path in sorted((root / "config").glob("*/achievements/achievements.json")):
        for item in json.loads(path.read_text(encoding="utf-8")).get("achievements", []):
            for key in ("name", "description"):
                value = item.get(key)
                if isinstance(value, dict):
                    chars |= set(value.get("ja", ""))
    # Mod settings (labels, hints and option labels) in mods/*/settings.json and
    # config/*/mods/*/settings.json, also drawn in the pause menu.
    for path in mod_settings_paths(root):
        for setting in json.loads(path.read_text(encoding="utf-8")).get("settings", []):
            for key in ("label", "hint"):
                value = setting.get(key)
                if isinstance(value, dict):
                    chars |= set(value.get("ja", ""))
            for option in setting.get("options", []):
                value = option.get("label")
                if isinstance(value, dict):
                    chars |= set(value.get("ja", ""))
    return "".join(sorted(c for c in chars if ord(c) >= 0x2000))


def subset_japanese(source: Path) -> Path:
    """runtime/ui/fonts/NotoSansJP-Subset.ttf from the whole Noto Sans JP."""
    from fontTools import subset  # noqa: E402  (only needed here)
    unicodes = {ord(c) for c in japanese_text()}
    for lo, hi in JAPANESE_RANGES:
        unicodes |= set(range(lo, hi + 1))
    options = subset.Options()
    options.layout_features = ["kern", "palt", "vert"]
    options.name_IDs = ["*"]
    font = subset.load_font(str(source), options)
    sub = subset.Subsetter(options)
    sub.populate(unicodes=sorted(unicodes))
    sub.subset(font)
    out = FONTS / "NotoSansJP-Subset.ttf"
    subset.save_font(font, str(out), options)
    return out


def add_japanese(source: Path) -> list[str]:
    """Adds to NotoSansJP-Subset.ttf the characters japanese_text() uses and it lacks, taken from another file of
    Noto Sans JP (a .ttf or .woff2 of the same version, as in the npm package @fontsource/noto-sans-jp).
    Returns them; everything already in the font stays as it is."""
    from fontTools.pens.recordingPen import DecomposingRecordingPen  # noqa: E402  (only needed here)
    from fontTools.pens.ttGlyphPen import TTGlyphPen  # noqa: E402
    from fontTools.ttLib import TTFont  # noqa: E402
    out = FONTS / "NotoSansJP-Subset.ttf"
    font, full = TTFont(str(out)), TTFont(str(source))
    version = [f["name"].getDebugName(5) for f in (font, full)]
    if version[0] != version[1] or font["head"].unitsPerEm != full["head"].unitsPerEm:
        sys.exit(f"error: {source} is another version of the font: {version[1]}, not {version[0]}")
    cmap, glyphs = full.getBestCmap(), full.getGlyphSet()
    added = [c for c in japanese_text() if ord(c) not in font.getBestCmap()]
    unknown = [c for c in added if ord(c) not in cmap]
    if unknown:
        sys.exit(f"error: {source} does not have {''.join(unknown)}")
    order = font.getGlyphOrder()
    for c in added:
        name, old = f"uni{ord(c):04X}", cmap[ord(c)]
        drawing = DecomposingRecordingPen(glyphs)
        glyphs[old].draw(drawing)
        pen = TTGlyphPen(None)
        drawing.replay(pen)
        order = [*order, name]
        font.setGlyphOrder(order)
        font["glyf"][name] = pen.glyph()
        font["glyf"][name].recalcBounds(font["glyf"])
        for table in ("hmtx", "vmtx"):
            font[table][name] = full[table][old]
        for table in font["cmap"].tables:
            if table.isUnicode() and table.format != 14:
                table.cmap[ord(c)] = name
    if added:
        font.save(str(out))
    return added


def main() -> None:
    ap = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    ap.add_argument("--japanese", type=Path, help="Noto Sans JP Regular: write NotoSansJP-Subset.ttf from it")
    ap.add_argument("--add-japanese", type=Path, help="any Noto Sans JP Regular of the same version: only add what is missing")
    args = ap.parse_args()
    if args.add_japanese:
        print("added: " + ("".join(add_japanese(args.add_japanese)) or "nothing"))
        return
    if args.japanese:
        out = subset_japanese(args.japanese)
        print(f"{out.relative_to(ROOT)}: {out.stat().st_size // 1024} KB")
        return
    sections = [HEADER]
    for name, font in EMBEDDED:
        sections.append(cpp_array(name, (FONTS / f"{font}.ttf").read_bytes()) + "\n")
    OUT.write_text("".join(sections), newline="\n")
    print(f"{OUT.relative_to(ROOT)}: {OUT.stat().st_size // 1024} KB")


if __name__ == "__main__":
    main()
