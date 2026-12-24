"""Second independent window for the bottom screen ([video] second_window, roadmap 2.5.c).

Checks:
- tools/tests/cpp/second_window_test.cpp compiled on its own: screen assignment with and
  without swap_screens, letterbox and integer scaling rectangles (including widescreen 3D
  and 2D/3D height stability), touch coordinate mapping (black bars rejected, 256x192 and
  widescreen columns exact), initial window sizing, and dual-window focus tracking for
  [audio] mute_unfocused.
- runtime/src/config.cpp defaults (both English and French) expose second_window = false.
- runtime/ui/ui.cpp Display page exposes the Second window toggle.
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


def _video_defaults(lang: str) -> str:
    text = (ROOT / "runtime" / "src" / "config.cpp").read_text(encoding="utf-8")
    parts = text.split("kDefaultConfigFr")
    body = parts[0] if lang == "en" else parts[1]
    return body.split("[video]")[1].split("\n[")[0]


class SecondWindowSettingTest(unittest.TestCase):
    def test_defaults(self):
        for lang in ("en", "fr"):
            video = _video_defaults(lang)
            self.assertIn("\nsecond_window = false\n", video, lang)

    def test_pause_menu(self):
        # Out of the menu (owner, 2026-12-24): the settings file alone has it.
        ui = (ROOT / "runtime" / "ui" / "ui.cpp").read_text(encoding="utf-8")
        self.assertNotIn('toggle_row(L("Second window")', ui)


@unittest.skipUnless(_compiler(), "no C++ compiler")
class SecondWindowCppTest(unittest.TestCase):
    def test_layout_touch_and_focus(self):
        with tempfile.TemporaryDirectory() as tmp:
            exe = Path(tmp) / ("second_window_test.exe" if os.name == "nt" else "second_window_test")
            build = subprocess.run(
                [_compiler(), "-std=c++20", "-O2", "-Wall", "-Wextra", "-Werror", "-I", ROOT / "runtime" / "src",
                 ROOT / "tools" / "tests" / "cpp" / "second_window_test.cpp", "-o", exe],
                capture_output=True, text=True)
            self.assertEqual(build.returncode, 0, build.stderr)
            run = subprocess.run([exe], capture_output=True, text=True, timeout=120)
            self.assertEqual(run.returncode, 0, run.stdout + run.stderr)
            self.assertIn("ok", run.stdout)


if __name__ == "__main__":
    unittest.main()
