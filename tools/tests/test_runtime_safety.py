"""C++ unit tests (standard + ASan/UBSan) and static hygiene checks for DS Wave 8B:
PERF-01, AUD-DS-6/8/9/10, DS-I05, DS-I10, DS-I14, DS-I15, DS-I17, and DS-M01
(roadmap 1.7.c, 1.8.b).

Compiles and runs tools/tests/cpp/runtime_safety_test.cpp directly against the real runtime
sources under both -Wall -Wextra -Werror and -fsanitize=address,undefined:
- PERF-01: O(1) overlay dispatch via g_overlay_by_id[256], static modules, >255 fallback.
- AUD-DS-6/8/9/10: mod_music length==0/to_pcm16/pre-allocation frame caps, lock-free atomic
  music slot polled per block (zero shared_future locking in music_mix), .SAD stream
  start_volume==0 fade-in scaling, and bank_at strict uint32/kRamEnd bounds.
- DS-I05: fiber_state sp alignment/range/flag/truncation guards + macOS _dyld image_range.
- DS-I10: json.cpp UTF-16 surrogate validation and locale-independent floats.
- DS-I14: android.cpp JNI ReleaseStringUTFChars null guards.
- DS-I15: discord.cpp UTF-8 boundary clip(), zero username logging, pause clamp, EINTR retry.
- DS-I17: arm7_card copy_file error_code + truncated saves, achievements parent dir creation,
  hash.cpp 0-byte sha256_file + nullptr/0 nonnull safety, arm7_rtc mktime/tm_isdst guards.
- DS-M01: zero residual Portuguese strings/comments in mods.cpp.
- Log hygiene: zero RecompLauncher Troubleshoot trigger words in normal NTR_LOG lines.
"""
import concurrent.futures
import os
import re
import shutil
import subprocess
import tempfile
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
FORBIDDEN_LOG_WORDS = re.compile(r"\b(missing|not found|error|failed)\b", re.I)

# Real error-reporting lines (not normal informational logs).
ALLOWED_ERROR_LOGS = {
    ("runtime/src/mods.cpp", "[mods] %s: error: %s\\n"),
    ("runtime/src/mods.cpp", "[mods] %s: error: %s: %s (its other files stay on)\\n"),
}


def _compiler() -> str | None:
    for name in ("c++", "g++", "clang++"):
        if shutil.which(name):
            return name
    return None


def _supports_asan_ubsan(compiler: str) -> bool:
    if os.name == "nt":
        return False
    with tempfile.TemporaryDirectory() as tmp:
        src = Path(tmp) / "probe.cpp"
        exe = Path(tmp) / "probe"
        src.write_text("int main() { return 0; }\n", encoding="utf-8")
        build = subprocess.run(
            [compiler, "-std=c++20", "-fsanitize=address,undefined", str(src), "-o", str(exe)],
            capture_output=True, text=True)
        if build.returncode != 0:
            return False
        run = subprocess.run([str(exe)], capture_output=True, text=True, timeout=30)
        return run.returncode == 0


def _runtime_sources() -> list[Path]:
    src = ROOT / "runtime" / "src"
    return [
        src / "dispatch.cpp",
        src / "mod_music.cpp",
        src / "arm7_sound.cpp",
        src / "native_sound.cpp",
        src / "fiber.cpp",
        src / "json.cpp",
        src / "android.cpp",
        src / "discord.cpp",
        src / "arm7_card.cpp",
        src / "save_store.cpp",
        *(src.parent / "game" / f"{name}.cpp" for name in ("layout", "save_file", "save_vault")),
        src / "savedata.cpp",
        src / "achievements.cpp",
        src / "hash.cpp",
        src / "arm7_rtc.cpp",
        src / "files.cpp",
        src / "lang.cpp",
        src / "config.cpp",
        ROOT / "tools" / "tests" / "cpp" / "runtime_safety_test.cpp",
    ]


@unittest.skipUnless(_compiler(), "no C++ compiler")
class RuntimeSafetyCppTest(unittest.TestCase):
    def _build_and_run(self, extra_flags: list[str], label: str) -> None:
        compiler = _compiler()
        assert compiler is not None
        src = ROOT / "runtime" / "src"
        with tempfile.TemporaryDirectory() as tmp:
            tmp_path = Path(tmp)
            work = tmp_path / "work"
            ipc_dir = work / "ipc"
            ipc_dir.mkdir(parents=True)

            exe = tmp_path / (f"runtime_safety_{label}.exe" if os.name == "nt" else f"runtime_safety_{label}")
            common_flags = [
                "-std=c++20", "-O1", "-g", "-Wall", "-Wextra", "-Werror",
                "-fno-stack-protector",
                *extra_flags,
                "-DNTR_KNOWN_DUMPS_HEADER=\"known_dumps_ie2fr.h\"",
                "-DNTR_GAME_HEADER=\"game_ie2fr.h\"",
                "-I", str(ROOT / "runtime" / "include"),
                "-I", str(src),
            ]
            sources = _runtime_sources()
            objs = [tmp_path / f"{i}_{p.stem}.o" for i, p in enumerate(sources)]

            def compile_one(pair: tuple[Path, Path]) -> subprocess.CompletedProcess[str]:
                source_path, obj_path = pair
                return subprocess.run(
                    [compiler, *common_flags, "-c", str(source_path), "-o", str(obj_path)],
                    capture_output=True, text=True,
                )

            workers = min(len(sources), max(1, os.cpu_count() or 1))
            with concurrent.futures.ThreadPoolExecutor(max_workers=workers) as pool:
                results = list(pool.map(compile_one, zip(sources, objs)))
            for source_path, res in zip(sources, results):
                self.assertEqual(res.returncode, 0, f"compile {source_path.name} ({label}) failed:\n{res.stderr}")

            link_libs = ["-pthread"]
            if os.name != "nt":
                link_libs.append("-ldl")
            link = subprocess.run(
                [compiler, *extra_flags, *map(str, objs), *link_libs, "-o", str(exe)],
                capture_output=True, text=True,
            )
            self.assertEqual(link.returncode, 0, f"link ({label}) failed:\n{link.stderr}")

            env = dict(os.environ)
            env["XDG_RUNTIME_DIR"] = str(ipc_dir)
            env["TMPDIR"] = str(ipc_dir)
            env["NTR_DISCORD_APP_ID"] = "1234567890"
            env.pop("NTR_RTC", None)
            if any("fsanitize" in f for f in extra_flags):
                env["ASAN_OPTIONS"] = "detect_leaks=0:halt_on_error=1:abort_on_error=1"
                env["UBSAN_OPTIONS"] = "print_stacktrace=1:halt_on_error=1"

            run = subprocess.run([str(exe), str(work)], env=env, capture_output=True, text=True, timeout=60)
            self.assertEqual(run.returncode, 0, f"run ({label}) failed:\n{run.stdout}\n{run.stderr}")
            self.assertEqual(run.stdout.strip(), "ok", run.stdout)
            self.assertIsNone(
                FORBIDDEN_LOG_WORDS.search(run.stderr),
                f"forbidden trigger word in runtime output ({label}):\n{run.stderr}",
            )

    def test_standard_build(self):
        self._build_and_run([], "std")

    def test_asan_ubsan_build(self):
        compiler = _compiler()
        assert compiler is not None
        if not _supports_asan_ubsan(compiler):
            self.skipTest("ASan/UBSan runtime unavailable on this toolchain")
        self._build_and_run(["-fsanitize=address,undefined", "-fno-omit-frame-pointer"], "asan_ubsan")


class RuntimeSafetyStaticAuditTest(unittest.TestCase):
    AUDITED_FILES = (
        "runtime/src/dispatch.cpp",
        "runtime/src/mod_music.cpp",
        "runtime/src/arm7_sound.cpp",
        "runtime/src/fiber.cpp",
        "runtime/src/json.cpp",
        "runtime/src/android.cpp",
        "runtime/src/discord.cpp",
        "runtime/src/arm7_card.cpp",
        "runtime/src/achievements.cpp",
        "runtime/src/hash.cpp",
        "runtime/src/arm7_rtc.cpp",
        "runtime/src/mods.cpp",
    )

    def test_normal_logs_have_no_recomp_launcher_triggers(self):
        for rel in self.AUDITED_FILES:
            text = (ROOT / rel).read_text(encoding="utf-8")
            for m in re.finditer(r'(?:NTR_LOG|log_detail)\s*\(\s*"([^"]+)"', text):
                msg = m.group(1)
                if (rel, msg) in ALLOWED_ERROR_LOGS:
                    continue
                self.assertIsNone(FORBIDDEN_LOG_WORDS.search(msg), f"{rel}: {msg}")

    def test_perf01_dispatch_uses_o1_table(self):
        text = (ROOT / "runtime/src/dispatch.cpp").read_text(encoding="utf-8")
        self.assertIn("g_overlay_by_id[kMaxOverlays]", text)
        self.assertIn("kMaxOverlays = 256", text)
        self.assertNotIn("std::atoi", text)

    def test_aud_ds_8_no_shared_future_in_sound_mixer(self):
        text = (ROOT / "runtime/src/arm7_sound.cpp").read_text(encoding="utf-8")
        self.assertNotIn("shared_future", text)
        self.assertNotIn("wait_for", text)
        self.assertIn("music_poll_pending()", text)

    def test_ds_i05_fiber_has_apple_dyld_image_range(self):
        text = (ROOT / "runtime/src/fiber.cpp").read_text(encoding="utf-8")
        self.assertIn("#elif defined(__APPLE__)", text)
        self.assertIn("_dyld_image_count()", text)
        self.assertIn("_dyld_get_image_header(", text)
        self.assertIn("_dyld_get_image_vmaddr_slide(", text)

    def test_ds_i14_android_guards_release_string_utf_chars(self):
        text = (ROOT / "runtime/src/android.cpp").read_text(encoding="utf-8")
        releases = list(re.finditer(r"ReleaseStringUTFChars\s*\([^,]+,\s*(\w+)\s*\)", text))
        self.assertGreaterEqual(len(releases), 2)
        for m in releases:
            var = m.group(1)
            preceding = text[max(0, m.start() - 120):m.start()]
            self.assertRegex(preceding, rf"if\s*\(\s*{re.escape(var)}\s*\)", "ReleaseStringUTFChars must be null-guarded")

    def test_ds_i15_discord_eintr_and_no_username_log(self):
        text = (ROOT / "runtime/src/discord.cpp").read_text(encoding="utf-8")
        self.assertNotIn("username", text)
        self.assertGreaterEqual(text.count("errno == EINTR"), 4)

    def test_online_log_has_no_character_name(self):
        # The game log goes into bug reports: no account or character name in it.
        text = (ROOT / "runtime/src/online_bridge.cpp").read_text(encoding="utf-8")
        for m in re.finditer(r"NTR_LOG\((.*?)\);", text, re.S):
            self.assertNotRegex(m.group(1), r"->name\b|\.name\b|username", m.group(0))

    def test_ds_i17_achievements_creates_parent_dirs_and_card_uses_ec(self):
        ach = (ROOT / "runtime/src/achievements.cpp").read_text(encoding="utf-8")
        self.assertIn("safe_file::write_both(", ach)  # which makes the folders
        safe = (ROOT / "runtime/src/safe_file.h").read_text(encoding="utf-8")
        self.assertIn("create_directories(file.parent_path(), ec)", safe)
        card = (ROOT / "runtime/src/arm7_card.cpp").read_text(encoding="utf-8")
        for m in re.finditer(r"fs::copy_file\s*\(([^;]+)\)", card):
            self.assertIn("ec", m.group(1), f"copy_file must pass std::error_code: {m.group(0)}")

    def test_ds_m01_no_portuguese_in_mods(self):
        text = (ROOT / "runtime/src/mods.cpp").read_text(encoding="utf-8")
        self.assertIsNone(
            re.search(r"\b(esperado|ignorado|arquivo|falhou|nenhum|somente|apenas)\b", text, re.I),
            "residual Portuguese text found in runtime/src/mods.cpp",
        )


if __name__ == "__main__":
    unittest.main()
