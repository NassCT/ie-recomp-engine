"""C++ unit tests (standard + ASan/UBSan) and static hygiene checks for DS-C08, DS-I04,
DS-I06, and AUD-DS-3 (roadmap 1.7.c).

Compiles and runs tools/tests/cpp/shutdown_signals_test.cpp against the real runtime
sources (diag.cpp, trace.cpp, discord.cpp, mod_music.cpp, mods.cpp, hle.cpp, plus their
supporting non-SDL modules):
- DS-C08: Joinable background threads in diag.cpp (watchdog), mods.cpp (deferred files,
  fingerprint, saved texts), and discord.cpp (IPC client) with immediate CV wakeup, clean
  teardown under standard and ASan/UBSan builds, and no concurrent unsetenv/getenv races.
- DS-I04: Async-signal-safe SIGTERM/SIGINT handlers setting volatile sig_atomic_t flag and
  verified round-trip via raise(SIGTERM) / raise(SIGINT) + diag_termination_requested().
- DS-I06: saved_texts_start() does not spawn a background thread on IE1/IE2 or when no
  active mod overrides event script files; IE3-JP text hooks stay gated behind
  NTR_IE3_JP_TEXT_HOOKS.
- AUD-DS-3: Single joinable WAV decoder worker in mod_music.cpp (wired from arm7_sound.cpp)
  with clean cancellation during resampling and zero detached threads.
- Log hygiene: Zero RecompLauncher Troubleshoot trigger words (missing, not found, error,
  failed) in normal NTR_LOG / log_detail lines of all touched files.
"""
import concurrent.futures
import os
import re
import shutil
import struct
import subprocess
import tempfile
import unittest
import zipfile
from pathlib import Path

from .test_ntr import build_rom

ROOT = Path(__file__).resolve().parents[2]
FORBIDDEN = re.compile(r"\b(missing|not found|error|failed)\b", re.I)

# Real error reporting lines (not normal informational logs).
ALLOWED_ERROR_LOGS = {
    ("runtime/src/mods.cpp", "[mods] %s: error: %s\\n"),
    ("runtime/src/mods.cpp", "[mods] %s: error: %s: %s (its other files stay on)\\n"),
    ("runtime/src/host.cpp", "[host] SDL_Init failed: %s\\n"),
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


def _make_pcm16_wav(rate: int, frames: int, left: int, right: int) -> bytes:
    """Builds a valid stereo 16-bit PCM WAV buffer."""
    payload = struct.pack("<hh", left, right) * frames
    fmt = struct.pack("<HHIIHH", 1, 2, rate, rate * 4, 4, 16)
    riff_size = 4 + (8 + len(fmt)) + (8 + len(payload))
    return (
        b"RIFF" + struct.pack("<I", riff_size) + b"WAVE"
        + b"fmt " + struct.pack("<I", len(fmt)) + fmt
        + b"data" + struct.pack("<I", len(payload)) + payload
    )


def _prepare_fixture(work: Path) -> None:
    """Creates a synthetic BEEF cartridge and a compressed .zip mod with music WAVs."""
    rom = build_rom(
        {
            "data_iz/test.bin": b"original-payload-bytes-0123456789",
            "data_iz/script/eve.pkh": b"PackNum\0" + bytes(0x30),
            "data_iz/script/eve.pkb": bytes(64),
        },
        game_code="BEEF",
        overlays=[bytes(range(32))],
    )
    (work / "synthetic.nds").write_bytes(rom)

    mods_dir = work / "mods"
    mods_dir.mkdir(parents=True, exist_ok=True)
    with zipfile.ZipFile(mods_dir / "testmod.zip", "w", compression=zipfile.ZIP_DEFLATED) as zf:
        zf.writestr("mod.ini", "[mod]\nname = TestMod\nversion = 1.0\ngame = BEEF\n")
        zf.writestr("files/data_iz/test.bin", b"replaced-compressed-payload-data!!" * 64)
        zf.writestr("music/testtrack.wav", _make_pcm16_wav(32728, 256, 6000, -6000))
        zf.writestr("music/longtrack.wav", _make_pcm16_wav(44100, 44100 * 3, 4000, -4000))
        zf.writestr("music/badtrack.wav", b"not-a-valid-wav-file")


def _runtime_sources() -> list[Path]:
    src = ROOT / "runtime" / "src"
    return [
        src / "diag.cpp",
        src / "trace.cpp",
        src / "discord.cpp",
        src / "mod_music.cpp",
        src / "mods.cpp",
        src / "mods_native_manifest.cpp",
        src / "mod_data.cpp",
        src / "mod_program.cpp",
        src / "game_files.cpp",
        src / "game_digest.cpp",
        src / "hle.cpp",
        src / "package.cpp",
        src / "nitro.cpp",
        src / "json.cpp",
        src / "mod_settings.cpp",
        src / "config.cpp",
        src / "files.cpp",
        src / "hash.cpp",
        src / "lang.cpp",
        src / "rom.cpp",
        ROOT / "tools" / "tests" / "cpp" / "shutdown_signals_test.cpp",
    ]


@unittest.skipUnless(_compiler(), "no C++ compiler")
class ShutdownSignalsCppTest(unittest.TestCase):
    def _build_and_run(self, extra_flags: list[str], label: str) -> None:
        compiler = _compiler()
        assert compiler is not None
        src = ROOT / "runtime" / "src"
        with tempfile.TemporaryDirectory() as tmp:
            tmp_path = Path(tmp)
            stub_inc = tmp_path / "stub_inc"
            (stub_inc / "SDL3").mkdir(parents=True)
            (stub_inc / "SDL3" / "SDL_stdinc.h").write_text(
                "#pragma once\n#include <cstdlib>\n"
                "inline const char* SDL_getenv(const char* name) { return std::getenv(name); }\n",
                encoding="utf-8",
            )
            work = tmp_path / "work"
            work.mkdir()
            _prepare_fixture(work)

            exe = tmp_path / (f"shutdown_signals_{label}.exe" if os.name == "nt" else f"shutdown_signals_{label}")
            common_flags = [
                "-std=c++20", "-O1", "-g", "-Wall", "-Wextra", "-Werror",
                *extra_flags,
                "-DNTR_KNOWN_DUMPS_HEADER=\"known_dumps_ie2fr.h\"",
                "-DNTR_GAME_HEADER=\"game_ie2fr.h\"",
                "-I", str(stub_inc),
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

            link = subprocess.run(
                [compiler, *extra_flags, *map(str, objs), "-pthread", "-o", str(exe)],
                capture_output=True, text=True,
            )
            self.assertEqual(link.returncode, 0, f"link ({label}) failed:\n{link.stderr}")

            env = dict(os.environ)
            env["XDG_RUNTIME_DIR"] = str(work)
            env["TMPDIR"] = str(work)
            env["NTR_DISCORD_APP_ID"] = "1234567890"
            env["NTR_MODS"] = "testmod.zip"
            env["NTR_LOG_FILE"] = ""
            if any("fsanitize" in f for f in extra_flags):
                env["ASAN_OPTIONS"] = "detect_leaks=0:halt_on_error=1:abort_on_error=1"
                env["UBSAN_OPTIONS"] = "print_stacktrace=1:halt_on_error=1"

            run = subprocess.run([str(exe), str(work)], env=env, capture_output=True, text=True, timeout=60)
            self.assertEqual(run.returncode, 0, f"run ({label}) failed:\n{run.stdout}\n{run.stderr}")
            self.assertEqual(run.stdout.strip(), "ok", run.stdout)
            self.assertIsNone(FORBIDDEN.search(run.stderr), f"forbidden trigger word in runtime output:\n{run.stderr}")

    def test_standard_build(self):
        self._build_and_run([], "std")

    def test_ie3_jp_hooks_build(self):
        self._build_and_run(["-DNTR_IE3_JP_TEXT_HOOKS"], "ie3jp")

    def test_asan_ubsan_build(self):
        compiler = _compiler()
        assert compiler is not None
        if not _supports_asan_ubsan(compiler):
            self.skipTest("ASan/UBSan runtime unavailable on this toolchain")
        self._build_and_run(["-fsanitize=address,undefined", "-fno-omit-frame-pointer"], "asan_ubsan")


class ShutdownSignalsStaticHygieneTest(unittest.TestCase):
    TOUCHED_FILES = (
        "runtime/src/diag.cpp",
        "runtime/src/trace.cpp",
        "runtime/src/mods.cpp",
        "runtime/src/hle.cpp",
        "runtime/src/mod_music.cpp",
        "runtime/src/arm7_sound.cpp",
        "runtime/src/discord.cpp",
        "runtime/src/boot.cpp",
        "runtime/src/host.cpp",
        "runtime/src/nitro.cpp",
    )

    def test_normal_logs_have_no_recomp_launcher_triggers(self):
        for rel in self.TOUCHED_FILES:
            text = (ROOT / rel).read_text(encoding="utf-8")
            for m in re.finditer(r'(?:NTR_LOG|log_detail)\s*\(\s*"([^"]+)"', text):
                msg = m.group(1)
                if (rel, msg) in ALLOWED_ERROR_LOGS:
                    continue
                self.assertIsNone(FORBIDDEN.search(msg), f"{rel}: {msg}")

    def test_no_detached_threads_in_audited_modules(self):
        for rel in (
            "runtime/src/diag.cpp",
            "runtime/src/mods.cpp",
            "runtime/src/mod_music.cpp",
            "runtime/src/arm7_sound.cpp",
            "runtime/src/discord.cpp",
        ):
            text = (ROOT / rel).read_text(encoding="utf-8")
            self.assertNotIn(".detach()", text, f"detached thread found in {rel}")

    def test_no_concurrent_env_mutation_in_boot_or_host(self):
        for rel in ("runtime/src/boot.cpp", "runtime/src/host.cpp"):
            text = (ROOT / rel).read_text(encoding="utf-8")
            code = "\n".join(line.split("//", 1)[0] for line in text.splitlines())
            self.assertIsNone(
                re.search(r"\b(?:SDL_setenv_unsafe|SDL_unsetenv_unsafe|setenv|unsetenv)\s*\(", code),
                f"unsafe parent env mutation found in {rel}",
            )

    def test_host_wires_signals_teardown_and_child_env(self):
        host = (ROOT / "runtime/src/host.cpp").read_text(encoding="utf-8")
        # DS-I04: install async-signal-safe handlers without SDL overwriting them, and poll in all loops.
        self.assertIn("diag_install_termination_handlers()", host)
        self.assertIn("SDL_HINT_NO_SIGNAL_HANDLERS", host)
        self.assertGreaterEqual(host.count("diag_termination_requested()"), 5)
        self.assertIn('quit("terminated by signal")', host)
        # DS-C08: join runtime background workers in clean dependency order.
        order = [
            host.index("music_loader_shutdown();"),
            host.index("mods_shutdown();"),
            host.index("discord_shutdown();"),
            host.index("diag_shutdown();"),
        ]
        self.assertEqual(order, sorted(order), "runtime worker shutdown order must be music -> mods -> discord -> diag")
        self.assertGreaterEqual(host.count("shutdown_runtime_workers();"), 5)
        # DS-I08: pass NTR_RESET_PARAMETER via an explicit child SDL_Environment.
        self.assertIn("SDL_CreateEnvironment(true)", host)
        self.assertIn("SDL_PROP_PROCESS_CREATE_ENVIRONMENT_POINTER", host)
        self.assertIn("SDL_DestroyEnvironment(child_env)", host)

    def test_trace_signal_handler_is_async_signal_safe(self):
        trace = (ROOT / "runtime/src/trace.cpp").read_text(encoding="utf-8")
        self.assertNotIn("on_interrupt_signal", trace)
        self.assertNotIn("std::_Exit", trace)
        self.assertIn("diag_install_termination_handlers()", trace)


if __name__ == "__main__":
    unittest.main()
