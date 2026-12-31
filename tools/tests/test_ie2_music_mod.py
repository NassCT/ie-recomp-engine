"""A music mod in the game (roadmap 1.6.b, docs/modding/MODS.md "Music").

The test makes a mod whose music/M206.wav and music/TITLE.wav are a test signal of its own
(440 Hz on the left, 660 Hz on the right: no game audio), and plays the start of a new game (the
route of test_ie2_newgame.py) to the opening scene. The title theme (stream TITLE.SAD) plays from
frame ~3034 (50.7 s) until A on "Nouvelle partie", when the game fades it out and stops it
(52.3 s); the game starts its track M206 at frame ~7300.
It checks the log ("[music] m206: the mod's track starts"), and that once the scene's music
plays, the recording holds the test signal all along, alone at times: the sound driver mutes
the game's track, and only the scene's sound effects come on top of it. Skipped without build/cmake-rel-ie2fr/game/ie2(.exe) and its
ie2firestorm.pak. About a minute and a half: 9 000 frames.
"""
import array
import cmath
import math
import os
import struct
import subprocess
import sys
import tempfile
import unittest
import wave
from pathlib import Path

from .test_ie2_newgame import EXE, GAME, route

EXIT_FRAME = 9000
RATE = 44100


def make_test_wav(path: Path, seconds: int) -> None:
    """A stereo 16-bit WAV: 440 Hz left, 660 Hz right, at 0.3 of full scale, looping on its
    second half (a "smpl" chunk)."""
    frames = RATE * seconds
    pcm = bytearray()
    for i in range(frames):
        t = i / RATE
        pcm += struct.pack("<hh", round(0.3 * 32767 * math.sin(2 * math.pi * 440 * t)),
                           round(0.3 * 32767 * math.sin(2 * math.pi * 660 * t)))
    fmt = struct.pack("<HHIIHH", 1, 2, RATE, RATE * 4, 4, 16)
    smpl = struct.pack("<9I", 0, 0, 0, 0, 0, 0, 0, 1, 0) + struct.pack("<6I", 0, 0, frames // 2, frames - 1, 0, 0)
    body = (b"WAVE" + b"fmt " + struct.pack("<I", len(fmt)) + fmt + b"smpl" + struct.pack("<I", len(smpl)) + smpl
            + b"data" + struct.pack("<I", len(pcm)) + bytes(pcm))
    path.write_bytes(b"RIFF" + struct.pack("<I", len(body)) + body)


def tone_share(samples: array.array, channel: int, start: int, count: int, rate: int, freq: float) -> float:
    """The share of a channel's energy at `freq` (Goertzel over a Hann window), 0 to 1."""
    part = [samples[(start + i) * 2 + channel] * (0.5 - 0.5 * math.cos(2 * math.pi * i / count)) for i in range(count)]
    total = sum(x * x for x in part) * count / 3  # what a pure tone at `freq` would give
    if total == 0:
        return 0.0
    w = cmath.exp(-2j * math.pi * freq / rate)
    acc, z = 0j, 1 + 0j
    for x in part:
        acc += x * z
        z *= w
    return min(1.0, abs(acc) ** 2 / total)


@unittest.skipUnless(EXE.exists() and (GAME / "ie2firestorm.pak").exists(), f"{EXE} or its ie2firestorm.pak missing")
class Ie2MusicModTest(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.tmp = tempfile.TemporaryDirectory()
        data = Path(cls.tmp.name)
        mod = data / "mods" / "TestMusic"
        (mod / "music").mkdir(parents=True)
        (mod / "mod.ini").write_text("[mod]\nname = Test music\nversion = 1\n", encoding="utf-8")
        make_test_wav(mod / "music" / "M206.wav", 6)
        make_test_wav(mod / "music" / "TITLE.wav", 6)
        env = dict(os.environ, NTR_HEADLESS="1", NTR_FAST="1", NTR_EXIT_FRAME=str(EXIT_FRAME), NTR_INPUT=route(),
                   NTR_DATA_DIR=str(data), NTR_SAVE=str(data / "t.sav"), NTR_MODS="TestMusic",
                   NTR_LOG_MUSIC="1", NTR_WAV=str(data / "sound.wav"))
        env.pop("NTR_MUTE", None)
        run = subprocess.run([str(EXE)], capture_output=True, text=True, encoding="utf-8", errors="replace",
                             env=env, timeout=900, cwd=GAME)
        cls.code, cls.out = run.returncode, run.stdout + run.stderr
        with wave.open(str(data / "sound.wav")) as w:
            cls.rate = w.getframerate()
            cls.samples = array.array("h", w.readframes(w.getnframes()))
        if sys.byteorder == "big":
            cls.samples.byteswap()

    @classmethod
    def tearDownClass(cls):
        cls.tmp.cleanup()

    def test_log(self):
        self.assertEqual(self.code, 0, self.out[-2000:])
        self.assertIn("[mods] TestMusic: 2 music tracks", self.out)
        self.assertIn("[music] title: stream, replaced by a mod", self.out)
        self.assertIn("[music] title: the mod's track starts", self.out)
        self.assertIn("[music] op00: stream\n", self.out)
        self.assertIn("[music] m206: music track, replaced by a mod", self.out)
        self.assertIn("[music] m206: the mod's track starts", self.out)

    def test_title_stream(self):
        # The track loads in the background while the game runs flat out: the faster the machine, the later it starts
        # (from 50.8 s), and it always fades out from 51.8 s. The best fifth of a second between the two is the track's.
        count = self.rate // 5
        for channel, tone in ((0, 440), (1, 660)):
            best = max(tone_share(self.samples, channel, self.rate * s // 20, count, self.rate, tone) for s in range(1016, 1034))
            self.assertGreater(best, 0.98)
        # stopped with the game's stream: not in the menu that follows
        later = [tone_share(self.samples, 0, s * self.rate, self.rate // 2, self.rate, 440) for s in range(54, 70, 3)]
        self.assertLess(max(later), 0.05, later)

    def test_the_mod_plays_instead_of_the_game(self):
        # from 2 s after the track starts (frame ~7300, 122 s) to the end of the run (150 s)
        count = self.rate // 2
        shares = []
        for second in range(126, 148, 2):
            start = second * self.rate
            shares.append((tone_share(self.samples, 0, start, count, self.rate, 440),
                           tone_share(self.samples, 1, start, count, self.rate, 660)))
        # The scene's sound effects and streamed sound come on top of it now and then; the
        # game's track would be there all the time: some windows must be the signal alone.
        pure = [s for s in shares if s[0] > 0.98 and s[1] > 0.98]
        self.assertGreaterEqual(len(pure), 3, shares)
        heard = [s for s in shares if s[0] > 0.2 and s[1] > 0.2]
        self.assertEqual(len(heard), len(shares), shares)

if __name__ == "__main__":
    unittest.main()
