"""Light frames (roadmap 1.8.b): when the 3D resolution is too high for the processor, the window
runs some frames without showing them (frame_pacer.h), and those frames draw the 3D at native
size and build no enlarged picture (host_light_frame). The game must not notice: it reads the
same native 3D picture at any size.

Two runs to the title screen without a window, the 3D at 4x: one plain, one with every frame
from 1000 to 2980 light (NTR_LIGHT_FRAMES, as a window catching up would make them). A light
frame's picture is at native size; the first full frame after them is the same picture as
in the plain run, enlarged as before. Integration test, like test_ie2_fast_forward.py: skipped
without build/cmake-rel-ie2fr/game/ie2(.exe) and its ie2firestorm.pak.
"""
import os
import subprocess
import tempfile
import unittest
from pathlib import Path

from .test_ie2_newgame import EXE, GAME, TITLE_FRAME, read_bmp

LIGHT = (1000, TITLE_FRAME - 10)
# The two frames right after the light ones: the game draws its 3D at 30 frames/s, so one of them
# draws no new 3D frame and shows the one the last light frame drew at native size.
AFTER = (LIGHT[1] + 1, LIGHT[1] + 2)
SHOTS = (TITLE_FRAME - 20, *AFTER, TITLE_FRAME)


@unittest.skipUnless(EXE.exists() and (GAME / "ie2firestorm.pak").exists(), f"{EXE} or its ie2firestorm.pak missing")
class Ie2LightFramesTest(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.tmp = tempfile.TemporaryDirectory()
        cls.runs = {name: cls.play(name, extra) for name, extra in
                    (("plain", {}), ("light", {"NTR_LIGHT_FRAMES": f"{LIGHT[0]}-{LIGHT[1]}"}))}

    @classmethod
    def play(cls, name, extra):
        tmp = Path(cls.tmp.name)
        env = {k: v for k, v in os.environ.items() if not k.startswith("NTR_")}
        env.update(NTR_HEADLESS="1", NTR_MUTE="1", NTR_3D_SCALE="4", NTR_MODS="", NTR_RTC="2026-01-01 12:00:00",
                   NTR_EXIT_FRAME=str(SHOTS[-1]), NTR_SCREENSHOT_FRAMES=",".join(map(str, SHOTS)),
                   NTR_SCREENSHOT=str(tmp / f"{name}-%d.bmp"), NTR_SAVE=str(tmp / f"{name}.sav"),
                   NTR_DATA_DIR=str(tmp), **extra)
        run = subprocess.run([str(EXE)], capture_output=True, text=True, encoding="utf-8", errors="replace",
                             env=env, timeout=600, cwd=GAME)
        shots = {f: read_bmp(tmp / f"{name}-{f}.bmp") for f in SHOTS if (tmp / f"{name}-{f}.bmp").exists()}
        return run.returncode, run.stdout + run.stderr, shots

    @classmethod
    def tearDownClass(cls):
        cls.tmp.cleanup()

    def test_both_end(self):
        for name, (code, out, shots) in self.runs.items():
            self.assertEqual(code, 0, f"{name}: {out[-2000:]}")
            self.assertEqual(sorted(shots), list(SHOTS), name)

    def test_light_frame_is_native(self):
        plain, light = self.runs["plain"][2][SHOTS[0]], self.runs["light"][2][SHOTS[0]]
        self.assertGreater(plain[0], 256, "the title screen has no enlarged 3D: nothing to compare")
        self.assertEqual(light[0], 256, "a light frame's picture is at native size")

    def test_shown_right_after_light_frames(self):
        # Shown without a new 3D frame, the last light frame's 3D is drawn again enlarged: the
        # picture no longer blinks between native and enlarged 3D (it "trembled").
        for frame in AFTER:
            plain, light = self.runs["plain"][2][frame], self.runs["light"][2][frame]
            self.assertEqual(plain[:2], light[:2], f"frame {frame}: enlarged as without light frames")

    def test_same_game_after(self):
        plain, light = self.runs["plain"][2][SHOTS[-1]], self.runs["light"][2][SHOTS[-1]]
        self.assertEqual(plain[:2], light[:2], "the full frame after light ones is enlarged as before")
        self.assertTrue(plain[2] == light[2], "light frames changed what the game does")


if __name__ == "__main__":
    unittest.main()
