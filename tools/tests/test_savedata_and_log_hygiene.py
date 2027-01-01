"""Unit, achievements, and log-hygiene tests for YEEJ 3-slot saves and host.cpp (roadmap 1.7.c).

Verifies:
- runtime/src/savedata.cpp (standard + ASan/UBSan): Japanese IE1 (YEEJ) 3-slot save layout
  (0x0040, 0x5580, 0xAAC0; header[0x24..0x27] active flags; 32-byte Shift-JIS area name;
  tie-breaking by (save_count, play_frames); deleted slots; corrupt CRC; empty/blank files)
  plus European IE1/IE2 single-slot and synthetic-header backward compatibility.
- runtime/src/achievements_game.cpp + achievements.cpp + savedata.cpp: achievements_init()
  unlocks first_save and chapter/level/members progress for YEEJ saves in Slot 1, Slot 2
  (with Slot 1 blank or deleted), and Slot 3, and ignores all-deleted saves.
- runtime/src/host.cpp log hygiene: non-fatal fallback paths never pass raw SDL_GetError()
  to normal NTR_LOG() lines (gated behind host_verbose_logs() + log_detail()), while
  genuine fatal/abort errors stay intact and all normal log literals stay free of
  RecompLauncher Troubleshoot trigger words (missing, not found, error, failed).
"""

from __future__ import annotations

import os
import re
import shutil
import subprocess
import tempfile
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
FORBIDDEN_LOG_WORDS = re.compile(r"\b(missing|not found|error|failed)\b", re.I)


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
            capture_output=True,
            text=True,
        )
        if build.returncode != 0:
            return False
        run = subprocess.run([str(exe)], capture_output=True, text=True, timeout=30)
        return run.returncode == 0


def _compile_savedata_test(tmp: Path, label: str, extra_flags: list[str]) -> Path:
    compiler = _compiler()
    assert compiler is not None
    src = ROOT / "runtime" / "src"
    exe = tmp / (f"savedata_test_{label}.exe" if os.name == "nt" else f"savedata_test_{label}")
    cmd = [
        compiler,
        "-std=c++20",
        "-O1",
        "-g",
        "-Wall",
        "-Wextra",
        "-Werror",
        *extra_flags,
        '-DNTR_KNOWN_DUMPS_HEADER="known_dumps_ie1jp.h"',
        '-DNTR_GAME_HEADER="game_ie1jp.h"',
        "-I",
        str(ROOT / "runtime" / "include"),
        "-I",
        str(src),
        str(src / "savedata.cpp"),
        str(src / "achievements.cpp"),
        str(src / "achievements_game.cpp"),
        str(src / "recomp_achievements.cpp"),
        str(src / "json.cpp"),
        str(src / "lang.cpp"),
        str(ROOT / "tools" / "tests" / "cpp" / "savedata_test.cpp"),
        "-o",
        str(exe),
    ]
    if os.name != "nt":
        cmd.append("-pthread")
    build = subprocess.run(cmd, capture_output=True, text=True)
    if build.returncode != 0:
        raise AssertionError(f"compile ({label}) failed:\n{build.stderr}")
    return exe


@unittest.skipUnless(_compiler(), "no C++ compiler")
class SaveDataAndYeejAchievementsTest(unittest.TestCase):
    @classmethod
    def setUpClass(cls) -> None:
        cls.tmp = tempfile.TemporaryDirectory()
        cls.exe = _compile_savedata_test(Path(cls.tmp.name), "std", [])

    @classmethod
    def tearDownClass(cls) -> None:
        cls.tmp.cleanup()

    def test_savedata_unit_suite(self) -> None:
        run = subprocess.run([str(self.exe), "--unit"], capture_output=True, text=True, timeout=60)
        self.assertEqual(run.returncode, 0, run.stdout + run.stderr)
        self.assertEqual(run.stdout.strip(), "ok")

    def test_savedata_unit_suite_asan_ubsan(self) -> None:
        compiler = _compiler()
        assert compiler is not None
        if not _supports_asan_ubsan(compiler):
            if os.environ.get("NTR_REQUIRE_ASAN") == "1":
                self.fail("ASan/UBSan runtime required (NTR_REQUIRE_ASAN=1) but unavailable")
            self.skipTest("ASan/UBSan runtime unavailable on this toolchain")
        with tempfile.TemporaryDirectory() as tmp:
            exe = _compile_savedata_test(Path(tmp), "asan", ["-fsanitize=address,undefined", "-fno-omit-frame-pointer"])
            env = dict(os.environ)
            env["ASAN_OPTIONS"] = "detect_leaks=0:halt_on_error=1:abort_on_error=1"
            env["UBSAN_OPTIONS"] = "print_stacktrace=1:halt_on_error=1"
            run = subprocess.run([str(exe), "--unit"], env=env, capture_output=True, text=True, timeout=60)
            self.assertEqual(run.returncode, 0, run.stdout + run.stderr)
            self.assertEqual(run.stdout.strip(), "ok")

    def test_yeej_achievements_init_across_all_three_slots(self) -> None:
        cases = (
            ("slot1", "first_save,chapter_02,level_10,members_16", "", 4, 2, 0),
            ("slot2", "first_save,chapter_02,chapter_03,level_10,members_16", "", 5, 3, 0),
            ("slot2_deleted1", "first_save", "chapter_02,level_10,members_16", 4, 2, 0),
            ("slot3", "first_save,chapter_02,chapter_03,chapter_04,level_10,members_16", "", 6, 4, 0),
            ("all_deleted", "", "", 0, 0, 1),
        )
        for mode, expected_boot, expected_live, expected_count, expected_ch, expected_empty in cases:
            with self.subTest(mode=mode), tempfile.TemporaryDirectory() as work:
                work_path = Path(work)
                base = work_path / "base"
                shutil.copytree(ROOT / "config" / "ie1jp" / "achievements", base / "achievements")
                saves = work_path / "saves"
                saves.mkdir()
                save_file = saves / "ie1jp.sav"
                env = dict(os.environ)
                env.pop("RL_SESSION", None)
                env.pop("RL_ACH_TEST", None)
                run = subprocess.run(
                    [str(self.exe), "--ach-yeej", str(base), str(save_file), mode],
                    env=env,
                    capture_output=True,
                    text=True,
                    timeout=30,
                )
                self.assertEqual(run.returncode, 0, run.stdout + run.stderr)
                expected_line = (
                    f"mode={mode} boot={expected_boot} live={expected_live} "
                    f"count={expected_count} discord={2 if mode == 'slot2_deleted1' else 1} "
                    f"ch={expected_ch} empty={expected_empty}"
                )
                self.assertEqual(run.stdout.strip(), expected_line)
                self.assertIsNone(FORBIDDEN_LOG_WORDS.search(run.stderr), f"forbidden word in stderr:\n{run.stderr}")


class HostLogHygieneStaticTest(unittest.TestCase):
    """Non-fatal fallback paths in host.cpp must not leak raw SDL_GetError() into normal logs."""

    ALLOWED_FATAL_SDL_GETERROR_PATTERNS = (
        r'log_sdl_fallback_detail',
        r'NTR_LOG\("\[host\] cannot restart: %s\\n", SDL_GetError\(\)\)',
        r'if \(!files\) p\.error = SDL_GetError\(\);',
        r'NTR_LOG\("\[host\] SDL_Init failed: %s\\n", SDL_GetError\(\)\)',
        r'NTR_LOG\("\[host\] cannot create the window: %s\\n", SDL_GetError\(\)\)',
        # the card is gone: the game starts again, and the driver's words are the only clue to why
        r'if \(!card_loss::says_lost\(SDL_GetError\(\)\)\) return;',
        r'NTR_LOG\("\[host\] the graphics card stopped answering: %s\\n", SDL_GetError\(\)\)',
    )

    def test_host_non_fatal_fallbacks_never_emit_raw_sdl_get_error(self) -> None:
        host = (ROOT / "runtime" / "src" / "host.cpp").read_text(encoding="utf-8")

        # 1. Helper exists, is gated behind host_verbose_logs(), and emits via log_detail (not NTR_LOG).
        m_helper = re.search(r"void log_sdl_fallback_detail\(const char\* tag\)\s*\{(.*?)\n\}", host, re.S)
        self.assertIsNotNone(m_helper, "log_sdl_fallback_detail helper missing in host.cpp")
        helper_body = m_helper.group(1)
        self.assertIn("host_verbose_logs()", helper_body)
        self.assertIn("SDL_GetError()", helper_body)
        self.assertIn("log_detail(", helper_body)
        self.assertNotIn("NTR_LOG(", helper_body)

        m_verbose = re.search(r"bool host_verbose_logs\(\)\s*\{(.*?)\n\}", host, re.S)
        self.assertIsNotNone(m_verbose, "host_verbose_logs helper missing in host.cpp")
        for flag in ("NTR_LOG_DETAIL", "NTR_DIAGNOSTIC", "NTR_PACING_LOG"):
            self.assertIn(f'"{flag}"', m_verbose.group(1))

        # 2. Every non-comment line calling SDL_GetError() must be either inside log_sdl_fallback_detail
        #    or one of the genuine fatal/abort paths.
        lines = host.splitlines()
        helper_start = host[: m_helper.start()].count("\n") + 1
        helper_end = host[: m_helper.end()].count("\n") + 1
        for lineno, raw in enumerate(lines, 1):
            code = raw.split("//", 1)[0]
            if "SDL_GetError" not in code:
                continue
            if helper_start <= lineno <= helper_end:
                continue
            matched = any(re.search(pat, code) for pat in self.ALLOWED_FATAL_SDL_GETERROR_PATTERNS[1:])
            self.assertTrue(
                matched,
                f"runtime/src/host.cpp:{lineno} passes raw SDL_GetError() outside fatal paths or log_sdl_fallback_detail:\n  {raw}",
            )

        # 3. Every audited non-fatal fallback function routes its detail through log_sdl_fallback_detail.
        for fn_name in (
            "plug_virtual_pad",
            "start_audio",
            "write_main_screen",
            "take_screenshot",
            "ready_pass",
            "smaa_tables",
            "open_second_window",
            "initial_window_size",
            "make_renderer",
            "apply_cartridge_icon",
        ):
            m_fn = re.search(rf"\b{fn_name}\s*\([^)]*\)\s*\{{(.*?)\n\}}", host, re.S)
            self.assertIsNotNone(m_fn, f"function {fn_name} not found in host.cpp")
            self.assertIn("log_sdl_fallback_detail(", m_fn.group(1), f"{fn_name} should use log_sdl_fallback_detail")
            self.assertNotIn("SDL_GetError", m_fn.group(1), f"{fn_name} must not call SDL_GetError() directly")

        # 4. Every NTR_LOG / log_detail string literal in host.cpp (except genuine fatal SDL_Init)
        #    must stay free of RecompLauncher Troubleshoot trigger words.
        for m in re.finditer(r'(?:NTR_LOG|log_detail)\s*\(\s*"([^"]+)"', host):
            msg = m.group(1)
            if msg == "[host] SDL_Init failed: %s\\n":
                continue
            self.assertIsNone(FORBIDDEN_LOG_WORDS.search(msg), f"host.cpp log literal has forbidden word: {msg!r}")

    def test_ui_and_gpu3d_non_fatal_fallbacks_gate_sdl_get_error(self) -> None:
        cases = (
            ("runtime/ui/ui.cpp", "ui_verbose_logs", ("png_texture",)),
            ("runtime/src/gpu3d.cpp", "hd_verbose_logs", ("dump_texture", "load_hd_picture")),
        )
        for rel, helper_name, fn_names in cases:
            text = (ROOT / rel).read_text(encoding="utf-8")
            with self.subTest(file=rel):
                m_verbose = re.search(rf"bool {helper_name}\(\)\s*\{{(.*?)\n\}}", text, re.S)
                self.assertIsNotNone(m_verbose, f"{helper_name} helper missing in {rel}")
                for flag in ("NTR_LOG_DETAIL", "NTR_DIAGNOSTIC", "NTR_PACING_LOG"):
                    self.assertIn(f'"{flag}"', m_verbose.group(1))

                # Every SDL_GetError() in these files must be guarded inside an `if (<helper>())` block.
                lines = text.splitlines()
                for lineno, raw in enumerate(lines, 1):
                    code = raw.split("//", 1)[0]
                    if "SDL_GetError" not in code:
                        continue
                    window = "\n".join(lines[max(0, lineno - 3) : lineno])
                    self.assertIn(
                        f"if ({helper_name}())",
                        window,
                        f"{rel}:{lineno} calls SDL_GetError() without {helper_name}() guard:\n  {raw}",
                    )

                for fn_name in fn_names:
                    m_fn = re.search(rf"\b{fn_name}\s*\([^)]*\)\s*\{{(.*?)\n\}}", text, re.S)
                    self.assertIsNotNone(m_fn, f"function {fn_name} not found in {rel}")
                    self.assertIn(f"if ({helper_name}())", m_fn.group(1))

                for m in re.finditer(r'NTR_LOG\s*\(\s*"([^"]+)"', text):
                    msg = m.group(1)
                    self.assertIsNone(FORBIDDEN_LOG_WORDS.search(msg), f"{rel} log literal has forbidden word: {msg!r}")


if __name__ == "__main__":
    unittest.main()
