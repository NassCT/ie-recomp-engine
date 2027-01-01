#!/usr/bin/env python3
"""Release kit: the SDK that IE Recomp downloads, with no game data and no game code.

Usage:

  python3 tools/release.py                                  # Windows x64, cross-built with llvm-mingw
  python3 tools/release.py --platform linux                 # Linux, host compiler and system SDL3
  python3 tools/release.py --platform macos                 # macOS, universal (Apple silicon and Intel)
  python3 tools/release.py --game ie2fr                     # a kit of one game only
  python3 tools/release.py --platform android               # the Android add-on (after
                                                            # tools/android.py template)

The launcher is IE Recomp (the ie-recomp repository): it downloads this kit, then prepares and
compiles the game on the player's PC from their own dump. The kit is the only package; --kit is
still accepted (the release workflow and older notes pass it) and changes nothing.

The kit holds every game of --game (config/<game>, comma-separated, default
ie2fr,ie2en,ie1,ie1en,ie1it: IE2 in French and English, then IE1 in French, English and Italian).
Each game provides its manifest, its DS Protect list, its icon, its achievements
(config/<game>/achievements) and its own mods (config/<game>/mods/<name>, installed with the
game); the launcher compiles it with the runtime headers of that game (-DNTR_GAME=<game> in
CMake). The first game is the kit's main game: its files are also at the top of the kit, where
launchers that know a single game per kit look for them.

Everything is written to build/release/:
  - ie-recomp-kit-<version>-<platform>.zip and sha256sums.txt, which the launcher's updater
    looks for;
  - assets.txt, the list of files the release workflow uploads.

Layout of the archive (a single top folder, read by the launcher as its sdk/):

  ie-recomp-kit/
    version.txt         the release version (VERSION)
    game.txt            game=<config>, stem=<short_name> (the executable: ie2.exe) of the main
                        game, versions=<code>:<stem>,... of every game of the kit (the player's
                        files: ie2firestorm.pak..., ie1.pak) and games=<config>,... (games/)
    games/<config>/     each game's own files: game.txt (its game, stem and versions),
                        dumps.json (the known dumps: SHA-1, game code, region, languages,
                        title), manifest.tsv, dsprot.tsv, code_variants.tsv, icon.ico,
                        achievements/, mods/
    manifest.tsv        recompiler input with {modules}/ paths (analyze.py manifest --template)
    bin/                ntr-recomp, plus dsd (pinned release, SHA-256 checked) for older
                        launchers and for games without config/<game>/dsprot.tsv; on macOS
                        both are universal binaries (arm64 and x86_64, macOS 11 or later)
    dsprot.tsv          the DS Protect functions that "ntr-recomp extract" decrypts
    code_variants.tsv   what "ntr-recomp extract" changes in another version's code (IE2
                        Tempête de Glace) to give the canonical version's modules
    include/ runtime/ game/   runtime and game entry sources (and the icon)
    ui/ imgui/          pause menu sources and Dear ImGui with its SDL3 backends
    sdl3/               SDL3 headers and import library (Windows); on Linux and macOS, when
                        SDL3_DIR names an SDL3 install prefix, its headers and libSDL3.so*
                        (or libSDL3*.dylib), so players need no SDL3 of their own (the launcher
                        links the game against them; on macOS with Apple's compiler from the
                        Command Line Tools)
    toolchain.txt       the llvm-mingw archive the launcher downloads (Windows)
    engine/             the engine already compiled by that very compiler (Windows,
                        tools/ready_engine.py): the PC only compiles the cartridge's code
    SDL3.dll (Windows), achievements/, mods/, licenses/ (engine and third-party components)

The Android add-on, ie-recomp-kit-<version>-android.zip (roadmap 2.7.e, docs/development/ANDROID.md),
goes with the PC kit: with it the launcher makes the Android app on the player's PC. It holds no
game code and no game data either:

  ie-recomp-kit/
    version.txt
    android/runtime.apk     the app without the game (tools/android.py template)
    android/sdl3/           SDL3 for Android: include/, lib/libSDL3.so (arm64-v8a)
    android/ndk.txt         the NDK the launcher downloads once the player has accepted its
                            licence: revision, dir, api, then <host>=<url> <size> <sha1>
    android/ndk-license.txt the licence the player reads and accepts in the launcher (taken
                            from Android's repository, repository2-3.xml)
    licenses/ie-recomp-engine.txt, licenses/SDL3.txt, licenses/ZXing.txt

The manifest is derived from config/<game> (function boundaries and names), so no dump is
required. Downloaded tools are cached in build/tools. Environment overrides: LLVM_MINGW, an
existing llvm-mingw folder to build ntr-recomp for Windows (Linux-hosted on Linux; on a Windows
host, a Windows-hosted one, else the pinned zip is downloaded and Ninja is the generator; WSL
is the tested way on a Windows PC); IMGUI_DIR, a Dear ImGui checkout of the pinned tag (when
GitHub archives are not reachable).
"""

import argparse
import hashlib
import json
import os
import shutil
import stat
import subprocess
import sys
import tarfile
import urllib.request
import zipfile
from pathlib import Path

import ready_engine  # tools/ready_engine.py
from gen_known_dumps import identity_of, title_of, versions_of  # tools/gen_known_dumps.py

ROOT = Path(__file__).resolve().parent.parent
TOOLS = ROOT / "build" / "tools"
RELEASE_DIR = ROOT / "build" / "release"

# Every game of the kit, the main one first (tools/release.py --game).
DEFAULT_GAME = "ie2fr,ie2en,ie2it,ie2es,ie1,ie1en,ie1it,ie1es,ie1jp"
KIT_PACKAGE = "ie-recomp-kit"

# llvm-mingw, one release for both hosts.
LLVM_MINGW_VERSION = "20260922"
_LLVM_MINGW_DOWNLOADS = f"https://github.com/mstorsjo/llvm-mingw/releases/download/{LLVM_MINGW_VERSION}"
# Linux-hosted build: cross-compiles ntr-recomp here.
LLVM_MINGW_LINUX_URL = f"{_LLVM_MINGW_DOWNLOADS}/llvm-mingw-{LLVM_MINGW_VERSION}-ucrt-ubuntu-22.04-x86_64.tar.xz"
LLVM_MINGW_LINUX_SHA256 = "bb7bb7654b33d5aa8712acb837c963b2e0c56352560c76105270a3268c665c21"
# Windows-hosted build: fetched by the launcher on the player's PC to compile the game.
LLVM_MINGW_WINDOWS_DIR = f"llvm-mingw-{LLVM_MINGW_VERSION}-ucrt-x86_64"
LLVM_MINGW_WINDOWS_URL = f"{_LLVM_MINGW_DOWNLOADS}/{LLVM_MINGW_WINDOWS_DIR}.zip"
LLVM_MINGW_WINDOWS_SHA256 = "e3ad77d117a4bea19a7a3b333341824d79a5a371004a10e25b8504e7b3047666"
LLVM_MINGW_WINDOWS_SIZE = 190725905

# dsd (ds-decomp), pinned per platform, and its licence.
_DSD_TAG = "v0.12.1"
_DSD_DOWNLOADS = f"https://github.com/AetiasHax/ds-decomp/releases/download/{_DSD_TAG}"
DSD_BINARIES = {
    "windows": (f"{_DSD_DOWNLOADS}/dsd-windows-x86_64.exe",
                "5917df26bffc05d4752276a2e0b1edd21bd6e920aabe1992be8a50efc9d10932"),
    "linux": (f"{_DSD_DOWNLOADS}/dsd-linux-x86_64",
              "256edde804dd8e5d7bc4c0e4187f85244ee4cd1f42bb427502e01fda6af43ceb"),
    "macos": (f"{_DSD_DOWNLOADS}/dsd-macos-arm64",
              "1bbb57fe66a37123a7e9a64459b174956ea69ea103ad3dfd2766f18ca63057c7"),
    # Joined with the arm64 one into a universal dsd (macos_dsd).
    "macos-x86_64": (f"{_DSD_DOWNLOADS}/dsd-macos-x86_64",
                     "21adcef119d6e9b6bb853b0e5cc626bc4c086d28d45abc9a91b715c78631a044"),
}
# The macOS kit: one universal kit for Apple silicon and Intel Macs, from macOS 11 (Big Sur, the
# first on Apple silicon). The game itself is compiled on the player's Mac, for that Mac.
MACOS_ARCHITECTURES = "arm64;x86_64"
MACOS_DEPLOYMENT_TARGET = "11.0"
DSD_LICENSE_URL = f"https://raw.githubusercontent.com/AetiasHax/ds-decomp/{_DSD_TAG}/LICENSE"
DSD_LICENSE_SHA256 = "6868b9ef46509224c823cc2f80d2d0bbd37086f89bb3ce2a570c0b04f0bb4a7b"

# Sources of the SDK: (folder below ROOT, folder below sdk/, file patterns).
SDK_SOURCES = (
    ("runtime/include/ntr", "include/ntr", ("*.h",)),
    ("runtime/src", "runtime", ("*.cpp", "*.h")),
    # The game layer: launchers compile every .cpp of runtime/, and nothing of game/ but main.cpp.
    # Its headers are included as "../game/...", the same place here and in the kit.
    ("runtime/game", "runtime", ("*.cpp",)),
    ("runtime/game", "game", ("*.h",)),
    ("runtime/game/objects", "game/objects", ("*.h",)),
    ("game", "game", ("main.cpp", "icon.rc")),
)
IMGUI_SOURCES = ("imgui.cpp", "imgui_draw.cpp", "imgui_tables.cpp", "imgui_widgets.cpp", "*.h")
IMGUI_BACKENDS = ("imgui_impl_sdl3.*", "imgui_impl_sdlrenderer3.*")
# Project and third-party licences copied to licenses/: (file below ROOT, or None for Dear ImGui's;
# name in licenses/). dsd's and SDL3's are added by stage_licenses.
LICENSES = (
    ("LICENSE", "ie-recomp-engine.txt"),
    (None, "imgui.txt"),
    ("runtime/ui/fonts/OFL-Kanit.txt", "kanit.txt"),
    ("runtime/ui/fonts/OFL-BarlowSemiCondensed.txt", "barlow-semi-condensed.txt"),
    ("runtime/ui/fonts/OFL-NotoSansJP.txt", "noto-sans-jp.txt"),
    ("runtime/shaders/LICENSE-fidelityfx-fsr.txt", "fidelityfx-fsr.txt"),
    ("runtime/shaders/LICENSE-smaa.txt", "smaa.txt"),
)


def run(cmd, **kwargs):
    """Echo a command, then run it; a failure raises CalledProcessError."""
    args = [str(part) for part in cmd]
    print("+", " ".join(args), flush=True)
    subprocess.run(args, check=True, **kwargs)


def sha256(path: Path) -> str:
    """Hex SHA-256 digest of a file."""
    with open(path, "rb") as stream:
        return hashlib.file_digest(stream, "sha256").hexdigest()


def fetch(url: str, digest: str) -> Path:
    """The file at url, cached in build/tools and verified against its pinned SHA-256."""
    TOOLS.mkdir(parents=True, exist_ok=True)
    target = TOOLS / url.rsplit("/", 1)[1]
    if target.exists() and sha256(target) == digest:
        return target
    print(f"downloading {url}", flush=True)
    partial = target.with_suffix(target.suffix + ".tmp")
    with urllib.request.urlopen(url) as response, open(partial, "wb") as out:
        shutil.copyfileobj(response, out)
    if sha256(partial) != digest:
        partial.unlink()
        sys.exit(f"error: {url} does not match the pinned SHA-256")
    partial.replace(target)
    return target


def llvm_mingw_host(host_os: str = os.name) -> Path:
    """The llvm-mingw that builds ntr-recomp for Windows: $LLVM_MINGW, or the pinned release
    unpacked in build/tools. On a Linux host (the usual case, and the tested one) the
    Linux-hosted tarball; on a Windows host (os.name == "nt") the Windows-hosted zip, the same one
    the launcher downloads to compile the game."""
    override = os.environ.get("LLVM_MINGW")
    if override:
        return Path(override)
    if host_os == "nt":
        unpacked = TOOLS / LLVM_MINGW_WINDOWS_DIR
        if not unpacked.exists():
            archive = fetch(LLVM_MINGW_WINDOWS_URL, LLVM_MINGW_WINDOWS_SHA256)
            # Unpacked beside it, then moved in one go: an interrupted extraction is not reused.
            partial = TOOLS / (LLVM_MINGW_WINDOWS_DIR + ".tmp")
            shutil.rmtree(partial, ignore_errors=True)
            with zipfile.ZipFile(archive) as zf:
                zf.extractall(partial)
            (partial / LLVM_MINGW_WINDOWS_DIR).replace(unpacked)
            shutil.rmtree(partial, ignore_errors=True)
        return unpacked
    archive = fetch(LLVM_MINGW_LINUX_URL, LLVM_MINGW_LINUX_SHA256)
    unpacked = TOOLS / archive.name.removesuffix(".tar.xz")
    if not unpacked.exists():
        with tarfile.open(archive) as tar:
            tar.extractall(TOOLS, filter="tar")
    return unpacked


def generator_options(host_os: str = os.name) -> list[str]:
    """CMake's generator: on Windows, Ninja (CMake would otherwise pick Visual Studio, which
    ignores the llvm-mingw compilers), unless CMAKE_GENERATOR chooses; elsewhere CMake's default."""
    if host_os == "nt" and not os.environ.get("CMAKE_GENERATOR"):
        return ["-G", "Ninja"]
    return []


def build(platform: str, game: str) -> tuple[Path, Path]:
    """Configure and build ntr-recomp.

    Returns the build folder and, for Windows, the folder of the SDL3 MinGW package (else None).
    The game itself is never built here: players build it on their own machine.
    """
    folder = "cmake-llvm" if platform == "windows" else "cmake-release"
    out = ROOT / "build" / f"{folder}-{game}"

    options = []
    env = dict(os.environ)
    if platform == "windows":
        toolchain = ROOT / "cmake" / "toolchains" / "llvm-mingw-x86_64.cmake"
        llvm_mingw = llvm_mingw_host().as_posix()
        options += [f"-DCMAKE_TOOLCHAIN_FILE={toolchain.as_posix()}", f"-DLLVM_MINGW={llvm_mingw}"]
        env["LLVM_MINGW"] = llvm_mingw
    elif platform == "macos":
        options += [f"-DCMAKE_OSX_ARCHITECTURES={MACOS_ARCHITECTURES}",
                    f"-DCMAKE_OSX_DEPLOYMENT_TARGET={MACOS_DEPLOYMENT_TARGET}"]
    options += ["-DCMAKE_BUILD_TYPE=Release",
                f"-DNTR_GENERATED_DIR={(out / 'no-generated-code').as_posix()}",
                f"-DNTR_GAME={game}"]
    imgui_dir = os.environ.get("IMGUI_DIR")
    if imgui_dir:
        options.append(f"-DFETCHCONTENT_SOURCE_DIR_IMGUI={Path(imgui_dir).as_posix()}")
    run(["cmake", "-S", ROOT, "-B", out, *generator_options(), *options], env=env)

    run(["cmake", "--build", out, "--target", "ntr-recomp", "-j", os.cpu_count() or 4])

    if platform != "windows":
        return out, None
    return out, out / "_deps" / "sdl3_mingw-src" / "x86_64-w64-mingw32"


def macos_dsd(target: Path):
    """dsd for the macOS kit: the arm64 and x86_64 releases joined by lipo into one universal
    file. Without lipo (not on a Mac), the arm64 one alone."""
    arm64 = fetch(*DSD_BINARIES["macos"])
    if not shutil.which("lipo"):
        print("warning: no lipo here, the kit's dsd is arm64 only", flush=True)
        shutil.copy2(arm64, target)
        return
    run(["lipo", "-create", arm64, fetch(*DSD_BINARIES["macos-x86_64"]), "-output", target])


def copy_tree(src: Path, dst: Path, patterns: tuple[str, ...]):
    """Copy the files of src matching patterns (not recursively) into dst."""
    dst.mkdir(parents=True, exist_ok=True)
    for pattern in patterns:
        for path in sorted(src.glob(pattern)):
            if path.is_file():
                shutil.copy2(path, dst / path.name)


def stage_sources(sdk: Path, out: Path, game: str, platform: str, sdl: Path | None) -> Path:
    """Copy the SDK sources, Dear ImGui and, for Windows, SDL3; returns the Dear ImGui folder."""
    for src, dst, patterns in SDK_SOURCES:
        copy_tree(ROOT / src, sdk / dst, patterns)
    # The game's icon (game/icon_<game>.ico, as CMakeLists.txt) is the kit's game/icon.ico.
    shutil.copy(ROOT / "game" / f"icon_{game}.ico", sdk / "game" / "icon.ico")
    copy_tree(ROOT / "runtime" / "ui", sdk / "ui", ("*.cpp", "*.h"))

    imgui_dir = os.environ.get("IMGUI_DIR")
    imgui = Path(imgui_dir) if imgui_dir else out / "_deps" / "imgui-src"
    copy_tree(imgui, sdk / "imgui", IMGUI_SOURCES)
    copy_tree(imgui / "backends", sdk / "imgui", IMGUI_BACKENDS)

    if platform == "windows":
        shutil.copy2(sdl / "bin" / "SDL3.dll", sdk)
        shutil.copytree(sdl / "include", sdk / "sdl3" / "include")
        (sdk / "sdl3" / "lib").mkdir(parents=True)
        shutil.copy2(sdl / "lib" / "libSDL3.dll.a", sdk / "sdl3" / "lib")
        (sdk / "toolchain.txt").write_text(f"url={LLVM_MINGW_WINDOWS_URL}\nsha256={LLVM_MINGW_WINDOWS_SHA256}\n"
                                           f"size={LLVM_MINGW_WINDOWS_SIZE}\ndir={LLVM_MINGW_WINDOWS_DIR}\n")
    return imgui


def stage_kit_sdl3(sdk: Path, platform: str):
    """Bundle the headers and shared libraries of the SDL3 prefix named by $SDL3_DIR (Linux, macOS kits)."""
    prefix = Path(os.environ["SDL3_DIR"])
    shutil.copytree(prefix / "include", sdk / "sdl3" / "include")
    lib_dir = sdk / "sdl3" / "lib"
    lib_dir.mkdir(parents=True)
    pattern = "lib*/libSDL3*.dylib" if platform == "macos" else "lib*/libSDL3.so*"
    for library in sorted(prefix.glob(pattern)):
        shutil.copy2(library, lib_dir / library.name, follow_symlinks=False)


def game_versions(game: str) -> tuple[str, list[str]]:
    """The stem of a game's executable (ie2) and its versions with the stems of their files
    (BEEF:ie2firestorm, BEBF:ie2blizzard)."""
    catalog = json.loads((ROOT / "config" / game / "dumps.json").read_text(encoding="utf-8"))
    identity = identity_of(game, catalog)
    versions = [f"{v['game_code']}:{v['stem']}" for v in versions_of(catalog, title_of(game, catalog), identity)]
    return identity["short_name"], versions


def stage_game(folder: Path, game: str, versions: list[str] | None = None):
    """A game's own files in folder: game.txt, manifest.tsv, dsprot.tsv, code_variants.tsv,
    achievements/ and mods/. versions: the versions= line (default: the game's own)."""
    folder.mkdir(parents=True, exist_ok=True)
    stem, own = game_versions(game)
    # The versions and the stems of their files (BEEF:ie2firestorm,BEBF:ie2blizzard): a
    # launcher reads them to know that this kit's game uses those names (older kits: ie2.*).
    (folder / "game.txt").write_text(f"game={game}\nstem={stem}\nversions={','.join(versions or own)}\n")
    # "ntr-recomp extract" decrypts the cartridge code with the game's DS Protect list
    # (dsprot.tsv). dsd is still shipped for launchers that call it (ie2-launcher 0.1.29
    # and older) and for games without that list.
    dsprot = ROOT / "config" / game / "dsprot.tsv"
    if dsprot.exists():
        shutil.copy2(dsprot, folder / "dsprot.tsv")
    # The other versions of the game (IE2 Tempête de Glace): the launcher passes this list to
    # "ntr-recomp extract", so a cartridge of any version gives the same code.
    variants = ROOT / "config" / game / "code_variants.tsv"
    if variants.exists():
        shutil.copy2(variants, folder / "code_variants.tsv")
    # The known dumps with their versions, regions and languages, for the launcher's list of games
    # (no game data: checksums, codes and names).
    shutil.copy2(ROOT / "config" / game / "dumps.json", folder / "dumps.json")
    # Always the game asked for: never the one in the environment.
    run([sys.executable, "-I", ROOT / "tools" / "analyze.py", "--game", game, "manifest", "--template", folder / "manifest.tsv"])
    stage_game_files(folder, game)


def stage_game_files(top: Path, game: str):
    """Achievements and bundled mods of the game."""
    config = ROOT / "config" / game
    if (config / "achievements" / "achievements.json").exists():
        shutil.copytree(config / "achievements", top / "achievements")
    # The game's own mods, shipped ready to be enabled.
    for ini_path in sorted((config / "mods").glob("*/mod.ini")):
        shutil.copytree(ini_path.parent, top / "mods" / ini_path.parent.name)


def builtin_mod_owners(games: list[str]) -> dict[str, str]:
    """The id (folder name) of each game's bundled mods, with its game. The launcher copies the
    mods of every game of the kit into the player's single mods/ folder (shared by every
    version), so two games may not bring a mod of the same id: SystemExit then."""
    owners: dict[str, str] = {}
    for game in games:
        for ini_path in sorted((ROOT / "config" / game / "mods").glob("*/mod.ini")):
            mod = ini_path.parent.name
            if mod.lower() in owners:
                sys.exit(f"error: config/{game}/mods/{mod} has the id of a mod of {owners[mod.lower()]}: "
                         "the mods of a kit share one folder, give it another name")
            owners[mod.lower()] = game
    return owners


def stage_licenses(top: Path, imgui: Path, sdl: Path | None):
    """licenses/: the project licence and the licences of the third-party components shipped."""
    folder = top / "licenses"
    folder.mkdir()
    for src, name in LICENSES:
        shutil.copy2(imgui / "LICENSE.txt" if src is None else ROOT / src, folder / name)
    shutil.copy2(fetch(DSD_LICENSE_URL, DSD_LICENSE_SHA256), folder / "dsd.txt")
    if sdl is not None:
        shutil.copy2(sdl.parent / "LICENSE.txt", folder / "SDL3.txt")


def write_zip(stage: Path, archive: Path):
    """Zip every file below stage in sorted path order; ZipInfo.from_file keeps modes and times."""
    archive.unlink(missing_ok=True)
    with zipfile.ZipFile(archive, "w", zipfile.ZIP_DEFLATED) as out:
        for path in sorted(stage.rglob("*")):
            if not path.is_file():
                continue
            info = zipfile.ZipInfo.from_file(path, path.relative_to(stage).as_posix())
            info.compress_type = zipfile.ZIP_DEFLATED
            out.writestr(info, path.read_bytes())


def update_checksums(sums: Path, archives: list[Path]):
    """Replace the lines of archives in sha256sums.txt (others are kept), sorted by file name."""
    names = {archive.name for archive in archives}
    previous = sums.read_text().splitlines() if sums.exists() else []
    lines = [line for line in previous if line.split()[-1] not in names]
    lines.extend(f"{sha256(archive)}  {archive.name}" for archive in archives)
    lines.sort(key=lambda line: line.split()[-1])
    sums.write_text("\n".join(lines) + "\n")


def ndk_license(xml: bytes, license_id: str) -> str:
    """The text of licence license_id in Android's repository2-3.xml."""
    import xml.etree.ElementTree as ElementTree
    for element in ElementTree.fromstring(xml).iter():
        if element.tag.rsplit("}", 1)[-1] == "license" and element.get("id") == license_id:
            return (element.text or "").strip() + "\n"
    sys.exit(f"error: licence {license_id} not found in the Android repository")


def android_addon(version: str) -> int:
    """ie-recomp-kit-<version>-android.zip (see the module's help)."""
    sys.path.insert(0, str(ROOT / "tools"))
    import android  # tools/android.py
    runtime_apk = android.OUT / "runtime.apk"
    if not runtime_apk.exists():
        sys.exit(f"error: {runtime_apk} missing: run tools/android.py template first")
    stage = RELEASE_DIR / "stage"
    shutil.rmtree(stage, ignore_errors=True)
    top = stage / KIT_PACKAGE
    folder = top / "android"
    folder.mkdir(parents=True)
    (top / "version.txt").write_text(version + "\n")
    shutil.copy2(runtime_apk, folder / "runtime.apk")
    prefix = android.sdl_prefix()
    shutil.copytree(prefix / "include", folder / "sdl3" / "include")
    (folder / "sdl3" / "lib").mkdir(parents=True)
    shutil.copy2(prefix / "lib" / android.ABI / "libSDL3.so", folder / "sdl3" / "lib" / "libSDL3.so")
    lines = [f"revision={android.NDK_REVISION}", f"dir={android.NDK_DIR}", f"api={android.API_LEVEL}",
             f"sdl3={android.SDL3_VERSION}"]
    lines += [f"{host}={url} {size} {sha1}" for host, (url, size, sha1) in sorted(android.NDK_ARCHIVES.items())]
    (folder / "ndk.txt").write_text("\n".join(lines) + "\n")
    with urllib.request.urlopen(android.NDK_REPOSITORY) as response:
        text = ndk_license(response.read(), android.NDK_LICENSE_ID)
    (folder / "ndk-license.txt").write_text(text, encoding="utf-8")
    (top / "licenses").mkdir()
    shutil.copy2(ROOT / "LICENSE", top / "licenses" / "ie-recomp-engine.txt")
    shutil.copy2(android.OUT / "SDL3-LICENSE.txt", top / "licenses" / "SDL3.txt")
    shutil.copy2(ROOT / "android" / "licenses" / "ZXing.txt", top / "licenses" / "ZXing.txt")

    archive = RELEASE_DIR / f"{KIT_PACKAGE}-{version}-android.zip"
    write_zip(stage, archive)
    sums = RELEASE_DIR / "sha256sums.txt"
    update_checksums(sums, [archive])
    (RELEASE_DIR / "assets.txt").write_text(f"{archive}\n{sums}\n", encoding="utf-8")
    print(f"release: {archive} ({archive.stat().st_size / 2**20:.1f} MiB)")
    return 0


def main() -> int:
    ap = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    ap.add_argument("--platform", choices=["windows", "linux", "macos", "android"], default="windows")
    ap.add_argument("--game", default=DEFAULT_GAME,
                    help=f"config/<game>, comma-separated, the main one first (default {DEFAULT_GAME})")
    ap.add_argument("--kit", action="store_true",
                    help="kept for compatibility: the kit is the only package (same output without it)")
    args = ap.parse_args()
    platform = args.platform
    games = [g.strip() for g in args.game.split(",") if g.strip()]
    for g in games:
        if not (ROOT / "config" / g / "dumps.json").exists():
            ap.error(f"config/{g}/dumps.json missing")
    game = games[0]  # the main game: built with ntr-recomp, its files also at the top
    exe = ".exe" if platform == "windows" else ""
    version = (ROOT / "VERSION").read_text().strip()
    if platform == "android":
        return android_addon(version)

    out, sdl = build(platform, game)

    stage = RELEASE_DIR / "stage"
    shutil.rmtree(stage, ignore_errors=True)
    # A single folder: the SDK itself.
    sdk = stage / KIT_PACKAGE
    bin_dir = sdk / "bin"
    bin_dir.mkdir(parents=True)

    shutil.copy2(out / "recompiler" / f"ntr-recomp{exe}", bin_dir)
    if platform == "macos":
        macos_dsd(bin_dir / "dsd")
    else:
        shutil.copy2(fetch(*DSD_BINARIES[platform]), bin_dir / f"dsd{exe}")
    executable = stat.S_IXUSR | stat.S_IXGRP | stat.S_IXOTH
    for path in bin_dir.iterdir():
        path.chmod(path.stat().st_mode | executable)
    (sdk / "version.txt").write_text(version + "\n")

    imgui = stage_sources(sdk, out, game, platform, sdl)
    # The commit, for the start line of the players' logs (runtime/src/diag.cpp).
    commit = subprocess.run(["git", "rev-parse", "--short=8", "HEAD"], cwd=ROOT, capture_output=True, text=True)
    if commit.returncode == 0:
        (sdk / "runtime" / "build_commit.h").write_text(f'#define NTR_BUILD_COMMIT "{commit.stdout.strip()}"\n')
    if platform in ("linux", "macos") and os.environ.get("SDL3_DIR"):
        stage_kit_sdl3(sdk, platform)
    # Each game in games/<game>/; the main one also at the top, with the versions of every
    # game (a launcher that knows games/ builds each game from its own folder).
    builtin_mod_owners(games)
    every = [v for g in games for v in game_versions(g)[1]]
    stage_game(sdk, game, every)
    with open(sdk / "game.txt", "a") as f:
        f.write(f"games={','.join(games)}\n")
    for g in games:
        stage_game(sdk / "games" / g, g)
        shutil.copy(ROOT / "game" / f"icon_{g}.ico", sdk / "games" / g / "icon.ico")
    stage_licenses(sdk, imgui, sdl)
    # Only the compiler toolchain.txt pins: what another one made is not what the player's would.
    if platform == "windows" and os.environ.get("LLVM_MINGW"):
        print("engine: left out, LLVM_MINGW is not the pinned compiler", flush=True)
    elif platform == "windows":
        cxx = llvm_mingw_host() / "bin" / f"x86_64-w64-mingw32-clang++{'.exe' if os.name == 'nt' else ''}"
        print(f"engine: {ready_engine.make(sdk, games, cxx)} objects", flush=True)

    archive = RELEASE_DIR / f"{KIT_PACKAGE}-{version}-{platform}.zip"
    write_zip(stage, archive)
    archives = [archive]
    sums = RELEASE_DIR / "sha256sums.txt"
    update_checksums(sums, archives)
    # Files the release workflow uploads (shown on the release page under these names).
    uploads = [str(path) for path in archives] + [str(sums)]
    (RELEASE_DIR / "assets.txt").write_text("\n".join(uploads) + "\n", encoding="utf-8")
    for path in archives:
        print(f"release: {path} ({path.stat().st_size / 2**20:.1f} MiB)")
    print(f"sums: {sums}")
    return 0


if __name__ == "__main__":
    sys.exit(main())
