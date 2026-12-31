#!/usr/bin/env python3
"""Checks a kit of tools/release.py before it goes anywhere (roadmap 2.7.d).

  python3 tools/check_package.py build/release/ie-recomp-kit-0.1.58-windows.zip [...]
  python3 tools/check_package.py --android build/release/ie-recomp-kit-0.1.62-android.zip [...]

Refused: anything that could be game data or game code (a dump, a save, a savestate, the data
package, generated code, a game executable, pictures other than the icons), a file outside the
zip's single top folder, and a zip without its required tools or Android add-on files (including
checking nested runtime.apk entries in --android mode). The game is built on the player's PC from
their own dump by the launcher (IE Recomp); the kit holds only the project's own code and tools.
"""
import argparse
import sys
import zipfile
from pathlib import PurePosixPath

# Game data and saves: dumps, saves, savestates, the game's data package, extracted files, game modules.
FORBIDDEN_SUFFIXES = {".nds", ".srl", ".3ds", ".cci", ".cia", ".sav", ".dsv", ".state", ".pak", ".narc",
                      ".bin", ".sdat", ".mods", ".bmp", ".png", ".jpg", ".wav", ".iemod"}
APK_FORBIDDEN_SUFFIXES = FORBIDDEN_SUFFIXES - {".png", ".bmp", ".jpg"}
# Code made from the game: the recompiler's output, the game built from it, Android game modules.
# ie2/ie2en/ie2it/ie2es for IE2's French, English, Italian and Spanish cartridges, ie1/ie1en/ie1it/ie1es/ie1jp
# for IE1's; boej, the name older builds used.
GAME_STEMS = ("boej", "ie2", "ie2en", "ie2it", "ie2es", "ie1", "ie1en", "ie1it", "ie1es", "ie1jp")
FORBIDDEN_NAMES = (
    {"funcs.h", "registry.c", "registry.cpp", "libmain.so", "module.json"}
    | {stem + ext for stem in GAME_STEMS for ext in ("", ".exe", ".pdb")}
    | {f"lib{stem}.so" for stem in GAME_STEMS}
)
FORBIDDEN_PARTS = {"gen", "extract", "dsd-ie2fr", "dsd-ie2en", "dsd-ie2it", "dsd-ie2es",
                   "dsd-ie1", "dsd-ie1en", "dsd-ie1it", "dsd-ie1es", "dsd-ie1jp", "savestates"}
# Pictures the project ships itself: the window icon and the achievements' icons.
ALLOWED_PICTURES = ("achievements/",)
ANDROID_REQUIRED = (
    "android/runtime.apk",
    "android/ndk.txt",
    "android/ndk-license.txt",
    "android/sdl3/lib/libSDL3.so",
)
APK_REQUIRED = (
    "AndroidManifest.xml",
    "classes.dex",
    "lib/arm64-v8a/libSDL3.so",
    "lib/arm64-v8a/libie_recomp_host.so",
)
APK_ALLOWED_IE_LIBS = {"libie_recomp_host.so", "libie_recomp_3ds_host.so"}


def _is_unsafe_zip_path(name: str) -> bool:
    if not name or name.startswith("/") or "\\" in name or "\x00" in name:
        return True
    parts = name.split("/")
    return any(part in ("", ".", "..") for part in parts)


def _check_entries(names: list[str], *, allow_pictures: bool = True) -> list[str]:
    out = []
    tops = {n.split("/", 1)[0] for n in names}
    if len(tops) != 1:
        out.append(f"more than one top folder: {sorted(tops)}")
    for name in names:
        if _is_unsafe_zip_path(name):
            out.append(f"unsafe path: {name}")
            continue
        p = PurePosixPath(name)
        # A game's own files are in games/<game>/ too (tools/release.py).
        inner = "/".join(p.parts[3:]) if p.parts[1:2] == ("games",) else "/".join(p.parts[1:])
        picture_ok = allow_pictures and p.suffix.lower() in {".png", ".bmp"} and inner.startswith(ALLOWED_PICTURES)
        if p.suffix.lower() in FORBIDDEN_SUFFIXES and not picture_ok:
            out.append(f"forbidden file type: {name}")
        if p.name.lower() in FORBIDDEN_NAMES:
            out.append(f"game file: {name}")
        if p.suffix.lower() == ".so" and p.name.lower().startswith("libie") and p.name.lower() not in APK_ALLOWED_IE_LIBS:
            out.append(f"game library: {name}")
        if FORBIDDEN_PARTS & set(p.parts[1:-1]):
            out.append(f"game folder: {name}")
    return out


def problems_in_apk(apk_name: str, names: list[str]) -> list[str]:
    """Checks the entries of a runtime APK (no game data, no game code, required runtime files)."""
    out = []
    for name in names:
        if _is_unsafe_zip_path(name):
            out.append(f"unsafe path in {apk_name}: {name}")
            continue
        p = PurePosixPath(name)
        if name.startswith("assets/game/"):
            out.append(f"game asset in {apk_name}: {name}")
        suffix = p.suffix.lower()
        if suffix in APK_FORBIDDEN_SUFFIXES:
            out.append(f"forbidden file type in {apk_name}: {name}")
        if suffix in {".png", ".bmp", ".jpg"} and not name.startswith("res/"):
            out.append(f"unexpected picture in {apk_name}: {name}")
        if p.name.lower() in FORBIDDEN_NAMES:
            out.append(f"game file in {apk_name}: {name}")
        if suffix == ".so" and (p.name.lower().startswith("libie") and p.name.lower() not in APK_ALLOWED_IE_LIBS
                                or p.name.lower() in {"ie3_eur.so", "ie3_eur_upd.so", "iego_eur.so", "iego_eur_upd.so"}):
            out.append(f"game library in {apk_name}: {name}")
        if p.name.lower() == "libie_recomp_3ds_host.so" and name != "lib/arm64-v8a/libie_recomp_3ds_host.so":
            out.append(f"unexpected 3DS host path in {apk_name}: {name}")
        if FORBIDDEN_PARTS & set(p.parts[:-1]):
            out.append(f"game folder in {apk_name}: {name}")
    name_set = set(names)
    for needed in APK_REQUIRED:
        if needed not in name_set:
            out.append(f"{needed} missing in {apk_name}")
    return out


def _zip_entry_names(z: zipfile.ZipFile) -> list[str]:
    """Collects ZIP entry names without losing raw unsafe paths on Windows.

    Python's ZipInfo.__init__ replaces os.sep ('\\' on Windows) with '/' and truncates at
    NUL bytes in ZipInfo.filename while keeping the untouched archive header name in
    ZipInfo.orig_filename. Inspecting both keeps unsafe-path checks consistent across OSes.
    """
    names: list[str] = []
    for info in z.infolist():
        raw = getattr(info, "orig_filename", info.filename)
        raw_is_safe_dir = raw.endswith("/") and not _is_unsafe_zip_path(raw[:-1])
        if not raw_is_safe_dir:
            names.append(raw)
        if info.filename != raw and not (info.filename.endswith("/") and not _is_unsafe_zip_path(info.filename[:-1])):
            names.append(info.filename)
    return names


def problems(path: str, *, android: bool = False) -> list[str]:
    with zipfile.ZipFile(path) as z:
        names = _zip_entry_names(z)
        if not android:
            return problems_in(names)
        posix_path = PurePosixPath(path.replace("\\", "/"))
        if posix_path.suffix.lower() == ".apk":
            return problems_in_apk(posix_path.name, names)
        out = _check_entries(names, allow_pictures=False)
        rel_map = {"/".join(PurePosixPath(n).parts[1:]): n for n in names}
        for needed in ANDROID_REQUIRED:
            if needed not in rel_map:
                out.append(f"{needed} missing")
        for info in z.infolist():
            raw = getattr(info, "orig_filename", info.filename)
            if raw.endswith("/") and not _is_unsafe_zip_path(raw[:-1]):
                continue
            if not _is_unsafe_zip_path(raw) and PurePosixPath(info.filename).suffix.lower() == ".apk":
                with z.open(info) as raw_apk, zipfile.ZipFile(raw_apk) as apk:
                    inner = _zip_entry_names(apk)
                out.extend(problems_in_apk(raw, inner))
        return out


def problems_in(names: list[str]) -> list[str]:
    """The same checks on a list of files ("<top>/<path>")."""
    out = _check_entries(names, allow_pictures=True)
    for needed in ("ntr-recomp", "dsd"):
        if not any(PurePosixPath(n).stem == needed for n in names):
            out.append(f"{needed} missing")
    return out


def main(argv: list[str] | None = None) -> int:
    parser = argparse.ArgumentParser(description="Check release kits for game data and game code.")
    parser.add_argument("--android", action="store_true", help="check Android add-on archives and nested APKs")
    parser.add_argument("archives", nargs="*", help="kit .zip path(s)")
    args = parser.parse_args(argv)
    if not args.archives:
        print(__doc__.strip())
        return 2
    bad = 0
    for path in args.archives:
        found = problems(path, android=args.android)
        print(f"{path}: {'OK' if not found else f'{len(found)} problem(s)'}")
        for line in found:
            print(f"  {line}")
        bad += bool(found)
    return 1 if bad else 0


if __name__ == "__main__":
    sys.exit(main())
