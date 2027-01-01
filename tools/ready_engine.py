#!/usr/bin/env python3
"""The engine already compiled, in the Windows kit (roadmap 2.7.d): half of a first preparation.

The player's PC compiles two things: the game's own code, which only their cartridge gives, and the
engine, the same for everybody. The launcher downloads one exact compiler (toolchain.txt), and its
Linux twin writes the same objects to the byte, but for their date. tools/release.py runs this on
the staged kit:

  engine/index.txt      ie-engine 1
                        toolchain <SHA-256 of the archive of toolchain.txt>
                        sources <digest() of the kit's sources>
                        <game> <folder>/<name>.cpp <command_id()> <SHA-256 of the object>   ...
  engine/<SHA-256>.o    the objects; games often share one

The launcher (ready_engine.rs) takes an object only when the compiler, every source of the kit and
the whole command are these; otherwise it compiles the file as before. No game data, no game code.
"""
import hashlib
import os
import subprocess
import sys
import tempfile
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path

FOLDER = "engine"
# What the launcher compiles, then what those files may read.
COMPILED = ("runtime", "ui", "imgui")
READ = ("game", "imgui", "include", "runtime", "sdl3/include", "ui")
COFF_X86_64 = b"\x64\x86"


def arguments(game: str, version: str, source: str) -> list[str]:
    """The launcher's command (prepare.rs, build) without the compiler and the object, {kit} for
    the kit's folder."""
    return ["-std=c++20", "-fno-stack-protector", "-I{kit}/include", "-I{kit}/imgui", "-I{kit}/sdl3/include",
            f'-DNTR_KNOWN_DUMPS_HEADER="known_dumps_{game}.h"', f'-DNTR_GAME_HEADER="game_{game}.h"',
            f'-DNTR_GAME_ID="{game}"', f'-DNTR_ENGINE_VERSION="{version}"', "-O2", "-DNDEBUG",
            "-c", f"{{kit}}/{source}"]


def command_id(args: list[str]) -> str:
    return hashlib.sha256("\n".join(args).encode()).hexdigest()


def digest(kit: Path) -> str:
    """One name for the text of every source of the kit, in the order of their names' bytes."""
    names = sorted(p.relative_to(kit).as_posix().encode() for folder in READ
                   for p in (kit / folder).rglob("*") if p.is_file())
    whole = hashlib.sha256()
    for name in names:
        whole.update(name + b"\n" + hashlib.sha256((kit / name.decode()).read_bytes()).hexdigest().encode() + b"\n")
    return whole.hexdigest()


def sources(kit: Path) -> list[str]:
    """What is compiled here. Not a file that says when it was (savestate.cpp: a state kept in
    memory belongs to one build of the game), which stays to the player's PC."""
    found = [f for folder in COMPILED for f in sorted((kit / folder).glob("*.cpp"))] + [kit / "game" / "main.cpp"]
    return [f.relative_to(kit).as_posix() for f in found if b"__TIME__" not in f.read_bytes()]


def undated(made: bytes) -> bytes:
    """An object without the time it was made at: the same kit twice, the same bytes."""
    if made[:2] != COFF_X86_64:
        sys.exit("error: not a Windows x64 object")
    return made[:4] + bytes(4) + made[8:]


def make(kit: Path, games: list[str], cxx: Path, jobs: int = os.cpu_count() or 2) -> int:
    """Writes engine/ in the kit; returns how many objects it holds."""
    spec = dict(line.split("=", 1) for line in (kit / "toolchain.txt").read_text().splitlines() if "=" in line)
    version = (kit / "version.txt").read_text().strip()
    out = kit / FOLDER
    out.mkdir()

    with tempfile.TemporaryDirectory() as tmp:
        def run(args: list[str], game: str, source: str, more: list[str]) -> Path:
            result = Path(tmp) / f"{game}-{source.replace('/', '-')}"
            command = [str(cxx), *(a.replace("{kit}", kit.as_posix()) for a in args), *more, "-o", str(result)]
            done = subprocess.run(command, capture_output=True, text=True, encoding="utf-8", errors="replace")
            if done.returncode:
                sys.exit(f"error: {game}: {source}\n{done.stderr}")
            return result

        def text_of(task: tuple[str, str]) -> str:
            game, source = task
            args = ["-E" if a == "-c" else a for a in arguments(game, version, source)]
            made = run(args, game, source, ["-P"])
            return hashlib.sha256(source.encode() + b"\n" + made.read_bytes()).hexdigest()

        def compiled(task: tuple[str, str]) -> str:
            made = undated(run(arguments(task[0], version, task[1]), *task, []).read_bytes())
            name = hashlib.sha256(made).hexdigest()
            (out / f"{name}.o").write_bytes(made)
            return name

        tasks = [(g, s) for g in games for s in sources(kit)]
        with ThreadPoolExecutor(jobs) as pool:
            # Two games whose text is the same share the object.
            texts = list(pool.map(text_of, tasks))
            first = {}
            for task, text in zip(tasks, texts):
                first.setdefault(text, task)
            objects = dict(zip(first, pool.map(compiled, first.values())))
    lines = ["ie-engine 1", f"toolchain {spec['sha256']}", f"sources {digest(kit)}"]
    lines += [f"{g} {s} {command_id(arguments(g, version, s))} {objects[text]}" for (g, s), text in zip(tasks, texts)]
    (out / "index.txt").write_text("\n".join(lines) + "\n", encoding="utf-8", newline="\n")
    return len(set(objects.values()))
