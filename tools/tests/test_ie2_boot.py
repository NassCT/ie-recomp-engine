"""IE2 boots to its intro video: the OS hooks of config/ie2fr/hle.tsv run, interrupts come
on, and the Mobiclip decoder plays.

Integration test: it runs build/cmake-rel-ie2fr/game/ie2.exe with the game data package
made from the player's own dump (ie2firestorm.pak next to it). Skipped when either is missing
(python tools/extract.py <dump> --game ie2fr, then python tools/build.py --game ie2fr).
"""

import os
import subprocess
import tempfile
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
GAME = ROOT / "build" / "cmake-rel-ie2fr" / "game"
EXE = GAME / ("ie2.exe" if os.name == "nt" else "ie2")


@unittest.skipUnless(EXE.exists() and (GAME / "ie2firestorm.pak").exists(), f"{EXE} or its ie2firestorm.pak missing")
class Ie2BootTest(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        with tempfile.TemporaryDirectory() as tmp:
            # The screenshot comes with a state dump (registers, threads) in the log.
            env = dict(os.environ, NTR_HEADLESS="1", NTR_FAST="1", NTR_MUTE="1", NTR_EXIT_FRAME="600",
                       NTR_LOG_THREAD="1", NTR_SCREENSHOT_FRAMES="120,590",
                       NTR_SCREENSHOT=str(Path(tmp) / "shot-%d.bmp"))
            run = subprocess.run([str(EXE)], capture_output=True, text=True, encoding="utf-8",
                                 errors="replace", env=env, timeout=120, cwd=GAME)
        cls.code, cls.out = run.returncode, run.stdout + run.stderr

    def test_runs_to_the_exit_frame(self):
        self.assertEqual(self.code, 0, self.out[-2000:])

    def test_threads_switch(self):
        # OS_LoadContext (hle os_load_context) starts a new guest thread on its own fiber.
        self.assertIn("[thread] context", self.out, self.out[-2000:])

    def test_interrupts_enabled(self):
        # NitroSDK 5 (OS_GetConsoleType) waits for the ARM7's main memory check at 0x02FFFFFA
        # before the game turns IME on; IE3's SDK did not.
        self.assertIn(" IME 1 ", self.out, self.out[-2000:])

    def test_intro_video_plays(self):
        # Overlay 95 holds the Mobiclip decoder (config/ie2fr/code_blobs.tsv); without its hook
        # the game stops at frame ~320 on an indirect call to 0x0217E4D4.
        overlays = [line for line in self.out.splitlines() if "active overlays:" in line]
        self.assertTrue(overlays and " 95" in overlays[-1], self.out[-2000:])


if __name__ == "__main__":
    unittest.main()
