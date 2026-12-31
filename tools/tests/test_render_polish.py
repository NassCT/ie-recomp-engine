"""DS render performance, widescreen, and host audio/input polish tests (roadmap 1.7.c, 1.8.b).

Compiles and runs tools/tests/cpp/render_polish_test.cpp directly against runtime/src/gpu3d.cpp,
runtime/src/gpu2d.cpp, runtime/src/wide_touch.cpp, and runtime/src/pool.cpp:
- R-09: side_pixel backdrop/layer reset + obj_window exclusion in widescreen side columns.
- R-14: wide_touch lifted_beyond smooth left drag + wide_touch_reset() state clearing.
- R-15: gpu2d big_lines clearing on native savestate load, truncated big_lines guard, and gpu_init.
- R-29/R-30: 3D rasterizer bit-for-bit identity (1T/3T/4T), zero-polygon & degenerate-polygon fast
  paths (active_threads == 1, rear-plane clear fog preserved).
- AUD-DS-5: AudioPacer fast-forward exit fade-in continuity.
- Source-level checks for host.cpp (R-18 focus-lost, R-26 vsync present_wait, AUD-DS-5 audio_fade),
  savestate.cpp (wide_touch_reset on load), and RecompLauncher Troubleshoot log hygiene.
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


class RenderPolishTest(unittest.TestCase):
    @unittest.skipUnless(_compiler(), "no C++ compiler")
    def test_cpp_render_polish_suite(self):
        src = ROOT / "runtime" / "src"
        with tempfile.TemporaryDirectory() as tmp:
            mock_inc = Path(tmp) / "mock"
            (mock_inc / "SDL3").mkdir(parents=True)
            (mock_inc / "SDL3" / "SDL.h").write_text(MOCK_SDL3_H, encoding="utf-8")
            exe = Path(tmp) / ("render_polish_test.exe" if os.name == "nt" else "render_polish_test")
            build = subprocess.run(
                [
                    _compiler(),
                    "-std=c++20",
                    "-O2",
                    "-Wall",
                    "-Wextra",
                    "-Werror",
                    '-DNTR_GAME_HEADER="game_ie2fr.h"',
                    "-I",
                    str(mock_inc),
                    "-I",
                    str(ROOT / "runtime" / "include"),
                    "-I",
                    str(src),
                    str(src / "gpu3d.cpp"),
                    str(src / "gpu2d.cpp"),
                    str(ROOT / "tools" / "tests" / "cpp" / "no_control_words.cpp"),
                    str(src / "art2d.cpp"),
                    str(src / "traced_letter.cpp"),
                    str(src / "word_picture.cpp"),
                    str(src / "wide_touch.cpp"),
                    str(src / "pool.cpp"),
                    str(ROOT / "tools" / "tests" / "cpp" / "render_polish_test.cpp"),
                    "-pthread",
                    "-o",
                    str(exe),
                ],
                capture_output=True,
                text=True,
            )
            self.assertEqual(build.returncode, 0, build.stderr)
            run = subprocess.run([str(exe)], capture_output=True, text=True, timeout=120)
            self.assertEqual(run.returncode, 0, run.stdout + run.stderr)
            self.assertIn("ok", run.stdout)

    def test_savestate_resets_wide_touch_on_load(self):
        savestate = (ROOT / "runtime" / "src" / "savestate.cpp").read_text(encoding="utf-8")
        m = re.search(r"void serialize_all\(StateIo& io\) \{(.*?)\n\}", savestate, re.S)
        self.assertIsNotNone(m)
        body = m.group(1)
        self.assertIn("if (io.loading())", body)
        self.assertIn("wide_touch_reset();", body)

    def test_host_focus_lost_present_wait_and_ff_fade(self):
        host = (ROOT / "runtime" / "src" / "host.cpp").read_text(encoding="utf-8")

        # R-18: SDL_EVENT_WINDOW_FOCUS_LOST resets touching, dragging_small, and touch pad.
        m_focus = re.search(r"case SDL_EVENT_WINDOW_FOCUS_LOST:\n(.*?)break;", host, re.S)  # not the background loop's
        self.assertIsNotNone(m_focus)
        focus_case = m_focus.group(1)
        self.assertIn("g_in.touching = false;", focus_case)
        self.assertIn("g_in.dragging_small = false;", focus_case)

        m_lost = re.search(r"if \(focus_lost && !g_in\.focus\.any\(\)\) \{(.*?)\n    \}", host, re.S)
        self.assertIsNotNone(m_lost)
        lost_block = m_lost.group(1)
        self.assertIn("g_in.touching = false;", lost_block)
        self.assertIn("g_in.dragging_small = false;", lost_block)
        self.assertIn("g_touch.pad.clear();", lost_block)

        # R-26: present_wait only recorded and subtracted when vsync is active, and cleared on restart_pacing.
        self.assertIn("g_clock.present_wait = g_video.vsync ? SDL_GetTicksNS() - before : 0;", host)
        m_wait = re.search(r"void wait_frame\(\) \{(.*?)\n    (?:const )?uint64_t took =", host, re.S)
        self.assertIsNotNone(m_wait)
        self.assertIn("g_video.vsync ?", m_wait.group(1))
        m_restart = re.search(r"void restart_pacing\(\) \{(.*?)\n\}", host, re.S)
        self.assertIsNotNone(m_restart)
        self.assertIn("g_clock.present_wait = 0;", m_restart.group(1))

        # AUD-DS-5: host_audio_push fades frames when AudioPacer sets fade_in or fade_out.
        m_audio = re.search(r"void host_audio_push\(.*?\n\}", host, re.S)
        self.assertIsNotNone(m_audio)
        self.assertIn("if (d.fade_in || d.fade_out)", m_audio.group(0))
        self.assertIn("audio_fade(", m_audio.group(0))

    def test_log_hygiene_no_troubleshoot_trigger_words(self):
        """RecompLauncher Troubleshoot flags logs containing missing/not found/error/failed."""
        files = [
            ROOT / "runtime" / "src" / "gpu3d.cpp",
            ROOT / "runtime" / "src" / "gpu2d.cpp",
            ROOT / "runtime" / "src" / "art2d.cpp",
            ROOT / "runtime" / "src" / "word_picture.cpp",
            ROOT / "runtime" / "src" / "wide_touch.cpp",
            ROOT / "runtime" / "src" / "savestate.cpp",
        ]
        for path in files:
            text = path.read_text(encoding="utf-8")
            calls = re.findall(r"NTR_LOG\([^;]*\);", text, re.S)
            for call in calls:
                # Extract string literals inside NTR_LOG(...) so identifier names like error.c_str()
                # are not confused with printed log text.
                literals = " ".join(re.findall(r'"((?:[^"\\]|\\.)*)"', call)).lower()
                for word in FORBIDDEN_LOG_WORDS:
                    self.assertNotIn(word, literals, f"forbidden word '{word}' in {path.name}: {call}")

        # Also check normal pacing/perf/audio/vsync status log lines in host.cpp.
        host = (ROOT / "runtime" / "src" / "host.cpp").read_text(encoding="utf-8")
        for tag in ("[pacing]", "[perf]", "[audio] the sound", "[host] vsync"):
            matches = [c for c in re.findall(r"NTR_LOG\([^;]*\);", host, re.S) if tag in c]
            self.assertTrue(matches, f"expected NTR_LOG calls with {tag} in host.cpp")
            for call in matches:
                literals = " ".join(re.findall(r'"((?:[^"\\]|\\.)*)"', call)).lower()
                for word in FORBIDDEN_LOG_WORDS:
                    self.assertNotIn(word, literals, f"forbidden word '{word}' in host.cpp: {call}")


if __name__ == "__main__":
    unittest.main()
