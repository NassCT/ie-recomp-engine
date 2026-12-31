"""The automatic 3D resolution in the game ([video] resolution_3d = auto, runtime/src/res_auto.h,
roadmap 1.8.b).

In a window (SDL's offscreen driver, real-time pacing), every frame slowed by 30 ms (NTR_STALL,
as an overloaded processor): Auto starts at x2 and steps down to x1 once the 3D is drawn, and
says so in the log. Without a window, a settings file with auto is read without a warning and
stays at x2 (nothing is measured). Integration test, like test_widescreen.py: skipped without
build/cmake-rel-ie2fr/game/ie2(.exe) and its ie2firestorm.pak.
"""
import os
import re
import subprocess
import tempfile
import unittest
from pathlib import Path

from .test_ie2_newgame import EXE, GAME

CHANGE = re.compile(r"\[video\] 3D resolution \(auto\): x(\d+) -> x(\d+)")


def run(extra: dict, window: bool) -> str:
    with tempfile.TemporaryDirectory() as tmp:
        cfg = Path(tmp) / "test.ini"
        cfg.write_text("[video]\nfullscreen = false\nresolution_3d = auto\ndefaults_from = 2\n", encoding="utf-8")
        env = {k: v for k, v in os.environ.items() if not k.startswith("NTR_")}
        env.update(NTR_MUTE="1", NTR_MODS="", NTR_CONFIG=str(cfg), NTR_DATA_DIR=tmp,
                   NTR_SAVE=str(Path(tmp) / "test.sav"), NTR_LOG_FILE="", **extra)
        if window:
            env.update(SDL_VIDEO_DRIVER="offscreen", SDL_AUDIO_DRIVER="dummy")
        else:
            env["NTR_HEADLESS"] = "1"
        out = subprocess.run([str(EXE)], cwd=GAME, env=env, capture_output=True, text=True, encoding="utf-8",
                             errors="replace", timeout=600)
        return out.stdout + out.stderr


@unittest.skipUnless(EXE.exists() and (GAME / "ie2firestorm.pak").exists(), f"{EXE} or its ie2firestorm.pak missing")
class Ie2AutoResolutionTest(unittest.TestCase):
    def test_overloaded_window_steps_down(self):
        log = run({"NTR_EXIT_FRAME": "700", "NTR_STALL": "1-100000/1:30"}, window=True)
        self.assertIn("[video] 3D resolution: auto, from x2", log, log[-2000:])
        changes = CHANGE.findall(log)
        self.assertEqual(changes, [("2", "1")], log[-2000:])

    def test_headless_reads_auto(self):
        log = run({"NTR_EXIT_FRAME": "60", "NTR_FAST": "1"}, window=False)
        self.assertIn("[video] 3D resolution: auto, from x2", log, log[-2000:])
        self.assertNotIn("resolution_3d", log)  # no warning about the value
        self.assertFalse(CHANGE.findall(log))


if __name__ == "__main__":
    unittest.main()
