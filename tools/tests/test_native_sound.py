"""Native music (roadmap 4.9, step 4 of the native port study): runtime/src/native_sound.cpp.

tools/tests/cpp/native_sound_test.cpp compiles the native sequencer on its own and plays small
synthetic wave banks ("swdl") and sequences ("smdl") built in memory, in the layout of IE1 and
IE2's sound driver: parsing (and refusing broken files), the event lengths, IMA-ADPCM decoding,
note timing at a given tempo, pitch (root key, coarse and fine tune, pitch bend, any output
rate), the envelope stages with the driver's duration tables, volume, expression and panning,
loops and the end of a song, band-limited interpolation against the nearest sample and linear,
the reverb's tail, and the sound effects (an entry of a "sedl" file, a one-shot note ended with
its sample, the call's volume and pan, the game stopping it, the driver's ticks, the DS timer's
pitch, the split's tuning against the sample's). No game data. A few seconds; needs a C++20 compiler.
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
class NativeSoundTest(unittest.TestCase):
    def test_sequencer(self):
        with tempfile.TemporaryDirectory() as tmp:
            exe = Path(tmp) / ("native_sound_test.exe" if os.name == "nt" else "native_sound_test")
            build = subprocess.run(
                [_compiler(), "-std=c++20", "-O1", "-Wall", "-Wextra", "-I", ROOT / "runtime" / "src",
                 ROOT / "runtime" / "src" / "native_sound.cpp",
                 ROOT / "tools" / "tests" / "cpp" / "native_sound_test.cpp", "-o", exe],
                capture_output=True, text=True)
            self.assertEqual(build.returncode, 0, build.stderr)
            self.assertNotIn("warning", build.stderr)
            run = subprocess.run([exe], capture_output=True, text=True, timeout=60)
            self.assertEqual(run.returncode, 0, run.stdout + run.stderr)
            self.assertIn("ok", run.stdout)

    def test_render_tool_builds(self):
        """The listening tool (native_sound_render.cpp) still compiles."""
        with tempfile.TemporaryDirectory() as tmp:
            build = subprocess.run(
                [_compiler(), "-std=c++20", "-O1", "-Wall", "-Wextra", "-I", ROOT / "runtime" / "src",
                 ROOT / "runtime" / "src" / "native_sound.cpp",
                 ROOT / "tools" / "tests" / "cpp" / "native_sound_render.cpp", "-o", Path(tmp) / "render"],
                capture_output=True, text=True)
            self.assertEqual(build.returncode, 0, build.stderr)


if __name__ == "__main__":
    unittest.main()
