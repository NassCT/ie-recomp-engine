"""The ARM7 sound driver's mixer (runtime/src/arm7_sound.cpp) against the DS hardware (roadmap 1.6.b).

tools/tests/cpp/sound_test.cpp compiles arm7_sound.cpp on its own, with a fake main RAM, sends it
SND command lists as the ARM9 does and checks the samples that come out, against GBATEK's "DS
Sound": one mixed sample per 1024 bus cycles (a stream at timer 0x200, as IE2's, comes out
unchanged, each sample once), the start delays (PCM 3 samples, ADPCM 11, PSG 1), volume, divider,
panning and master volume as N/128 with 127 counting as 128, clipping, PSG duty cycles (LOW
first, duty 7 silent), the noise LFSR, IMA-ADPCM decoding and its loop state, and the SND alarm.
Also the music mods (music/<track>.wav, with mod_music.cpp): WAV files of every sample format read
and resampled without aliasing, and a track whose wave bank is replaced muted in favour of the WAV,
sound effects still mixed over it, the fade after the track's last note. A few seconds; needs a
C++20 compiler.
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
class SoundMixerTest(unittest.TestCase):
    def test_mixer(self):
        with tempfile.TemporaryDirectory() as tmp:
            exe = Path(tmp) / ("sound_test.exe" if os.name == "nt" else "sound_test")
            build = subprocess.run(
                [_compiler(), "-std=c++20", "-O1", "-Wall", "-Wextra", "-I", ROOT / "runtime" / "include",
                 "-I", ROOT / "runtime" / "src", ROOT / "runtime" / "src" / "arm7_sound.cpp",
                 ROOT / "runtime" / "src" / "mod_music.cpp", ROOT / "runtime" / "src" / "native_sound.cpp",
                 ROOT / "tools" / "tests" / "cpp" / "sound_test.cpp", "-pthread", "-o", exe],
                capture_output=True, text=True)
            self.assertEqual(build.returncode, 0, build.stderr)
            run = subprocess.run([exe], capture_output=True, text=True, timeout=60)
            self.assertEqual(run.returncode, 0, run.stdout + run.stderr)
            self.assertIn("ok", run.stdout)


if __name__ == "__main__":
    unittest.main()
