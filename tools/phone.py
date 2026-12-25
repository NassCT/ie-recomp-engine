#!/usr/bin/env python3
"""Prepares a game the way a phone will: with a C compiler only (roadmap 2.7.e, decision 0015).

The phone receives a folder made here, without anything from a cartridge, and turns the player's
.nds file into the game by itself. This tool plays both parts on a PC, so that every step can be
tried, timed and tested without a phone:

  python3 tools/phone.py pack --game ie1 [--target <device> --toolchain arm64.cmake] [--sdl3 <prefix>]
      makes build/phone/<game>/pack/: the engine already compiled in one object file, the C
      header, and the recompiler's inputs. No game data.
  python3 tools/phone.py prepare --game ie1 --cartridge game.nds --recompiler <ntr-recomp>
      does the phone's steps (code taken from the cartridge, translation to C, compilation,
      link) from the pack alone, and says how long each took and how much memory it needed.
      Writes build/phone/<game>/<stem>.

  python3 tools/phone.py kit --packs <pack> <pack>... --compiler <libie_compiler.so> --out kit.iekit
      puts the packs of several games and the phone's compiler in the one file that the app takes
      (PrepareKit.java). Build the app for that very file: tools/android.py template --kit kit.iekit.

--target names the processor and system the game is for, as clang writes it
(aarch64-linux-gnu); both commands take the PC's own by default.

For Android, give aarch64-linux-android24, the NDK's build/cmake/android.toolchain.cmake and SDL3
for Android. The pack then links into the library that the app loads (lib<stem>.so) without any
file of the NDK. --phone-cc "qemu-aarch64-static .../phone-cc" compiles and links with the phone's own
compiler (tools/phone_compiler.py) instead of this PC's.
"""
import argparse
import hashlib
import json
import os
import re
import shlex
import shutil
import subprocess
import sys
import time
import zipfile
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
sys.path.insert(0, str(ROOT / "tools"))
import android  # noqa: E402
import gen_known_dumps  # noqa: E402

# The flags of game/CMakeLists.txt for the generated code; position-independent, as Android's
# libraries must be.
C_FLAGS = ["-std=c11", "-O1", "-w", "-fPIC", "-fno-stack-protector", "-fno-strict-aliasing"]

# What the game's library asks of Android; SDL3 is in the app.
SYSTEM_LIBRARIES = ("android", "log", "dl", "SDL3", "m", "c")
# A compiler may call these for a plain C assignment.
ALWAYS = {"memcpy", "memmove", "memset", "memcmp"}
ANDROID_LINK = ["-shared", "--fix-cortex-a53-843419", "-z", "now", "-z", "relro", "-z", "max-page-size=16384",
                "--no-rosegment", "--hash-style=gnu", "--eh-frame-hdr", "-m", "aarch64linux", "--no-undefined",
                "-Bsymbolic", "--build-id=sha1", "--strip-all"]
# What a pack leaves to the code of the game (registry.c).
TABLES = {"_ZN3ntr13kModHookSlotsE", "_ZN3ntr14kRecompModulesE", "_ZN3ntr16g_mod_hook_flagsE",
          "_ZN3ntr18kRecompModuleCountE"}


def is_android(target: str) -> bool:
    if "-android" not in target:
        return False
    if not re.fullmatch(r"aarch64-linux-android\d+", target):
        sys.exit(f"error: {target}: for Android, aarch64-linux-android and the API level (24)")
    return True


def stem_of(game: str) -> str:
    return json.loads((ROOT / "config" / game / "dumps.json").read_text(encoding="utf-8"))["short_name"]


def run(cmd) -> None:
    done = subprocess.run([str(c) for c in cmd])
    if done.returncode:
        sys.exit(f"error: {Path(cmd[0]).name} failed (exit code {done.returncode})")


def check_replaceable(out: Path) -> None:
    """Making a pack empties its folder: only a former pack, or nothing, may be there."""
    if out.exists() and not (out.is_dir() and (not any(out.iterdir()) or (
            (out / "manifest.tsv").exists() and any(out.glob("*-runtime.o"))))):
        sys.exit(f"error: {out} exists and is not a pack: choose another folder")


def pack(game: str, target: str, toolchain: Path | None, sdl3: Path | None, out: Path) -> Path:
    """The folder a phone needs to prepare this game."""
    if bool(target) != bool(toolchain):  # a PC's engine in a pack for another device, or the reverse
        sys.exit("error: --target and --toolchain go together")
    if is_android(target) and not sdl3:
        sys.exit("error: --sdl3 <SDL3 for Android> (build/android/sdl3, made by tools/android.py)")
    check_replaceable(out)
    build = ROOT / "build" / f"cmake-prebuilt-{game}{'-' + target if target else ''}"
    options = ["-DCMAKE_BUILD_TYPE=Release", "-DCMAKE_POSITION_INDEPENDENT_CODE=ON", "-DNTR_PREBUILT=ON",
               "-DNTR_BUILD_RECOMPILER=OFF", "-DNTR_BUILD_ANDROID_HOST=OFF", f"-DNTR_GAME={game}",
               f"-DNTR_GENERATED_DIR={build / 'no-generated-code'}"]
    if toolchain:
        options.append(f"-DCMAKE_TOOLCHAIN_FILE={toolchain.resolve()}")
        if is_android(target):
            options += ["-DANDROID_ABI=arm64-v8a", f"-DANDROID_PLATFORM=android-{target.rpartition('android')[2]}",
                        "-DANDROID_STL=c++_static"]
    else:
        options += ["-DCMAKE_C_COMPILER=clang", "-DCMAKE_CXX_COMPILER=clang++"]
    if sdl3:
        options.append(f"-DSDL3_DIR={sdl3.resolve() / 'lib' / 'cmake' / 'SDL3'}")
    if os.environ.get("IMGUI_DIR"):
        options.append(f"-DFETCHCONTENT_SOURCE_DIR_IMGUI={os.environ['IMGUI_DIR']}")
    run(["cmake", "-S", ROOT, "-B", build, "-G", "Ninja", *options])
    run(["cmake", "--build", build, "--target", "ntr-prebuilt"])
    if out.exists():
        shutil.rmtree(out)
    (out / "include" / "ntr").mkdir(parents=True)
    stem = stem_of(game)
    shutil.copy2(build / "game" / "prebuilt" / f"{stem}-runtime.o", out)
    shutil.copy2(ROOT / "runtime" / "include" / "ntr" / "guest_c.h", out / "include" / "ntr")
    if is_android(target):
        prebuilt = next((toolchain.resolve().parents[2] / "toolchains/llvm/prebuilt").glob("*/bin")).parent
        api = target.rpartition("android")[2]
        real = [prebuilt / "sysroot/usr/lib/aarch64-linux-android" / api, sdl3.resolve() / "lib" / "arm64-v8a"]
        empty_libraries(out / f"{stem}-runtime.o", real, prebuilt / "bin", out / "lib")
    for name in ("dsprot.tsv", "code_variants.tsv"):
        if (ROOT / "config" / game / name).exists():
            shutil.copy2(ROOT / "config" / game / name, out)
    run([sys.executable, ROOT / "tools" / "analyze.py", "--game", game, "manifest", "--template", out / "manifest.tsv"])
    describe(game, target, out)
    size = sum(p.stat().st_size for p in out.rglob("*") if p.is_file())
    print(f"pack: {out} ({size / (1 << 20):.1f} MiB)")
    return out


def compile_flags(target: str) -> list[str]:
    # -nostdinc: a system header sneaking in here would be missing on the phone.
    return [*([f"--target={target}"] if target else []), *C_FLAGS, "-nostdinc", "-I{pack}/include"]


def link_flags(stem: str) -> list[str]:
    """Android's, for ld.lld."""
    return [*ANDROID_LINK, "-soname", f"lib{stem}.so", "-o", "{out}", f"{{pack}}/{stem}-runtime.o", "@{objects}",
            "-L{pack}/lib", *(f"-l{name}" for name in SYSTEM_LIBRARIES)]


def describe(game: str, target: str, out: Path) -> None:
    """What android/compiler/prepare.cpp reads beside the translator's lists: the cartridges it knows,
    the arguments of the compiler and the linker, the module's description. Then the pack's name."""
    catalog = json.loads((ROOT / "config" / game / "dumps.json").read_text(encoding="utf-8"))
    achievements = ROOT / "config" / game / "achievements"
    has_achievements = (achievements / "achievements.json").exists()
    if has_achievements:
        shutil.copytree(achievements, out / "achievements")
    known = []
    for dump in catalog["dumps"]:
        if not gen_known_dumps.is_supported(catalog, dump):
            continue
        code = dump.get("game_code") or catalog["game_code"]
        about = android.build_module_manifest(
            game, None, game_code=code,
            achievements_rel="game/achievements/achievements.json" if has_achievements else "")
        known.append(f"{dump['sha1']}\t{code}\t{about['module_id']}")
        write(out / f"module-{about['module_id']}.json", json.dumps(about, indent=2, ensure_ascii=False))
    write(out / "dumps.tsv", "\n".join(known))
    write(out / "compile.txt", "\n".join(compile_flags(target)))
    if is_android(target):
        write(out / "link.txt", "\n".join(link_flags(stem_of(game))))
    # Work begun with another pack must not be gone on with.
    whole = hashlib.sha256()
    for file in sorted(p for p in out.rglob("*") if p.is_file()):
        whole.update(f"{file.relative_to(out).as_posix()} {android.sha256(file)}\n".encode())
    (out / "pack-id").write_bytes(whole.hexdigest().encode())


def write(path: Path, text: str) -> None:
    path.write_bytes((text + "\n").encode("utf-8"))


def kit(packs: list[Path], compiler: Path, out: Path) -> None:
    files = {"kit.txt": b"IE Recomp\n", "libie_compiler.so": compiler.read_bytes()}
    for folder in packs:
        about = json.loads(next(folder.glob("module-*.json")).read_text(encoding="utf-8"))
        if not (folder / "pack-id").exists() or about["abi"] != android.ABI:
            sys.exit(f"error: {folder} is not a pack for Android")
        for file in sorted(p for p in folder.rglob("*") if p.is_file()):
            files[f"packs/{about['game_id']}/{file.relative_to(folder).as_posix()}"] = file.read_bytes()
    out.parent.mkdir(parents=True, exist_ok=True)
    with zipfile.ZipFile(out, "w", zipfile.ZIP_DEFLATED, compresslevel=9) as made:
        for name, data in files.items():  # kit.txt first; no date: the same content is the same file
            made.writestr(zipfile.ZipInfo(name), data, zipfile.ZIP_DEFLATED, 9)
    print(f"kit: {out} ({out.stat().st_size / (1 << 20):.1f} MiB), SHA-256 {android.sha256(out)}")


def symbols(nm: str, file: Path, *options: str) -> dict[str, str]:
    """{name: letter of its kind} as nm says it, without versions."""
    said = subprocess.run([nm, "-P", *options, str(file)], capture_output=True, text=True, check=True).stdout
    return {line.split()[0].split("@")[0]: line.split()[1] for line in said.splitlines() if line.strip()}


def empty_libraries(runtime: Path, real: list[Path], tools: Path, out: Path) -> None:
    """One library per system library the engine uses, with only the names it uses and no code: the
    phone's linker needs to know where each name lives, and Android gives the real ones."""
    nm, clang = str(tools / "llvm-nm"), str(tools / "clang")
    wanted = set(symbols(nm, runtime, "--undefined-only")) | ALWAYS
    out.mkdir(parents=True)
    for name in SYSTEM_LIBRARIES:
        file = next((d / f"lib{name}.so" for d in real if (d / f"lib{name}.so").exists()), None)
        if not file:
            sys.exit(f"error: lib{name}.so for Android not found")
        there = symbols(nm, file, "-D", "--defined-only")
        lines = []
        for symbol in sorted(wanted & set(there)):
            kind = "%object" if there[symbol] in "BDRVbdr" else "%function"
            lines += [f".globl {symbol}", f".type {symbol}, {kind}", f"{symbol}: .xword 0", f".size {symbol}, 8"]
        wanted -= set(there)
        source = out / f"{name}.s"
        source.write_text(".data\n" + "\n".join(lines) + "\n", encoding="utf-8")
        run([clang, "--target=aarch64-linux-android24", "-fuse-ld=lld", "-nostdlib", "-shared", f"-Wl,-soname,lib{name}.so",
             "-o", out / f"lib{name}.so", source])
        source.unlink()
    kinds = symbols(nm, runtime, "--undefined-only")
    # Known here rather than on the phone, after minutes of compiling.
    lost = sorted(s for s in wanted if kinds.get(s) == "U" and s not in TABLES)
    if lost:
        sys.exit("error: in none of Android's libraries: " + ", ".join(lost))


def measured(cmd) -> float:
    """Runs a command and returns the most memory it used, in MiB."""
    if not hasattr(os, "wait4"):  # Windows
        run(cmd)
        return 0.0
    p = subprocess.Popen([str(c) for c in cmd], stdout=subprocess.DEVNULL)
    _, status, usage = os.wait4(p.pid, 0)
    p.returncode = os.waitstatus_to_exitcode(status)
    if p.returncode:
        sys.exit(f"error: {Path(cmd[0]).name} failed (exit code {p.returncode})")
    return usage.ru_maxrss / (1 << 20 if sys.platform == "darwin" else 1 << 10)


def prepare(game: str, cartridge: Path, recompiler: Path, target: str, sdl3: Path | None, folder: Path, work: Path,
            out: Path, jobs: int, clang: str, phone_cc: str = "") -> dict[str, tuple[float, float]]:
    """The phone's steps. Returns {step: (seconds, MiB)}."""
    steps = {}
    stem = stem_of(game)
    if work.exists():
        shutil.rmtree(work)
    work.mkdir(parents=True)

    def step(name, action):
        t = time.monotonic()
        memory = action()
        steps[name] = (time.monotonic() - t, memory)
        print(f"  {name}: {steps[name][0]:.1f} s, {memory:.0f} MiB", flush=True)

    modules, gen, objects = work / "modules", work / "gen", work / "obj"
    tables = [folder / "dsprot.tsv"]
    if (folder / "code_variants.tsv").exists():
        tables.append(folder / "code_variants.tsv")
    step("extract", lambda: measured([recompiler, "extract", cartridge, modules, *tables]))
    manifest = (folder / "manifest.tsv").read_text(encoding="utf-8")
    (work / "manifest.tsv").write_text(manifest.replace("{modules}", modules.as_posix()), encoding="utf-8")
    step("translate", lambda: measured([recompiler, "--emit-c", work / "manifest.tsv", gen]))

    objects.mkdir()
    out.parent.mkdir(parents=True, exist_ok=True)
    aim = [f"--target={target}"] if target else []
    sources = sorted(gen.glob("*.c"), key=lambda p: -p.stat().st_size)
    flags = [f.replace("{pack}", str(folder)) for f in compile_flags(target)]
    said = f"compile ({len(sources)} files, {jobs} at a time)"
    if phone_cc:  # all of them in one process, as in the app
        step(said, lambda: measured([*shlex.split(phone_cc), "compile", "-j", jobs, gen, objects, *flags]))
    else:
        with ThreadPoolExecutor(jobs) as pool:
            step(said, lambda: max(
                pool.map(lambda c: measured([clang, *flags, "-c", c, "-o", objects / f"{c.stem}.o"]), sources)))
    libraries = [f"-L{sdl3 / 'lib'}", f"-Wl,-rpath,{sdl3 / 'lib'}"] if sdl3 else []
    # The C++ library is the system's here; no ASLR, as for the PC game (game/CMakeLists.txt).
    listed = work / "objects.txt"  # a file, for the length of the command line
    listed.write_text("\n".join(f'"{o.as_posix()}"' for o in sorted(objects.glob("*.o"))), encoding="utf-8")
    if is_android(target):
        linker = [*shlex.split(phone_cc), "link"] if phone_cc else ["ld.lld"]
        step("link", lambda: measured([*linker, *(
            a.replace("{pack}", str(folder)).replace("{objects}", str(listed)).replace("{out}", str(out))
            for a in link_flags(stem))]))
    else:
        step("link", lambda: measured([clang, "--driver-mode=g++", *aim, "-fuse-ld=lld", "-no-pie", "-Wl,--strip-all", "-o", out,
                                       folder / f"{stem}-runtime.o", f"@{listed}", *libraries, "-lSDL3",
                                       "-lm", "-ldl", "-pthread"]))
    print(f"game: {out} ({out.stat().st_size / (1 << 20):.1f} MiB)")
    return steps


def main() -> int:
    ap = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    ap.add_argument("command", choices=["pack", "prepare", "kit"])
    ap.add_argument("--game", default=os.environ.get("NTR_GAME") or "ie2fr")
    ap.add_argument("--target", default="", help="clang's name of the device (default: this PC)")
    ap.add_argument("--toolchain", type=Path, help="pack: CMake toolchain file for that device")
    ap.add_argument("--sdl3", type=Path, help="SDL3 for that device (its prefix)")
    ap.add_argument("--pack", type=Path, help="the pack's folder (default build/phone/<game>/pack)")
    ap.add_argument("--packs", type=Path, nargs="+", help="kit: the packs' folders")
    ap.add_argument("--compiler", type=Path, help="kit: libie_compiler.so (tools/phone_compiler.py)")
    ap.add_argument("--cartridge", type=Path, help="prepare: the player's .nds file")
    ap.add_argument("--recompiler", type=Path, help="prepare: ntr-recomp")
    ap.add_argument("--clang", default="clang")
    ap.add_argument("--phone-cc", default="", help="prepare: the command of tools/phone_compiler.py's phone-cc")
    ap.add_argument("--jobs", type=int, default=2, help="prepare: files compiled at once (default 2, as on a phone)")
    ap.add_argument("--out", type=Path, help="prepare: the game's file (default build/phone/<game>/<stem>)")
    args = ap.parse_args()
    if args.command == "kit":
        if not args.packs or not args.compiler or not args.out:
            ap.error("kit needs --packs, --compiler and --out")
        kit(args.packs, args.compiler, args.out)
        return 0
    base = ROOT / "build" / "phone" / args.game
    folder = (args.pack or base / "pack").resolve()
    if args.command == "pack":
        pack(args.game, args.target, args.toolchain, args.sdl3, folder)
        return 0
    if not args.cartridge or not args.recompiler:
        ap.error("prepare needs --cartridge and --recompiler")
    stem = stem_of(args.game)
    out = (args.out or base / (f"lib{stem}.so" if is_android(args.target) else stem)).resolve()
    prepare(args.game, args.cartridge.resolve(), args.recompiler.resolve(), args.target,
            args.sdl3.resolve() if args.sdl3 else None, folder, base / "work", out, max(1, args.jobs), args.clang, args.phone_cc)
    return 0


if __name__ == "__main__":
    sys.exit(main())
