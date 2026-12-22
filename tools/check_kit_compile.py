#!/usr/bin/env python3
"""Compiles a Windows kit's own sources as the launcher does on the player's PC (roadmap 2.7.d).

  python3 tools/check_kit_compile.py build/release/ie-recomp-kit-0.1.64-windows.zip [--games ie1,ie2fr]

The kit is only source code: a header that Linux's C++ library happens to bring in, but not the
players' (libc++ of the pinned llvm-mingw), passes every other check and stops the preparation on
Windows. The flags are those of prepare.rs in the launcher; only the syntax is checked (no object
is written) and the code generated from a cartridge is not there.
"""
import argparse
import os
import subprocess
import sys
import tempfile
import zipfile
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
import release  # noqa: E402

FOLDERS = ("runtime", "ui", "imgui")


def compiler() -> Path:
    exe = ".exe" if os.name == "nt" else ""
    return release.llvm_mingw_host() / "bin" / f"x86_64-w64-mingw32-clang++{exe}"


def command(cxx: Path, kit: Path, game: str, source: Path) -> list[str]:
    return [str(cxx), "-std=c++20", "-fno-stack-protector", f"-I{kit / 'include'}", f"-I{kit / 'imgui'}",
            f"-I{kit / 'sdl3' / 'include'}", f'-DNTR_KNOWN_DUMPS_HEADER="known_dumps_{game}.h"',
            f'-DNTR_GAME_HEADER="game_{game}.h"', f'-DNTR_GAME_ID="{game}"', '-DNTR_ENGINE_VERSION="check"',
            "-O2", "-DNDEBUG", "-fsyntax-only", str(source)]


def sources(kit: Path) -> list[Path]:
    return [f for folder in FOLDERS for f in sorted((kit / folder).glob("*.cpp"))]


def check(kit: Path, games: list[str], jobs: int, cxx: Path) -> list[str]:
    """The compiler's messages for the sources that do not compile ([] when all do)."""
    def one(task: tuple[str, Path]) -> str:
        game, source = task
        done = subprocess.run(command(cxx, kit, game, source), capture_output=True, text=True,
                              encoding="utf-8", errors="replace")
        return f"{game}: {source.relative_to(kit)}\n{done.stderr}" if done.returncode else ""
    with ThreadPoolExecutor(jobs) as pool:
        return [m for m in pool.map(one, [(g, s) for g in games for s in sources(kit)]) if m]


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("kit", type=Path)
    parser.add_argument("--games", default="ie1,ie2fr", help="one game of each engine is enough (default: ie1,ie2fr)")
    parser.add_argument("--jobs", type=int, default=os.cpu_count() or 2)
    args = parser.parse_args()
    cxx = compiler()
    with tempfile.TemporaryDirectory() as tmp:
        with zipfile.ZipFile(args.kit) as zf:
            zf.extractall(tmp)
        kit = Path(tmp) / release.KIT_PACKAGE
        found = sources(kit)
        if not found:
            sys.exit(f"error: no source found in {args.kit}")
        failures = check(kit, args.games.split(","), args.jobs, cxx)
    for message in failures:
        print(message, file=sys.stderr)
    print(f"{args.kit.name}: {len(found)} sources x {args.games}: " + (f"{len(failures)} do not compile" if failures else "all compile"))
    return 1 if failures else 0


if __name__ == "__main__":
    sys.exit(main())
