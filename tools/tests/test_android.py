"""The Android host app and dynamic game modules (roadmap 2.7.e, decision 0010, docs/development/ANDROID.md).

- tools/tests/cpp/touch_pad_test.cpp: phone layout and touch controls (runtime/src/touch_pad.h).
- tools/tests/cpp/touch_words_test.cpp: what the touch buttons say on each screen (runtime/src/touch_words.h).
- tools/tests/cpp/module_loader_test.cpp: C/C++ dynamic module ABI (ntr/module_abi.h),
  module.json manifest validation, .iemod/.zip installer, read-only .so enforcement, dlopen/dlsym
  loading of compiled libie1.so / libie2.so test modules, and libie_recomp_host.so end-to-end
  execution on Linux x86_64.
- tools/android.py: Decision 0010 .iemod module packaging/verification and legacy APK alignment.
- android/app/src/main/AndroidManifest.xml & build.gradle: single exported LauncherActivity,
  non-exported :game GameActivity, zero per-game launcher intents, version/ABI pin agreement.
- android/app/src/main/java/io/github/nassct/ierecomp/*.java: JVM unit tests of ModuleManifest,
  GameLaunchConfig and ModuleStore + javac --release 8 compile verification of LauncherActivity,
  GameActivity and ModuleBridge without touching any Android SDK.
"""
import hashlib
import http.server
import importlib.util
import json
import os
import re
import shutil
import ssl
import subprocess
import sys
import tempfile
import threading
import unittest
import xml.etree.ElementTree as ET
import zipfile
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
ANDROID_NS = "{http://schemas.android.com/apk/res/android}"


def _compiler() -> str | None:
    for name in ("c++", "g++", "clang++"):
        if shutil.which(name):
            return name
    return None


def _sanitizer_flags() -> list[str]:
    if os.environ.get("NTR_REQUIRE_ASAN") == "1" and os.name == "posix":
        return ["-fsanitize=address,undefined", "-fno-omit-frame-pointer", "-g"]
    return []


def _android():
    spec = importlib.util.spec_from_file_location("android_tool", ROOT / "tools" / "android.py")
    module = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(module)
    return module


def _fake_pak(path: Path, game_code: bytes, extra: bytes = b"dummy-pak-data") -> Path:
    header = bytearray(64)
    header[0x0C:0x10] = game_code
    path.write_bytes(bytes(header) + extra)
    return path


@unittest.skipUnless(_compiler(), "no C++ compiler")
class TouchPadTest(unittest.TestCase):
    def test_layout_and_fingers(self):
        self.build_and_run("touch_pad_test")

    def test_words(self):
        self.build_and_run("touch_words_test")

    def build_and_run(self, name):
        with tempfile.TemporaryDirectory() as tmp:
            exe = Path(tmp) / (f"{name}.exe" if os.name == "nt" else name)
            build = subprocess.run(
                [_compiler(), "-std=c++20", "-O2", "-Wall", "-Wextra", "-Werror", *_sanitizer_flags(),
                 "-I", ROOT / "runtime" / "src",
                 ROOT / "tools" / "tests" / "cpp" / f"{name}.cpp", "-o", exe],
                capture_output=True, text=True)
            self.assertEqual(build.returncode, 0, build.stderr)
            run = subprocess.run([exe], capture_output=True, text=True, timeout=60)
            self.assertEqual(run.returncode, 0, run.stdout + run.stderr)
            self.assertIn("ok", run.stdout)


@unittest.skipUnless(_compiler(), "no C++ compiler")
class MatchMarkerGeometryTest(unittest.TestCase):
    def test_role_shapes_and_clip(self):
        with tempfile.TemporaryDirectory() as tmp:
            exe = Path(tmp) / ("match_marker_geometry_test.exe" if os.name == "nt" else "match_marker_geometry_test")
            build = subprocess.run(
                [_compiler(), "-std=c++20", "-O2", "-Wall", "-Wextra", "-Werror", *_sanitizer_flags(),
                 "-I", ROOT / "runtime" / "include",
                 ROOT / "tools" / "tests" / "cpp" / "match_marker_geometry_test.cpp", "-o", exe],
                capture_output=True, text=True)
            self.assertEqual(build.returncode, 0, build.stderr)
            run = subprocess.run([exe], capture_output=True, text=True, timeout=60)
            self.assertEqual(run.returncode, 0, run.stdout + run.stderr)
            self.assertIn("ok", run.stdout)


@unittest.skipUnless(_compiler(), "no C++ compiler")
class ReplayLifecycleTest(unittest.TestCase):
    def test_interrupted_replay_preserves_pending_request(self):
        with tempfile.TemporaryDirectory() as tmp:
            exe = Path(tmp) / ("replay_lifecycle_test.exe" if os.name == "nt" else "replay_lifecycle_test")
            build = subprocess.run(
                [_compiler(), "-std=c++20", "-O2", "-Wall", "-Wextra", "-Werror", *_sanitizer_flags(),
                 "-I", ROOT / "runtime" / "src",
                 ROOT / "tools" / "tests" / "cpp" / "replay_lifecycle_test.cpp", "-o", exe],
                capture_output=True, text=True)
            self.assertEqual(build.returncode, 0, build.stderr)
            run = subprocess.run([exe], capture_output=True, text=True, timeout=60)
            self.assertEqual(run.returncode, 0, run.stdout + run.stderr)
            self.assertIn("ok", run.stdout)


class AndroidDisplayResetTest(unittest.TestCase):
    def test_mobile_display_reset_includes_touch_only_on_android(self):
        # The real Restore action calls restore_defaults(head.sections, head.keys).
        # Verify the selection, not an actual menu click or Android run.
        text = (ROOT / "runtime/ui/ui.cpp").read_text(encoding="utf-8")
        page_head = text.split("PageHead page_head(", 1)[1]
        display = page_head.split("case Page::Display:", 1)[1].split("case Page::Sound:", 1)[0]
        android, desktop = display.split("#ifdef __ANDROID__", 1)[1].split("#else", 1)
        self.assertIn('h.sections = {"video", "touch"};', android)
        self.assertIn('h.sections = {"video"};', desktop.split("#endif", 1)[0])
        self.assertNotIn("h.keys", display)
        self.assertIn("restore_defaults(head.sections, head.keys);", text)


class ApkPackingTest(unittest.TestCase):
    def test_stage_3ds_host(self):
        android = _android()
        with tempfile.TemporaryDirectory() as tmp:
            tmp = Path(tmp)
            android.OUT = tmp / "build"
            host = tmp / android.HOST_3DS_LIB_NAME
            header = bytearray(64)
            header[:6] = b"\x7fELF\x02\x01"
            import struct
            struct.pack_into("<HH", header, 16, 3, 183)
            host.write_bytes(header)
            stage = android.stage_3ds_host(host, "0.1.0")
            self.assertEqual((stage / android.ABI / host.name).read_bytes(), header)
            with self.assertRaises(ValueError):
                android.stage_3ds_host(host, "wrong-version")
            bad = tmp / "libie3_eur.so"
            bad.write_bytes(header)
            with self.assertRaises(ValueError):
                android.stage_3ds_host(bad, "0.1.0")
            host.write_bytes(b"not an ELF")
            with self.assertRaises(ValueError):
                android.stage_3ds_host(host, "0.1.0")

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
            pak = _fake_pak(Path(tmp) / "x.pak", b"BEEF")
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


class ModulePackagingTest(unittest.TestCase):
    """Decision 0010 .iemod module manifest and archive packaging/verification."""

    def test_pack_and_verify_ie1_and_ie2_modules(self):
        android = _android()
        ver = android.engine_version()
        with tempfile.TemporaryDirectory() as tmp:
            tmp = Path(tmp)
            for game, code, expected_id, expected_lib in (
                ("ie1", b"YEEF", "ie1", "lib/arm64-v8a/libie1.so"),
                ("ie2fr", b"BEEF", "ie2firestorm", "lib/arm64-v8a/libie2.so"),
                ("ie2fr", b"BEBF", "ie2blizzard", "lib/arm64-v8a/libie2.so"),
            ):
                with self.subTest(expected_id):
                    lib = tmp / f"{expected_id}.so"
                    lib.write_bytes(b"\x7fELF" + os.urandom(4096))
                    pak = _fake_pak(tmp / f"{expected_id}.pak", code)
                    out = tmp / f"{expected_id}.iemod"
                    manifest = android.pack_module(game, lib, out, pak)
                    self.assertEqual(manifest["format_version"], android.MODULE_FORMAT_VERSION)
                    self.assertEqual(manifest["abi_version"], android.MODULE_ABI_VERSION)
                    self.assertTrue(manifest["host_only"])
                    self.assertEqual(manifest["engine_version"], ver)
                    self.assertEqual(manifest["module_id"], expected_id)
                    self.assertEqual(manifest["library"], expected_lib)
                    self.assertEqual(manifest["game_code"], code.decode())
                    self.assertEqual(manifest["region"], "FRA")
                    self.assertEqual(manifest["languages"], ["fr"])
                    verified = android.verify_module(out, expected_engine_version=ver, expected_abi=android.ABI)
                    self.assertEqual(verified["module_id"], expected_id)

    def test_pack_and_verify_all_nine_ds_games(self):
        android = _android()
        ver = android.engine_version()
        all_variants = (
            ("ie1", b"YEEF", "ie1", "lib/arm64-v8a/libie1.so", "FRA", ["fr"]),
            ("ie1en", b"YEEP", "ie1en", "lib/arm64-v8a/libie1en.so", "EUR", ["en"]),
            ("ie1it", b"YEEI", "ie1it", "lib/arm64-v8a/libie1it.so", "ITA", ["it"]),
            ("ie1es", b"YEES", "ie1es", "lib/arm64-v8a/libie1es.so", "ESP", ["es"]),
            ("ie1jp", b"YEEJ", "ie1jp", "lib/arm64-v8a/libie1jp.so", "JPN", ["ja"]),
            ("ie2fr", b"BEEF", "ie2firestorm", "lib/arm64-v8a/libie2.so", "FRA", ["fr"]),
            ("ie2fr", b"BEBF", "ie2blizzard", "lib/arm64-v8a/libie2.so", "FRA", ["fr"]),
            ("ie2en", b"BEEP", "ie2firestorm-en", "lib/arm64-v8a/libie2en.so", "EUR", ["en"]),
            ("ie2en", b"BEBP", "ie2blizzard-en", "lib/arm64-v8a/libie2en.so", "EUR", ["en"]),
            ("ie2it", b"BEEI", "ie2firestorm-it", "lib/arm64-v8a/libie2it.so", "ITA", ["it"]),
            ("ie2it", b"BEBI", "ie2blizzard-it", "lib/arm64-v8a/libie2it.so", "ITA", ["it"]),
            ("ie2es", b"BEES", "ie2firestorm-es", "lib/arm64-v8a/libie2es.so", "ESP", ["es"]),
            ("ie2es", b"BEBS", "ie2blizzard-es", "lib/arm64-v8a/libie2es.so", "ESP", ["es"]),
        )
        seen_games = set()
        with tempfile.TemporaryDirectory() as tmp:
            tmp = Path(tmp)
            for game, code, expected_id, expected_lib, expected_region, expected_langs in all_variants:
                with self.subTest(game=game, code=code.decode()):
                    if game not in seen_games:
                        png = android.icon_png(game, 256)
                        self.assertTrue(png.startswith(b"\x89PNG"), f"missing PNG icon for {game}")
                        seen_games.add(game)
                    lib = tmp / f"{expected_id}.so"
                    lib.write_bytes(b"\x7fELF" + os.urandom(1024))
                    pak = _fake_pak(tmp / f"{expected_id}.pak", code)
                    out = tmp / f"{expected_id}.iemod"
                    manifest = android.pack_module(game, lib, out, pak)
                    self.assertEqual(manifest["module_id"], expected_id)
                    self.assertEqual(manifest["game_id"], game)
                    self.assertEqual(manifest["game_code"], code.decode())
                    self.assertEqual(manifest["library"], expected_lib)
                    self.assertEqual(manifest["region"], expected_region)
                    self.assertEqual(manifest["languages"], expected_langs)
                    self.assertTrue(manifest["title"])
                    verified = android.verify_module(out, expected_engine_version=ver, expected_abi=android.ABI)
                    self.assertEqual(verified["module_id"], expected_id)
        self.assertEqual(len(seen_games), 9)

    def test_verify_module_rejects_tampering_and_standalone(self):
        android = _android()
        with tempfile.TemporaryDirectory() as tmp:
            tmp = Path(tmp)
            lib = tmp / "libie2.so"
            lib.write_bytes(b"\x7fELF" + b"payload")
            pak = _fake_pak(tmp / "ie2firestorm.pak", b"BEEF")
            good = tmp / "good.iemod"
            manifest = android.pack_module("ie2fr", lib, good, pak)

            # Tampered library fails SHA-256 verification.
            tampered = tmp / "tampered.iemod"
            with zipfile.ZipFile(tampered, "w") as zf:
                zf.writestr("module.json", json.dumps(manifest))
                zf.writestr(manifest["library"], b"\x7fELFtampered")
                zf.writestr(manifest["pak"], pak.read_bytes())
            with self.assertRaises(ValueError):
                android.verify_module(tampered)

            # host_only=False is rejected (Decision 0010).
            standalone = tmp / "standalone.iemod"
            bad_manifest = dict(manifest, host_only=False)
            with zipfile.ZipFile(standalone, "w") as zf:
                zf.writestr("module.json", json.dumps(bad_manifest))
                zf.writestr(manifest["library"], lib.read_bytes())
                zf.writestr(manifest["pak"], pak.read_bytes())
            with self.assertRaises(ValueError):
                android.verify_module(standalone)

            # Zip Slip traversal is rejected.
            traversal = tmp / "traversal.iemod"
            with zipfile.ZipFile(traversal, "w") as zf:
                zf.writestr("module.json", json.dumps(manifest))
                zf.writestr("../escape.txt", b"nope")
                zf.writestr(manifest["library"], lib.read_bytes())
            with self.assertRaises(ValueError):
                android.verify_module(traversal)

            # ZIP symlink entry is rejected.
            symlink_bundle = tmp / "symlink.iemod"
            with zipfile.ZipFile(symlink_bundle, "w") as zf:
                zf.writestr("module.json", json.dumps(manifest))
                zi = zipfile.ZipInfo("game/link")
                zi.external_attr = (0o120777 << 16)
                zf.writestr(zi, b"/etc/passwd")
                zf.writestr(manifest["library"], lib.read_bytes())
                zf.writestr(manifest["pak"], pak.read_bytes())
            with self.assertRaises(ValueError):
                android.verify_module(symlink_bundle)

            # Duplicate ZIP entries are rejected.
            dup_bundle = tmp / "dup.iemod"
            with zipfile.ZipFile(dup_bundle, "w") as zf:
                zf.writestr("module.json", json.dumps(manifest))
                zf.writestr("module.json", json.dumps(manifest))
                zf.writestr(manifest["library"], lib.read_bytes())
                zf.writestr(manifest["pak"], pak.read_bytes())
            with self.assertRaises(ValueError):
                android.verify_module(dup_bundle)

            # Non-ELF .so library is rejected even if SHA-256 matches.
            non_elf = tmp / "non_elf.iemod"
            fake_bytes = b"not-an-elf-binary"
            non_elf_manifest = dict(manifest, library_sha256=hashlib.sha256(fake_bytes).hexdigest())
            with zipfile.ZipFile(non_elf, "w") as zf:
                zf.writestr("module.json", json.dumps(non_elf_manifest))
                zf.writestr(manifest["library"], fake_bytes)
                zf.writestr(manifest["pak"], pak.read_bytes())
            with self.assertRaises(ValueError):
                android.verify_module(non_elf)


class AndroidManifestAndGradleTest(unittest.TestCase):
    """Enforces Decision 0010 manifest & Gradle invariants without touching any Android SDK."""

    def test_single_launcher_and_unexported_game_activity(self):
        manifest_path = ROOT / "android" / "app" / "src" / "main" / "AndroidManifest.xml"
        root = ET.parse(manifest_path).getroot()
        app = root.find("application")
        self.assertIsNotNone(app)
        activities = app.findall("activity")
        self.assertEqual(len(activities), 3, "Expected exactly LauncherActivity, GameActivity and ScanActivity")

        launcher_activities = []
        game_activities = []
        for act in activities:
            name = act.get(ANDROID_NS + "name")
            exported = act.get(ANDROID_NS + "exported")
            filters = act.findall("intent-filter")
            has_launcher = any(
                cat.get(ANDROID_NS + "name") in ("android.intent.category.LAUNCHER",
                                                 "android.intent.category.LEANBACK_LAUNCHER")
                for flt in filters for cat in flt.findall("category")
            )
            if name == ".LauncherActivity":
                self.assertEqual(exported, "true")
                self.assertTrue(has_launcher)
                launcher_activities.append(act)
            elif name == ".GameActivity":
                self.assertEqual(exported, "false", "GameActivity must NEVER be exported (Decision 0010)")
                self.assertEqual(act.get(ANDROID_NS + "process"), ":game")
                self.assertEqual(filters, [], "GameActivity must NOT declare any intent-filter")
                self.assertFalse(has_launcher)
                game_activities.append(act)
            elif name == ".ScanActivity":
                self.assertEqual(exported, "false", "only the launcher opens the camera")
                self.assertEqual(filters, [], "ScanActivity must NOT declare any intent-filter")
            else:
                self.fail(f"Unexpected activity in AndroidManifest.xml: {name}")

        self.assertEqual(len(launcher_activities), 1)
        self.assertEqual(len(game_activities), 1)

        launcher_cfg = launcher_activities[0].get(ANDROID_NS + "configChanges") or ""
        for token in ("orientation", "screenSize", "screenLayout", "smallestScreenSize"):
            self.assertIn(token, launcher_cfg, f"LauncherActivity configChanges must handle {token}")

        # SAF-only policy (decision 0010): never request broad external storage permissions.
        perms = [p.get(ANDROID_NS + "name") for p in root.findall("uses-permission")]
        for forbidden_perm in (
            "android.permission.READ_EXTERNAL_STORAGE",
            "android.permission.WRITE_EXTERNAL_STORAGE",
            "android.permission.MANAGE_EXTERNAL_STORAGE",
        ):
            self.assertNotIn(forbidden_perm, perms, f"Host app must use SAF, never {forbidden_perm}")

    def test_game_activity_always_goes_through_the_host_loader(self):
        # The libraries stay inside the APK (extractNativeLibs false): nativeLibraryDir is empty on
        # a phone, so looking for the loader there made the app skip it and start nothing.
        gradle = (ROOT / "android" / "app" / "build.gradle").read_text(encoding="utf-8")
        self.assertIn("useLegacyPackaging false", gradle)
        source = (ROOT / "android" / "app" / "src" / "main" / "java" / "io" / "github" / "nassct" /
                  "ierecomp" / "GameActivity.java").read_text(encoding="utf-8")
        self.assertNotIn("getApplicationInfo", source)
        self.assertIn('return new String[]{"SDL3", launchConfig.is3ds() ? HOST_3DS_LIB_NAME : HOST_LIB_NAME};', source)
        self.assertIn("return System.mapLibraryName(launchConfig.is3ds() ? HOST_3DS_LIB_NAME : HOST_LIB_NAME);", source)
        self.assertIn('HOST_3DS_LIB_NAME = "ie_recomp_3ds_host"', source)
        self.assertIn('HOST_LIB_NAME = "ie_recomp_host"', source)

    def test_gradle_files_consistent_and_balanced(self):
        android = _android()
        for rel in ("android/build.gradle", "android/settings.gradle", "android/app/build.gradle"):
            text = (ROOT / rel).read_text(encoding="utf-8")
            self.assertEqual(text.count("{"), text.count("}"), f"Unbalanced braces in {rel}")
            self.assertEqual(text.count("("), text.count(")"), f"Unbalanced parentheses in {rel}")
        app_gradle = (ROOT / "android" / "app" / "build.gradle").read_text(encoding="utf-8")
        self.assertIn(f'applicationId "{android.HOST_APP_ID}"', app_gradle)
        self.assertIn('if (privatePreview)', app_gradle)
        self.assertIn('applicationIdSuffix ".preview"', app_gradle)
        self.assertIn(f'buildConfigField "String", "HOST_APP_ID", "\\"{android.HOST_APP_ID}\\""', app_gradle)
        self.assertIn(f"def moduleAbiVersion = {android.MODULE_ABI_VERSION}", app_gradle)
        self.assertIn('buildConfigField "String", "ENGINE_VERSION"', app_gradle)
        self.assertIn('buildConfigField "int", "MODULE_ABI_VERSION"', app_gradle)

    def test_android_theme_and_info_log_hygiene(self):
        bg_xml = (ROOT / "android" / "app" / "src" / "main" / "res" / "drawable" / "ic_launcher_background.xml")
        self.assertIn("#050B1E", bg_xml.read_text(encoding="utf-8"))

        # Normal info log lines must never contain RecompLauncher error trigger keywords.
        bad_words = re.compile(r"\b(?:missing|not found|error|failed)\b", re.IGNORECASE)
        info_call = re.compile(r"(?:Log\.i|host_log_info)\s*\(([^;]+)\)")
        android_root = ROOT / "android"
        for src in list(android_root.rglob("*.java")) + list(android_root.rglob("*.cpp")):
            text = src.read_text(encoding="utf-8")
            for match in info_call.finditer(text):
                literals = re.findall(r'"([^"\\]*(?:\\.[^"\\]*)*)"', match.group(1))
                for lit in literals:
                    self.assertIsNone(
                        bad_words.search(lit),
                        f"{src.relative_to(ROOT)}: info log contains error keyword: {lit!r}",
                    )


@unittest.skipUnless(os.name == "posix" and _compiler(), "POSIX C++20 compiler required for dlopen/dlsym tests")
class ModuleAbiLoaderCppTest(unittest.TestCase):
    """Builds real shared libraries (libie1.so, libie2.so, bad ABI/magic/engine/standalone .so,
    libie_recomp_host.so) and runs tools/tests/cpp/module_loader_test.cpp on Linux x86_64."""

    def _compile_shared(self, cxx: str, src_path: Path, out_so: Path, engine_ver: str):
        cmd = [
            cxx, "-std=c++20", "-shared", "-fPIC", "-Wall", "-Wextra", "-Werror", *_sanitizer_flags(),
            f'-DNTR_ENGINE_VERSION="{engine_ver}"',
            "-I", str(ROOT / "runtime" / "include"),
            str(src_path), "-o", str(out_so),
        ]
        res = subprocess.run(cmd, capture_output=True, text=True)
        self.assertEqual(res.returncode, 0, f"failed building {out_so.name}:\n{res.stderr}")

    def test_dynamic_module_abi_and_loader_on_linux(self):
        cxx = _compiler()
        android = _android()
        ver = android.engine_version()
        with tempfile.TemporaryDirectory() as tmp:
            tmp = Path(tmp)
            libs = tmp / "libs"
            libs.mkdir()

            # Build real test game modules (libie1.so, libie2.so) and negative-case shared libs.
            sources = {
                "libie1.so": f"""
#include <ntr/module_abi.h>
#include <cstring>
extern "C" {{
NTR_MODULE_EXPORT const NtrModuleInfo* ntr_module_describe(void) {{
    static const NtrModuleInfo kInfo = {{
        NTR_MODULE_MAGIC, uint32_t(sizeof(NtrModuleInfo)), NTR_MODULE_ABI_VERSION,
        NTR_MODULE_FLAG_HOST_ONLY, NTR_ENGINE_VERSION, "3.4.18",
        "ie1", "ie1", "Inazuma Eleven", "YEEF"
    }};
    return &kInfo;
}}
NTR_MODULE_EXPORT int ntr_module_run(const NtrHostContext* host) {{
    if (!host || !host->host_app_id || std::strcmp(host->host_app_id, NTR_HOST_APP_ID) != 0) return -10;
    if (host->on_log) host->on_log("running ie1 inside host", host->user_data);
    return 11;
}}
}}
""",
                "libie2.so": f"""
#include <ntr/module_abi.h>
#include <cstdio>
#include <cstring>
extern "C" {{
NTR_MODULE_EXPORT const NtrModuleInfo* ntr_module_describe(void) {{
    static const NtrModuleInfo kInfo = {{
        NTR_MODULE_MAGIC, uint32_t(sizeof(NtrModuleInfo)), NTR_MODULE_ABI_VERSION,
        NTR_MODULE_FLAG_HOST_ONLY, NTR_ENGINE_VERSION, "3.4.18",
        "ie2fr", "ie2", "Inazuma Eleven 2 - Tempête de Feu", "BEEF,BEBF"
    }};
    return &kInfo;
}}
NTR_MODULE_EXPORT int ntr_module_run(const NtrHostContext* host) {{
    if (!host || !host->host_app_id || std::strcmp(host->host_app_id, NTR_HOST_APP_ID) != 0) return -10;
    if (!host->module_dir || !host->data_dir || !host->pak_path || !host->game_code) return -11;
    const int susp = (host->flags & NTR_HOST_FLAG_SUSPEND_STATE) ? 1 : 0;
    const int phone = (host->flags & NTR_HOST_FLAG_PHONE_LAYOUT) ? 1 : 0;
    char buf[256];
    std::snprintf(buf, sizeof buf, "ie2 code=%s suspend=%d phone=%d", host->game_code, susp, phone);
    if (host->on_log) host->on_log(buf, host->user_data);
    return (susp == 1 && phone == 1 && std::strcmp(host->game_code, "BEEF") == 0) ? 42 : -12;
}}
}}
""",
                "libbad_abi.so": """
#include <ntr/module_abi.h>
extern "C" {
NTR_MODULE_EXPORT const NtrModuleInfo* ntr_module_describe(void) {
    static const NtrModuleInfo kInfo = {
        NTR_MODULE_MAGIC, uint32_t(sizeof(NtrModuleInfo)), 999u,
        NTR_MODULE_FLAG_HOST_ONLY, NTR_ENGINE_VERSION, "3.4.18",
        "ie2fr", "ie2", "Bad ABI", "BEEF"
    };
    return &kInfo;
}
NTR_MODULE_EXPORT int ntr_module_run(const NtrHostContext*) { return 0; }
}
""",
                "libbad_magic.so": """
#include <ntr/module_abi.h>
extern "C" {
NTR_MODULE_EXPORT const NtrModuleInfo* ntr_module_describe(void) {
    static const NtrModuleInfo kInfo = {
        0xDEADBEEFu, uint32_t(sizeof(NtrModuleInfo)), NTR_MODULE_ABI_VERSION,
        NTR_MODULE_FLAG_HOST_ONLY, NTR_ENGINE_VERSION, "3.4.18",
        "ie2fr", "ie2", "Bad Magic", "BEEF"
    };
    return &kInfo;
}
NTR_MODULE_EXPORT int ntr_module_run(const NtrHostContext*) { return 0; }
}
""",
                "libbad_engine.so": """
#include <ntr/module_abi.h>
extern "C" {
NTR_MODULE_EXPORT const NtrModuleInfo* ntr_module_describe(void) {
    static const NtrModuleInfo kInfo = {
        NTR_MODULE_MAGIC, uint32_t(sizeof(NtrModuleInfo)), NTR_MODULE_ABI_VERSION,
        NTR_MODULE_FLAG_HOST_ONLY, "0.0.1", "3.4.18",
        "ie2fr", "ie2", "Old Engine", "BEEF"
    };
    return &kInfo;
}
NTR_MODULE_EXPORT int ntr_module_run(const NtrHostContext*) { return 0; }
}
""",
                "libstandalone.so": """
#include <ntr/module_abi.h>
extern "C" {
NTR_MODULE_EXPORT const NtrModuleInfo* ntr_module_describe(void) {
    static const NtrModuleInfo kInfo = {
        NTR_MODULE_MAGIC, uint32_t(sizeof(NtrModuleInfo)), NTR_MODULE_ABI_VERSION,
        NTR_MODULE_FLAG_NONE, NTR_ENGINE_VERSION, "3.4.18",
        "ie2fr", "ie2", "Not Host Only", "BEEF"
    };
    return &kInfo;
}
NTR_MODULE_EXPORT int ntr_module_run(const NtrHostContext*) { return 0; }
}
""",
                "libno_symbols.so": "extern \"C\" int unrelated_symbol(void) { return 1; }\n",
            }
            for name, code in sources.items():
                src_file = tmp / f"{name}.cpp"
                src_file.write_text(code, encoding="utf-8")
                self._compile_shared(cxx, src_file, libs / name, ver)

            # Compile ntr-common sources once (-fPIC) and link into both host_so and test_exe.
            src = ROOT / "runtime" / "src"
            common_srcs = [
                src / "module_loader.cpp",
                src / "json.cpp",
                src / "hash.cpp",
                src / "package.cpp",
                src / "files.cpp",
                src / "lang.cpp",
                src / "setup.cpp",
            ]
            common_objs = []
            for sfile in common_srcs:
                obj = tmp / f"{sfile.stem}.o"
                c_res = subprocess.run(
                    [cxx, "-std=c++20", "-fPIC", "-Wall", "-Wextra", "-Werror", *_sanitizer_flags(),
                     f'-DNTR_ENGINE_VERSION="{ver}"',
                     "-I", str(ROOT / "runtime" / "include"), "-I", str(src),
                     "-c", str(sfile), "-o", str(obj)],
                    capture_output=True, text=True)
                self.assertEqual(c_res.returncode, 0, c_res.stderr)
                common_objs.append(str(obj))

            host_so = libs / "libie_recomp_host.so"
            host_build = subprocess.run(
                [cxx, "-std=c++20", "-shared", "-fPIC", "-Wall", "-Wextra", "-Werror", *_sanitizer_flags(),
                 f'-DNTR_ENGINE_VERSION="{ver}"',
                 "-I", str(ROOT / "runtime" / "include"), "-I", str(src),
                 str(ROOT / "android" / "host" / "host_loader.cpp"),
                 *common_objs, "-ldl", "-o", str(host_so)],
                capture_output=True, text=True)
            self.assertEqual(host_build.returncode, 0, host_build.stderr)

            # Package real .iemod bundles using tools/android.py.
            signer_fp = hashlib.sha256(b"player-pc-signing-cert").hexdigest()
            ie1_bundle = tmp / "ie1.iemod"
            android.pack_module("ie1", libs / "libie1.so", ie1_bundle, abi="x86_64", include_achievements=False)

            ie2_pak = _fake_pak(tmp / "ie2firestorm.pak", b"BEEF")
            ie2_bundle = tmp / "ie2firestorm.iemod"
            ie2_manifest = android.pack_module(
                "ie2fr", libs / "libie2.so", ie2_bundle, ie2_pak, abi="x86_64",
                signer_fingerprint=signer_fp, include_achievements=False)

            traversal_bundle = tmp / "traversal.iemod"
            with zipfile.ZipFile(traversal_bundle, "w") as zf:
                zf.writestr("module.json", json.dumps(ie2_manifest))
                zf.writestr("../escape.txt", b"evil")
                zf.write(libs / "libie2.so", ie2_manifest["library"])

            bad_sha_bundle = tmp / "bad_sha.iemod"
            with zipfile.ZipFile(bad_sha_bundle, "w") as zf:
                zf.writestr("module.json", json.dumps(ie2_manifest))
                zf.writestr(ie2_manifest["library"], b"\x7fELFcorrupt")
                zf.write(ie2_pak, ie2_manifest["pak"])

            symlink_bundle = tmp / "symlink.iemod"
            with zipfile.ZipFile(symlink_bundle, "w") as zf:
                zf.writestr("module.json", json.dumps(ie2_manifest))
                zi = zipfile.ZipInfo("game/link")
                zi.external_attr = (0o120777 << 16)
                zf.writestr(zi, b"/etc/passwd")
                zf.write(libs / "libie2.so", ie2_manifest["library"])
                zf.write(ie2_pak, ie2_manifest["pak"])

            dup_bundle = tmp / "dup.iemod"
            with zipfile.ZipFile(dup_bundle, "w") as zf:
                zf.writestr("module.json", json.dumps(ie2_manifest))
                zf.writestr("module.json", json.dumps(ie2_manifest))
                zf.write(libs / "libie2.so", ie2_manifest["library"])
                zf.write(ie2_pak, ie2_manifest["pak"])

            non_elf_bundle = tmp / "non_elf.iemod"
            fake_so = b"not-an-elf-shared-object"
            non_elf_manifest = dict(ie2_manifest, library_sha256=hashlib.sha256(fake_so).hexdigest())
            with zipfile.ZipFile(non_elf_bundle, "w") as zf:
                zf.writestr("module.json", json.dumps(non_elf_manifest))
                zf.writestr(ie2_manifest["library"], fake_so)
                zf.write(ie2_pak, ie2_manifest["pak"])

            # Compile and run module_loader_test.
            test_exe = tmp / "module_loader_test"
            build = subprocess.run(
                [cxx, "-std=c++20", "-Wall", "-Wextra", "-Werror", *_sanitizer_flags(),
                 f'-DNTR_ENGINE_VERSION="{ver}"',
                 "-I", str(ROOT / "runtime" / "include"), "-I", str(src),
                 str(ROOT / "tools" / "tests" / "cpp" / "module_loader_test.cpp"),
                 str(src / "config.cpp"),
                 *common_objs, "-ldl", "-o", str(test_exe)],
                capture_output=True, text=True)
            self.assertEqual(build.returncode, 0, build.stderr)

            run_env = dict(os.environ)
            if _sanitizer_flags():
                run_env.setdefault("ASAN_OPTIONS", "detect_leaks=0:halt_on_error=1:abort_on_error=1")
                run_env.setdefault("UBSAN_OPTIONS", "print_stacktrace=1:halt_on_error=1")
            run = subprocess.run(
                [str(test_exe), str(tmp / "work"), str(libs), ver, str(ie1_bundle), str(ie2_bundle),
                 str(traversal_bundle), str(bad_sha_bundle), str(symlink_bundle), str(dup_bundle),
                 str(non_elf_bundle), signer_fp, str(host_so)],
                env=run_env, capture_output=True, text=True, timeout=60)
            self.assertEqual(run.returncode, 0, run.stdout + run.stderr)
            self.assertIn("ok", run.stdout)


@unittest.skipUnless(shutil.which("javac") and shutil.which("java"), "JDK (javac/java) required")
class AndroidJavaBridgeTest(unittest.TestCase):
    """Runs JVM unit tests on the Android host app's ModuleManifest, GameLaunchConfig and
    ModuleStore, and compile-verifies LauncherActivity, GameActivity and ModuleBridge with
    javac --release 8 against minimal test stubs (no Android SDK needed)."""

    def test_preparation_status_v2_measurement(self):
        java_root = ROOT / "android" / "app" / "src" / "main" / "java" / "io" / "github" / "nassct" / "ierecomp"
        sources = [java_root / name for name in (
            "ModuleManifest.java", "ModuleStore.java", "GameLaunchConfig.java",
            "PrepareKit.java", "PreparationNotices.java", "PreparationOrigin.java",
            "ModuleReplacement.java", "PhonePreparer.java", "PrepareStatus.java", "GameSession.java")]
        with tempfile.TemporaryDirectory() as tmp:
            comp = subprocess.run(
                ["javac", "--release", "8", "-encoding", "UTF-8", "-Xlint:all,-options", "-Werror",
                 "-d", tmp, *map(str, sources), str(ROOT / "tools" / "tests" / "java" / "AndroidPrepareStatusV2Test.java")],
                capture_output=True, text=True)
            self.assertEqual(comp.returncode, 0, comp.stderr)
            work = Path(tmp) / "work"
            work.mkdir()
            run = subprocess.run(["java", "-Xmx128m", "-cp", tmp, "io.github.nassct.ierecomp.AndroidPrepareStatusV2Test", str(work)],
                                 capture_output=True, text=True, timeout=60)
            self.assertEqual(run.returncode, 0, run.stdout + run.stderr)
            self.assertIn("ok", run.stdout)

    def test_preparation_status_across_processes(self):
        java_root = ROOT / "android" / "app" / "src" / "main" / "java" / "io" / "github" / "nassct" / "ierecomp"
        sources = [java_root / name for name in (
            "ModuleManifest.java", "ModuleStore.java", "GameLaunchConfig.java",
            "PrepareKit.java", "PreparationNotices.java", "PreparationOrigin.java", "ModuleReplacement.java", "PhonePreparer.java", "PrepareStatus.java", "KitDownload.java", "GameSession.java")]
        with tempfile.TemporaryDirectory() as tmp:
            comp = subprocess.run(
                ["javac", "--release", "8", "-encoding", "UTF-8", "-Xlint:all,-options", "-Werror",
                 "-d", tmp, *map(str, sources), str(ROOT / "tools" / "tests" / "java" / "AndroidPrepareStatusTest.java")],
                capture_output=True, text=True)
            self.assertEqual(comp.returncode, 0, comp.stderr)
            work = Path(tmp) / "work"
            work.mkdir()
            run = subprocess.run(["java", "-cp", tmp, "io.github.nassct.ierecomp.AndroidPrepareStatusTest", str(work)],
                                 capture_output=True, text=True, timeout=60)
            self.assertEqual(run.returncode, 0, run.stdout + run.stderr)
            self.assertIn("ok", run.stdout)

    def test_3ds_phone_preparation_container_and_kit(self):
        java_root = ROOT / "android" / "app" / "src" / "main" / "java" / "io" / "github" / "nassct" / "ierecomp"
        sources = [java_root / name for name in (
            "ModuleManifest.java", "ModuleStore.java", "GameLaunchConfig.java", "PrepareKit.java", "PreparationNotices.java", "PreparationOrigin.java", "ModuleReplacement.java", "GameSession.java", "PhonePreparer.java")]
        with tempfile.TemporaryDirectory() as tmp:
            comp = subprocess.run(
                ["javac", "--release", "8", "-encoding", "UTF-8", "-Xlint:all,-options", "-Werror", "-d", tmp,
                 *map(str, sources), str(ROOT / "tools" / "tests" / "java" / "Android3dsPreparationTest.java")],
                capture_output=True, text=True)
            self.assertEqual(comp.returncode, 0, comp.stderr)
            work = Path(tmp) / "work"
            work.mkdir()
            run = subprocess.run(["java", "-cp", tmp, "io.github.nassct.ierecomp.Android3dsPreparationTest", str(work)],
                                 capture_output=True, text=True, timeout=60)
            self.assertEqual(run.returncode, 0, run.stdout + run.stderr)
            self.assertIn("ok", run.stdout)

    def test_preparation_notices(self):
        java_root = ROOT / "android" / "app" / "src" / "main" / "java" / "io" / "github" / "nassct" / "ierecomp"
        sources = [java_root / name for name in (
            "ModuleManifest.java", "ModuleStore.java", "GameLaunchConfig.java",
            "PrepareKit.java", "PreparationNotices.java", "PreparationOrigin.java", "ModuleReplacement.java", "GameSession.java")]
        with tempfile.TemporaryDirectory() as tmp:
            comp = subprocess.run(
                ["javac", "--release", "8", "-encoding", "UTF-8", "-Xlint:all,-options", "-Werror",
                 "-d", tmp, *map(str, sources), str(ROOT / "tools" / "tests" / "java" / "PreparationNoticesTest.java")],
                capture_output=True, text=True)
            self.assertEqual(comp.returncode, 0, comp.stderr)
            work = Path(tmp) / "work"
            work.mkdir()
            run = subprocess.run(["java", "-Xmx128m", "-cp", tmp, "io.github.nassct.ierecomp.PreparationNoticesTest", str(work)],
                                 capture_output=True, text=True, timeout=60)
            self.assertEqual(run.returncode, 0, run.stdout + run.stderr)
            self.assertIn("ok", run.stdout)

    def test_preparation_origin(self):
        java_root = ROOT / "android" / "app" / "src" / "main" / "java" / "io" / "github" / "nassct" / "ierecomp"
        sources = [java_root / name for name in (
            "ModuleManifest.java", "ModuleStore.java", "GameLaunchConfig.java",
            "PrepareKit.java", "PreparationNotices.java", "PreparationOrigin.java", "ModuleReplacement.java", "GameSession.java", "PhonePreparer.java")]
        with tempfile.TemporaryDirectory() as tmp:
            comp = subprocess.run(
                ["javac", "--release", "8", "-encoding", "UTF-8", "-Xlint:all,-options", "-Werror",
                 "-d", tmp, *map(str, sources), str(ROOT / "tools" / "tests" / "java" / "PreparationOriginTest.java")],
                capture_output=True, text=True)
            self.assertEqual(comp.returncode, 0, comp.stderr)
            work = Path(tmp) / "work"
            work.mkdir()
            run = subprocess.run(["java", "-Xmx128m", "-cp", tmp, "io.github.nassct.ierecomp.PreparationOriginTest", str(work)],
                                 capture_output=True, text=True, timeout=60)
            self.assertEqual(run.returncode, 0, run.stdout + run.stderr)
            self.assertIn("ok", run.stdout)

    def test_module_replacement_rollback(self):
        java_root = ROOT / "android" / "app" / "src" / "main" / "java" / "io" / "github" / "nassct" / "ierecomp"
        sources = [java_root / name for name in (
            "ModuleManifest.java", "ModuleStore.java", "GameLaunchConfig.java",
            "PrepareKit.java", "PreparationNotices.java", "PreparationOrigin.java",
            "ModuleReplacement.java", "GameSession.java")]
        with tempfile.TemporaryDirectory() as tmp:
            comp = subprocess.run(
                ["javac", "--release", "8", "-encoding", "UTF-8", "-Xlint:all,-options", "-Werror",
                 "-d", tmp, *map(str, sources), str(ROOT / "tools" / "tests" / "java" / "ModuleRollbackTest.java")],
                capture_output=True, text=True)
            self.assertEqual(comp.returncode, 0, comp.stderr)
            work = Path(tmp) / "work"
            work.mkdir()
            run = subprocess.run(["java", "-Xmx128m", "-cp", tmp, "io.github.nassct.ierecomp.ModuleRollbackTest", str(work)],
                                 capture_output=True, text=True, timeout=60)
            self.assertEqual(run.returncode, 0, run.stdout + run.stderr)
            self.assertIn("ok", run.stdout)

    def test_app_update_keeps_the_player_files(self):
        java_root = ROOT / "android" / "app" / "src" / "main" / "java" / "io" / "github" / "nassct" / "ierecomp"
        sources = [java_root / name for name in (
            "ModuleManifest.java", "ModuleStore.java", "GameLaunchConfig.java",
            "PrepareKit.java", "PreparationNotices.java", "PreparationOrigin.java",
            "ModuleReplacement.java", "GameSession.java")]
        with tempfile.TemporaryDirectory() as tmp:
            folder = Path(tmp)
            comp = subprocess.run(
                ["javac", "--release", "8", "-encoding", "UTF-8", "-Xlint:all,-options", "-Werror",
                 "-d", tmp, *map(str, sources), str(ROOT / "tools" / "tests" / "java" / "AppUpdateTest.java")],
                capture_output=True, text=True)
            self.assertEqual(comp.returncode, 0, comp.stderr)
            pak = _fake_pak(folder / "ie1.pak", b"YEEF")
            arguments = [str(folder / "work")]
            (folder / "work").mkdir()
            for version in ("0.1.65", "0.1.66"):
                library = folder / "libie1.so"
                library.write_bytes(b"\x7fELF" + os.urandom(2048))
                bundle = folder / f"{version}.iemod"
                _android().pack_module("ie1", library, bundle, pak, engine_ver=version, include_achievements=False)
                arguments += [version, str(bundle)]
            run = subprocess.run(["java", "-Xmx128m", "-cp", tmp, "io.github.nassct.ierecomp.AppUpdateTest", *arguments],
                                 capture_output=True, text=True, timeout=60)
            self.assertEqual(run.returncode, 0, run.stdout + run.stderr)
            self.assertIn("ok", run.stdout)

    def test_pending_cartridge_fd_ownership(self):
        java_root = ROOT / "android" / "app" / "src" / "main" / "java" / "io" / "github" / "nassct" / "ierecomp"
        with tempfile.TemporaryDirectory() as tmp:
            comp = subprocess.run(
                ["javac", "--release", "8", "-encoding", "UTF-8", "-Xlint:all,-options", "-Werror", "-d", tmp,
                 str(java_root / "PendingCartridgeFd.java"), str(ROOT / "tools" / "tests" / "java" / "PendingCartridgeFdTest.java")],
                capture_output=True, text=True)
            self.assertEqual(comp.returncode, 0, comp.stderr)
            run = subprocess.run(["java", "-cp", tmp, "io.github.nassct.ierecomp.PendingCartridgeFdTest"],
                                 capture_output=True, text=True, timeout=60)
            self.assertEqual(run.returncode, 0, run.stdout + run.stderr)
            self.assertIn("ok", run.stdout)

    def test_cartridge_hash_progress(self):
        java_root = ROOT / "android" / "app" / "src" / "main" / "java" / "io" / "github" / "nassct" / "ierecomp"
        with tempfile.TemporaryDirectory() as tmp:
            comp = subprocess.run(
                ["javac", "--release", "8", "-encoding", "UTF-8", "-Xlint:all,-options", "-Werror", "-d", tmp,
                 str(java_root / "CartridgeHash.java"), str(ROOT / "tools" / "tests" / "java" / "CartridgeHashTest.java")],
                capture_output=True, text=True)
            self.assertEqual(comp.returncode, 0, comp.stderr)
            run = subprocess.run(["java", "-cp", tmp, "io.github.nassct.ierecomp.CartridgeHashTest"],
                                 capture_output=True, text=True, timeout=60)
            self.assertEqual(run.returncode, 0, run.stdout + run.stderr)
            self.assertIn("ok", run.stdout)

    def test_remembered_cartridge_private_marker(self):
        java_root = ROOT / "android" / "app" / "src" / "main" / "java" / "io" / "github" / "nassct" / "ierecomp"
        sources = [java_root / name for name in ("ModuleManifest.java", "RememberedCartridge.java")]
        with tempfile.TemporaryDirectory() as tmp:
            comp = subprocess.run(
                ["javac", "--release", "8", "-encoding", "UTF-8", "-Xlint:all,-options", "-Werror",
                 "-d", tmp, *map(str, sources), str(ROOT / "tools" / "tests" / "java" / "RememberedCartridgeTest.java")],
                capture_output=True, text=True)
            self.assertEqual(comp.returncode, 0, comp.stderr)
            run = subprocess.run(["java", "-cp", tmp, "io.github.nassct.ierecomp.RememberedCartridgeTest", tmp],
                                 capture_output=True, text=True, timeout=60)
            self.assertEqual(run.returncode, 0, run.stdout + run.stderr)
            self.assertIn("ok", run.stdout)

    def test_java_module_store_and_compile_check(self):
        android = _android()
        ver = android.engine_version()
        java_root = ROOT / "android" / "app" / "src" / "main" / "java" / "io" / "github" / "nassct" / "ierecomp"
        core_sources = [
            java_root / "ModuleManifest.java",
            java_root / "GameLaunchConfig.java",
            java_root / "ModuleStore.java",
            java_root / "PrepareKit.java",
            java_root / "PreparationNotices.java",
            java_root / "PreparationOrigin.java",
            java_root / "ModuleReplacement.java",
            java_root / "GameSession.java",
            java_root / "GameCatalog.java",
            java_root / "ModuleError.java",
            java_root / "SaveBackupManager.java",
        ]
        with tempfile.TemporaryDirectory() as tmp:
            tmp = Path(tmp)
            classes = tmp / "classes"
            classes.mkdir()

            # 1. Compile pure Java 8 core classes + AndroidModuleHostTest.
            comp = subprocess.run(
                ["javac", "--release", "8", "-encoding", "UTF-8", "-Xlint:all,-options", "-Werror", "-d", str(classes),
                 *[str(p) for p in core_sources],
                 str(ROOT / "tools" / "tests" / "java" / "AndroidModuleHostTest.java")],
                capture_output=True, text=True)
            self.assertEqual(comp.returncode, 0, comp.stderr)

            # 2. Build real .iemod bundles with tools/android.py for JVM test consumption.
            signer_fp = hashlib.sha256(b"player-pc-key").hexdigest()
            ie1_so = tmp / "libie1.so"
            ie1_so.write_bytes(b"\x7fELF" + os.urandom(2048))
            ie1_pak = _fake_pak(tmp / "ie1.pak", b"YEEF")
            ie1_bundle = tmp / "ie1.iemod"
            android.pack_module("ie1", ie1_so, ie1_bundle, ie1_pak, include_achievements=False)

            ie2_so = tmp / "libie2.so"
            ie2_so.write_bytes(b"\x7fELF" + os.urandom(2048))
            ie2_pak = _fake_pak(tmp / "ie2firestorm.pak", b"BEEF")
            ie2_bundle = tmp / "ie2firestorm.iemod"
            ie2_manifest = android.pack_module(
                "ie2fr", ie2_so, ie2_bundle, ie2_pak, signer_fingerprint=signer_fp, include_achievements=False)

            traversal = tmp / "traversal.iemod"
            with zipfile.ZipFile(traversal, "w") as zf:
                zf.writestr("module.json", json.dumps(ie2_manifest))
                zf.writestr("../evil.so", b"nope")
                zf.write(ie2_so, ie2_manifest["library"])

            bad_sha = tmp / "bad_sha.iemod"
            with zipfile.ZipFile(bad_sha, "w") as zf:
                zf.writestr("module.json", json.dumps(ie2_manifest))
                zf.writestr(ie2_manifest["library"], b"\x7fELFbad")
                zf.write(ie2_pak, ie2_manifest["pak"])

            dup_zip = tmp / "dup_jvm.iemod"
            with zipfile.ZipFile(dup_zip, "w") as zf:
                zf.writestr("module.json", json.dumps(ie2_manifest))
                zf.writestr("module.json", json.dumps(ie2_manifest))
                zf.write(ie2_so, ie2_manifest["library"])
                zf.write(ie2_pak, ie2_manifest["pak"])

            non_elf_zip = tmp / "non_elf_jvm.iemod"
            fake_bytes = b"plain-text-not-elf"
            non_elf_manifest = dict(ie2_manifest, library_sha256=hashlib.sha256(fake_bytes).hexdigest())
            with zipfile.ZipFile(non_elf_zip, "w") as zf:
                zf.writestr("module.json", json.dumps(non_elf_manifest))
                zf.writestr(ie2_manifest["library"], fake_bytes)
                zf.write(ie2_pak, ie2_manifest["pak"])

            too_many_zip = tmp / "too_many_jvm.iemod"
            with zipfile.ZipFile(too_many_zip, "w") as zf:
                zf.writestr("module.json", json.dumps(ie2_manifest))
                for idx in range(1030):
                    zf.writestr(f"pad/f{idx}.txt", b"x")

            # Direct .so + module.json + .pak folder for installFromSharedLibrary().
            direct_dir = tmp / "direct_so"
            direct_dir.mkdir()
            bliz_so = direct_dir / "libie2.so"
            bliz_so.write_bytes(b"\x7fELF" + os.urandom(1024))
            bliz_pak = _fake_pak(direct_dir / "ie2blizzard.pak", b"BEBF")
            bliz_manifest = android.build_module_manifest("ie2fr", bliz_so, bliz_pak)
            (direct_dir / "module.json").write_text(json.dumps(bliz_manifest, indent=2), encoding="utf-8")

            run = subprocess.run(
                ["java", "-Dfile.encoding=UTF-8", "-cp", str(classes), "io.github.nassct.ierecomp.AndroidModuleHostTest",
                 str(tmp / "jvm_work"), ver, str(ie1_bundle), str(ie2_bundle),
                 str(traversal), str(bad_sha), str(dup_zip), str(non_elf_zip), str(too_many_zip), str(direct_dir)],
                capture_output=True, text=True, timeout=60)
            self.assertEqual(run.returncode, 0, run.stdout + run.stderr)
            self.assertIn("ok", run.stdout)

            # 3. Compile-verify LauncherActivity, GameActivity and ModuleBridge against minimal
            # Android/SDL3 stubs (proves zero syntax/type/lint errors without installing Android SDK).
            base_strings_xml = ROOT / "android" / "app" / "src" / "main" / "res" / "values" / "strings.xml"
            r_fields = "\n".join(
                f"        public static final int {el.get('name')} = {idx + 1};"
                for idx, el in enumerate(ET.parse(base_strings_xml).getroot().findall("string"))
            )
            stubs = tmp / "stubs"
            stub_files = {
                "io/github/nassct/ierecomp/BuildConfig.java": f"""
package io.github.nassct.ierecomp;
public final class BuildConfig {{
    public static final String HOST_APP_ID = "{android.HOST_APP_ID}";
    public static final String ENGINE_VERSION = "{ver}";
    public static final String ENGINE_3DS_VERSION = "";
    public static final String SDL3_VERSION = "{android.SDL3_VERSION}";
    public static final int MODULE_ABI_VERSION = {android.MODULE_ABI_VERSION};
    public static final String TARGET_CPU_ABI = "{android.ABI}";
    public static final String KIT_SHA256 = String.valueOf("");
    public static final String KIT_URL = String.valueOf("");
}}
""",
                "io/github/nassct/ierecomp/R.java": f"""
package io.github.nassct.ierecomp;
public final class R {{
    public static final class string {{
{r_fields}
    }}
}}
""",
                "io/github/nassct/ierecomp/PrepareService.java": """
package io.github.nassct.ierecomp;
import android.content.Context;
final class PrepareService {
    static String progressLabel(Context context, int stage, PrepareStatus.CompileMeasurement compile) { return ""; }
}
""",
                "android/os/Build.java": """
package android.os;
public class Build {
    public static final String MANUFACTURER = System.getProperty("x");
    public static final String MODEL = System.getProperty("x");
    public static final String[] SUPPORTED_ABIS = new String[0];
    public static class VERSION {
        public static final String RELEASE = System.getProperty("x");
        public static final int SDK_INT = Integer.getInteger("x", 35);
    }
}
""",
                "android/app/ApplicationExitInfo.java": """
package android.app;
import java.io.IOException;
import java.io.InputStream;
public final class ApplicationExitInfo {
    public InputStream getTraceInputStream() throws IOException { return null; }
}
""",
                "android/app/ActivityManager.java": """
package android.app;
import java.util.ArrayList;
import java.util.List;
public class ActivityManager {
    public List<ApplicationExitInfo> getHistoricalProcessExitReasons(String pkg, int pid, int max) {
        return new ArrayList<ApplicationExitInfo>();
    }
}
""",
                "android/os/Looper.java": """
                    package android.os;
                    public final class Looper {
                        public static Looper getMainLooper() { return new Looper(); }
                    }
                """,
                "android/os/Handler.java": """
                    package android.os;
                    public class Handler {
                        public Handler(Looper looper) {}
                        public final boolean post(Runnable r) { return true; }
                        public final boolean postDelayed(Runnable r, long delay) { return true; }
                        public final void removeCallbacks(Runnable r) {}
                    }
                """,
                "android/os/Bundle.java": """
package android.os;
public class Bundle {
    public void putString(String key, String value) {}
    public String getString(String key) { return null; }
}
""",
                "android/os/ParcelFileDescriptor.java": """
package android.os;
import java.io.FileDescriptor;
import java.io.IOException;
public class ParcelFileDescriptor implements java.io.Closeable {
    public FileDescriptor getFileDescriptor() { return new FileDescriptor(); }
    public int getFd() { return 0; }
    public int detachFd() { return 0; }
    public long getStatSize() { return -1; }
    public static ParcelFileDescriptor dup(FileDescriptor fd) throws IOException { return new ParcelFileDescriptor(); }
    public static class AutoCloseInputStream extends java.io.InputStream {
        public AutoCloseInputStream(ParcelFileDescriptor pfd) {}
        public int read() { return -1; }
    }
    public void close() throws IOException {}
}
""",
                "android/system/ErrnoException.java": """
package android.system;
public class ErrnoException extends Exception {
    private static final long serialVersionUID = 1L;
}
""",
                "android/system/OsConstants.java": "package android.system; public class OsConstants { public static final int SEEK_SET = 0; public static final int SEEK_END = 2; }",
                "android/system/Os.java": """
package android.system;
public class Os {
    public static void setenv(String name, String value, boolean overwrite) throws ErrnoException {}
    public static void unsetenv(String name) throws ErrnoException {}
    public static long lseek(java.io.FileDescriptor fd, long off, int whence) throws ErrnoException { return 0; }
}
""",
                "android/os/SystemClock.java": "package android.os; public class SystemClock { public static long elapsedRealtime() { return 0; } public static long uptimeMillis() { return 0; } }",
                "android/R.java": "package android; public final class R { public static final class attr { public static final int progressBarStyleHorizontal = 0; } }",
                "android/net/Uri.java": """
package android.net;
public class Uri {
    private final String document;
    public Uri() { this(""); }
    private Uri(String text) { document = text; }
    public static Uri parse(String text) { return new Uri(text); }
    @Override public String toString() { return document; }
    @Override public boolean equals(Object other) { return other instanceof Uri && document.equals(((Uri)other).document); }
    @Override public int hashCode() { return document.hashCode(); }
}
""",
                "android/content/UriPermission.java": """
package android.content;
import android.net.Uri;
public class UriPermission {
    private final Uri uri; private final boolean read;
    public UriPermission(Uri uri, boolean read) { this.uri = uri; this.read = read; }
    public Uri getUri() { return uri; }
    public boolean isReadPermission() { return read; }
}
""",
                "android/content/ContentResolver.java": """
package android.content;
import android.net.Uri;
import java.io.InputStream;
import java.io.OutputStream;
import java.io.FileNotFoundException;
public class ContentResolver {
    public InputStream openInputStream(Uri uri) throws FileNotFoundException { return null; }
    public android.os.ParcelFileDescriptor openFileDescriptor(Uri uri, String mode) throws FileNotFoundException { return null; }
    public OutputStream openOutputStream(Uri uri) throws FileNotFoundException { return null; }
    public void takePersistableUriPermission(Uri uri, int flags) {}
    public java.util.List<UriPermission> getPersistedUriPermissions() { return java.util.Collections.emptyList(); }
}
""",
                "android/content/pm/ApplicationInfo.java": """
package android.content.pm;
public class ApplicationInfo { public String nativeLibraryDir = ""; }
""",
                "android/content/res/Configuration.java": """
package android.content.res;
public class Configuration {
    public static final int ORIENTATION_PORTRAIT = 1;
    public static final int ORIENTATION_LANDSCAPE = 2;
    public int orientation = ORIENTATION_PORTRAIT;
    public int screenWidthDp = 411;
}
""",
                "android/content/res/Resources.java": """
package android.content.res;
import android.util.DisplayMetrics;
public class Resources {
    public DisplayMetrics getDisplayMetrics() { return new DisplayMetrics(); }
    public Configuration getConfiguration() { return new Configuration(); }
}
""",
                "android/util/DisplayMetrics.java": "package android.util; public class DisplayMetrics { public float density = 1f; public int widthPixels = 400; }",
                "android/util/Log.java": """
package android.util;
public final class Log {
    public static int i(String tag, String msg) { return 0; }
    public static int w(String tag, String msg) { return 0; }
    public static int e(String tag, String msg) { return 0; }
    public static int e(String t, String m, Throwable e) { return 0; }
}
""",
                "android/content/Context.java": """
package android.content;
import android.content.pm.ApplicationInfo;
import android.content.res.Resources;
import java.io.File;
public class Context {
    public static final String ACTIVITY_SERVICE = "activity";
    public static final int RECEIVER_NOT_EXPORTED = 4;
    public Intent registerReceiver(BroadcastReceiver r, IntentFilter f) { return null; }
    public Intent registerReceiver(BroadcastReceiver r, IntentFilter f, int flags) { return null; }
    public void unregisterReceiver(BroadcastReceiver r) {}
    public Object startForegroundService(Intent i) { return null; }
    public Object startService(Intent i) { return null; }
    public Object getSystemService(String name) { return null; }
    public File getFilesDir() { return new File("."); }
    public File getNoBackupFilesDir() { return new File("no_backup"); }
    public ApplicationInfo getApplicationInfo() { return new ApplicationInfo(); }
    public ContentResolver getContentResolver() { return new ContentResolver(); }
    public Resources getResources() { return new Resources(); }
    public String getString(int id) { return ""; }
    public String getString(int id, Object... args) { return ""; }
}
""",
                "android/content/Intent.java": """
package android.content;
import android.net.Uri;
public class Intent {
    public static final String ACTION_OPEN_DOCUMENT = "android.intent.action.OPEN_DOCUMENT";
    public static final String ACTION_CREATE_DOCUMENT = "android.intent.action.CREATE_DOCUMENT";
    public static final String CATEGORY_OPENABLE = "android.intent.category.OPENABLE";
    public static final String EXTRA_TITLE = "android.intent.extra.TITLE";
    public Intent(String action) {}
    public Intent(Context ctx, Class<?> cls) {}
    public Intent addCategory(String c) { return this; }
    public Intent setType(String t) { return this; }
    public Intent putExtra(String k, String v) { return this; }
    public Intent putExtra(String k, boolean v) { return this; }
    public Intent putExtra(String k, int v) { return this; }
    public String getStringExtra(String k) { return null; }
    public boolean getBooleanExtra(String k, boolean d) { return d; }
    public int getIntExtra(String k, int d) { return d; }
    private Uri data; private int flags;
    public Uri getData() { return data; }
    public int getFlags() { return flags; }
    public static final int FLAG_GRANT_READ_URI_PERMISSION = 1;
    public static final int FLAG_GRANT_PERSISTABLE_URI_PERMISSION = 64;
    public Intent() {}
    public Intent setClassName(Context c, String name) { return this; }
    public Intent setData(Uri u) { data = u; return this; }
    public Intent addFlags(int f) { flags |= f; return this; }
}
""",
                "android/content/BroadcastReceiver.java": """
package android.content;
public abstract class BroadcastReceiver { public abstract void onReceive(Context context, Intent intent); }
""",
                "android/content/IntentFilter.java": """
package android.content;
public class IntentFilter { public IntentFilter(String action) {} }
""",
                "android/content/DialogInterface.java": """
package android.content;
public interface DialogInterface {
    interface OnClickListener { void onClick(DialogInterface dialog, int which); }
}
""",
                "android/graphics/Color.java": """
package android.graphics;
public class Color {
    public static final int WHITE = -1;
    public static int parseColor(String s) { return 0; }
}
""",
                "android/graphics/Typeface.java": """
package android.graphics;
public class Typeface {
    public static final Typeface DEFAULT = new Typeface();
    public static final Typeface DEFAULT_BOLD = new Typeface();
}
""",
                "android/graphics/drawable/Drawable.java": "package android.graphics.drawable; public class Drawable {}",
                "android/graphics/drawable/GradientDrawable.java": """
package android.graphics.drawable;
public class GradientDrawable extends Drawable {
    public static final int RECTANGLE = 0;
    public enum Orientation { TOP_BOTTOM, LEFT_RIGHT }
    public GradientDrawable() {}
    public GradientDrawable(Orientation o, int[] colors) {}
    public void setShape(int s) {}
    public void setColor(int c) {}
    public void setCornerRadius(float r) {}
    public void setStroke(int w, int c) {}
}
""",
                "android/view/Gravity.java": """
package android.view;
public class Gravity {
    public static final int START = 0;
    public static final int CENTER_VERTICAL = 16;
    public static final int CENTER = 17;
}
""",
                "android/view/WindowInsets.java": """
package android.view;
public class WindowInsets {
    @Deprecated public int getSystemWindowInsetLeft() { return 0; }
    @Deprecated public int getSystemWindowInsetTop() { return 0; }
    @Deprecated public int getSystemWindowInsetRight() { return 0; }
    @Deprecated public int getSystemWindowInsetBottom() { return 0; }
}
""",
                "android/view/WindowManager.java": """
package android.view;
public interface WindowManager {
    class LayoutParams {
        public static final int FLAG_KEEP_SCREEN_ON = 128;
    }
}
""",
                "android/view/Window.java": """
package android.view;
public class Window {
    public void addFlags(int flags) {}
    public void clearFlags(int flags) {}
    public void setStatusBarColor(int color) {}
    public void setNavigationBarColor(int color) {}
    public void addContentView(View view, ViewGroup.LayoutParams params) {}
    public View getDecorView() { return new View(null); }
}
""",
                "android/view/HapticFeedbackConstants.java": "package android.view; public final class HapticFeedbackConstants { public static final int VIRTUAL_KEY = 1; }",
                "android/view/ViewParent.java": "package android.view; public interface ViewParent {}",
                "android/view/View.java": """
package android.view;
import android.content.Context;
import android.graphics.drawable.Drawable;
public class View {
    public static final int VISIBLE = 0;
    public static final int GONE = 8;
    public interface OnClickListener { void onClick(View v); }
    public interface OnApplyWindowInsetsListener { WindowInsets onApplyWindowInsets(View v, WindowInsets insets); }
    public View(Context c) {}
    public void setPadding(int l, int t, int r, int b) {}
    public void setBackground(Drawable d) {}
    public void setBackgroundColor(int c) {}
    public void setVisibility(int v) {}
    public void setMinimumHeight(int h) {}
    public void setMinimumWidth(int w) {}
    public void setEnabled(boolean e) {}
    public void setFocusable(boolean f) {}
    public void setClickable(boolean c) {}
    public boolean isAttachedToWindow() { return true; }
    public boolean hasWindowFocus() { return true; }
    public boolean performHapticFeedback(int constant) { return true; }
    private ViewParent parent;
    void attachForTest(ViewParent parent) { this.parent = parent; }
    public ViewParent getParent() { return parent; }
    public void setContentDescription(CharSequence s) {}
    public void setOnClickListener(OnClickListener l) {}
    public void setOnApplyWindowInsetsListener(OnApplyWindowInsetsListener l) {}
    public void setLayoutParams(ViewGroup.LayoutParams p) {}
}
""",
                "android/view/ViewGroup.java": """
package android.view;
import android.content.Context;
public class ViewGroup extends View implements ViewParent {
    public static class LayoutParams {
        public static final int MATCH_PARENT = -1;
        public static final int WRAP_CONTENT = -2;
        public LayoutParams(int w, int h) {}
    }
    public static class MarginLayoutParams extends LayoutParams {
        public MarginLayoutParams(int w, int h) { super(w, h); }
        public void setMargins(int l, int t, int r, int b) {}
    }
    public ViewGroup(Context c) { super(c); }
    public void addView(View v) { v.attachForTest(this); }
    public void addView(View v, LayoutParams params) { v.attachForTest(this); }
    public void removeView(View v) { v.attachForTest(null); }
    public void removeAllViews() {}
}
""",
                "android/widget/LinearLayout.java": """
package android.widget;
import android.content.Context;
import android.view.ViewGroup;
public class LinearLayout extends ViewGroup {
    public static final int HORIZONTAL = 0;
    public static final int VERTICAL = 1;
    public static class LayoutParams extends ViewGroup.MarginLayoutParams {
        public LayoutParams(int w, int h) { super(w, h); }
        public LayoutParams(int w, int h, float weight) { super(w, h); }
    }
    public LinearLayout(Context c) { super(c); }
    public void setOrientation(int o) {}
    public void setGravity(int g) {}
}
""",
                "android/widget/ScrollView.java": """
package android.widget;
import android.content.Context;
import android.view.ViewGroup;
public class ScrollView extends ViewGroup { public ScrollView(Context c) { super(c); } }
""",
                "android/widget/TextView.java": """
package android.widget;
import android.content.Context;
import android.graphics.Typeface;
import android.view.View;
public class TextView extends View {
    public TextView(Context c) { super(c); }
    public void setText(CharSequence s) {}
    public void setText(int resId) {}
    public void setTextColor(int c) {}
    public void setTextSize(float s) {}
    public void setTypeface(Typeface tf) {}
    public void setAllCaps(boolean allCaps) {}
    public void setLineSpacing(float add, float mult) {}
    public void setGravity(int gravity) {}
}
""",
                "android/widget/ProgressBar.java": """
package android.widget;
import android.content.Context;
import android.view.View;
public class ProgressBar extends View {
    public ProgressBar(Context c, Object attrs, int style) { super(c); }
    public void setMax(int max) {}
    public void setIndeterminate(boolean indeterminate) {}
    public void setProgress(int progress) {}
}
""",
                "android/widget/Button.java": """
package android.widget;
import android.content.Context;
public class Button extends TextView { public Button(Context c) { super(c); } }
""",
                "android/widget/Toast.java": """
package android.widget;
import android.content.Context;
public class Toast {
    public static final int LENGTH_SHORT = 0;
    public static final int LENGTH_LONG = 1;
    public static Toast makeText(Context c, CharSequence s, int d) { return new Toast(); }
    public void show() {}
}
""",
                "android/app/AlertDialog.java": """
package android.app;
import android.content.Context;
import android.content.DialogInterface;
import android.view.View;
public class AlertDialog {
    public void show() {}
    public void dismiss() {}
    public static class Builder {
        public Builder(Context c) {}
        public Builder setTitle(int id) { return this; }
        public Builder setTitle(CharSequence t) { return this; }
        public Builder setMessage(CharSequence m) { return this; }
        public Builder setView(View v) { return this; }
        public Builder setPositiveButton(int id, DialogInterface.OnClickListener l) { return this; }
        public Builder setNegativeButton(int id, DialogInterface.OnClickListener l) { return this; }
        public AlertDialog create() { return new AlertDialog(); }
        public AlertDialog show() { return new AlertDialog(); }
    }
}
""",
                "android/app/Activity.java": """
package android.app;
import android.content.Context;
import android.content.Intent;
import android.content.res.Configuration;
import android.os.Bundle;
import android.view.View;
import android.view.Window;
public class Activity extends Context {
    public static final int RESULT_OK = -1;
    protected void onCreate(Bundle savedInstanceState) {}
    protected void onResume() {}
    protected void onPause() {}
    protected void onSaveInstanceState(Bundle outState) {}
    protected void onDestroy() {}
    public void onConfigurationChanged(Configuration newConfig) {}
    protected void onActivityResult(int req, int res, Intent data) {}
    public void setContentView(View v) {}
    public Intent getIntent() { return null; }
    public Window getWindow() { return new Window(); }
    public void startActivity(Intent i) {}
    public void requestPermissions(String[] names, int req) {}
    public void startActivityForResult(Intent i, int req) {}
    public void runOnUiThread(Runnable r) { r.run(); }
    public boolean isFinishing() { return false; }
    public boolean isDestroyed() { return false; }
    public void finish() {}
}
""",
                "io/github/nassct/ierecomp/ScanActivity.java": """
package io.github.nassct.ierecomp;
public final class ScanActivity extends android.app.Activity {
    public static final String EXTRA_CODE = "";
    public static final String EXTRA_PROBLEM = "";
    public static final String NO_PERMISSION = "";
}
""",
                "org/libsdl/app/SDLActivity.java": """
package org.libsdl.app;
import android.app.Activity;
public class SDLActivity extends Activity {
    protected String[] getLibraries() { return new String[]{"SDL3"}; }
    protected String getMainSharedObject() { return "libmain.so"; }
    protected String getMainFunction() { return "SDL_main"; }
    protected String[] getArguments() { return new String[0]; }
}
""",
            }
            stub_paths = []
            for rel, code in stub_files.items():
                p = stubs / rel
                p.parent.mkdir(parents=True, exist_ok=True)
                p.write_text(code, encoding="utf-8")
                stub_paths.append(p)

            android_classes = tmp / "android_classes"
            android_classes.mkdir()
            # They need the camera's, ZXing's and the notifications' classes: the app's own build compiles them.
            apart = ("ScanActivity.java", "PrepareService.java")
            all_java = sorted(p for p in java_root.glob("*.java") if p.name not in apart)
            comp_all = subprocess.run(
                ["javac", "--release", "8", "-encoding", "UTF-8", "-Xlint:all,-options", "-Werror",
                 "-d", str(android_classes),
                 *[str(p) for p in stub_paths], *[str(p) for p in all_java],
                 str(ROOT / "tools" / "tests" / "java" / "RememberedCartridgeBridgeTest.java"),
                 str(ROOT / "tools" / "tests" / "java" / "CartridgeVerificationOverlayTest.java")],
                capture_output=True, text=True)
            self.assertEqual(comp_all.returncode, 0, comp_all.stderr)
            bridge = subprocess.run(["java", "-cp", str(android_classes), "io.github.nassct.ierecomp.RememberedCartridgeBridgeTest", str(tmp)],
                                    capture_output=True, text=True, timeout=60)
            self.assertEqual(bridge.returncode, 0, bridge.stdout + bridge.stderr)
            self.assertIn("ok", bridge.stdout)
            overlay = subprocess.run(["java", "-cp", str(android_classes), "io.github.nassct.ierecomp.CartridgeVerificationOverlayTest"],
                                     capture_output=True, text=True, timeout=60)
            self.assertEqual(overlay.returncode, 0, overlay.stdout + overlay.stderr)
            self.assertIn("ok", overlay.stdout)

    @unittest.skipUnless(shutil.which("openssl"), "openssl not installed")
    def test_java_receives_a_module_from_the_pc(self):
        java_root = ROOT / "android" / "app" / "src" / "main" / "java" / "io" / "github" / "nassct" / "ierecomp"
        module = bytes(i % 251 for i in range(100000))

        heard = []

        class Pc(http.server.BaseHTTPRequestHandler):
            def do_GET(self):
                heard.append(self.path)
                if self.path == "/modules/gone.iemod":
                    return  # closed without an answer
                answers = {
                    "/modules": json.dumps({"modules": [{"file": "ie1.iemod", "title": "Inazuma Eleven",
                                                         "size": len(module), "engine_version": "0.1.64",
                                                         "signer": "AB12"}]}).encode(),
                    "/modules/ie1.iemod": module, "/modules/cut.iemod": module[:5000]}
                allowed = self.headers.get("X-IE-Recomp-Code") == "00112233445566778899AABBCCDDEEFF"
                body = answers.get(self.path, b"") if allowed else b""
                self.send_response(200 if allowed else 403)
                self.send_header("Content-Length", str(len(body) * (2 if "cut" in self.path else 1)))
                self.end_headers()
                self.wfile.write(body)

            def log_message(self, *args):
                pass

        with tempfile.TemporaryDirectory() as tmp:
            tmp = Path(tmp)
            subprocess.run(["openssl", "req", "-x509", "-newkey", "ec", "-pkeyopt", "ec_paramgen_curve:prime256v1",
                            "-nodes", "-subj", "/CN=IE Recomp", "-days", "2", "-keyout", str(tmp / "key.pem"),
                            "-out", str(tmp / "cert.pem")], check=True, capture_output=True)
            der = ssl.PEM_cert_to_DER_cert((tmp / "cert.pem").read_text())
            comp = subprocess.run(
                ["javac", "--release", "8", "-encoding", "UTF-8", "-Xlint:all,-options", "-Werror", "-d", str(tmp),
                 str(java_root / "PcLink.java"), str(java_root / "ModuleManifest.java"),
                 str(ROOT / "tools" / "tests" / "java" / "AndroidPcLinkTest.java")], capture_output=True, text=True)
            self.assertEqual(comp.returncode, 0, comp.stderr)
            tls = ssl.SSLContext(ssl.PROTOCOL_TLS_SERVER)
            tls.load_cert_chain(tmp / "cert.pem", tmp / "key.pem")
            server = http.server.ThreadingHTTPServer(("127.0.0.1", 0), Pc)
            server.handle_error = lambda *args: None  # the phone hangs up on a wrong certificate
            server.socket = tls.wrap_socket(server.socket, server_side=True)
            threading.Thread(target=server.serve_forever, daemon=True).start()
            try:
                run = subprocess.run(
                    ["java", "-cp", str(tmp), "io.github.nassct.ierecomp.AndroidPcLinkTest",
                     str(server.server_port), hashlib.sha256(der).hexdigest().upper()],
                    capture_output=True, text=True, timeout=60)
            finally:
                server.shutdown()
                server.server_close()
            self.assertEqual(run.returncode, 0, run.stdout + run.stderr)
            self.assertIn("/installed/ie1.iemod", heard)

    def test_java_all_nine_ds_games_roundtrip(self):
        """Verifies Java ModuleManifest, ModuleStore and GameLaunchConfig install and launch all
        9 DS game IDs (13 cartridge variants, including Japanese UTF-8 and accented EU titles)."""
        android = _android()
        ver = android.engine_version()
        java_root = ROOT / "android" / "app" / "src" / "main" / "java" / "io" / "github" / "nassct" / "ierecomp"
        core_sources = [
            java_root / "ModuleManifest.java",
            java_root / "GameLaunchConfig.java",
            java_root / "ModuleStore.java",
            java_root / "PrepareKit.java",
            java_root / "PreparationNotices.java",
            java_root / "PreparationOrigin.java",
            java_root / "ModuleReplacement.java",
            java_root / "GameSession.java",
        ]
        all_variants = (
            ("ie1", b"YEEF", "ie1", "FRA · FR"),
            ("ie1en", b"YEEP", "ie1en", "EUR · EN"),
            ("ie1it", b"YEEI", "ie1it", "ITA · IT"),
            ("ie1es", b"YEES", "ie1es", "ESP · ES"),
            ("ie1jp", b"YEEJ", "ie1jp", "JPN · JA"),
            ("ie2fr", b"BEEF", "ie2firestorm", "FRA · FR"),
            ("ie2fr", b"BEBF", "ie2blizzard", "FRA · FR"),
            ("ie2en", b"BEEP", "ie2firestorm-en", "EUR · EN"),
            ("ie2en", b"BEBP", "ie2blizzard-en", "EUR · EN"),
            ("ie2it", b"BEEI", "ie2firestorm-it", "ITA · IT"),
            ("ie2it", b"BEBI", "ie2blizzard-it", "ITA · IT"),
            ("ie2es", b"BEES", "ie2firestorm-es", "ESP · ES"),
            ("ie2es", b"BEBS", "ie2blizzard-es", "ESP · ES"),
        )
        with tempfile.TemporaryDirectory() as tmp:
            tmp = Path(tmp)
            classes = tmp / "classes"
            classes.mkdir()
            driver = tmp / "AllNineGamesTest.java"
            driver.write_text("""
package io.github.nassct.ierecomp;
import java.io.File;
import java.io.FileInputStream;
import java.util.List;
public final class AllNineGamesTest {
    public static void main(String[] args) throws Exception {
        File work = new File(args[0]);
        String ver = args[1];
        ModuleStore store = new ModuleStore(new File(work, "files"), ver, "arm64-v8a");
        int count = (args.length - 2) / 3;
        for (int i = 0; i < count; i++) {
            File bundle = new File(args[2 + i * 3]);
            String expectedId = args[3 + i * 3];
            String expectedRegLang = args[4 + i * 3];
            ModuleStore.InstalledModule mod;
            try (FileInputStream in = new FileInputStream(bundle)) {
                mod = store.installFromZip(in, false);
            }
            if (!expectedId.equals(mod.manifest.moduleId)) {
                throw new AssertionError("module_id mismatch: " + mod.manifest.moduleId + " != " + expectedId);
            }
            if (!expectedRegLang.equals(mod.manifest.formatRegionAndLanguages())) {
                throw new AssertionError("region/lang mismatch for " + expectedId + ": "
                        + mod.manifest.formatRegionAndLanguages() + " != " + expectedRegLang);
            }
            ModuleManifest roundtrip = ModuleManifest.parse(mod.manifest.toJson());
            roundtrip.validate(ver, "arm64-v8a");
            if (!mod.manifest.title.equals(roundtrip.title)) {
                throw new AssertionError("UTF-8 title lost on round-trip for " + expectedId);
            }
            GameLaunchConfig cfg = store.prepareLaunch(expectedId);
            File ini = new File(cfg.dataDir, expectedId + ".ini");
            if (!ini.isFile()) {
                throw new AssertionError("default ini absent for " + expectedId);
            }
        }
        List<ModuleStore.InstalledModule> list = store.listInstalled();
        if (list.size() != count) {
            throw new AssertionError("expected " + count + " installed modules, got " + list.size());
        }
        for (ModuleStore.InstalledModule m : list) {
            if (!m.compatible) {
                throw new AssertionError("incompatible module: " + m.manifest.moduleId + ": " + m.compatibilityMessage);
            }
        }
        System.out.println("ok " + list.size());
    }
}
""", encoding="utf-8")
            comp = subprocess.run(
                ["javac", "--release", "8", "-encoding", "UTF-8", "-Xlint:all", "-d", str(classes),
                 *[str(p) for p in core_sources], str(driver)],
                capture_output=True, text=True)
            self.assertEqual(comp.returncode, 0, comp.stderr)

            java_args = [str(tmp / "work"), ver]
            for game, code, expected_id, expected_reg_lang in all_variants:
                lib = tmp / f"{expected_id}.so"
                lib.write_bytes(b"\x7fELF" + os.urandom(512))
                pak = _fake_pak(tmp / f"{expected_id}.pak", code)
                out = tmp / f"{expected_id}.iemod"
                android.pack_module(game, lib, out, pak, include_achievements=False)
                java_args.extend([str(out), expected_id, expected_reg_lang])

            run = subprocess.run(
                ["java", "-Dfile.encoding=UTF-8", "-cp", str(classes),
                 "io.github.nassct.ierecomp.AllNineGamesTest", *java_args],
                capture_output=True, text=True, timeout=60)
            self.assertEqual(run.returncode, 0, run.stdout + run.stderr)
            self.assertIn("ok 13", run.stdout)


class AndroidStringResourcesTest(unittest.TestCase):
    """Validates all 6 Android host app string resource files (en, fr, it, ja, es, de):
    valid XML, 100% key parity, exact printf specifier parity, Android apostrophe/quote escaping,
    reference coverage against Java/Manifest, language sanity checks and zero forbidden mentions."""

    RES_DIR = ROOT / "android" / "app" / "src" / "main" / "res"
    LOCALES = {
        "en": "values",
        "fr": "values-fr",
        "it": "values-it",
        "ja": "values-ja",
        "es": "values-es",
        "de": "values-de",
    }
    PRINTF_RE = re.compile(r"%(?:[0-9]+\$)?[-#+ 0,(]*[0-9]*(?:\.[0-9]+)?[a-zA-Z%]")

    @classmethod
    def _parse_strings(cls, path: Path) -> tuple[list[str], dict[str, str]]:
        tree = ET.parse(path)
        root = tree.getroot()
        if root.tag != "resources":
            raise AssertionError(f"{path}: expected <resources> root, got <{root.tag}>")
        order: list[str] = []
        strings: dict[str, str] = {}
        for child in root:
            if child.tag != "string":
                raise AssertionError(f"{path}: unexpected tag <{child.tag}>")
            name = child.get("name")
            if not name:
                raise AssertionError(f"{path}: <string> missing name attribute")
            if name in strings:
                raise AssertionError(f"{path}: duplicate string key '{name}'")
            if len(child) > 0:
                raise AssertionError(f"{path}: unexpected nested elements in <string name='{name}'>")
            text = child.text or ""
            if not text.strip():
                raise AssertionError(f"{path}: empty string for '{name}'")
            order.append(name)
            strings[name] = text
        return order, strings

    @classmethod
    def _format_specifiers(cls, text: str) -> list[str]:
        return [m for m in cls.PRINTF_RE.findall(text) if m != "%%"]

    @staticmethod
    def _unescaped_quotes(text: str) -> list[str]:
        """Checks Android XML string escaping rules: outside double-quoted literals, apostrophes
        (') and double quotes (\") must be escaped with a preceding odd number of backslashes."""
        stripped = text.strip()
        if len(stripped) >= 2 and stripped[0] == '"' and stripped[-1] == '"':
            inner = stripped[1:-1]
            # Inside outer double quotes, only unescaped internal double quotes are invalid.
            bad = []
            for idx, ch in enumerate(inner):
                if ch == '"':
                    slashes = 0
                    j = idx - 1
                    while j >= 0 and inner[j] == "\\":
                        slashes += 1
                        j -= 1
                    if slashes % 2 == 0:
                        bad.append(f'unescaped " at offset {idx}')
            return bad
        bad = []
        for idx, ch in enumerate(text):
            if ch in ("'", '"'):
                slashes = 0
                j = idx - 1
                while j >= 0 and text[j] == "\\":
                    slashes += 1
                    j -= 1
                if slashes % 2 == 0:
                    bad.append(f"unescaped {ch} at offset {idx}")
        return bad

    def test_six_language_xml_parity_escaping_and_specifiers(self):
        base_path = self.RES_DIR / self.LOCALES["en"] / "strings.xml"
        self.assertTrue(base_path.is_file(), f"missing {base_path}")
        base_order, base_strings = self._parse_strings(base_path)
        self.assertGreaterEqual(len(base_order), 14)
        self.assertEqual(base_strings["app_name"], "Inazuma Eleven Recomp")

        # Every R.string.* used in Java or @string/* in AndroidManifest.xml must exist in base strings.xml.
        java_dir = ROOT / "android" / "app" / "src" / "main" / "java"
        used_keys: set[str] = set()
        for java_file in java_dir.rglob("*.java"):
            used_keys.update(re.findall(r"\bR\.string\.([a-zA-Z0-9_]+)\b", java_file.read_text(encoding="utf-8")))
        manifest_text = (ROOT / "android" / "app" / "src" / "main" / "AndroidManifest.xml").read_text(encoding="utf-8")
        used_keys.update(re.findall(r"@string/([a-zA-Z0-9_]+)", manifest_text))
        self.assertTrue(used_keys, "expected Android code/manifest to reference @string / R.string keys")
        self.assertEqual(used_keys, set(base_strings), "R.string/@string keys must match values/strings.xml exactly")

        # Load forbidden-mention regex dynamically from commit-msg hook if installed.
        forbidden_re = None
        hook_path = ROOT / ".git" / "hooks" / "commit-msg"
        if hook_path.is_file():
            m = re.search(r"grep -qiE '([^']+)'", hook_path.read_text(encoding="utf-8"))
            if m:
                terms = [t for t in m.group(1).split("|") if t not in ("cursor", "generated by")]
                forbidden_re = re.compile(r"\b(?:" + "|".join(terms) + r")\b", re.IGNORECASE)

        # Keys legitimately sharing identical spelling with English in specific locales.
        cognate_exemptions = {
            "fr": {"app_name", "edition_ie1", "edition_subtitle_format", "region_fra", "region_eur"},
            "it": {"app_name", "edition_ie1", "edition_subtitle_format"},
            "ja": {"app_name"},
            "es": {"app_name", "edition_ie1", "edition_subtitle_format"},
            "de": {"app_name", "edition_ie1", "edition_subtitle_format", "region_jpn"},
        }
        expected_titles = {
            "en": ("Inazuma Eleven", "Inazuma Eleven 2: Firestorm", "Inazuma Eleven 2: Blizzard", "Preview"),
            "fr": ("Inazuma Eleven", "Inazuma Eleven 2 : Tempête de Feu", "Inazuma Eleven 2 : Tempête de Glace", "Aperçu"),
            "it": ("Inazuma Eleven", "Inazuma Eleven 2: Tempesta di Fuoco", "Inazuma Eleven 2: Bufera di Neve", "Anteprima"),
            "ja": ("イナズマイレブン", "イナズマイレブン2 脅威の侵略者 ファイア", "イナズマイレブン2 脅威の侵略者 ブリザード", "プレビュー"),
            "es": ("Inazuma Eleven", "Inazuma Eleven 2: Tormenta de Fuego", "Inazuma Eleven 2: Ventisca Eterna", "Avance"),
            "de": ("Inazuma Eleven", "Inazuma Eleven 2: Feuersturm", "Inazuma Eleven 2: Eissturm", "Vorschau"),
        }

        for lang, folder in self.LOCALES.items():
            path = self.RES_DIR / folder / "strings.xml"
            with self.subTest(lang=lang, path=str(path.relative_to(ROOT))):
                self.assertTrue(path.is_file(), f"missing {path}")
                raw = path.read_text(encoding="utf-8")
                self.assertTrue(raw.startswith('<?xml version="1.0" encoding="utf-8"?>'), "UTF-8 XML declaration")
                if forbidden_re is not None:
                    self.assertIsNone(forbidden_re.search(raw), f"forbidden mention found in {path}")
                order, strings = self._parse_strings(path)
                self.assertEqual(order, base_order, f"{lang}: keys/order must match values/strings.xml")
                for key, base_val in base_strings.items():
                    val = strings[key]
                    self.assertEqual(
                        self._format_specifiers(val),
                        self._format_specifiers(base_val),
                        f"{lang}/{key}: printf format specifier mismatch ({val!r} vs {base_val!r})",
                    )
                    self.assertEqual(
                        self._unescaped_quotes(val), [], f"{lang}/{key}: invalid Android quote/apostrophe escaping"
                    )
                    self.assertEqual(
                        "\\n" in val, "\\n" in base_val, f"{lang}/{key}: newline structure mismatch"
                    )
                    if lang != "en" and key not in cognate_exemptions[lang]:
                        self.assertNotEqual(val, base_val, f"{lang}/{key}: string left untranslated")

                exp_ie1, exp_fire, exp_ice, exp_preview = expected_titles[lang]
                self.assertEqual(strings["edition_ie1"], exp_ie1)
                self.assertEqual(strings["edition_ie2_fire"], exp_fire)
                self.assertEqual(strings["edition_ie2_ice"], exp_ice)
                self.assertEqual(strings["badge_preview"], exp_preview)

                if lang == "fr":
                    self.assertIn("Copie de sécurité", strings["backup_saves_action"])
                    self.assertIn("ton PC", strings["no_modules_installed"])
                elif lang == "es":
                    self.assertIn("¿", strings["trust_signer_title"])
                    self.assertIn("?", strings["trust_signer_title"])
                    self.assertIn("¿", strings["trust_signer_message"])
                    self.assertIn("¿", strings["remove_confirm_title"])
                    self.assertIn("¿", strings["clear_resume_confirm_title"])
                elif lang == "ja":
                    self.assertIn("？", strings["trust_signer_title"])
                    self.assertIn("：", strings["module_installed"])
                    self.assertIn("カートリッジ", strings["no_modules_installed"])
                    self.assertEqual(strings["edition_subtitle_format"], "%1$s（%2$s版）")
                elif lang == "de":
                    self.assertIn("Spielstände", strings["module_removed"])
                    self.assertIn("Spielebibliothek", strings["launcher_subtitle"])
                    self.assertEqual(strings["close_action"], "Schließen")
                elif lang == "it":
                    self.assertIn("cartuccia", strings["no_modules_installed"])
                    self.assertIn("salvataggi", strings["module_removed"])
                    self.assertIn("Copia di backup", strings["backup_saves_action"])


if __name__ == "__main__":
    unittest.main()
