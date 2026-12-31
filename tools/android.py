#!/usr/bin/env python3
"""Android host app and dynamic game modules (roadmap 2.7.e, decision 0010, docs/development/ANDROID.md).

IE Recomp on Android is a single signed host app (io.github.nassct.ierecomp) containing the
launcher UI, SDL3 and the native module loader (libie_recomp_host.so) — with NO game code and
NO game data. Each game is built on the player's PC from their own cartridge as a private
dynamic module (.iemod zip holding module.json, lib/arm64-v8a/lib<stem>.so, the data package
and achievements) and imported into the host app.

Usage:

  python3 tools/android.py sdl                    # SDL's Android archive -> build/android/sdl3/
  python3 tools/android.py host                   # libie_recomp_host.so (game-free host loader, NDK)
  python3 tools/android.py template               # build/android/runtime.apk (single host app, SDK + Gradle)
  python3 tools/android.py build [--game ie2fr]   # lib<stem>.so module with NDK (ANDROID_NDK_HOME)
  python3 tools/android.py module [--game ie2fr] [--pak build/ie2fr.pak] [--out game.iemod]
                                                  # Decision 0010 .iemod module bundle + manifest + SHA-256
  python3 tools/android.py package [--game ie2fr] [--pak build/ie2fr.pak] [--out game.apk]
                                                  # Transitional fallback standalone APK (decision 0010 #4)

Nothing here accepts a licence: the Android SDK and NDK must already be installed by whoever
uses them (the licence is theirs to accept). The host APK holds no game data and no game code.
"""

import argparse
import hashlib
import json
import os
import re
import shutil
import struct
import subprocess
import sys
import urllib.request
import zipfile
import zlib
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
OUT = ROOT / "build" / "android"
TOOLS = ROOT / "build" / "tools"

SDL3_VERSION = "3.4.18"
SDL3_ANDROID_URL = (f"https://github.com/libsdl-org/SDL/releases/download/release-{SDL3_VERSION}/"
                    f"SDL3-devel-{SDL3_VERSION}-android.zip")
SDL3_ANDROID_SHA256 = "e09e4d6593335d089ba124375e8b8abd0fd75173dffcd2c17012b45af121d4e9"

# Decision 0010 dynamic game module contract (must match runtime/include/ntr/module_abi.h
# and android/app/src/main/java/io/github/nassct/ierecomp/ModuleManifest.java).
MODULE_FORMAT_VERSION = 1
MODULE_ABI_VERSION = 1
HOST_APP_ID = "io.github.nassct.ierecomp"
HOST_LIB_NAME = "libie_recomp_host.so"
HOST_3DS_LIB_NAME = "libie_recomp_3ds_host.so"

# The NDK the launcher downloads on the player's PC once the player has accepted its licence
# (Android's repository, repository2-3.xml: size and SHA-1 as published there). The kit's
# android/ndk.txt carries them.
NDK_REVISION = "29.0.14206865"
NDK_DIR = "android-ndk-r29"
NDK_ARCHIVES = {
    "windows": ("https://dl.google.com/android/repository/android-ndk-r29-windows.zip", 833850862,
                "ab3bb30fbb9e6903666d60c55d11e78b04e07472"),
    "linux": ("https://dl.google.com/android/repository/android-ndk-r29-linux.zip", 783549481,
              "87e2bb7e9be5d6a1c6cdf5ec40dd4e0c6d07c30b"),
    "macos": ("https://dl.google.com/android/repository/android-ndk-r29-darwin.zip", 1049519838,
              "03d29fbb57e3c05a7d53597dd011d856c1456a4f"),
}
NDK_REPOSITORY = "https://dl.google.com/android/repository/repository2-3.xml"
NDK_LICENSE_ID = "android-sdk-license"

# The oldest Android the app runs on (app/build.gradle's minSdk): 7.0, with APK signature v2.
API_LEVEL = 24
ABI = "arm64-v8a"
# Alignment in the APK: native libraries on 16 KiB pages (Android 15 devices may use them),
# everything else stored on 4 bytes, as zipalign does.
LIB_ALIGN = 16384
DATA_ALIGN = 4
# Where the game's files go in a transitional fallback APK (runtime/src/bundle.cpp unpacks them).
GAME_ASSETS = "assets/game/"


def engine_version() -> str:
    return (ROOT / "VERSION").read_text(encoding="utf-8").strip()


def run(cmd, **kwargs):
    args = [str(part) for part in cmd]
    print("+", " ".join(args), flush=True)
    subprocess.run(args, check=True, **kwargs)


def sha256(path: Path) -> str:
    with open(path, "rb") as stream:
        return hashlib.file_digest(stream, "sha256").hexdigest()


def fetch(url: str, digest: str) -> Path:
    """The file at url, cached in build/tools and checked against its SHA-256."""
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


# --- SDL3 for Android -------------------------------------------------------------------------

def sdl_aar() -> Path:
    """SDL3-<version>.aar, taken from SDL's Android archive (pinned)."""
    aar = OUT / f"SDL3-{SDL3_VERSION}.aar"
    if not aar.exists():
        OUT.mkdir(parents=True, exist_ok=True)
        with zipfile.ZipFile(fetch(SDL3_ANDROID_URL, SDL3_ANDROID_SHA256)) as zf:
            aar.write_bytes(zf.read(f"SDL3-{SDL3_VERSION}.aar"))
            (OUT / "SDL3-LICENSE.txt").write_bytes(zf.read("LICENSE.txt"))
    return aar


def sdl_prefix() -> Path:
    """build/android/sdl3/: the arm64 SDL3 as an install prefix (include/, lib/arm64-v8a/,
    lib/cmake/SDL3/, share/java/SDL3/), the layout the archive's own CMake files expect."""
    prefix = OUT / "sdl3"
    lib = prefix / "lib" / ABI / "libSDL3.so"
    if lib.exists():
        return prefix
    with zipfile.ZipFile(sdl_aar()) as aar:
        for name in aar.namelist():
            if name.endswith("/"):
                continue
            target = None
            if name.startswith("prefab/modules/SDL3-Headers/include/"):
                target = prefix / "include" / name.removeprefix("prefab/modules/SDL3-Headers/include/")
            elif name == f"prefab/modules/SDL3-shared/libs/android.{ABI}/libSDL3.so":
                target = lib
            elif name == f"prefab/modules/SDL3_test/libs/android.{ABI}/libSDL3_test.a":
                target = prefix / "lib" / ABI / "libSDL3_test.a"
            elif name.startswith("cmake/"):
                target = prefix / "lib" / "cmake" / "SDL3" / name.removeprefix("cmake/")
            elif name == "classes.jar":
                target = prefix / "share" / "java" / "SDL3" / f"SDL3-{SDL3_VERSION}.jar"
            if target is not None:
                target.parent.mkdir(parents=True, exist_ok=True)
                target.write_bytes(aar.read(name))
    return prefix


# --- the single host APK (Gradle) -------------------------------------------------------------

def icon_png(game: str, size: int) -> bytes:
    """The largest picture of game/icon_<game>.ico (PNG inside), as is."""
    data = (ROOT / "game" / f"icon_{game}.ico").read_bytes()
    count = struct.unpack_from("<H", data, 4)[0]
    best = None
    for i in range(count):
        w, h, _, _, _, _, length, offset = struct.unpack_from("<BBBBHHII", data, 6 + 16 * i)
        w, h = w or 256, h or 256
        if data[offset:offset + 4] == b"\x89PNG" and (best is None or w > best[0]):
            best = (w, data[offset:offset + length])
    if best is None:
        sys.exit(f"error: game/icon_{game}.ico holds no PNG picture")
    return best[1]


def padded_png(png: bytes, canvas: int) -> bytes:
    """The picture centred on a transparent canvas x canvas square (adaptive icons crop the
    edges of their foreground)."""
    sys.path.insert(0, str(ROOT / "tools"))
    from ntr.png import read_png, write_png_rgba  # tools/ntr/png.py
    w, h, pixels = read_png(png)
    rows = []
    left, top = (canvas - w) // 2, (canvas - h) // 2
    for y in range(canvas):
        row = bytearray(canvas * 4)
        if top <= y < top + h:
            for x in range(w):
                row[(left + x) * 4:(left + x) * 4 + 4] = bytes(pixels[y - top][x])
        rows.append(bytes(row))
    return write_png_rgba(canvas, canvas, rows)


def write_icons(game: str):
    res = ROOT / "android" / "app" / "src" / "main" / "res" / "mipmap-xxxhdpi"
    res.mkdir(parents=True, exist_ok=True)
    png = icon_png(game, 256)
    (res / "ic_launcher.png").write_bytes(png)
    (res / "ic_launcher_foreground.png").write_bytes(padded_png(png, 432))


def stage_3ds_host(library: Path, version: str) -> Path:
    """Stage only the separate game-free ARM64 library (not a recompiled game)."""
    if library.name != HOST_3DS_LIB_NAME or not re.fullmatch(r"[0-9]+\.[0-9]+\.[0-9]+", version):
        raise ValueError("Expected the 3DS host library and its engine version")
    with library.open("rb") as f:
        header = f.read(64)
    if (len(header) != 64 or header[:6] != b"\x7fELF\x02\x01"
            or struct.unpack_from("<HH", header, 16) != (3, 183)):
        raise ValueError("The 3DS host must be an ARM64 ELF shared library")
    stage = OUT / "host-3ds-jni"
    dest = stage / ABI / HOST_3DS_LIB_NAME
    dest.parent.mkdir(parents=True, exist_ok=True)
    if any(p.is_file() and p != dest for p in stage.rglob("*")):
        raise ValueError("Unexpected file in 3DS host staging directory")
    shutil.copy2(library, dest)
    return stage


def template(game: str, kit: Path | None = None, kit_url: str = "", preview: bool = False,
             host_3ds: Path | None = None, host_3ds_version: str = "") -> Path:
    """build/android/runtime.apk, with Gradle (GRADLE, else gradle on the PATH) and the Android
    SDK (ANDROID_HOME) already installed. `kit` (tools/phone.py kit) is the only one that the app
    will take to prepare games on the phone; without it, none."""
    if kit_url and (kit is None or not re.fullmatch(
            r"https://github\.com/NassCT/(?:ie-recomp-engine|ie-recomp)/releases/download/[A-Za-z0-9._-]+/[A-Za-z0-9._-]+\.iekit",
            kit_url)):
        sys.exit("error: --kit-url needs the matching --kit and an official project release URL")
    if bool(host_3ds) != bool(host_3ds_version):
        sys.exit("error: --3ds-host and --3ds-host-version must be supplied together")
    stage_3ds = stage_3ds_host(host_3ds, host_3ds_version) if host_3ds else None
    libs = ROOT / "android" / "app" / "libs"
    libs.mkdir(parents=True, exist_ok=True)
    shutil.copy2(sdl_aar(), libs / f"SDL3-{SDL3_VERSION}.aar")
    # SDL's archive keeps libSDL3.so under prefab/, which Gradle does not package: put it in
    # jniLibs/ so it lands in lib/<abi>/ of the APK, beside the game-free host loader
    # (`tools/android.py host`), without which the app can start no game.
    jni = ROOT / "android" / "app" / "src" / "main" / "jniLibs" / ABI
    jni.mkdir(parents=True, exist_ok=True)
    shutil.copy2(sdl_prefix() / "lib" / ABI / "libSDL3.so", jni / "libSDL3.so")
    host_lib = OUT / HOST_LIB_NAME
    if not host_lib.exists():
        sys.exit(f"error: {host_lib} missing; make it with: python3 tools/android.py host")
    shutil.copy2(host_lib, jni / HOST_LIB_NAME)
    write_icons(game)
    gradle = os.environ.get("GRADLE") or shutil.which("gradle")
    if not gradle:
        sys.exit("error: Gradle not found (GRADLE or gradle on the PATH)")
    run([gradle, "-p", ROOT / "android", "--no-daemon", "assembleRelease", f"-PsdlVersion={SDL3_VERSION}",
         f"-PkitSha256={sha256(kit) if kit else ''}", f"-PkitUrl={kit_url}", f"-PprivatePreview={str(preview).lower()}",
         f"-Pengine3dsVersion={host_3ds_version}", f"-Pengine3dsJni={stage_3ds or ''}"])
    built = ROOT / "android" / "app" / "build" / "outputs" / "apk" / "release" / "app-release-unsigned.apk"
    target = OUT / "runtime.apk"
    shutil.copy2(built, target)
    with zipfile.ZipFile(target) as apk:
        names = apk.namelist()
    for needed in ("AndroidManifest.xml", "classes.dex", f"lib/{ABI}/libSDL3.so", f"lib/{ABI}/{HOST_LIB_NAME}"):
        if needed not in names:
            sys.exit(f"error: {target} has no {needed}")
    if (f"lib/{ABI}/{HOST_3DS_LIB_NAME}" in names) != bool(host_3ds):
        sys.exit("error: APK 3DS host presence does not match the requested configuration")
    print(f"host APK: {target} ({target.stat().st_size >> 10} KiB)")
    return target


# --- native libraries (NDK) -------------------------------------------------------------------

def ndk_home() -> Path:
    for var in ("ANDROID_NDK_HOME", "ANDROID_NDK_ROOT", "ANDROID_NDK_LATEST_HOME"):
        if os.environ.get(var):
            return Path(os.environ[var])
    sys.exit("error: set ANDROID_NDK_HOME to an installed NDK (its licence is yours to accept)")


def build_host_loader() -> Path:
    """Cross-compiles libie_recomp_host.so (the game-free host module loader) with the NDK."""
    ndk = ndk_home()
    out = ROOT / "build" / "cmake-android-host"
    options = [f"-DCMAKE_TOOLCHAIN_FILE={ndk / 'build' / 'cmake' / 'android.toolchain.cmake'}",
               f"-DANDROID_ABI={ABI}", f"-DANDROID_PLATFORM=android-{API_LEVEL}", "-DANDROID_STL=c++_static",
               "-DCMAKE_BUILD_TYPE=Release", "-DNTR_BUILD_RECOMPILER=OFF", "-DNTR_BUILD_ANDROID_HOST=ON",
               f"-DNTR_GENERATED_DIR={out / 'no-generated-code'}",
               f"-DSDL3_DIR={sdl_prefix() / 'lib' / 'cmake' / 'SDL3'}"]
    if os.environ.get("IMGUI_DIR"):
        options.append(f"-DFETCHCONTENT_SOURCE_DIR_IMGUI={os.environ['IMGUI_DIR']}")
    run(["cmake", "-S", ROOT, "-B", out, "-G", "Ninja", *options])
    run(["cmake", "--build", out, "--target", "ie-recomp-host", "-j", str(os.cpu_count() or 4)])
    built = out / "android" / "host" / HOST_LIB_NAME
    OUT.mkdir(parents=True, exist_ok=True)
    target = OUT / HOST_LIB_NAME
    shutil.copy2(built, target)
    return target


def build_library(game: str, generated: Path | None, *, module: bool = True) -> Path:
    """Cross-compiles the game module library (lib<stem>.so by default, or legacy libmain.so with
    module=False) with the NDK's CMake toolchain. Without generated code, compiles ntr-runtime
    and ie-recomp-host as a build check."""
    ndk = ndk_home()
    out = ROOT / "build" / f"cmake-android-{game}"
    gen = generated or (ROOT / "build" / f"recomp-{game}" / "gen")
    options = [f"-DCMAKE_TOOLCHAIN_FILE={ndk / 'build' / 'cmake' / 'android.toolchain.cmake'}",
               f"-DANDROID_ABI={ABI}", f"-DANDROID_PLATFORM=android-{API_LEVEL}", "-DANDROID_STL=c++_static",
               "-DCMAKE_BUILD_TYPE=Release", "-DNTR_BUILD_RECOMPILER=OFF", f"-DNTR_GAME={game}",
               f"-DNTR_ANDROID_MODULE={'ON' if module else 'OFF'}",
               f"-DNTR_GENERATED_DIR={gen}", f"-DSDL3_DIR={sdl_prefix() / 'lib' / 'cmake' / 'SDL3'}"]
    if os.environ.get("IMGUI_DIR"):
        options.append(f"-DFETCHCONTENT_SOURCE_DIR_IMGUI={os.environ['IMGUI_DIR']}")
    run(["cmake", "-S", ROOT, "-B", out, "-G", "Ninja", *options])
    if not any((gen / name).exists() for name in ("registry.cpp", "registry.c")):
        run(["cmake", "--build", out, "--target", "ntr-runtime", "ie-recomp-host", "-j", str(os.cpu_count() or 4)])
        print("no generated code: the runtime and host loader were compiled, not the game")
        return out
    stem = json.loads((ROOT / "config" / game / "dumps.json").read_text(encoding="utf-8"))["short_name"]
    run(["cmake", "--build", out, "--target", stem, "-j", str(os.cpu_count() or 4)])
    lib_name = f"lib{stem}.so" if module else "libmain.so"
    return out / "game" / lib_name


# --- Decision 0010 dynamic game module bundles (.iemod) ---------------------------------------

def _is_safe_rel_path(rel: str) -> bool:
    if not rel or rel.startswith("/") or rel.endswith("/"):
        return False
    for seg in rel.split("/"):
        if not seg or seg in (".", "..") or "\\" in seg or ":" in seg or "\x00" in seg:
            return False
    return True


def dump_metadata(game: str, pak: Path | None = None, game_code: str | None = None) -> dict:
    """Resolves module metadata (module_id, lib_stem, game_code, region, languages, title,
    subtitle) from config/<game>/dumps.json for the given .pak or game code."""
    catalog = json.loads((ROOT / "config" / game / "dumps.json").read_text(encoding="utf-8"))
    code = game_code
    if not code and pak is not None:
        with open(pak, "rb") as f:
            f.seek(0x0C)
            code = f.read(4).decode("ascii", "replace")
    selected = None
    for dump in catalog.get("dumps", []):
        if code and dump.get("game_code") == code:
            selected = dump
            break
    if selected is None:
        canonical = catalog.get("canonical")
        for dump in catalog.get("dumps", []):
            if dump.get("variant") == canonical:
                selected = dump
                break
    if selected is None and catalog.get("dumps"):
        selected = catalog["dumps"][0]
    selected = selected or {}
    lib_stem = catalog["short_name"]
    return {
        "module_id": selected.get("stem") or lib_stem,
        "lib_stem": lib_stem,
        "game_id": game,
        "game_code": selected.get("game_code") or catalog.get("game_code", ""),
        "region": selected.get("region") or "EUR",
        "languages": list(selected.get("languages") or [selected.get("ui_language") or catalog.get("ui_language", "en")]),
        "title": selected.get("title") or catalog.get("title", game),
        "subtitle": selected.get("subtitle") if "subtitle" in selected else catalog.get("subtitle", ""),
    }


def build_module_manifest(
    game: str,
    library: Path | None,
    pak: Path | None = None,
    *,
    abi: str = ABI,
    engine_ver: str | None = None,
    game_code: str | None = None,
    signer_fingerprint: str = "",
    signature: str = "",
    achievements_rel: str = "",
) -> dict:
    """Builds the module.json dictionary matching ModuleManifest in C++ and Java. Without a library,
    the description of a game still to be made on the phone: {library_sha256} and {pak_sha256}
    stand for what android/compiler/prepare.cpp will fill in."""
    meta = dump_metadata(game, pak, game_code)
    lib_rel = f"lib/{abi}/lib{meta['lib_stem']}.so"
    manifest = {
        "format_version": MODULE_FORMAT_VERSION,
        "abi_version": MODULE_ABI_VERSION,
        "host_only": True,
        "engine_version": engine_ver or engine_version(),
        "sdl_version": SDL3_VERSION,
        "abi": abi,
        "module_id": meta["module_id"],
        "game_id": meta["game_id"],
        "game_code": meta["game_code"],
        "region": meta["region"],
        "languages": meta["languages"],
        "title": meta["title"],
    }
    if meta["subtitle"]:
        manifest["subtitle"] = meta["subtitle"]
    manifest["library"] = lib_rel
    manifest["library_sha256"] = sha256(library) if library else "{library_sha256}"
    if library is None:
        manifest["pak"] = f"game/{meta['module_id']}.pak"
        manifest["pak_sha256"] = "{pak_sha256}"
    elif pak is not None:
        manifest["pak"] = f"game/{meta['module_id']}.pak"
        manifest["pak_sha256"] = sha256(pak)
    if achievements_rel:
        manifest["achievements"] = achievements_rel
    if signer_fingerprint:
        manifest["signer_fingerprint"] = signer_fingerprint.lower()
    if signature:
        manifest["signature"] = signature
    return manifest


def pack_module(
    game: str,
    library: Path,
    out: Path,
    pak: Path | None = None,
    *,
    abi: str = ABI,
    engine_ver: str | None = None,
    game_code: str | None = None,
    signer_fingerprint: str = "",
    signature: str = "",
    include_achievements: bool = True,
) -> dict:
    """Packages a Decision 0010 .iemod module archive (zip) containing module.json, the shared
    library lib/<abi>/lib<stem>.so, optional data package and achievements."""
    achievements_dir = ROOT / "config" / game / "achievements"
    has_achievements = include_achievements and (achievements_dir / "achievements.json").exists()
    manifest = build_module_manifest(
        game,
        library,
        pak,
        abi=abi,
        engine_ver=engine_ver,
        game_code=game_code,
        signer_fingerprint=signer_fingerprint,
        signature=signature,
        achievements_rel="game/achievements/achievements.json" if has_achievements else "",
    )
    out.parent.mkdir(parents=True, exist_ok=True)
    with zipfile.ZipFile(out, "w") as zf:
        zf.writestr("module.json", json.dumps(manifest, indent=2, ensure_ascii=False) + "\n",
                    compress_type=zipfile.ZIP_DEFLATED)
        zf.write(library, manifest["library"], compress_type=zipfile.ZIP_STORED)
        if pak is not None:
            zf.write(pak, manifest["pak"], compress_type=zipfile.ZIP_STORED)
        if has_achievements:
            for path in sorted(achievements_dir.rglob("*")):
                if path.is_file():
                    rel = f"game/achievements/{path.relative_to(achievements_dir).as_posix()}"
                    zf.write(path, rel, compress_type=zipfile.ZIP_DEFLATED)
    return manifest


MAX_BUNDLE_ENTRIES = 1024
MAX_BUNDLE_BYTES = 1024 * 1024 * 1024  # 1 GiB uncompressed budget
MAX_MANIFEST_BYTES = 256 * 1024


def verify_module(
    bundle: Path,
    *,
    expected_engine_version: str | None = None,
    expected_abi: str | None = None,
) -> dict:
    """Validates a .iemod archive's manifest, path safety, symlinks, bounds, ELF magic,
    host-only flag and SHA-256 digests."""
    with zipfile.ZipFile(bundle) as zf:
        seen: set[str] = set()
        total_bytes = 0
        for info in zf.infolist():
            if info.is_dir():
                continue
            if len(seen) >= MAX_BUNDLE_ENTRIES:
                raise ValueError("module bundle exceeds entry count limit")
            if ((info.external_attr >> 16) & 0o170000) == 0o120000:
                raise ValueError(f"symlink entry is forbidden in module bundle: {info.filename}")
            if not _is_safe_rel_path(info.filename):
                raise ValueError(f"unsafe path in module bundle: {info.filename}")
            if info.filename in seen:
                raise ValueError(f"duplicate entry in module bundle: {info.filename}")
            seen.add(info.filename)
            total_bytes += info.file_size
            if total_bytes > MAX_BUNDLE_BYTES:
                raise ValueError("module bundle exceeds uncompressed size limit")
        if "module.json" not in seen:
            raise ValueError("module.json is absent from module bundle")
        manifest_info = zf.getinfo("module.json")
        if manifest_info.file_size > MAX_MANIFEST_BYTES:
            raise ValueError("module.json exceeds size limit")
        raw_manifest = zf.read(manifest_info)
        if len(raw_manifest) > MAX_MANIFEST_BYTES:
            raise ValueError("module.json exceeds size limit")
        manifest = json.loads(raw_manifest.decode("utf-8"))
        if not isinstance(manifest, dict):
            raise ValueError("module.json must be a JSON object")
        if manifest.get("format_version") != MODULE_FORMAT_VERSION:
            raise ValueError(f"unsupported format_version: {manifest.get('format_version')}")
        if manifest.get("abi_version") != MODULE_ABI_VERSION:
            raise ValueError(f"unsupported abi_version: {manifest.get('abi_version')}")
        if manifest.get("host_only") is not True:
            raise ValueError("module must declare host_only=true")
        if expected_engine_version and manifest.get("engine_version") != expected_engine_version:
            raise ValueError(
                f"engine_version mismatch: {manifest.get('engine_version')} != {expected_engine_version}")
        if expected_abi and manifest.get("abi") != expected_abi:
            raise ValueError(f"abi mismatch: {manifest.get('abi')} != {expected_abi}")
        lib_rel = manifest.get("library", "")
        if not _is_safe_rel_path(lib_rel) or lib_rel not in seen:
            raise ValueError(f"library entry absent or unsafe: {lib_rel}")
        lib_bytes = zf.read(lib_rel)
        if lib_rel.endswith(".so") and lib_bytes[:4] != b"\x7fELF":
            raise ValueError(f"library is not a valid ELF shared object: {lib_rel}")
        lib_sha = hashlib.sha256(lib_bytes).hexdigest()
        if lib_sha != manifest.get("library_sha256"):
            raise ValueError("library SHA-256 mismatch")
        pak_rel = manifest.get("pak", "")
        if pak_rel:
            if not _is_safe_rel_path(pak_rel) or pak_rel not in seen:
                raise ValueError(f"pak entry absent or unsafe: {pak_rel}")
            pak_sha = hashlib.sha256(zf.read(pak_rel)).hexdigest()
            if pak_sha != manifest.get("pak_sha256"):
                raise ValueError("pak SHA-256 mismatch")
        ach_rel = manifest.get("achievements", "")
        if ach_rel and (not _is_safe_rel_path(ach_rel) or ach_rel not in seen):
            raise ValueError(f"achievements entry absent or unsafe: {ach_rel}")
    return manifest


# --- transitional fallback APK (decision 0010 #4) ---------------------------------------------

def aligned_extra(offset_of_data: int, align: int) -> bytes:
    """An extra field (Android's zipalign id 0xD935) padding the data to `align` bytes."""
    if align <= 1:
        return b""
    pad = (-(offset_of_data + 6)) % align
    return struct.pack("<HHH", 0xD935, 2 + pad, align) + b"\0" * pad


def pack_apk(template_apk: Path, out: Path, added: list[tuple[str, Path]]):
    """The runtime APK with the `added` files (name in the APK, file on disk), every stored entry
    aligned (libraries on 16 KiB, others on 4 bytes) and compressed entries copied as they are.
    Unsigned: the signature (scheme v2) is added after this, over the result."""
    entries = []
    with zipfile.ZipFile(template_apk) as src:
        names = {name for name, _ in added}
        for info in src.infolist():
            if info.filename in names or info.filename.startswith("META-INF/"):
                continue  # replaced, or an old signature
            entries.append((info, src.read(info.filename)))
    out.parent.mkdir(parents=True, exist_ok=True)
    with open(out, "wb") as f:
        central = []

        def write_entry(name: str, data: bytes, compress: bool, date_time=(2026, 1, 1, 0, 0, 0)):
            raw = name.encode()
            crc = zlib.crc32(data) & 0xFFFFFFFF
            if compress:
                c = zlib.compressobj(9, zlib.DEFLATED, -15)
                body = c.compress(data) + c.flush()
                method, extra = 8, b""
            else:
                body, method = data, 0
                align = LIB_ALIGN if name.endswith(".so") else DATA_ALIGN
                extra = aligned_extra(f.tell() + 30 + len(raw), align)
            year, month, day, hour, minute, second = date_time
            dos_time = hour << 11 | minute << 5 | second // 2
            dos_date = max(year - 1980, 0) << 9 | month << 5 | day
            offset = f.tell()
            if len(body) >= 0xFFFFFFFF or offset >= 0xFFFFFFFF:
                sys.exit("error: the APK would need zip64")
            f.write(struct.pack("<IHHHHHIIIHH", 0x04034B50, 20, 0x0800, method, dos_time, dos_date, crc,
                                len(body), len(data), len(raw), len(extra)) + raw + extra)
            f.write(body)
            central.append(struct.pack("<IHHHHHHIIIHHHHHII", 0x02014B50, 20, 20, 0x0800, method, dos_time,
                                       dos_date, crc, len(body), len(data), len(raw), 0, 0, 0, 0, 0, offset) + raw)

        for info, data in entries:
            write_entry(info.filename, data, info.compress_type == zipfile.ZIP_DEFLATED, info.date_time)
        for name, path in added:
            write_entry(name, path.read_bytes(), False)
        start = f.tell()
        for record in central:
            f.write(record)
        size = f.tell() - start
        f.write(struct.pack("<IHHHHIIH", 0x06054B50, 0, 0, len(central), len(central), size, start, 0))


def check_aligned(apk: Path) -> list[str]:
    """Stored entries that are not aligned as Android wants (empty when all are)."""
    bad = []
    with zipfile.ZipFile(apk) as zf, open(apk, "rb") as f:
        for info in zf.infolist():
            if info.compress_type != zipfile.ZIP_STORED:
                continue
            f.seek(info.header_offset)
            header = f.read(30)
            name_len, extra_len = struct.unpack_from("<HH", header, 26)
            data = info.header_offset + 30 + name_len + extra_len
            align = LIB_ALIGN if info.filename.endswith(".so") else DATA_ALIGN
            if data % align:
                bad.append(info.filename)
    return bad


def game_files(game: str, pak: Path) -> list[tuple[str, Path]]:
    """The game's files for assets/game/: the package (under the stem of its version) and the
    achievements."""
    stem = version_stem(game, pak)
    files = [(f"{GAME_ASSETS}{stem}.pak", pak)]
    achievements = ROOT / "config" / game / "achievements"
    if (achievements / "achievements.json").exists():
        for path in sorted(achievements.rglob("*")):
            if path.is_file():
                files.append((f"{GAME_ASSETS}achievements/{path.relative_to(achievements).as_posix()}", path))
    return files


def version_stem(game: str, pak: Path) -> str:
    """ie2firestorm, ie2blizzard...: the stem of the version whose game code the package has."""
    return dump_metadata(game, pak)["module_id"]


def sign(unsigned: Path, out: Path):
    """apksigner (the newest of ANDROID_HOME/build-tools) with build/android/ie-recomp.keystore,
    made with keytool the first time: never a key in the repository."""
    home = os.environ.get("ANDROID_HOME") or os.environ.get("ANDROID_SDK_ROOT")
    tools = sorted((Path(home) / "build-tools").glob("*/apksigner*")) if home else []
    apksigner = shutil.which("apksigner") or (str(tools[-1]) if tools else None)
    if not apksigner:
        sys.exit("error: apksigner not found (ANDROID_HOME/build-tools); the unsigned APK is " + str(unsigned))
    keystore = OUT / "ie-recomp.keystore"
    if not keystore.exists():
        run(["keytool", "-genkeypair", "-keystore", keystore, "-storepass", "ie-recomp", "-alias", "ie-recomp",
             "-keyalg", "EC", "-groupname", "secp256r1", "-validity", "36500", "-dname", "CN=IE Recomp player"])
    run([apksigner, "sign", "--ks", keystore, "--ks-pass", "pass:ie-recomp", "--min-sdk-version", str(API_LEVEL),
         "--v1-signing-enabled", "false", "--out", out, unsigned])


def main() -> int:
    ap = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    ap.add_argument("command", choices=["sdl", "host", "template", "build", "module", "package"])
    ap.add_argument("--game", default=os.environ.get("NTR_GAME") or "ie2fr")
    ap.add_argument("--generated", type=Path, help="generated C++ (default build/recomp-<game>/gen)")
    ap.add_argument("--pak", type=Path, help="the game's package (default build/<game>.pak)")
    ap.add_argument("--library", type=Path, help="game shared library (default lib<stem>.so from 'build')")
    ap.add_argument("--out", type=Path, help="output file (.iemod for 'module', .apk for 'package')")
    ap.add_argument("--kit", type=Path, help="template: the preparation kit the app takes (tools/phone.py kit)")
    ap.add_argument("--kit-url", default="", help="template: optional official GitHub release URL of that exact kit")
    ap.add_argument("--preview", action="store_true", help="template: private test APK with a separate application ID")
    ap.add_argument("--3ds-host", type=Path, dest="host_3ds", help="template: game-free libie_recomp_3ds_host.so")
    ap.add_argument("--3ds-host-version", default="", dest="host_3ds_version", help="template: exact 3DS engine version")
    ap.add_argument("--legacy-apk", action="store_true",
                    help="build libmain.so instead of lib<stem>.so (transitional fallback APK)")
    ap.add_argument("--signer-fingerprint", default="", help="optional 64-hex SHA-256 of the PC signing key")
    args = ap.parse_args()

    if args.command == "sdl":
        print(f"SDL3 for Android: {sdl_prefix()}")
    elif args.command == "host":
        print(f"host loader: {build_host_loader()}")
    elif args.command == "template":
        template(args.game, args.kit, args.kit_url, args.preview, args.host_3ds, args.host_3ds_version)
    elif args.command == "build":
        print(f"built: {build_library(args.game, args.generated, module=not args.legacy_apk)}")
    elif args.command == "module":
        pak = args.pak or ROOT / "build" / f"{args.game}.pak"
        meta = dump_metadata(args.game, pak if pak.exists() else None)
        library = args.library or ROOT / "build" / f"cmake-android-{args.game}" / "game" / f"lib{meta['lib_stem']}.so"
        for needed in (library, pak):
            if not needed.exists():
                sys.exit(f"error: {needed} missing")
        out = args.out or OUT / f"{meta['module_id']}.iemod"
        manifest = pack_module(args.game, library, out, pak, signer_fingerprint=args.signer_fingerprint)
        verify_module(out, expected_engine_version=manifest["engine_version"], expected_abi=ABI)
        print(f"module: {out} ({out.stat().st_size >> 20} MiB): import it in the IE Recomp Android app")
    else:
        pak = args.pak or ROOT / "build" / f"{args.game}.pak"
        library = args.library or ROOT / "build" / f"cmake-android-{args.game}" / "game" / "libmain.so"
        for needed in (OUT / "runtime.apk", library, pak):
            if not needed.exists():
                sys.exit(f"error: {needed} missing")
        unsigned = OUT / "unsigned.apk"
        pack_apk(OUT / "runtime.apk", unsigned, [(f"lib/{ABI}/libmain.so", library), *game_files(args.game, pak)])
        bad = check_aligned(unsigned)
        if bad:
            sys.exit(f"error: not aligned: {bad}")
        out = args.out or OUT / f"{version_stem(args.game, pak)}.apk"
        sign(unsigned, out)
        unsigned.unlink()
        print(f"APK (transitional fallback): {out} ({out.stat().st_size >> 20} MiB)")
    return 0


if __name__ == "__main__":
    sys.exit(main())
