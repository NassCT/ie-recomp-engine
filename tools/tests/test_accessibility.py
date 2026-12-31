"""Accessibility settings (roadmap 2.5, idea 4 of docs/IDEES.md): colour-vision filters
(daltonization), flash limiter, size and contrast of the pause menu, presses instead of held keys.

tools/tests/cpp/accessibility_test.cpp checks runtime/src/accessibility.h alone: every correction
matrix keeps greys and alpha, strength 0 and off are the identity, the colour pairs each colour
vision mixes up end up further apart (as that vision sees them), a white flash rises at most one
step per frame while a slow fade and a lasting bright screen are left alone. Under a second;
needs a C++20 compiler. The other tests read the sources: defaults off in both .ini texts, the
pause menu's rows, the host's hooks.
"""
import os
import shutil
import subprocess
import tempfile
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]


def _compiler() -> str | None:
    for name in ("c++", "g++", "clang++"):
        if shutil.which(name):
            return name
    return None


@unittest.skipUnless(_compiler(), "no C++ compiler")
class AccessibilityUnitTest(unittest.TestCase):
    def test_filters(self):
        with tempfile.TemporaryDirectory() as tmp:
            exe = Path(tmp) / ("accessibility_test.exe" if os.name == "nt" else "accessibility_test")
            build = subprocess.run(
                [_compiler(), "-std=c++20", "-O2", "-Wall", "-Wextra", "-Werror", "-I", ROOT / "runtime" / "src",
                 ROOT / "tools" / "tests" / "cpp" / "accessibility_test.cpp", "-o", exe],
                capture_output=True, text=True)
            self.assertEqual(build.returncode, 0, build.stderr)
            run = subprocess.run([exe], capture_output=True, text=True, timeout=120)
            self.assertEqual(run.returncode, 0, run.stdout + run.stderr)
            self.assertIn("ok", run.stdout)


class AccessibilitySettingsTest(unittest.TestCase):
    def test_defaults_off(self):
        text = (ROOT / "runtime" / "src" / "config.cpp").read_text(encoding="utf-8")
        en, fr = text.split("kDefaultConfigFr", 1)
        for lang, body in (("en", en), ("fr", fr)):
            section = body.split("[accessibility]")[1].split("\n[")[0]
            for line in ("color_filter = off", "color_strength = 100", "ui_scale = 100", "high_contrast = false",
                         "reduce_flashes = false", "hold_toggles = false", "match_markers = false"):
                self.assertIn("\n" + line + "\n", section, f"{lang}: {line}")

    def test_pause_menu(self):
        ui = (ROOT / "runtime" / "ui" / "ui.cpp").read_text(encoding="utf-8")
        self.assertIn('section(L("COLOURS AND FLASHES"))', ui)
        for key in ("color_filter", "color_strength", "ui_scale", "high_contrast", "reduce_flashes", "hold_toggles", "match_markers"):
            self.assertIn(f'"accessibility", "{key}"', ui)
        # The notices follow the chosen size too.
        self.assertNotIn("g_u = std::clamp(io.DisplaySize.y / 520, 0.6f, 3.0f);", ui)

    def test_host_hooks(self):
        host = (ROOT / "runtime" / "src" / "host.cpp").read_text(encoding="utf-8")
        self.assertIn("g_a11y.process(i, pixels[i]", host)
        self.assertIn("read_accessibility_settings();", host)
        self.assertIn("ui::set_accessibility(", host)
        self.assertIn("if (g_in.hold_toggles)", host)
        self.assertIn('cfg.get_bool("accessibility","match_markers")', host)
        self.assertIn("marker_trials && *marker_trials=='1'", host)
        self.assertEqual(host.count("g_video.distinct_match_markers && !online_rules()"), 2)



if __name__ == "__main__":
    unittest.main()
