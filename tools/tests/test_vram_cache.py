"""DS Wave 9 render cache, memory, clipping, and UI cleanup tests (roadmap 1.8.b, 1.7.c).

Compiles and runs tools/tests/cpp/vram_cache_test.cpp directly against runtime/src/vram.cpp,
memory.cpp, io.cpp, gpu3d.cpp, gpu2d.cpp, and pool.cpp (both -O2 and ASan/UBSan):
- R-31: VRAM-generation-keyed 3D texture decode cache (hits, per-granule Texture & TexPalette
  invalidation, DMA uploads, format 7/3/5 coverage, savestate load invalidation, bounded LRU).
- R-50: persistent LCS scratch buffers in blend_segments() + release on disable.
- R-21: int64_t clip_to_plane() overflow safety with INT32_MIN/INT32_MAX under ASan/UBSan.
- R-32: 3D/2D buffer capacity shrinking on scale/widescreen downscale, plus host.cpp GPU target
  release checks.
- R-36, R-39, R-41: draw_pause_label scaling, glow() layer cap, dead UI symbol cleanup, and
  RecompLauncher Troubleshoot log hygiene.
"""
import os
import re
import shutil
import subprocess
import tempfile
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
FORBIDDEN_LOG_WORDS = ("missing", "not found", "error", "failed")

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
            capture_output=True, text=True)
        if build.returncode != 0:
            return False
        run = subprocess.run([str(exe)], capture_output=True, text=True, timeout=30)
        return run.returncode == 0


class VramCacheAndWave9Test(unittest.TestCase):
    def _build_and_run(self, extra_flags: list[str], label: str) -> None:
        compiler = _compiler()
        assert compiler is not None
        src = ROOT / "runtime" / "src"
        with tempfile.TemporaryDirectory() as tmp:
            mock_inc = Path(tmp) / "mock"
            (mock_inc / "SDL3").mkdir(parents=True)
            (mock_inc / "SDL3" / "SDL.h").write_text(MOCK_SDL3_H, encoding="utf-8")
            exe = Path(tmp) / (f"vram_cache_test_{label}.exe" if os.name == "nt" else f"vram_cache_test_{label}")
            cmd = [
                compiler, "-std=c++20", "-Wall", "-Wextra", "-Werror",
                *extra_flags,
                "-I", str(mock_inc),
                "-I", str(ROOT / "runtime" / "include"),
                "-I", str(src),
                str(src / "vram.cpp"),
                str(src / "memory.cpp"),
                str(src / "io.cpp"),
                str(src / "gpu3d.cpp"),
                str(src / "art2d.cpp"),
                str(src / "traced_letter.cpp"),
                str(src / "word_picture.cpp"),
                str(src / "gpu2d.cpp"),
                str(ROOT / "tools" / "tests" / "cpp" / "no_control_words.cpp"),
                str(src / "pool.cpp"),
                str(ROOT / "tools" / "tests" / "cpp" / "vram_cache_test.cpp"),
                "-pthread",
                "-o", str(exe),
            ]
            build = subprocess.run(cmd, capture_output=True, text=True)
            self.assertEqual(build.returncode, 0, f"build ({label}) failed:\n{build.stderr}")
            env = dict(os.environ)
            if any("fsanitize" in f for f in extra_flags):
                env["ASAN_OPTIONS"] = "detect_leaks=0:halt_on_error=1:abort_on_error=1"
                env["UBSAN_OPTIONS"] = "print_stacktrace=1:halt_on_error=1"
            run = subprocess.run([str(exe)], env=env, capture_output=True, text=True, timeout=120)
            self.assertEqual(run.returncode, 0, f"run ({label}) failed:\n{run.stdout}\n{run.stderr}")
            self.assertIn("ok", run.stdout)

    @unittest.skipUnless(_compiler(), "no C++ compiler")
    def test_vram_cache_suite_release(self) -> None:
        self._build_and_run(["-O2"], "o2")

    @unittest.skipUnless(_compiler(), "no C++ compiler")
    def test_vram_cache_suite_asan_ubsan(self) -> None:
        compiler = _compiler()
        assert compiler is not None
        if not _supports_asan_ubsan(compiler):
            if os.environ.get("NTR_REQUIRE_ASAN") == "1":
                self.fail("ASan/UBSan runtime required (NTR_REQUIRE_ASAN=1) but unavailable")
            self.skipTest("ASan/UBSan runtime unavailable on this toolchain")
        self._build_and_run(["-O1", "-g", "-fsanitize=address,undefined", "-fno-omit-frame-pointer"], "asan_ubsan")

    def test_r32_host_releases_disabled_gpu_targets(self) -> None:
        host = (ROOT / "runtime" / "src" / "host.cpp").read_text(encoding="utf-8")
        m = re.search(r"void apply_video_settings\(\) \{(.*?)\n\}", host, re.S)
        self.assertIsNotNone(m)
        body = m.group(1)
        for token in (
            "drop_pass_state(g_video.smaa_weight);",
            "drop_tex(g_video.smaa_area_tex);",
            "drop_tex(g_video.smaa_search_tex);",
            "drop_tex(g_video.integer_up[2]);",
            "drop_pass_state(g_video.smaa_mix[sub]);",
        ):
            self.assertIn(token, body)

    def test_r36_r39_r41_ui_polish_and_dead_code_cleanup(self) -> None:
        host = (ROOT / "runtime" / "src" / "host.cpp").read_text(encoding="utf-8")
        ui_h = (ROOT / "runtime" / "include" / "ntr" / "ui.h").read_text(encoding="utf-8")
        ui_cpp = (ROOT / "runtime" / "ui" / "ui.cpp").read_text(encoding="utf-8")

        # R-36: draw_pause_label scales hint font size with display height.
        m_pause = re.search(r"void draw_pause_label\(\) \{(.*?)\n\}", host, re.S)
        self.assertIsNotNone(m_pause)
        self.assertIn("std::clamp(vp->Size.y / 36.0f", m_pause.group(1))

        # R-39: glow() caps shadow layers at <= 16.
        m_glow = re.search(r"void glow\(.*?\n\}", ui_cpp, re.S)
        self.assertIsNotNone(m_glow)
        self.assertIn("std::clamp(int(blur / std::max(U(2), 2.0f)), 6, 16)", m_glow.group(0))

        # R-41: dead legacy color constants and internal-only png_texture removed from ui.h; dead slanted() removed.
        for dead in ("kBackground", "kPrimary", "kPrimaryHover", "kPrimaryActive",
                     "kHighlight", "kMagenta", "kSuccess", "kError", "png_texture"):
            self.assertNotIn(dead, ui_h, f"dead symbol '{dead}' should not be in ui.h")
        self.assertNotIn("void slanted(", ui_cpp)

    def test_log_hygiene_no_troubleshoot_trigger_words(self) -> None:
        files = [
            ROOT / "runtime" / "src" / "vram.cpp",
            ROOT / "runtime" / "src" / "gpu3d.cpp",
            ROOT / "runtime" / "src" / "gpu2d.cpp",
            ROOT / "runtime" / "src" / "art2d.cpp",
            ROOT / "runtime" / "src" / "word_picture.cpp",
            ROOT / "runtime" / "src" / "text_hd.cpp",
            ROOT / "runtime" / "ui" / "ui.cpp",
        ]
        for path in files:
            text = path.read_text(encoding="utf-8")
            for call in re.findall(r"NTR_LOG\([^;]*\);", text, re.S):
                literals = " ".join(re.findall(r'"((?:[^"\\]|\\.)*)"', call)).lower()
                for word in FORBIDDEN_LOG_WORDS:
                    self.assertNotIn(word, literals, f"forbidden word '{word}' in {path.name}: {call}")


if __name__ == "__main__":
    unittest.main()
