#!/usr/bin/env python3
"""Build pipeline: manifest -> ntr-recomp -> generated C++ -> game executable.

Usage:

  python3 tools/build.py                   # native Release build of ie2fr in build/cmake-rel-ie2fr
                                           # (a Windows host uses Ninja and LLVM-MinGW clang)
  python3 tools/build.py --trace           # native RelWithDebInfo with function tracing, build/cmake-ie2fr
  python3 tools/build.py --windows         # ie2.exe cross-built with MinGW-w64, build/cmake-win-ie2fr
  python3 tools/build.py --windows --dist /mnt/c/Games/ie2   # same, then copy ie2.exe there
  python3 tools/build.py --game <game>     # another config/<game>, built in build/<dir>-<game>

Requirements, once per checkout: run tools/extract.py on the retail dump, then
"tools/analyze.py dsd" (docs/development/DEVELOPMENT.md). --windows also needs
x86_64-w64-mingw32-g++ on the PATH.

The game data package written by tools/extract.py (build/<game>.pak) is placed next to the
executable, and copied along with --dist, so the game starts with no arguments and no dump.

The kit for players (downloaded by the launcher, IE Recomp; no game code) is made by
tools/release.py.
"""

import argparse
import json
import os
import shutil
import subprocess
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
MINGW_TOOLCHAIN = ROOT / "cmake" / "toolchains" / "mingw-w64-x86_64.cmake"
DEFAULT_GAME = "ie2fr"
MINGW_COMPILER = "x86_64-w64-mingw32-g++"


def run(cmd):
    """Echo a command, then run it; a failure raises CalledProcessError."""
    args = [str(part) for part in cmd]
    print("+", " ".join(args), flush=True)
    subprocess.run(args, check=True)


def place(src: Path, dst: Path):
    """Make dst a hard link to src (no extra disk space), or a copy across file systems."""
    if dst.exists() and dst.stat().st_ino == src.stat().st_ino:
        return
    dst.unlink(missing_ok=True)
    try:
        os.link(src, dst)
    except OSError:
        shutil.copy2(src, dst)


def per_game(name: str, game: str) -> Path:
    """build/<name>-<game>: each game has its own folders (as tools/analyze.py)."""
    return ROOT / "build" / f"{name}-{game}"


def build_dirs(game: str, trace: bool = False, cross: bool = False) -> tuple[Path, Path, Path]:
    """The native build folder, the folder the game is built in, and the ntr-recomp work folder."""
    native = per_game("cmake" if trace else "cmake-rel", game)
    game_build = per_game("cmake-win", game) if cross else native
    return native, game_build, per_game("recomp", game)


def build_commands(game: str, windows_host: bool, trace: bool = False, cross: bool = False,
                   jobs: int = 4) -> list[list[str]]:
    """The commands main() runs, in order: manifest, ntr-recomp, generated code, game."""
    native, game_build, recomp = build_dirs(game, trace, cross)
    generated = recomp / "gen"

    options = ["-DNTR_TRACE=" + ("ON" if trace else "OFF"),
               "-DCMAKE_BUILD_TYPE=" + ("RelWithDebInfo" if trace else "Release"),
               "-DNTR_GAME=" + game, "-DNTR_GENERATED_DIR=" + str(generated)]

    native_options = list(options)
    if windows_host:
        # A native Windows build: without these CMake would pick Visual Studio or NMake. Linked
        # statically like cmake/toolchains/llvm-mingw-x86_64.cmake, so no libc++.dll is needed.
        native_options = ["-G", "Ninja", "-DCMAKE_CXX_COMPILER=clang++", "-DCMAKE_C_COMPILER=clang",
                          "-DCMAKE_EXE_LINKER_FLAGS=-static", *options]
    if cross:
        game_options = [*options, "-DNTR_BUILD_RECOMPILER=OFF", "-DCMAKE_TOOLCHAIN_FILE=" + str(MINGW_TOOLCHAIN)]
    else:
        game_options = native_options

    commands = [
        # The game is always given: analyze.py would otherwise use NTR_GAME from the environment.
        [sys.executable, "-I", ROOT / "tools" / "analyze.py", "--game", game, "manifest"],
        ["cmake", "-S", ROOT, "-B", native, *native_options],
        ["cmake", "--build", native, "--target", "ntr-recomp", "-j", jobs],
        # ntr-recomp runs on the build machine, so it always comes from the native build.
        [native / "recompiler" / "ntr-recomp", recomp / "manifest.tsv", generated],
        # Configured again so that the game target sees the generated sources.
        ["cmake", "-S", ROOT, "-B", game_build, *game_options],
        # The game's target is its file name (game/CMakeLists.txt).
        ["cmake", "--build", game_build, "--target", file_stem(game), "-j", jobs],
    ]
    return [[str(part) for part in cmd] for cmd in commands]


def sdl_dlls(game_build: Path, windows_exe: bool) -> list[Path]:
    """SDL3.dll from the SDL3-devel-*-mingw package, which a Windows executable needs beside it."""
    if not windows_exe:
        return []
    return list((game_build / "_deps").glob("sdl3_mingw-src/x86_64-w64-mingw32/bin/SDL3.dll"))


def file_stem(game: str) -> str:
    """The executable's name (NTR_FILE_STEM, roadmap item 2.1.b), the same for every version:
    the short_name of config/<game>/dumps.json (ie2)."""
    catalog = json.loads((ROOT / "config" / game / "dumps.json").read_text(encoding="utf-8"))
    return catalog["short_name"]


def canonical_stem(game: str) -> str:
    """The stem of the canonical version's files (ie2firestorm): its dump's stem, else the
    short_name."""
    catalog = json.loads((ROOT / "config" / game / "dumps.json").read_text(encoding="utf-8"))
    dump = next((d for d in catalog["dumps"] if d["variant"] == catalog.get("canonical")), {})
    return dump.get("stem") or catalog["short_name"]


def other_versions(game: str) -> list[tuple[str, str]]:
    """(variant, stem) of the supported dumps of another version than the canonical one."""
    catalog = json.loads((ROOT / "config" / game / "dumps.json").read_text(encoding="utf-8"))
    return [(d["variant"], d["stem"]) for d in catalog["dumps"]
            if d.get("supported") and d["variant"] != catalog["canonical"] and d.get("stem")]


def achievements_dir(game: str) -> Path | None:
    """Folder of the game's achievements (ntr/achievements.h): config/<game>/achievements/ when
    it has an achievements.json, else None."""
    own = ROOT / "config" / game / "achievements"
    return own if (own / "achievements.json").exists() else None


def copy_to_dist(dist: Path, files: list[Path], achievements: Path | None):
    """Copy the built files to dist, skipping those already there (the package is large)."""
    dist.mkdir(parents=True, exist_ok=True)
    for src in files:
        dst = dist / src.name
        if dst.exists():
            old, new = dst.stat(), src.stat()
            if old.st_size == new.st_size and old.st_mtime >= new.st_mtime:
                continue
        shutil.copy2(src, dst)
        print(f"copied to: {dst}")
    if achievements:
        shutil.copytree(achievements, dist / "achievements", dirs_exist_ok=True)


def main() -> int:
    ap = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    ap.add_argument("--game", default=os.environ.get("NTR_GAME") or DEFAULT_GAME,
                    help="config/<game> to build (default: NTR_GAME or ie2fr)")
    ap.add_argument("--trace", action="store_true", help="record guest function entries (slower)")
    ap.add_argument("--windows", action="store_true", help="cross-compile the game (ie2.exe) with MinGW-w64")
    ap.add_argument("--dist", type=Path, help="copy the built executable to this directory")
    ap.add_argument("--jobs", type=int, default=os.cpu_count() or 4)
    args = ap.parse_args()
    game = args.game

    if args.windows and not shutil.which(MINGW_COMPILER):
        sys.exit(f"error: {MINGW_COMPILER} not found (Arch: pacman -S mingw-w64-gcc)")

    native_windows = os.name == "nt"
    for cmd in build_commands(game, windows_host=native_windows, trace=args.trace,
                              cross=args.windows, jobs=args.jobs):
        run(cmd)

    game_build = build_dirs(game, args.trace, args.windows)[1]
    windows_exe = args.windows or native_windows
    stem = file_stem(game)
    exe = game_build / "game" / (stem + ".exe" if windows_exe else stem)
    out_dir = exe.parent
    print(f"built: {exe}")

    # The game opens <stem>.pak from its own folder (ie2firestorm.pak).
    pak = ROOT / "build" / f"{game}.pak"
    has_pak = pak.exists()
    if has_pak:
        place(pak, out_dir / f"{canonical_stem(game)}.pak")
    else:
        print(f"warning: {pak} not found; create it with: python tools/extract.py <your dump.nds> --game {game}")
    # The other versions' packages, when made (tools/extract.py: build/<game>-<variant>.pak),
    # under their own stem: ie2blizzard.pak (Tempête de Glace, the same executable).
    for variant, version_stem in other_versions(game):
        other = ROOT / "build" / f"{game}-{variant}.pak"
        if other.exists():
            place(other, out_dir / f"{version_stem}.pak")

    # Achievement definitions and icons are read from beside the executable.
    achievements = achievements_dir(game)
    shutil.rmtree(out_dir / "achievements", ignore_errors=True)
    if achievements:
        shutil.copytree(achievements, out_dir / "achievements")

    # A Windows executable needs SDL3.dll (from the package CMake fetched) beside it, or it
    # exits with 0xC0000135; it also goes to --dist.
    dlls = sdl_dlls(game_build, windows_exe)
    for dll in dlls:
        place(dll, out_dir / dll.name)

    if args.dist:
        copy_to_dist(args.dist, [exe] + ([out_dir / f"{canonical_stem(game)}.pak"] if has_pak else []) + dlls, achievements)
    return 0


if __name__ == "__main__":
    sys.exit(main())
