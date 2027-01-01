#!/usr/bin/env python3
"""Builds the C compiler that the Android app loads to prepare a game on the phone (roadmap 2.7.e,
decision 0015): Clang and LLD for ARM64 only, in one library, from LLVM's published source.

  python3 tools/phone_compiler.py --llvm <llvm-project source> --ndk <Android NDK> [--jobs n]

Writes build/phone/compiler/: libie_compiler.so (for the app) and phone-cc (the same compiler as
a command, static, for tests under qemu-aarch64). LLVM takes about half an hour to build on four
cores, only when its version changes. Its licence is Apache-2.0 with the LLVM exception.
"""
import argparse
import os
import re
import shutil
import subprocess
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
VERSION = "21.1.8"  # the series of the NDK r29, which makes the modules on a PC
TABLES = ["llvm-tblgen", "clang-tblgen", "llvm-min-tblgen"]
COMMON = [
    "-DCMAKE_BUILD_TYPE=Release", "-DLLVM_ENABLE_PROJECTS=clang;lld", "-DLLVM_TARGETS_TO_BUILD=AArch64",
    "-DLLVM_ENABLE_ZLIB=OFF", "-DLLVM_ENABLE_ZSTD=OFF", "-DLLVM_ENABLE_LIBXML2=OFF",
    "-DLLVM_ENABLE_LIBEDIT=OFF", "-DLLVM_ENABLE_LIBPFM=OFF", "-DLLVM_ENABLE_PLUGINS=OFF",
    "-DLLVM_ENABLE_BINDINGS=OFF", "-DLLVM_INCLUDE_TESTS=OFF", "-DLLVM_INCLUDE_BENCHMARKS=OFF",
    "-DLLVM_INCLUDE_EXAMPLES=OFF", "-DLLVM_INCLUDE_DOCS=OFF", "-DLLVM_ENABLE_ASSERTIONS=OFF",
    "-DCLANG_ENABLE_STATIC_ANALYZER=OFF", "-DCLANG_PLUGIN_SUPPORT=OFF", "-DCLANG_INCLUDE_TESTS=OFF",
    "-DCMAKE_CXX_VISIBILITY_PRESET=hidden", "-DCMAKE_VISIBILITY_INLINES_HIDDEN=ON",
]


def run(cmd) -> None:
    done = subprocess.run([str(c) for c in cmd])
    if done.returncode:
        sys.exit(f"error: {Path(cmd[0]).name} failed (exit code {done.returncode})")


def build(llvm: Path, ndk: Path, work: Path, out: Path, jobs: int) -> None:
    # LLVM writes part of its own source with small programs that must run on this PC.
    host = work / "host"
    run(["cmake", "-S", llvm / "llvm", "-B", host, "-G", "Ninja", *COMMON,
         "-DCMAKE_C_COMPILER=clang", "-DCMAKE_CXX_COMPILER=clang++"])
    run(["ninja", "-C", host, f"-j{jobs}", *TABLES])
    phone = work / "phone"
    run(["cmake", "-S", llvm / "llvm", "-B", phone, "-G", "Ninja", *COMMON,
         f"-DCMAKE_TOOLCHAIN_FILE={ndk / 'build/cmake/android.toolchain.cmake'}",
         "-DANDROID_ABI=arm64-v8a", "-DANDROID_PLATFORM=android-24", "-DANDROID_STL=c++_static",
         f"-DLLVM_NATIVE_TOOL_DIR={host / 'bin'}",
         "-DLLVM_HOST_TRIPLE=aarch64-linux-android24", "-DLLVM_DEFAULT_TARGET_TRIPLE=aarch64-linux-android24",
         "-DLLVM_EXTERNAL_PROJECTS=phone_compiler",
         f"-DLLVM_EXTERNAL_PHONE_COMPILER_SOURCE_DIR={ROOT / 'android/compiler'}"])
    run(["ninja", "-C", phone, f"-j{jobs}", "ie_compiler", "phone-cc"])
    out.mkdir(parents=True, exist_ok=True)
    strip = next((ndk / "toolchains/llvm/prebuilt").glob("*/bin/llvm-strip*"))
    for made in (next((phone / "lib").glob("libie_compiler.so")), phone / "bin/phone-cc"):
        run([strip, "--strip-all", "-o", out / made.name, made])
        print(f"{out / made.name}: {(out / made.name).stat().st_size / (1 << 20):.1f} MiB")
    # What an object of an earlier kit is trusted by (ie_cc_id): it must name this version.
    if f"llvm {VERSION} AArch64 aarch64-linux-android24 ".encode() not in (out / "libie_compiler.so").read_bytes():
        sys.exit("error: the compiler does not say what it is")
    shutil.copy(llvm / "llvm/LICENSE.TXT", out / "LLVM-LICENSE.txt")


def main() -> int:
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--llvm", type=Path, required=True, help=f"llvm-project-{VERSION}.src")
    ap.add_argument("--ndk", type=Path, default=os.environ.get("ANDROID_NDK_HOME"))
    ap.add_argument("--work", type=Path, default=ROOT / "build/phone/compiler-work")
    ap.add_argument("--out", type=Path, default=ROOT / "build/phone/compiler")
    ap.add_argument("--jobs", type=int, default=os.cpu_count() or 1)
    args = ap.parse_args()
    if not args.ndk or not (args.ndk / "build/cmake/android.toolchain.cmake").exists():
        sys.exit("error: --ndk <folder of the Android NDK>, or ANDROID_NDK_HOME")
    if not (args.llvm / "llvm/CMakeLists.txt").exists():
        sys.exit(f"error: {args.llvm} is not LLVM's source")
    parts = re.findall(r"set\(LLVM_VERSION_(?:MAJOR|MINOR|PATCH) (\d+)\)",
                       (args.llvm / "cmake/Modules/LLVMVersion.cmake").read_text(encoding="utf-8"))
    if ".".join(parts) != VERSION:
        sys.exit(f"error: {args.llvm} is LLVM {'.'.join(parts)}, not {VERSION}")
    build(args.llvm.resolve(), Path(args.ndk).resolve(), args.work.resolve(), args.out.resolve(), max(1, args.jobs))
    return 0


if __name__ == "__main__":
    sys.exit(main())
