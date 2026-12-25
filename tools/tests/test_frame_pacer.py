"""How the windowed game paces its frames and shows them with vsync (runtime/src/frame_pacer.h,
roadmap 1.7.c, the judder of a scrolling picture in full screen).

tools/tests/cpp/frame_pacer_test.cpp simulates a display whose true refresh rate differs a
little from the one it reports, frames that take 3 to 12 ms of work, and presents that wait for
the display (vsync, one frame queued), do not (no vsync) or show nothing (a hidden window). It
checks which displays lock (60, 59.94, 120 Hz yes; 75, 144 Hz no), that the old pacing (the DS
clock, 59.83 frames/s, no vsync) repeats or drops hundreds of frames in two minutes on a 60 Hz
display, and that locked to the display none is repeated or dropped whether it reports its
rate exactly or 0.1 % off, at 120 Hz too; that a 30 ms frame is absorbed and a 45 ms one costs
one repeated refresh and one frame caught up unseen, without slowing the game; that a hidden
window or a slow present keeps about the display's rate; and fast forward. Under a second;
needs a C++20 compiler.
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
class FramePacerTest(unittest.TestCase):
    def test_pacer(self):
        with tempfile.TemporaryDirectory() as tmp:
            exe = Path(tmp) / ("frame_pacer_test.exe" if os.name == "nt" else "frame_pacer_test")
            build = subprocess.run(
                [_compiler(), "-std=c++20", "-O2", "-Wall", "-Wextra", "-Werror", "-I", ROOT / "runtime" / "src",
                 ROOT / "tools" / "tests" / "cpp" / "frame_pacer_test.cpp", "-o", exe],
                capture_output=True, text=True)
            self.assertEqual(build.returncode, 0, build.stderr)
            run = subprocess.run([exe], capture_output=True, text=True, timeout=120)
            self.assertEqual(run.returncode, 0, run.stdout + run.stderr)
            self.assertIn("ok", run.stdout)


class FpsCapSettingTest(unittest.TestCase):
    def test_defaults(self):
        text = (ROOT / "runtime" / "src" / "config.cpp").read_text(encoding="utf-8")
        en, fr = text.split("kDefaultConfigFr", 1)
        for lang, body in (("en", en), ("fr", fr)):
            video = body.split("[video]")[1].split("\n[")[0]
            self.assertIn("\nfps_cap = 60\n", video, lang)

    def test_pause_menu(self):
        ui = (ROOT / "runtime" / "ui" / "ui.cpp").read_text(encoding="utf-8")
        # One list for the cap and the pictures in between, which do not go together.
        self.assertIn('store("video", "interpolate_3d", smooth ? "true" : "false");', ui)
        self.assertIn('store("video", "fps_cap", pressed == 3 ? "30" : pressed == 2 ? "unlimited" : "60");', ui)


if __name__ == "__main__":
    unittest.main()
