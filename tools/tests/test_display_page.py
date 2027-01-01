"""The Display page: its preview's logic, the settings taken away and what the page offers.

tools/tests/cpp/display_preview_test.cpp checks the part of the picture the preview shows, where it
starts, when a picture is too heavy for the PC, which 3D sizes a display can show, and that an older
settings file (Soft, Sharp, FXAA, FSR 1) falls back to the nearest choice without a word in the log.
A few seconds; needs a C++20 compiler.
"""
import os
import re
import shutil
import subprocess
import tempfile
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
SRC = ROOT / "runtime" / "src"


def _compiler() -> str | None:
    return next((name for name in ("c++", "g++", "clang++") if shutil.which(name)), None)


@unittest.skipUnless(_compiler(), "no C++ compiler")
class PreviewLogicTest(unittest.TestCase):
    def test_preview_and_old_settings(self):
        with tempfile.TemporaryDirectory() as tmp:
            exe = Path(tmp) / ("display_preview_test.exe" if os.name == "nt" else "display_preview_test")
            build = subprocess.run(
                [_compiler(), "-std=c++20", "-O1", "-Wall", "-Wextra", "-Werror",
                 "-I", ROOT / "runtime" / "include", "-I", SRC,
                 ROOT / "tools" / "tests" / "cpp" / "display_preview_test.cpp",
                 SRC / "config.cpp", SRC / "files.cpp", SRC / "hash.cpp", SRC / "lang.cpp", "-pthread", "-o", exe], capture_output=True, text=True)
            self.assertEqual(build.returncode, 0, build.stderr[:4000])
            run = subprocess.run([exe, tmp], capture_output=True, text=True, timeout=60)
            self.assertEqual(run.returncode, 0, run.stdout + run.stderr)


class DisplayPageTest(unittest.TestCase):
    """What the page writes, read from the sources."""

    def setUp(self):
        self.ui = (ROOT / "runtime" / "ui" / "ui.cpp").read_text(encoding="utf-8")
        self.host = (SRC / "host.cpp").read_text(encoding="utf-8")

    def test_the_choices_left(self):
        self.assertIn('"video", "text_font", {"ds", "modern"}', self.ui)
        # Taken out: our own interface, and what only existed before 0.1.65. The speed test is back since 2027-01-01.
        for gone in ('"upscaler"', '"fxaa"', '"redrawn"', '"original_hd"', '"fsr1"',
                     '"video", "interface"', '"pause_menu"'):
            self.assertNotIn(gone, self.ui)
        self.assertIn('check_choice("post_aa", {"off", "smaa"}', self.host)

    def test_the_choices_are_lists(self):
        # Rows of buttons are for the photo's panel and the online window's own tabs.
        body = re.search(r"int list_row\(.*?\n\}", self.ui, re.S).group(0)
        self.assertIn("list_box(", body)
        for name in ("choice_row", "edges_row", "frame_rate_row"):
            self.assertIn("list_row(", re.search(r"void %s\(.*?\n\}" % name, self.ui, re.S).group(0), name)

    def test_the_small_screen_is_placed_with_the_mouse(self):
        # Owner, 2026-12-23: no setting for its place, size or side; the page says how under Widescreen.
        for gone in ('"pip_spot"', '"pip_size"', '"wide_side"'):
            self.assertNotIn(gone, self.ui)
        body = re.search(r"void screens_rows\(.*?\n\}", self.ui, re.S).group(0)
        self.assertLess(body.index('"video", "widescreen"'), body.index("hold the right click"))
        # What the player chose, by mouse or in an older file, is still read.
        for kept in ("pip_spot", "pip_size", "wide_side"):
            self.assertIn(kept, self.host)

    def test_no_choice_is_left_out(self):
        # Owner, 2026-12-25: well ordered, not removed. The renderer and what draws the 3D fold under ADVANCED.
        for kept in ("post_aa", "smooth_textures", "hd_textures", "filter", "swap_screens"):
            self.assertIn('"video", "%s"' % kept, self.ui)
        body = re.search(r"void advanced_rows\(.*?\n\}", self.ui, re.S).group(0)
        self.assertLess(body.index('fold(L("ADVANCED")'), body.index("std::vector<GraphicsApi>"))

    def test_edge_smoothing(self):
        body = re.search(r"void edges_row\(.*?\n\}", self.ui, re.S).group(0)
        # What the PC cannot do now is left as the player had it.
        self.assertIn('if (gpu_3d) store("video", "supersampling"', body)
        self.assertIn("labels, now, !on_gpu)", body)

    def test_the_preview_stays_out_of_the_way(self):
        body = re.search(r"void preview_panel\(.*?\n\}", self.ui, re.S).group(0)
        self.assertIn("ImGuiItemFlags_NoNav", body)  # the arrows and the D-pad walk the settings only
        for key in ("ImGuiKey_C", "ImGuiKey_GamepadFaceUp"):
            self.assertIn(key, body)


if __name__ == "__main__":
    unittest.main()
