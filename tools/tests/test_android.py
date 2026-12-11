"""The Android app (roadmap 2.7.e, docs/development/ANDROID.md).

- tools/tests/cpp/touch_pad_test.cpp: where the phone layout puts the two screens and the touch
  controls (runtime/src/touch_pad.h) on a portrait phone, a 16:9 one, a tablet and in landscape,
  that no control overlaps another or a screen when they go below, and the fingers (stylus on
  the bottom screen, the cross's eight directions, buttons let go when the finger leaves).
- tools/android.py: the APK it assembles keeps every stored entry aligned as Android wants
  (native libraries on 16 KiB, the rest on 4 bytes), drops an old signature and replaces
  entries of the same name; the game's files go under assets/game/ with the version's stem.
- runtime/src/bundle.cpp is checked on the PC build (it only reads a zip).

Under a few seconds; the C++ part needs a C++20 compiler.
"""
import importlib.util
import os
import shutil
import subprocess
import sys
import tempfile
import unittest
import zipfile
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]


def _compiler() -> str | None:
    for name in ("c++", "g++", "clang++"):
        if shutil.which(name):
            return name
    return None


def _android():
    spec = importlib.util.spec_from_file_location("android_tool", ROOT / "tools" / "android.py")
    module = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(module)
    return module


@unittest.skipUnless(_compiler(), "no C++ compiler")
class TouchPadTest(unittest.TestCase):
    def test_layout_and_fingers(self):
        with tempfile.TemporaryDirectory() as tmp:
            exe = Path(tmp) / ("touch_pad_test.exe" if os.name == "nt" else "touch_pad_test")
            build = subprocess.run(
                [_compiler(), "-std=c++20", "-O2", "-Wall", "-Wextra", "-Werror", "-I", ROOT / "runtime" / "src",
                 ROOT / "tools" / "tests" / "cpp" / "touch_pad_test.cpp", "-o", exe],
                capture_output=True, text=True)
            self.assertEqual(build.returncode, 0, build.stderr)
            run = subprocess.run([exe], capture_output=True, text=True, timeout=60)
            self.assertEqual(run.returncode, 0, run.stdout + run.stderr)
            self.assertIn("ok", run.stdout)


class ApkPackingTest(unittest.TestCase):
    def test_aligned_and_replaced(self):
        android = _android()
        with tempfile.TemporaryDirectory() as tmp:
            tmp = Path(tmp)
            template = tmp / "runtime.apk"
            with zipfile.ZipFile(template, "w") as zf:
                zf.writestr("AndroidManifest.xml", b"\x03\x00" * 333, compress_type=zipfile.ZIP_DEFLATED)
                zf.writestr("classes.dex", b"dex\n" * 1000, compress_type=zipfile.ZIP_DEFLATED)
                zf.writestr("resources.arsc", b"r" * 777)  # stored: must end up 4-aligned
                zf.writestr("lib/arm64-v8a/libSDL3.so", b"\x7fELF" + b"s" * 5000)
                zf.writestr("lib/arm64-v8a/libmain.so", b"old")
                zf.writestr("META-INF/CERT.SF", b"old signature")
            lib = tmp / "libmain.so"
            lib.write_bytes(b"\x7fELF" + os.urandom(20000))
            pak = tmp / "game.pak"
            pak.write_bytes(os.urandom(12345))
            out = tmp / "out.apk"
            android.pack_apk(template, out, [("lib/arm64-v8a/libmain.so", lib), ("assets/game/ie2firestorm.pak", pak)])
            self.assertEqual(android.check_aligned(out), [])
            with zipfile.ZipFile(out) as zf:
                self.assertIsNone(zf.testzip())
                names = zf.namelist()
                self.assertEqual(names.count("lib/arm64-v8a/libmain.so"), 1)
                self.assertNotIn("META-INF/CERT.SF", names)
                self.assertEqual(zf.read("lib/arm64-v8a/libmain.so"), lib.read_bytes())
                self.assertEqual(zf.read("assets/game/ie2firestorm.pak"), pak.read_bytes())
                self.assertEqual(zf.read("classes.dex"), b"dex\n" * 1000)
                self.assertEqual(zf.getinfo("lib/arm64-v8a/libmain.so").compress_type, zipfile.ZIP_STORED)
            # A misaligned zip is caught.
            bad = tmp / "bad.apk"
            with zipfile.ZipFile(bad, "w") as zf:
                zf.writestr("a", b"x")
                zf.writestr("lib/arm64-v8a/libx.so", b"y")
            self.assertIn("lib/arm64-v8a/libx.so", android.check_aligned(bad))

    def test_version_stem(self):
        android = _android()
        with tempfile.TemporaryDirectory() as tmp:
            pak = Path(tmp) / "x.pak"
            header = bytearray(64)
            header[0x0C:0x10] = b"BEEF"  # the French Firestorm's game code
            pak.write_bytes(bytes(header))
            self.assertEqual(android.version_stem("ie2fr", pak), "ie2firestorm")

    def test_pins(self):
        android = _android()
        self.assertEqual(set(android.NDK_ARCHIVES), {"windows", "linux", "macos"})
        for url, size, sha1 in android.NDK_ARCHIVES.values():
            self.assertTrue(url.startswith("https://dl.google.com/android/repository/android-ndk-r29-"))
            self.assertGreater(size, 100 << 20)
            self.assertEqual(len(sha1), 40)
        self.assertEqual(len(android.SDL3_ANDROID_SHA256), 64)
        # The app's minimum Android (gradle) and the NDK target agree.
        gradle = (ROOT / "android" / "app" / "build.gradle").read_text(encoding="utf-8")
        self.assertIn(f"minSdk {android.API_LEVEL}", gradle)


if __name__ == "__main__":
    unittest.main()
