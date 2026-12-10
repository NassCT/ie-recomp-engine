#!/usr/bin/env python3
"""Checks a kit of tools/release.py before it goes anywhere (roadmap 2.7.d).

  python3 tools/check_package.py build/release/ie-recomp-kit-0.1.58-windows.zip [...]

Refused: anything that could be game data or game code (a dump, a save, a savestate, the data
package, generated code, a game executable, pictures other than the icons), a file outside the
zip's single top folder, and a zip without ntr-recomp or dsd. The game is built on the player's
PC from their own dump by the launcher (IE Recomp); the kit holds only the project's own code
and tools.
"""
import sys
import zipfile
from pathlib import PurePosixPath

# Game data and saves: dumps, saves, savestates, the game's data package, extracted files.
FORBIDDEN_SUFFIXES = {".nds", ".srl", ".sav", ".dsv", ".state", ".pak", ".narc", ".bin", ".sdat",
                      ".mods", ".bmp", ".png", ".jpg", ".wav"}
# Code made from the game: the recompiler's output, the game built from it.
# ie2 for IE2 (NTR_FILE_STEM, roadmap 2.1.b), ie2en for its English cartridges, ie1, ie1en and
# ie1it for IE1's French, English and Italian cartridges; boej, the name older builds used.
GAME_STEMS = ("boej", "ie2", "ie2en", "ie1", "ie1en", "ie1it")
FORBIDDEN_NAMES = {"funcs.h"} | {stem + ext for stem in GAME_STEMS for ext in ("", ".exe", ".pdb")}
FORBIDDEN_PARTS = {"gen", "extract", "dsd-ie2fr", "dsd-ie2en", "dsd-ie1", "dsd-ie1en", "dsd-ie1it", "savestates"}
# Pictures the project ships itself: the window icon and the achievements' icons.
ALLOWED_PICTURES = ("achievements/",)


def problems(path: str) -> list[str]:
    with zipfile.ZipFile(path) as z:
        return problems_in([n for n in z.namelist() if not n.endswith("/")])


def problems_in(names: list[str]) -> list[str]:
    """The same checks on a list of files ("<top>/<path>")."""
    out = []
    tops = {n.split("/", 1)[0] for n in names}
    if len(tops) != 1:
        out.append(f"more than one top folder: {sorted(tops)}")
    top = next(iter(tops)) if tops else ""
    for name in names:
        p = PurePosixPath(name)
        # A game's own files are in games/<game>/ too (tools/release.py).
        inner = "/".join(p.parts[3:]) if p.parts[1:2] == ("games",) else "/".join(p.parts[1:])
        picture_ok = p.suffix.lower() in {".png", ".bmp"} and inner.startswith(ALLOWED_PICTURES)
        if p.suffix.lower() in FORBIDDEN_SUFFIXES and not picture_ok:
            out.append(f"forbidden file type: {name}")
        if p.name.lower() in FORBIDDEN_NAMES:
            out.append(f"game file: {name}")
        if FORBIDDEN_PARTS & set(p.parts[1:-1]):
            out.append(f"game folder: {name}")
    for needed in ("ntr-recomp", "dsd"):
        if not any(PurePosixPath(n).stem == needed for n in names):
            out.append(f"{needed} missing")
    return out


def main() -> int:
    if len(sys.argv) < 2:
        print(__doc__.strip())
        return 2
    bad = 0
    for path in sys.argv[1:]:
        found = problems(path)
        print(f"{path}: {'OK' if not found else f'{len(found)} problem(s)'}")
        for line in found:
            print(f"  {line}")
        bad += bool(found)
    return 1 if bad else 0


if __name__ == "__main__":
    sys.exit(main())
