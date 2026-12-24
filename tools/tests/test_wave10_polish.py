"""Unit and static-verification tests for DS Wave 10 (roadmap 1.7.c, 1.8.b):

- R-27: interpolate_3d short-circuits at x1 scale with zero wasted command logging, tween
  building, rasterization, or RAM allocation (verified directly on runtime/src/gpu3d.cpp).
- R-10: LCD filter mask uses independent per-screen DS texel grid coordinates (lcd_grid_spec)
  so hybrid layout's 12.5%-taller screens (768x648, 1536x1296) and widescreen margins have
  zero horizontal moire.
- R-28: SDL_GPU with vsync = auto on 120/180/240 Hz displays keeps tear-free hw_vsync = 1
  and cadence-syncs the pacer via plan_vsync() + pre_present_sleep_ns().
- DS-M02: PiP mouse-wheel resize debounces .ini writes (~400 ms inactivity) and flushes on
  pause / menu / background / exit / restart; hot getenv calls in irq.cpp and arm7_wm.cpp
  remain cached.
- DS-I13: Consistent UTF-8 path / file / env handling (fs_path, utf8_string, open_file,
  SDL_getenv) across game/main.cpp, arm7_card.cpp, diag.cpp, host.cpp, trace.cpp, mods.cpp,
  and pxi.cpp, verified with accented + CJK filenames.
- DS-M03: Shared CRC-16/CRC-32 helpers in common.h, direct <atomic> includes, PXI tag bounds,
  touch_pad w <= 0 / h <= 0 guards, check_choice null guard, and CRLF trimming.
- R-44: tools/shaders.py --check verifies structural integrity, SPIR-V/DXBC magic bytes,
  SMAA LUT parity, and optional compiler bytecode parity without modifying shaders_embedded.h.
- Log hygiene: zero RecompLauncher Troubleshoot trigger words in normal NTR_LOG calls.
"""

from __future__ import annotations

import os
import re
import shutil
import stat
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path
from unittest import mock

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "tools"))

import shaders  # noqa: E402

FORBIDDEN_LOG_WORDS = re.compile(r"\b(missing|not found|error|failed)\b", re.I)

MOCK_SDL3_H = """#pragma once
#include <cstddef>
#include <cstdint>
struct SDL_Surface { int w, h, pitch; void* pixels; };
struct SDL_IOStream {};
constexpr uint32_t SDL_PIXELFORMAT_RGBA32 = 1;
inline uint64_t SDL_GetTicksNS() { return 1000000ull; }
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


class Wave10CppSuiteTest(unittest.TestCase):
    @unittest.skipUnless(_compiler(), "no C++ compiler")
    def test_wave10_cpp_units(self) -> None:
        src = ROOT / "runtime" / "src"
        with tempfile.TemporaryDirectory() as tmp:
            tmp_path = Path(tmp)
            mock_inc = tmp_path / "mock"
            (mock_inc / "SDL3").mkdir(parents=True)
            (mock_inc / "SDL3" / "SDL.h").write_text(MOCK_SDL3_H, encoding="utf-8")
            exe = tmp_path / ("wave10_polish_test.exe" if os.name == "nt" else "wave10_polish_test")
            work = tmp_path / "work"
            work.mkdir()
            build = subprocess.run(
                [
                    _compiler(),
                    "-std=c++20",
                    "-O2",
                    "-Wall",
                    "-Wextra",
                    "-Werror",
                    '-DNTR_KNOWN_DUMPS_HEADER="known_dumps_ie2fr.h"',
                    '-DNTR_GAME_HEADER="game_ie2fr.h"',
                    "-I",
                    str(mock_inc),
                    "-I",
                    str(ROOT / "runtime" / "include"),
                    "-I",
                    str(src),
                    str(src / "gpu3d.cpp"),
                    str(ROOT / "tools" / "tests" / "cpp" / "no_control_words.cpp"),
                    str(src / "art2d.cpp"),
                    str(src / "traced_letter.cpp"),
                    str(src / "word_picture.cpp"),
                    str(src / "pool.cpp"),
                    str(src / "files.cpp"),
                    str(src / "arm7_card.cpp"),
                    str(src / "save_store.cpp"),
                    *(str(src.parent / "game" / f"{name}.cpp") for name in ("layout", "save_file", "save_vault")),
                    str(src / "package.cpp"),
                    str(src / "savedata.cpp"),
                    str(src / "mod_settings.cpp"),
                    str(src / "json.cpp"),
                    str(src / "lang.cpp"),
                    str(src / "config.cpp"),
                    str(ROOT / "tools" / "tests" / "cpp" / "wave10_polish_test.cpp"),
                    "-pthread",
                    "-o",
                    str(exe),
                ],
                capture_output=True,
                text=True,
            )
            self.assertEqual(build.returncode, 0, build.stderr)
            run = subprocess.run([str(exe), str(work)], capture_output=True, text=True, timeout=120)
            self.assertEqual(run.returncode, 0, run.stdout + run.stderr)
            self.assertEqual(run.stdout.strip(), "ok")


class Wave10StaticAndHygieneTest(unittest.TestCase):
    def test_r10_host_lcd_uses_anisotropic_geometry_grid(self) -> None:
        host = (ROOT / "runtime" / "src" / "host.cpp").read_text(encoding="utf-8")
        m = re.search(r"void overlay_lcd_mask_in\(.*?\n\}", host, re.S)
        self.assertIsNotNone(m)
        body = m.group(0)
        self.assertIn("lcd_grid_spec(dst.w, dst.h, margin)", body)
        self.assertIn("SDL_TEXTURE_ADDRESS_WRAP", body)
        self.assertIn("SDL_GetRenderTextureAddressMode(", body)
        self.assertIn("SDL_RenderGeometry(", body)
        self.assertIn("grid.u_max", body)
        self.assertIn("grid.v_max", body)
        self.assertIn("overlay_lcd_mask(dst, which)", host)

    def test_r28_host_uses_plan_vsync_and_pre_present_hold(self) -> None:
        host = (ROOT / "runtime" / "src" / "host.cpp").read_text(encoding="utf-8")
        m = re.search(r"void apply_vsync\(\) \{(.*?)\n\}", host, re.S)
        self.assertIsNotNone(m)
        body = m.group(1)
        self.assertIn("plan_vsync(", body)
        self.assertIn("plan.cadence_sync", body)
        self.assertIn("g_clock.pacer.configure(plan.period_ns, plan.locked, div, plan.cadence_sync, plan.refresh_ns)", body)
        self.assertIn("g_clock.pacer.pre_present_sleep_ns(before, runs_free())", host)
        self.assertIn("bool runs_free() { return fast_forward() ||", host)

    def test_dsm02_pip_wheel_debounce_and_cached_getenv(self) -> None:
        host = (ROOT / "runtime" / "src" / "host.cpp").read_text(encoding="utf-8")
        m_wheel = re.search(r"case SDL_EVENT_MOUSE_WHEEL:\s*\{(.*?)\n        \}", host, re.S)
        self.assertIsNotNone(m_wheel)
        self.assertIn("schedule_overlay_save();", m_wheel.group(1))
        self.assertNotIn("save_overlay_settings();", m_wheel.group(1))

        for fn_sig in (
            r"void end_windowed_frame\(\)",
            r"void quit\(const char\* reason\)",
            r"void enter_background\(\)",
            r"void shutdown_sdl\(\)",
            r"void relaunch\([^\)]*\)",
            r"bool open_menu\([^\)]*\)",
            r"void run_pause\(\)",
        ):
            m = re.search(fn_sig + r" \{(.*?)\n\}", host, re.S)
            self.assertIsNotNone(m, fn_sig)
            expected = "flush_overlay_save_if_due();" if "end_windowed_frame" in fn_sig else "flush_overlay_save();"
            self.assertIn(expected, m.group(1), fn_sig)

        irq = (ROOT / "runtime" / "src" / "irq.cpp").read_text(encoding="utf-8")
        self.assertIn('static const bool log_irq = std::getenv("NTR_LOG_IRQ")', irq)
        wm = (ROOT / "runtime" / "src" / "arm7_wm.cpp").read_text(encoding="utf-8")
        self.assertIn('static const bool log_wm = std::getenv("NTR_LOG_WM")', wm)

    def test_dsi13_utf8_file_and_env_uniformity(self) -> None:
        main_cpp = (ROOT / "game" / "main.cpp").read_text(encoding="utf-8")
        self.assertNotIn(".extension().string()", main_cpp)
        self.assertIn("ntr::utf8_string(ntr::fs_path(path).extension())", main_cpp)

        card = (ROOT / "runtime" / "src" / "arm7_card.cpp").read_text(encoding="utf-8")
        self.assertNotIn("std::ofstream", card)
        self.assertNotIn("std::ifstream", card)
        self.assertIn('open_file(tmp, "wb")', card)
        self.assertIn('open_file(g_backup_file, "rb")', card)

        diag = (ROOT / "runtime" / "src" / "diag.cpp").read_text(encoding="utf-8")
        self.assertNotIn("std::ofstream", diag)
        self.assertNotIn("std::ifstream", diag)
        self.assertNotIn("fs::path(custom)", diag)
        self.assertIn('env_utf8("NTR_LOG_FILE", custom)', diag)
        self.assertIn('open_file(fs_path(custom), "w")', diag)

        host = (ROOT / "runtime" / "src" / "host.cpp").read_text(encoding="utf-8")
        self.assertNotIn("std::fopen(", host)
        for var in ("NTR_SCREENSHOT", "NTR_WINDOW_SHOT", "NTR_SECOND_WINDOW_SHOT", "NTR_MENU_SHOT",
                    "NTR_BOT_TO", "NTR_BOT_FROM", "NTR_REPLAY", "NTR_WAV", "NTR_RAM_DUMP", "NTR_CONFIG"):
            self.assertNotIn(f'std::getenv("{var}")', host)
            self.assertIn(f'SDL_getenv("{var}")', host)

        mods = (ROOT / "runtime" / "src" / "mods.cpp").read_text(encoding="utf-8")
        self.assertNotIn('std::getenv("NTR_CONFIG")', mods)
        self.assertIn('SDL_getenv("NTR_CONFIG")', mods)

        trace = (ROOT / "runtime" / "src" / "trace.cpp").read_text(encoding="utf-8")
        self.assertIn('NTR_TRACE_GETENV("NTR_COVERAGE")', trace)

        pxi = (ROOT / "runtime" / "src" / "pxi.cpp").read_text(encoding="utf-8")
        self.assertIn('NTR_PXI_GETENV("NTR_SAVE")', pxi)

    def test_dsm03_hygiene_and_edge_guards(self) -> None:
        # Every runtime file mentioning std::atomic directly includes <atomic>.
        for path in sorted((ROOT / "runtime").rglob("*")):
            if path.suffix in (".cpp", ".h"):
                text = path.read_text(encoding="utf-8", errors="ignore")
                if "std::atomic" in text:
                    self.assertIn("#include <atomic>", text, f"missing <atomic> in {path.relative_to(ROOT)}")

        # check_choice null guard in host.cpp.
        host = (ROOT / "runtime" / "src" / "host.cpp").read_text(encoding="utf-8")
        m_choice = re.search(r"void check_choice\(.*?\n\}", host, re.S)
        self.assertIsNotNone(m_choice)
        self.assertIn("if (const Config::Entry* entry = cfg.find(", m_choice.group(0))
        self.assertNotIn("*cfg.find(", m_choice.group(0))

        # No duplicate CRC-32 in savedata.cpp or duplicate CRC-16 loops in arm7_nvram.cpp / bios.cpp.
        savedata = (ROOT / "runtime" / "src" / "savedata.cpp").read_text(encoding="utf-8")
        self.assertNotIn("0xEDB88320", savedata)
        self.assertIn("crc32_bytes(", savedata)
        nvram = (ROOT / "runtime" / "src" / "arm7_nvram.cpp").read_text(encoding="utf-8")
        self.assertNotIn("0xA001", nvram)
        self.assertIn("crc16_update(", nvram)
        bios = (ROOT / "runtime" / "src" / "bios.cpp").read_text(encoding="utf-8")
        self.assertNotIn("^ 0xA001", bios)
        self.assertNotIn("? 0xA001", bios)
        self.assertIn("crc16_step(", bios)

        # PXI tag bounds guard.
        pxi = (ROOT / "runtime" / "src" / "pxi.cpp").read_text(encoding="utf-8")
        self.assertIn("if (tag >= 32) return;", pxi)
        self.assertIn("tag < 32 && kTagNames[tag]", pxi)

    def test_log_hygiene_in_wave10_touched_files(self) -> None:
        """Normal informational logs never contain RecompLauncher Troubleshoot trigger words."""
        checked = (
            ROOT / "runtime" / "src" / "gpu3d.cpp",
            ROOT / "runtime" / "src" / "arm7_card.cpp",
            ROOT / "runtime" / "src" / "diag.cpp",
            ROOT / "runtime" / "src" / "pxi.cpp",
            ROOT / "runtime" / "src" / "trace.cpp",
        )
        for path in checked:
            text = path.read_text(encoding="utf-8")
            for call in re.findall(r"(?:NTR_LOG|log_detail)\([^;]*\);", text, re.S):
                literals = " ".join(re.findall(r'"((?:[^"\\]|\\.)*)"', call))
                # diag.cpp crash/fatal lines are real error handlers, not normal runtime logs.
                if path.name == "diag.cpp" and ("[crash]" in literals or "fatal" in literals.lower()):
                    continue
                self.assertIsNone(FORBIDDEN_LOG_WORDS.search(literals), f"{path.name}: {call}")

        # Check all [host] vsync lines in host.cpp specifically.
        host = (ROOT / "runtime" / "src" / "host.cpp").read_text(encoding="utf-8")
        vsync_logs = [c for c in re.findall(r"NTR_LOG\([^;]*\);", host, re.S) if "[host] vsync" in c]
        self.assertGreaterEqual(len(vsync_logs), 4)
        for call in vsync_logs:
            literals = " ".join(re.findall(r'"((?:[^"\\]|\\.)*)"', call))
            self.assertIsNone(FORBIDDEN_LOG_WORDS.search(literals), f"host.cpp: {call}")


class ShadersCheckTest(unittest.TestCase):
    """R-44: tools/shaders.py --check structural, SMAA LUT, and compiler bytecode verification."""

    def test_cli_check_passes_without_modifying_header(self) -> None:
        header = ROOT / "runtime" / "src" / "shaders_embedded.h"
        before = header.read_bytes()
        proc = subprocess.run(
            [sys.executable, str(ROOT / "tools" / "shaders.py"), "--check"],
            capture_output=True,
            text=True,
            timeout=60,
        )
        self.assertEqual(proc.returncode, 0, proc.stdout + proc.stderr)
        self.assertIn("ok: 6 shader(s)", proc.stdout)
        self.assertIn("2 SMAA LUT(s) verified", proc.stdout)
        self.assertEqual(header.read_bytes(), before)

    def _copy_fixture(self, tmp: Path) -> tuple[Path, Path]:
        sources = tmp / "shaders"
        shutil.copytree(ROOT / "runtime" / "shaders", sources)
        header = tmp / "shaders_embedded.h"
        shutil.copy2(ROOT / "runtime" / "src" / "shaders_embedded.h", header)
        return header, sources

    def test_detects_missing_and_orphan_shaders(self) -> None:
        with tempfile.TemporaryDirectory() as tmp:
            header, sources = self._copy_fixture(Path(tmp))
            text = header.read_text(encoding="utf-8")

            # Missing EmbeddedShader descriptor.
            header.write_text(text.replace("kFxaaShader", "kRemovedFxaa"), encoding="utf-8")
            errs, _ = shaders.check_embedded(header=header, sources=sources, check_compilers=False)
            self.assertTrue(any("missing EmbeddedShader kFxaaShader" in e for e in errs), errs)

            # Orphan extra shader descriptor without .frag.hlsl.
            orphan = (
                "\ninline const unsigned char kBogusSpirv[20] = {\n"
                "    3,2,35,7,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,\n"
                "};\n"
                "inline constexpr EmbeddedShader kBogusShader = "
                "{kBogusSpirv, sizeof kBogusSpirv, nullptr, 0, nullptr, 0};\n"
            )
            header.write_text(text + orphan, encoding="utf-8")
            errs, _ = shaders.check_embedded(header=header, sources=sources, check_compilers=False)
            self.assertTrue(any("orphan EmbeddedShader kBogusShader" in e for e in errs), errs)

    def test_detects_corrupt_magic_size_and_smaa_lut(self) -> None:
        with tempfile.TemporaryDirectory() as tmp:
            header, sources = self._copy_fixture(Path(tmp))
            orig = header.read_text(encoding="utf-8")

            # Corrupt SPIR-V magic header.
            bad_spv = orig.replace("    3,2,35,7,", "    0,0,0,0,", 1)
            header.write_text(bad_spv, encoding="utf-8")
            errs, _ = shaders.check_embedded(header=header, sources=sources, check_compilers=False)
            self.assertTrue(any("invalid SPIR-V magic" in e for e in errs), errs)

            # Corrupt DXBC magic header (68,88,66,67 == "DXBC").
            bad_dxil = orig.replace("    68,88,66,67,", "    68,88,66,0,", 1)
            header.write_text(bad_dxil, encoding="utf-8")
            errs, _ = shaders.check_embedded(header=header, sources=sources, check_compilers=False)
            self.assertTrue(any("invalid DXBC magic" in e for e in errs), errs)

            # Corrupt MSL byte with a NUL terminator.
            m_msl = re.search(r"(inline const unsigned char kRcasMsl\[\d+\] = \{\n    )(\d+)", orig)
            self.assertIsNotNone(m_msl)
            bad_msl = orig[: m_msl.start(2)] + "0" + orig[m_msl.end(2) :]
            header.write_text(bad_msl, encoding="utf-8")
            errs, _ = shaders.check_embedded(header=header, sources=sources, check_compilers=False)
            self.assertTrue(any("kRcasMsl" in e and "NUL" in e for e in errs), errs)

            # Declared vs parsed byte length mismatch.
            bad_len = re.sub(r"kRcasSpirv\[(\d+)\]", lambda m: f"kRcasSpirv[{int(m.group(1)) + 4}]", orig, count=1)
            header.write_text(bad_len, encoding="utf-8")
            errs, _ = shaders.check_embedded(header=header, sources=sources, check_compilers=False)
            self.assertTrue(any("kRcasSpirv: declared" in e for e in errs), errs)

            # Corrupted SMAA LUT byte.
            m_search = re.search(r"(inline const unsigned char kSmaaSearchTex\[1024\] = \{\n    )(\d+)", orig)
            self.assertIsNotNone(m_search)
            flipped = (int(m_search.group(2)) + 1) & 0xFF
            bad_lut = orig[: m_search.start(2)] + str(flipped) + orig[m_search.end(2) :]
            header.write_text(bad_lut, encoding="utf-8")
            errs, _ = shaders.check_embedded(header=header, sources=sources, check_compilers=False)
            self.assertTrue(any("kSmaaSearchTex: embedded bytes do not match" in e for e in errs), errs)

    def test_compiler_bytecode_verification_path(self) -> None:
        """When glslc/dxc/spirv-cross are available, check_embedded verifies outputs against header."""
        with tempfile.TemporaryDirectory() as tmp:
            tmp_path = Path(tmp)
            header, sources = self._copy_fixture(tmp_path)
            arrays, _, _, parse_errs = shaders.parse_embedded_header(header.read_text(encoding="utf-8"))
            self.assertEqual(parse_errs, [])

            # Fake compilers that write exact embedded bytes -> check must pass.
            def fake_spv(src: Path, out: Path, _dxc: str | None) -> None:
                name = shaders.ident(src.name[: -len(shaders.SUFFIX)])
                out.write_bytes(arrays[f"k{name}Spirv"])

            def fake_dxil(src: Path, out: Path, _dxc: str) -> None:
                name = shaders.ident(src.name[: -len(shaders.SUFFIX)])
                out.write_bytes(arrays[f"k{name}Dxil"])

            def fake_msl(spv: Path, out: Path, _sc: str) -> None:
                out.write_bytes(arrays[f"k{spv.stem}Msl"])

            with (
                mock.patch.object(shaders, "find_dxc", return_value="/fake/dxc"),
                mock.patch.object(shaders, "find_spirv_cross", return_value="/fake/spirv-cross"),
                mock.patch.object(shaders.shutil, "which", return_value=None),
                mock.patch.object(shaders, "compile_spirv", side_effect=fake_spv),
                mock.patch.object(shaders, "compile_dxil", side_effect=fake_dxil),
                mock.patch.object(shaders, "compile_msl", side_effect=fake_msl),
            ):
                errs, summary = shaders.check_embedded(header=header, sources=sources, check_compilers=True)
                self.assertEqual(errs, [])
                self.assertEqual(summary["compilers"], ["dxc(spirv)", "dxc(dxil)", "spirv-cross(msl)"])

            # Stale DXIL bytecode -> check must fail with clear out-of-sync error.
            def stale_dxil(src: Path, out: Path, _dxc: str) -> None:
                name = shaders.ident(src.name[: -len(shaders.SUFFIX)])
                data = bytearray(arrays[f"k{name}Dxil"])
                if name == "Rcas":
                    data[-1] ^= 0xFF
                out.write_bytes(bytes(data))

            with (
                mock.patch.object(shaders, "find_dxc", return_value="/fake/dxc"),
                mock.patch.object(shaders, "find_spirv_cross", return_value=None),
                mock.patch.object(shaders.shutil, "which", return_value=None),
                mock.patch.object(shaders, "compile_spirv", side_effect=fake_spv),
                mock.patch.object(shaders, "compile_dxil", side_effect=stale_dxil),
            ):
                errs, _ = shaders.check_embedded(header=header, sources=sources, check_compilers=True)
                self.assertTrue(any("kRcasDxil is out of sync" in e for e in errs), errs)

            # Stale MSL source -> check must fail with clear out-of-sync error.
            def stale_msl(spv: Path, out: Path, _sc: str) -> None:
                data = arrays[f"k{spv.stem}Msl"]
                if spv.stem == "SmaaWeights":
                    data = data + b"\n"
                out.write_bytes(data)

            with (
                mock.patch.object(shaders, "find_dxc", return_value=None),
                mock.patch.object(shaders, "find_spirv_cross", return_value="/fake/spirv-cross"),
                mock.patch.object(shaders.shutil, "which", return_value=None),
                mock.patch.object(shaders, "compile_msl", side_effect=stale_msl),
            ):
                errs, _ = shaders.check_embedded(header=header, sources=sources, check_compilers=True)
                self.assertTrue(any("kSmaaWeightsMsl is out of sync" in e for e in errs), errs)


if __name__ == "__main__":
    unittest.main()
