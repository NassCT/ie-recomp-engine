"""IE2's sound, recorded to a WAV file (roadmap 1.6.a, 1.6.c).

The sound driver of the port (runtime/src/arm7_sound.cpp, the ARM7 in HLE) was written for
IE3. IE2 uses an older NitroSDK; this test checks that its sound comes out:
  0-2 s      silence while the game starts
  5-39 s     the intro video and its sound
  2400       A skips the rest of the video: the title screen and its music (from ~50 s)
The levels were measured on 2026-12-09, with the DS mixer's levels: about 3 800 to 6 800 (RMS,
16-bit) during the video, about 2 500 on the title screen, no clipped sample, and two runs give
the same file. The output rate is the DS mixer's, 32728 Hz.
Integration test, like test_ie2_newgame.py: skipped without build/cmake-rel-ie2fr/game/ie2(.exe)
and its ie2firestorm.pak. About 15 seconds: 3 600 frames.
"""
import array
import math
import os
import subprocess
import sys
import tempfile
import unittest
import wave
from pathlib import Path

from .test_ie2_newgame import EXE, GAME

EXIT_FRAME = 3600


@unittest.skipUnless(EXE.exists() and (GAME / "ie2firestorm.pak").exists(), f"{EXE} or its ie2firestorm.pak missing")
class Ie2SoundTest(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.tmp = tempfile.TemporaryDirectory()
        tmp = Path(cls.tmp.name)
        env = dict(os.environ, NTR_HEADLESS="1", NTR_FAST="1", NTR_EXIT_FRAME=str(EXIT_FRAME),
                   NTR_INPUT="2400-2410:A", NTR_WAV=str(tmp / "sound.wav"), NTR_SAVE=str(tmp / "test.sav"))
        env.pop("NTR_MUTE", None)
        run = subprocess.run([str(EXE)], capture_output=True, text=True, encoding="utf-8",
                             errors="replace", env=env, timeout=600, cwd=GAME)
        cls.code, cls.out = run.returncode, run.stdout + run.stderr
        with wave.open(str(tmp / "sound.wav")) as w:
            cls.channels, cls.width, cls.rate = w.getnchannels(), w.getsampwidth(), w.getframerate()
            cls.samples = array.array("h", w.readframes(w.getnframes()))
        if sys.byteorder == "big":
            cls.samples.byteswap()

    @classmethod
    def tearDownClass(cls):
        cls.tmp.cleanup()

    def level(self, second: int) -> float:
        """RMS of both channels over one second."""
        part = self.samples[second * self.rate * 2:(second + 1) * self.rate * 2]
        return math.sqrt(sum(s * s for s in part) / max(len(part), 1))

    def test_ends_without_unhandled_code(self):
        self.assertEqual(self.code, 0, self.out[-2000:])
        self.assertNotIn("unhandled at", self.out)
        self.assertNotIn("is not implemented", self.out)  # a sound command the driver lacks

    def test_format(self):
        self.assertEqual((self.channels, self.width), (2, 2))
        self.assertGreater(len(self.samples) / 2 / self.rate, EXIT_FRAME / 60 - 1)

    def test_silence_then_the_intro_video(self):
        self.assertLess(self.level(0), 50)
        quiet = [s for s in range(5, 40) if self.level(s) < 500]
        self.assertEqual(quiet, [], "seconds of the intro video without sound")

    def test_title_screen_music(self):
        quiet = [s for s in range(52, 59) if self.level(s) < 300]
        self.assertEqual(quiet, [], "seconds of the title screen without music")

    def test_not_noise(self):
        clipped = sum(1 for s in self.samples if s in (-32768, 32767))
        self.assertLess(clipped, len(self.samples) // 1000)
        # Music is the same on both channels, give or take the panning: noise is not.
        left, right = self.samples[0::2], self.samples[1::2]
        start, end = 5 * self.rate, 40 * self.rate
        l, r = left[start:end], right[start:end]
        ml, mr = sum(l) / len(l), sum(r) / len(r)
        cov = sum((a - ml) * (b - mr) for a, b in zip(l, r))
        var = math.sqrt(sum((a - ml) ** 2 for a in l) * sum((b - mr) ** 2 for b in r))
        self.assertGreater(cov / var, 0.3)


if __name__ == "__main__":
    unittest.main()
