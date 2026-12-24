"""Unit and static-verification tests for DS Wave 8D (roadmap 1.7.c, 1.8.b, T.2):

- R-12: pause/swap screen cache invalidation (swap_screens, apply_video_settings, frame-0 guard).
- R-13: draw_toast() active presentation viewport lookup and right-aligned X clamping.
- R-17: std::floor stylus pixel conversion around zero (no truncation jump).
- R-19: swap_screens() preserves PiP geometry (commits active drag, keeps pip_* settings).
- R-20: draw_dimmed_frame() honours integer_scale and integer-snapped origin.
- R-25: draw_stylus_cursor_in() clips strictly to active touch rect and never paints over PiP.
- R-35: ui.cpp drives edge smoothing and the 3D's renderer from the active renderer (on_sdl_gpu).
- R-38: ui.cpp clamps every wrapped text width to a positive minimum (U(40)).
- DS-D02: host.cpp header comment matches config.cpp default keyboard/gamepad shortcuts.
- I18N-34: tools/embed_font.py scans both mods/*/settings.json and config/*/mods/*/settings.json.
- DS-P03: tools/gen_known_dumps.py --check passes on repo and fails on stale/missing/orphan headers.
- DS-P04: .github/workflows/tests.yml runs --check and Linux ASan/UBSan suites with private guard.
- DS-D01..DS-D04, R-42: documentation alignment across README, DEVELOPMENT, GRAPHICS, PERFORMANCE.
"""

from __future__ import annotations

import contextlib
import io
import json
import os
import re
import shutil
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "tools"))

import embed_font  # noqa: E402
import gen_known_dumps  # noqa: E402


def _compiler() -> str | None:
    for name in ("c++", "g++", "clang++"):
        if shutil.which(name):
            return name
    return None


class HostAndUiPolishTest(unittest.TestCase):
    @classmethod
    def setUpClass(cls) -> None:
        cls.host = (ROOT / "runtime" / "src" / "host.cpp").read_text(encoding="utf-8")
        cls.ui = (ROOT / "runtime" / "ui" / "ui.cpp").read_text(encoding="utf-8")

    def test_r12_swap_and_settings_invalidate_caches(self) -> None:
        m_swap = re.search(r"void swap_screens\(\) \{(.*?)\n\}", self.host, re.S)
        self.assertIsNotNone(m_swap)
        self.assertIn("invalidate_screen_caches();", m_swap.group(1))

        m_apply = re.search(r"void apply_video_settings\(\) \{(.*?)\n\}", self.host, re.S)
        self.assertIsNotNone(m_apply)
        self.assertIn("was_swap != g_video.swap", m_apply.group(1))
        self.assertIn("invalidate_screen_caches();", m_apply.group(1))

        # Invalidated marker 0 must never match frame 0.
        self.assertIn("if (done_frame != 0 && done_frame == g_clock.picture) return true;", self.host)
        self.assertIn("if (g_video.integer_up_frame[place] == 0 || g_video.integer_up_frame[place] != g_clock.picture)",
                      self.host)

    def test_r13_short_messages_are_drawn_by_the_interface(self) -> None:
        """The debug font has no accents: the messages go through the interface's fonts, inside one of its frames
        (a frame of their own would lose the press of a slider of the photo panel)."""
        m = re.search(r"void draw_toast\(\) \{(.*?)\n\}", self.host, re.S)
        self.assertIsNotNone(m)
        self.assertIn("ui::short_message(", m.group(1))
        self.assertNotIn("SDL_RenderDebugText", m.group(1))
        self.assertEqual(len(re.findall(r"^ +draw_toast\(\);\n +ui::end_(?:overlay_)?frame\(", self.host, re.M)),
                         len(re.findall(r"^ +draw_toast\(\);", self.host, re.M)))
        ui = (ROOT / "runtime" / "ui" / "ui.cpp").read_text(encoding="utf-8")
        m = re.search(r"void short_message\(.*?\n\}", ui, re.S)
        self.assertIsNotNone(m)
        self.assertIn("io.DisplaySize.x - (margin + pad) * 2", m.group(0))  # never wider than the window

    @unittest.skipUnless(_compiler(), "no C++ compiler")
    def test_r17_stylus_floor_around_zero(self) -> None:
        self.assertNotIn("int(st.x)", self.host)
        self.assertIn("widescreen_stylus_pixel(st.x,", self.host)
        program = r"""
#include <cstdio>
#include "widescreen.h"
int main() {
    using ntr::widescreen_stylus_pixel;
    if (widescreen_stylus_pixel(-0.01f, -42, 297) != -1) return 1;
    if (widescreen_stylus_pixel(-0.99f, -42, 297) != -1) return 2;
    if (widescreen_stylus_pixel(-1.00f, -42, 297) != -1) return 3;
    if (widescreen_stylus_pixel(-1.01f, -42, 297) != -2) return 4;
    if (widescreen_stylus_pixel(0.00f, -42, 297) != 0) return 5;
    if (widescreen_stylus_pixel(0.99f, -42, 297) != 0) return 6;
    if (widescreen_stylus_pixel(-99.0f, -42, 297) != -42) return 7;
    if (widescreen_stylus_pixel(500.0f, -42, 297) != 297) return 8;
    std::puts("ok");
    return 0;
}
"""
        with tempfile.TemporaryDirectory() as tmp:
            src = Path(tmp) / "stylus_floor.cpp"
            exe = Path(tmp) / ("stylus_floor.exe" if os.name == "nt" else "stylus_floor")
            src.write_text(program, encoding="utf-8")
            build = subprocess.run(
                [_compiler(), "-std=c++20", "-Wall", "-Wextra", "-Werror",
                 "-I", str(ROOT / "runtime" / "src"), str(src), "-o", str(exe)],
                capture_output=True, text=True)
            self.assertEqual(build.returncode, 0, build.stderr)
            run = subprocess.run([str(exe)], capture_output=True, text=True, timeout=30)
            self.assertEqual(run.returncode, 0, run.stdout + run.stderr)

    def test_r19_swap_screens_preserves_pip_geometry(self) -> None:
        m = re.search(r"void swap_screens\(\) \{(.*?)\n\}", self.host, re.S)
        self.assertIsNotNone(m)
        body = m.group(1)
        self.assertIn("finish_overlay_drag();", body)
        self.assertLess(body.index("finish_overlay_drag();"), body.index("g_video.swap = !g_video.swap;"))
        self.assertNotIn("reset_overlay(", body)
        self.assertIn("g_in.touching = false;", body)

    def test_r20_draw_dimmed_frame_respects_integer_scale(self) -> None:
        m = re.search(r"void draw_dimmed_frame\(bool dim\) \{(.*?)\n\}", self.host, re.S)
        self.assertIsNotNone(m)
        body = m.group(1)
        self.assertIn("g_video.integer_scale", body)
        self.assertIn("if (integer && k >= 1.0f) k = std::floor(k);", body)
        self.assertIn("integer ? std::floor((ow - lw * k) * 0.5f)", body)
        self.assertIn("integer ? std::floor((oh - lh * k) * 0.5f)", body)

    def test_r25_stylus_cursor_clipped_to_touch_rect_and_below_top_pip(self) -> None:
        m = re.search(r"void draw_stylus_cursor_in\(SDL_Renderer\* renderer, const SDL_FRect& r\) \{(.*?)\n\}",
                      self.host, re.S)
        self.assertIsNotNone(m)
        body = m.group(1)
        self.assertIn("if (!inside(r, x, y)) return;", body)
        self.assertIn("if (on_small_screen(float(lw), float(lh), x, y)) return;", body)
        self.assertIn("SDL_SetRenderClipRect(renderer, &clip);", body)
        self.assertIn("SDL_SetRenderClipRect(renderer, had_clip ? &prev_clip : nullptr);", body)

        m_layout = re.search(r"void draw_layout\(float ox, float oy, float k, bool with_stylus = false\) \{(.*?)\n\}",
                             self.host, re.S)
        self.assertIsNotNone(m_layout)
        lbody = m_layout.group(1)
        # In overlay mode, big==1 cursor is drawn before the PiP frame/small screen.
        self.assertLess(lbody.index("if (with_stylus && big == 1)"), lbody.index("if (screen_rect(small, r))"))
        self.assertGreater(lbody.index("if (with_stylus && small == 1)"), lbody.index("place(small, small, r);"))

    def test_r35_ui_gpu_controls_follow_active_renderer(self) -> None:
        # Without SDL_GPU (Direct3D 11, OpenGL), what needs it is greyed and says what to choose.
        self.assertIn('bool on_sdl_gpu() { return g_session.options.active_renderer.rfind("SDL_GPU", 0) == 0; }', self.ui)
        m = re.search(r"void picture_rows\([^)]*\) \{(.*?)\n\}", self.ui, re.S)
        self.assertIsNotNone(m)
        body = m.group(1)
        self.assertIn("const bool on_gpu = on_sdl_gpu();", body)
        self.assertIn('{"software", "gpu"}, {L("Processor"), L("Graphics card (test)")}, !on_gpu);', body)
        self.assertIn("edges_row(on_gpu, gpu_3d && !refused, needs);", body)

    def test_r38_ui_wrap_widths_have_positive_floor(self) -> None:
        # Check ask_dialog and sidebar subtitle (previously unclamped) plus note/tip/opt/mods/achievements.
        m_ask = re.search(r"bool ask_dialog\(.*?\n\}", self.ui, re.S)
        self.assertIsNotNone(m_ask)
        self.assertIn("const float wrap = std::max(U(40), ImGui::GetContentRegionAvail().x);", m_ask.group(0))
        self.assertIn("const float sub_w = std::max(U(40), left_w);", self.ui)
        self.assertIn("text_w = std::max(U(40), stacked ? width : width - cw - U(24));", self.ui)
        self.assertIn("const float text_w = std::max(U(40), width - (text_x - p.x) - button_w - U(24));", self.ui)
        self.assertIn("const float text_w = std::max(U(40), width - (text_x - p.x) - when_w);", self.ui)

    def test_ds_d02_host_header_bindings_comment_current(self) -> None:
        header = "\n".join(self.host.splitlines()[:60])
        self.assertIn("W A S D or arrows = D-pad, V = A, C = B,", header)
        self.assertIn("X = X, Z = Y, Q = L, E = R", header)
        self.assertIn("F4 swaps the screens", header)
        self.assertIn("auto A while\n// F is held (F3 toggles it", header)
        self.assertIn("right trigger is fast forward and the left trigger is rewind", header)
        self.assertNotIn("X = A, Z = B, S = X, A = Y", header)
        self.assertNotIn("left trigger auto A", header)


class EmbedFontModSettingsTest(unittest.TestCase):
    def test_i18n34_scans_top_level_mods_and_config_mods(self) -> None:
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            top_mod = root / "mods" / "SampleMod"
            cfg_mod = root / "config" / "demo" / "mods" / "BuiltinMod"
            top_mod.mkdir(parents=True)
            cfg_mod.mkdir(parents=True)
            (top_mod / "settings.json").write_text(json.dumps({
                "settings": [{
                    "id": "opt1",
                    "label": {"ja": "雷門"},
                    "hint": {"ja": "帝国"},
                    "options": [{"id": "a", "label": {"ja": "稲妻"}}],
                }]
            }), encoding="utf-8")
            (cfg_mod / "settings.json").write_text(json.dumps({
                "settings": [{
                    "id": "opt2",
                    "label": {"ja": "吹雪"},
                    "hint": {"ja": "豪炎寺"},
                    "options": [{"id": "b", "label": {"ja": "円堂"}}],
                }]
            }), encoding="utf-8")
            chars = embed_font.japanese_text(root=root)
            for kanji in ("雷", "門", "帝", "国", "稲", "妻", "吹", "雪", "豪", "炎", "寺", "円", "堂"):
                self.assertIn(kanji, chars)


class GenKnownDumpsCheckTest(unittest.TestCase):
    def test_ds_p03_repo_headers_are_in_sync(self) -> None:
        run = subprocess.run(
            [sys.executable, str(ROOT / "tools" / "gen_known_dumps.py"), "--check"],
            capture_output=True, text=True, check=False,
        )
        self.assertEqual(run.returncode, 0, run.stdout + run.stderr)
        self.assertIn("ok:", run.stdout)

    def test_ds_p03_detects_stale_missing_and_orphan_headers(self) -> None:
        sample_dumps = {
            "game_code": "DEMO",
            "title": "Demo Game",
            "canonical": "retail",
            "dumps": [{
                "sha1": "0" * 40,
                "variant": "retail",
                "region": "EUR",
                "languages": ["en"],
            }],
        }
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            (root / "config" / "demo").mkdir(parents=True)
            (root / "runtime" / "src").mkdir(parents=True)
            (root / "config" / "demo" / "dumps.json").write_text(json.dumps(sample_dumps), encoding="utf-8")

            def run_tool(argv: list[str]) -> tuple[int, str, str]:
                out_buf, err_buf = io.StringIO(), io.StringIO()
                with contextlib.redirect_stdout(out_buf), contextlib.redirect_stderr(err_buf):
                    rc = gen_known_dumps.main(argv, root=root)
                return rc, out_buf.getvalue(), err_buf.getvalue()

            # 1. Missing header -> non-zero
            rc, _, err = run_tool(["--check"])
            self.assertEqual(rc, 1)
            self.assertIn("missing header", err)

            # 2. Generate header -> passes
            self.assertEqual(run_tool(["--game", "demo"])[0], 0)
            self.assertEqual(run_tool(["--check"])[0], 0)
            self.assertEqual(run_tool(["--check", "--game", "demo"])[0], 0)

            # 3. Stale header -> non-zero
            hdr = gen_known_dumps.header_path("demo", root)
            hdr.write_text(hdr.read_text(encoding="utf-8") + "// stale\n", encoding="utf-8")
            rc, _, err = run_tool(["--check"])
            self.assertEqual(rc, 1)
            self.assertIn("out of date", err)
            self.assertEqual(run_tool(["--check", "--game", "demo"])[0], 1)

            # 4. Restore valid header, add orphan header -> non-zero on full --check
            self.assertEqual(run_tool(["--game", "demo"])[0], 0)
            (root / "runtime" / "src" / "known_dumps_orphan.h").write_text("// orphan\n", encoding="utf-8")
            rc, _, err = run_tool(["--check"])
            self.assertEqual(rc, 1)
            self.assertIn("no matching config/orphan/dumps.json", err)
            self.assertEqual(run_tool(["--check", "--game", "demo"])[0], 0)


class CiAndDocsAlignmentTest(unittest.TestCase):
    def test_ds_p03_p04_tests_workflow_checks_and_private_guard(self) -> None:
        wf = (ROOT / ".github" / "workflows" / "tests.yml").read_text(encoding="utf-8")
        guard = "if: ${{ !github.event.repository.private || github.event_name == 'workflow_dispatch' }}"
        self.assertEqual(wf.count(guard), 2, "every job in tests.yml must keep the private-repo manual guard")
        self.assertIn("tools/gen_known_dumps.py --check", wf)
        self.assertIn("asan-ubsan:", wf)
        self.assertIn("tests.test_runtime_safety", wf)
        self.assertIn("tests.test_shutdown_signals", wf)
        self.assertIn("tests.test_cpp_units", wf)

    def test_ds_d01_savestate_slot_count_aligned(self) -> None:
        rt_h = (ROOT / "runtime" / "src" / "runtime.h").read_text(encoding="utf-8")
        m = re.search(r"constexpr int kStateSlots\s*=\s*(\d+);", rt_h)
        self.assertIsNotNone(m)
        slots = m.group(1)
        self.assertEqual(slots, "6")

        cfg = (ROOT / "runtime" / "src" / "config.cpp").read_text(encoding="utf-8")
        self.assertIn(f"1 to {slots}", cfg)
        self.assertIn(f"de 1 à {slots}", cfg)

        readme = (ROOT / "README.md").read_text(encoding="utf-8")
        self.assertIn(f"{slots} savestates", readme)

        dev = (ROOT / "docs" / "development" / "DEVELOPMENT.md").read_text(encoding="utf-8")
        self.assertIn(f"**Savestates:** {slots} slots (`kStateSlots = {slots}`)", dev)

        changelog = (ROOT / "CHANGELOG.md").read_text(encoding="utf-8")
        unreleased = changelog.split("## [0.1.62]")[0]
        self.assertNotIn("emplacements 1 à 9", unreleased)

    def test_ds_d03_d04_r42_docs_cover_current_features(self) -> None:
        readme = (ROOT / "README.md").read_text(encoding="utf-8")
        dev = (ROOT / "docs" / "development" / "DEVELOPMENT.md").read_text(encoding="utf-8")
        graphics = (ROOT / "docs" / "graphics" / "GRAPHICS.md").read_text(encoding="utf-8")
        perf = (ROOT / "docs" / "graphics" / "PERFORMANCE.md").read_text(encoding="utf-8")

        for token in ("16:10", "TexteHD-en", "16-row", "NTR_3D_THREADS", "--benchmark"):
            self.assertIn(token, readme, f"README.md missing {token}")
        for token in ("phone_screens", "ui_language", "TexteHD-en", "gen_known_dumps.py --check",
                      "16-row", "NTR_3D_THREADS", "--benchmark", "NTR_BENCHMARK"):
            self.assertIn(token, dev, f"DEVELOPMENT.md missing {token}")
        for token in ("16-row", "NTR_3D_THREADS", "phone_screens = auto"):
            self.assertIn(token, graphics, f"GRAPHICS.md missing {token}")
        for token in ("16-row", "NTR_3D_THREADS", "--benchmark", "NTR_BENCHMARK"):
            self.assertIn(token, perf, f"PERFORMANCE.md missing {token}")

    def test_no_array_chosen_then_indexed(self):
        """GCC 13 miscompiles « (a ? x : b ? y : z)[i] » on local arrays (the help's twelve equal names)."""
        chosen = re.compile(r"\([^()?]*\?[^()?:]*:[^()?]*\?[^()]*\)\[")
        for folder in ("runtime/ui", "runtime/src", "runtime/include"):
            for path in sorted((ROOT / folder).rglob("*")):
                if path.suffix not in (".h", ".cpp") or "third_party" in path.parts:
                    continue
                for number, line in enumerate(path.read_text(encoding="utf-8").splitlines(), 1):
                    code = line.split("//")[0]
                    self.assertIsNone(chosen.search(code), f"{path.relative_to(ROOT)}:{number}: choose a pointer first")


if __name__ == "__main__":
    unittest.main()
