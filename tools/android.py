#!/usr/bin/env python3
"""Android app of the game (roadmap 2.7.e, docs/development/ANDROID.md): option A, the PC builds it.

The game code is generated from the player's own cartridge, so it is never distributed: the
Android app is made on the PC, like the PC game. A prebuilt *runtime APK* (SDL3's Java side and
libSDL3.so, the manifest and the icon; no game) comes with the kit; the PC compiles libmain.so
(the runtime and the generated code) with Android's NDK, puts it and the game's data package
into the runtime APK, and signs the result with a key made on that PC. The player then copies
the APK to the phone. The launcher (IE Recomp) does all that for players; this tool is the
developers' way, and the release's (the runtime APK and the kit's android/ folder).

Usage:

  python3 tools/android.py sdl                 # SDL's Android archive -> build/android/sdl3/ (a prefix)
  python3 tools/android.py template            # build/android/runtime.apk (needs the Android SDK
                                               # and Gradle: the release workflow's runner has them)
  python3 tools/android.py build [--game ie2fr] # libmain.so with the NDK (ANDROID_NDK_HOME), from
                                               # build/recomp-<game>/gen (tools/build.py makes it)
  python3 tools/android.py package [--game ie2fr] [--pak build/ie2fr.pak] [--out game.apk]
                                               # runtime.apk + libmain.so + the package, aligned,
                                               # then signed with apksigner (ANDROID_HOME) and a
                                               # key in build/android/ (made with keytool)

Nothing here accepts a licence: the Android SDK and NDK must already be installed by whoever
uses them (the licence is theirs to accept). The runtime APK holds no game data and no game code.
"""

import argparse
import hashlib
import json
import os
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
# Where the game's files go in the APK (runtime/src/bundle.cpp unpacks them on the phone).
GAME_ASSETS = "assets/game/"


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


# --- the runtime APK (Gradle) -----------------------------------------------------------------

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


def template(game: str) -> Path:
    """build/android/runtime.apk, with Gradle (GRADLE, else gradle on the PATH) and the Android
    SDK (ANDROID_HOME) already installed."""
    libs = ROOT / "android" / "app" / "libs"
    libs.mkdir(parents=True, exist_ok=True)
    shutil.copy2(sdl_aar(), libs / f"SDL3-{SDL3_VERSION}.aar")
    # SDL's archive keeps libSDL3.so under prefab/, which Gradle does not package: put it in
    # jniLibs/ so it lands in lib/<abi>/ of the APK.
    jni = ROOT / "android" / "app" / "src" / "main" / "jniLibs" / ABI
    jni.mkdir(parents=True, exist_ok=True)
    shutil.copy2(sdl_prefix() / "lib" / ABI / "libSDL3.so", jni / "libSDL3.so")
    write_icons(game)
    gradle = os.environ.get("GRADLE") or shutil.which("gradle")
    if not gradle:
        sys.exit("error: Gradle not found (GRADLE or gradle on the PATH)")
    run([gradle, "-p", ROOT / "android", "--no-daemon", "assembleRelease", f"-PsdlVersion={SDL3_VERSION}"])
    built = ROOT / "android" / "app" / "build" / "outputs" / "apk" / "release" / "app-release-unsigned.apk"
    target = OUT / "runtime.apk"
    shutil.copy2(built, target)
    with zipfile.ZipFile(target) as apk:
        names = apk.namelist()
    for needed in ("AndroidManifest.xml", "classes.dex", f"lib/{ABI}/libSDL3.so"):
        if needed not in names:
            sys.exit(f"error: {target} has no {needed}")
    print(f"runtime APK: {target} ({target.stat().st_size >> 10} KiB)")
    return target


# --- libmain.so (NDK) --------------------------------------------------------------------------

def ndk_home() -> Path:
    for var in ("ANDROID_NDK_HOME", "ANDROID_NDK_ROOT", "ANDROID_NDK_LATEST_HOME"):
        if os.environ.get(var):
            return Path(os.environ[var])
    sys.exit("error: set ANDROID_NDK_HOME to an installed NDK (its licence is yours to accept)")


def build_library(game: str, generated: Path | None) -> Path:
    """libmain.so, cross-compiled with the NDK's CMake toolchain. Without generated code, only
    the runtime is compiled (a check, as the Android workflow does)."""
    ndk = ndk_home()
    out = ROOT / "build" / f"cmake-android-{game}"
    gen = generated or (ROOT / "build" / f"recomp-{game}" / "gen")
    options = [f"-DCMAKE_TOOLCHAIN_FILE={ndk / 'build' / 'cmake' / 'android.toolchain.cmake'}",
               f"-DANDROID_ABI={ABI}", f"-DANDROID_PLATFORM=android-{API_LEVEL}", "-DANDROID_STL=c++_static",
               "-DCMAKE_BUILD_TYPE=Release", "-DNTR_BUILD_RECOMPILER=OFF", f"-DNTR_GAME={game}",
               f"-DNTR_GENERATED_DIR={gen}", f"-DSDL3_DIR={sdl_prefix() / 'lib' / 'cmake' / 'SDL3'}"]
    if os.environ.get("IMGUI_DIR"):
        options.append(f"-DFETCHCONTENT_SOURCE_DIR_IMGUI={os.environ['IMGUI_DIR']}")
    run(["cmake", "-S", ROOT, "-B", out, "-G", "Ninja", *options])
    if not (gen / "funcs.h").exists():
        run(["cmake", "--build", out, "--target", "ntr-runtime", "-j", os.cpu_count() or 4])
        print("no generated code: the runtime was compiled, not the game")
        return out
    stem = json.loads((ROOT / "config" / game / "dumps.json").read_text(encoding="utf-8"))["short_name"]
    run(["cmake", "--build", out, "--target", stem, "-j", os.cpu_count() or 4])
    return out / "game" / "libmain.so"


# --- the APK ----------------------------------------------------------------------------------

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
    with open(pak, "rb") as f:
        f.seek(0x0C)
        code = f.read(4).decode("ascii", "replace")
    catalog = json.loads((ROOT / "config" / game / "dumps.json").read_text(encoding="utf-8"))
    for dump in catalog["dumps"]:
        if dump.get("game_code") == code and dump.get("stem"):
            return dump["stem"]
    return catalog["short_name"]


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
    ap.add_argument("command", choices=["sdl", "template", "build", "package"])
    ap.add_argument("--game", default=os.environ.get("NTR_GAME") or "ie2fr")
    ap.add_argument("--generated", type=Path, help="generated C++ (default build/recomp-<game>/gen)")
    ap.add_argument("--pak", type=Path, help="the game's package (default build/<game>.pak)")
    ap.add_argument("--library", type=Path, help="libmain.so (default the one 'build' makes)")
    ap.add_argument("--out", type=Path, help="the signed APK (default build/android/<stem>.apk)")
    args = ap.parse_args()

    if args.command == "sdl":
        print(f"SDL3 for Android: {sdl_prefix()}")
    elif args.command == "template":
        template(args.game)
    elif args.command == "build":
        print(f"built: {build_library(args.game, args.generated)}")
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
        print(f"APK: {out} ({out.stat().st_size >> 20} MiB): copy it to the phone and open it there")
    return 0


if __name__ == "__main__":
    sys.exit(main())
