"""How the game's sound reaches the audio device (runtime/src/audio_pacer.h, roadmap 1.6.b).

tools/tests/cpp/audio_pacer_test.cpp feeds the pacer one frame of sound per emulated frame and
plays it on a simulated device whose clock runs up to 0.3 % faster or slower than the frame
pacing, taking its samples in blocks of 8 to 31 ms, with frames up to 4 ms late. Over ten
minutes: no dropped frame, no silence and no starved device, the queue stays near its target
(50 ms) and the playback rate moves by 0.5 % at most. Also fast forward (the queue stays at the
target, and so does the latency after it), a 200 ms stall (one refill with silence) and late
frames caught up (nothing dropped). The old code dropped a frame each time the queue passed
167 ms, so latency crept up to that and then clicked. Also the game locked to a 60 Hz display
(frames 0.29 % faster, AudioPacer::set_speed: nothing changes) and a gap made on purpose (a
savestate loaded, a rewind let go: restart() refills without raising the target, roadmap 1.7.c).
Short cuts heard on Windows (1.7.c): a frame 40 ms late no longer runs the device dry (the
queue starts at 67 ms), one 60 ms late does at most twice in ten minutes (the target grows by
what was missing and a frame: a frame at a time took three cuts), a device that takes 40 ms
blocks never runs out with the target fitted to it, and where the sound stops it fades out
from its last samples (audio_tail, AudioHistory) instead of a hard cut.
A few seconds; needs a C++20 compiler.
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
class AudioPacerTest(unittest.TestCase):
    def test_pacer(self):
        with tempfile.TemporaryDirectory() as tmp:
            exe = Path(tmp) / ("audio_pacer_test.exe" if os.name == "nt" else "audio_pacer_test")
            build = subprocess.run(
                [_compiler(), "-std=c++20", "-O2", "-Wall", "-Wextra", "-Werror", "-I", ROOT / "runtime" / "src",
                 ROOT / "tools" / "tests" / "cpp" / "audio_pacer_test.cpp", "-o", exe],
                capture_output=True, text=True)
            self.assertEqual(build.returncode, 0, build.stderr)
            run = subprocess.run([exe], capture_output=True, text=True, timeout=120)
            self.assertEqual(run.returncode, 0, run.stdout + run.stderr)
            self.assertIn("ok", run.stdout)


if __name__ == "__main__":
    unittest.main()
