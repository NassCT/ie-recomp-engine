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
"""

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
)
BYTES_PER_LINE = 24
HEADER = ("// Made by tools/embed_font.py from runtime/ui/fonts/ (Kanit, Barlow Semi Condensed; SIL OFL 1.1). "
          "Do not edit.\n#pragma once\n\n")


def cpp_array(name: str, data: bytes) -> str:
    """An inline C++ byte array definition, BYTES_PER_LINE decimal values per line."""
    lines = []
    for start in range(0, len(data), BYTES_PER_LINE):
        chunk = data[start:start + BYTES_PER_LINE]
        lines.append("    " + ",".join(map(str, chunk)) + ",\n")
    body = "".join(lines) or "\n"  # an empty array keeps one blank line
    return f"inline const unsigned char {name}[{len(data)}] = {{\n" + body + "};\n"


def main() -> None:
    sections = [HEADER]
    for name, font in EMBEDDED:
        sections.append(cpp_array(name, (FONTS / f"{font}.ttf").read_bytes()) + "\n")
    OUT.write_text("".join(sections), newline="\n")
    print(f"{OUT.relative_to(ROOT)}: {OUT.stat().st_size // 1024} KB")


if __name__ == "__main__":
    main()
