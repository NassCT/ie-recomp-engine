"""The warning when the PC does not keep up with the 3D resolution, in IE2 (runtime/src/perf_warning.h,
roadmap 1.8.b; the detection alone: test_perf_warning.py).

NTR_SLOW_NOTICE shows the notice at ×6 at a frame; the pause menu then opens on the question (×4
offered), drawn over the game (SDL's offscreen video driver). Then, in a window on Xvfb with
xdotool's keys, "Switch to ×4" writes resolution_3d = 4 in the settings file and logs the answer.
Integration test: skipped without build/cmake-rel-ie2fr/game/ie2(.exe) and its ie2firestorm.pak
(Xvfb and xdotool for the second part). About 70 seconds.
"""
import os
import subprocess
import tempfile
import unittest
from pathlib import Path

from .test_ie2_mouse import WINDOW_TOOLS, play_in_window
from .test_ie2_newgame import EXE, GAME


@unittest.skipUnless(EXE.exists() and (GAME / "ie2firestorm.pak").exists(), f"{EXE} or its ie2firestorm.pak missing")
class SlowWarningGameTest(unittest.TestCase):
    """The notice and the menu's question in the game (NTR_SLOW_NOTICE forces the notice)."""

    def setUp(self):
        self.exe, self.game = EXE, GAME

    def test_menu_asks(self):
        with tempfile.TemporaryDirectory() as tmp:
            tmp = Path(tmp)
            ini = tmp / "test.ini"
            ini.write_text("[video]\nresolution_3d = 6\n", encoding="utf-8")
            out = tmp / "menu.png"
            env = dict(os.environ, SDL_VIDEO_DRIVER="offscreen", NTR_FAST="1", NTR_MUTE="1", NTR_DATA_DIR=str(tmp),
                       NTR_CONFIG=str(ini), NTR_SAVE=str(tmp / "t.sav"), NTR_SLOW_NOTICE="300",
                       NTR_MENU_SHOT=f"500:{out}")
            env.pop("NTR_3D_SCALE", None)
            run = subprocess.run([str(self.exe)], capture_output=True, text=True, env=env, timeout=300, cwd=self.game)
            self.assertIn("[perf] NTR_SLOW_NOTICE", run.stdout + run.stderr)
            self.assertTrue(out.exists() and out.read_bytes().startswith(b"\x89PNG"))

    def test_switch_in_a_window(self):
        if not WINDOW_TOOLS:
            self.skipTest("needs Linux, Xvfb and xdotool")
        with tempfile.TemporaryDirectory() as tmp:
            tmp = Path(tmp)
            press = lambda key: ["keydown", key, "sleep", "0.15", "keyup", key, "sleep", "1.5"]
            # Esc opens the menu on the question; Right shows the focus on its default button,
            # "Switch to ×4"; Enter takes it; Esc resumes.
            actions = [(600, lambda w: ["windowfocus", "--sync", w, *press("Escape"), *press("Right"),
                                        *press("Return"), *press("Escape")])]
            log = []
            code, done, _ = play_in_window(tmp, "", actions, settings="resolution_3d = 6\n",
                                           extra_env={"NTR_SLOW_NOTICE": "400", "NTR_3D_SCALE": ""}, log=log)
            text = "".join(log)
            self.assertEqual(code, 0, text[-2000:])
            self.assertEqual(len(done), 1)
            self.assertIn("[perf] the player switched the 3D resolution from x6 to x4", text)
            self.assertIn("resolution_3d = 4", (tmp / "window.ini").read_text(encoding="utf-8"))


if __name__ == "__main__":
    unittest.main()
