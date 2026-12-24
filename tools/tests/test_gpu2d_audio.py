"""Headless C++ unit tests for DS Wave 12: GPU2D/3D, Audio Stack, Timing, and Threads
(R-22, R-24, R-33, R-34, R-43, AUD-DS-12, DS-I11, DS-T01; roadmap 1.8.b, T.1).

Compiles and runs tools/tests/cpp/gpu2d_audio_test.cpp directly against the real runtime
sources (vram.cpp, memory.cpp, gpu2d.cpp, gpu3d.cpp, pool.cpp, arm7_sound.cpp,
mod_music.cpp, timing.cpp, thread.cpp, fiber.cpp) in both Release (-O2) and ASan/UBSan:
- VRAM bank mapping, LCDC vs CPU windows, and per-granule generation counters.
- GPU2D: exhaustive 32,768-value BGR555 constexpr LUT check (R-34), 2D composition / alpha
  blending / windows / display capture, Engine A vs B DISPCNT bit 22 masking (R-22), and
  zero-reallocation steady-state build_big_line() (R-34, R-33).
- GPU3D: Z-buffer (+/-0x200) & W-buffer (+/-0xFF) DEPTH_TEST_EQUAL boundaries (R-24),
  BOX_TEST in 4:3 / 16:9 / sub-viewports, far-plane clipping, POS_TEST, and SSE2 streaming
  clear head/tail handling across 16:10 / 16:9 odd & non-multiple-of-4 scales (R-33).
- Audio stack (AUD-DS-12): IMA-ADPCM loop_start == 0 / 4 without underflow (AUD-DS-2),
  audio_fade symmetry & bounds (AUD-DS-4), mod_music empty / length == 0 & bounds (AUD-DS-6),
  bank_at strict uint32 / kRamEnd bounds (AUD-DS-9), lock-free atomic MusicLoadState (AUD-DS-8).
- Kernel (DS-I11): atomic g_clock & monotonic concurrent reads, VBlank/HBlank/VCount/Timer
  IRQs, near-UINT64_MAX saturation, and OSThread fiber recycling across 300 distinct
  OS_CreateThread/OS_ExitThread lifecycles without fiber pool exhaustion.
- Static source hygiene checks (constexpr LUT, atomic clock, thread reaping, zero
  RecompLauncher Troubleshoot trigger words in normal NTR_LOG lines).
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

MOCK_SDL3_H = """#pragma once
#include <cstddef>
#include <cstdint>
struct SDL_Surface { int w, h, pitch; void* pixels; };
struct SDL_IOStream {};
constexpr uint32_t SDL_PIXELFORMAT_RGBA32 = 1;
inline uint64_t SDL_GetTicksNS() { return 0; }
inline SDL_Surface* SDL_CreateSurface(int, int, uint32_t) { return nullptr; }
inline bool SDL_SavePNG(SDL_Surface*, const char*) { return false; }
inline void SDL_DestroySurface(SDL_Surface*) {}
inline SDL_IOStream* SDL_IOFromConstMem(const void*, size_t) { return nullptr; }
inline SDL_Surface* SDL_LoadPNG_IO(SDL_IOStream*, bool) { return nullptr; }
inline SDL_Surface* SDL_ConvertSurface(SDL_Surface*, uint32_t) { return nullptr; }
inline const char* SDL_GetError() { return ""; }
"""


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
            capture_output=True, text=True,
        )
        if build.returncode != 0:
            return False
        run = subprocess.run([str(exe)], capture_output=True, text=True, timeout=30)
        return run.returncode == 0


def _runtime_sources() -> list[Path]:
    src = ROOT / "runtime" / "src"
    return [
        src / "vram.cpp",
        src / "memory.cpp",
        src / "gpu2d.cpp",
        ROOT / "tools" / "tests" / "cpp" / "no_control_words.cpp",
        src / "art2d.cpp",
        src / "traced_letter.cpp",
        src / "word_picture.cpp",
        src / "gpu3d.cpp",
        src / "pool.cpp",
        src / "arm7_sound.cpp",
        src / "native_sound.cpp",
        src / "mod_music.cpp",
        src / "timing.cpp",
        src / "thread.cpp",
        src / "fiber.cpp",
        ROOT / "tools" / "tests" / "cpp" / "gpu2d_audio_test.cpp",
    ]


class Gpu2dAudioCppTest(unittest.TestCase):
    def _build_and_run(self, extra_flags: list[str], label: str) -> None:
        compiler = _compiler()
        assert compiler is not None
        src = ROOT / "runtime" / "src"
        with tempfile.TemporaryDirectory() as tmp:
            tmp_path = Path(tmp)
            mock_inc = tmp_path / "mock"
            (mock_inc / "SDL3").mkdir(parents=True)
            (mock_inc / "SDL3" / "SDL.h").write_text(MOCK_SDL3_H, encoding="utf-8")

            exe = tmp_path / (f"gpu2d_audio_test_{label}.exe" if os.name == "nt" else f"gpu2d_audio_test_{label}")
            common_flags = [
                "-std=c++20", "-Wall", "-Wextra", "-Werror",
                "-fno-stack-protector",
                *extra_flags,
                "-I", str(mock_inc),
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
            if any("fsanitize" in f for f in extra_flags):
                env["ASAN_OPTIONS"] = (
                    "detect_leaks=0:detect_stack_use_after_return=0:halt_on_error=1:abort_on_error=1"
                )
                env["UBSAN_OPTIONS"] = "print_stacktrace=1:halt_on_error=1"

            run = subprocess.run([str(exe)], env=env, capture_output=True, text=True, timeout=120)
            self.assertEqual(run.returncode, 0, f"run ({label}) failed:\n{run.stdout}\n{run.stderr}")
            self.assertEqual(run.stdout.strip(), "ok", run.stdout)
            self.assertIsNone(
                FORBIDDEN_LOG_WORDS.search(run.stderr),
                f"forbidden trigger word in stderr ({label}):\n{run.stderr}",
            )

    @unittest.skipUnless(_compiler(), "no C++ compiler")
    def test_gpu2d_audio_release(self) -> None:
        self._build_and_run(["-O2"], "release")

    @unittest.skipUnless(_compiler(), "no C++ compiler")
    def test_gpu2d_audio_asan_ubsan(self) -> None:
        compiler = _compiler()
        assert compiler is not None
        if not _supports_asan_ubsan(compiler):
            if os.environ.get("NTR_REQUIRE_ASAN") == "1":
                self.fail("ASan/UBSan runtime required (NTR_REQUIRE_ASAN=1) but unavailable")
            self.skipTest("ASan/UBSan runtime unavailable on this toolchain")
        self._build_and_run(["-O1", "-g", "-fsanitize=address,undefined", "-fno-omit-frame-pointer"], "asan_ubsan")


class Gpu2dAudioStaticAuditTest(unittest.TestCase):
    AUDITED_FILES = (
        "runtime/src/gpu2d.cpp",
        "runtime/src/gpu3d.cpp",
        "runtime/src/timing.cpp",
        "runtime/src/thread.cpp",
        "runtime/src/arm7_sound.cpp",
        "runtime/src/mod_music.cpp",
        "runtime/src/vram.cpp",
    )

    def test_r34_constexpr_bgr555_lut(self) -> None:
        text = (ROOT / "runtime/src/gpu2d.cpp").read_text(encoding="utf-8")
        self.assertIn("constexpr std::array<uint32_t, 32768> kBgr555ToArgb", text)
        self.assertIn("kBgr555ToArgb[c & 0x7FFFu]", text)

    def test_r33_streaming_clear_handles_head_tail(self) -> None:
        text = (ROOT / "runtime/src/gpu3d.cpp").read_text(encoding="utf-8")
        self.assertIn("void fill_span_streaming(", text)
        self.assertIn("fill_span_streaming(g_back.sprite.data()", text)

    def test_ds_i11_atomic_clock_and_thread_recycling(self) -> None:
        timing = (ROOT / "runtime/src/timing.cpp").read_text(encoding="utf-8")
        self.assertIn("std::atomic<uint64_t> g_clock", timing)
        thread = (ROOT / "runtime/src/thread.cpp").read_text(encoding="utf-8")
        self.assertIn("void reap_terminated_threads()", thread)

    def test_log_hygiene_no_recomp_launcher_triggers(self) -> None:
        for rel in self.AUDITED_FILES:
            text = (ROOT / rel).read_text(encoding="utf-8")
            for call in re.findall(r"(?:NTR_LOG|log_detail)\([^;]*\);", text, re.S):
                literals = " ".join(re.findall(r'"((?:[^"\\]|\\.)*)"', call))
                self.assertIsNone(
                    FORBIDDEN_LOG_WORDS.search(literals),
                    f"forbidden RecompLauncher trigger word in {rel}: {call}",
                )


if __name__ == "__main__":
    unittest.main()
