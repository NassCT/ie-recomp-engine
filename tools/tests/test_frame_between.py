"""The pictures between two 3D frames ([video] interpolate_3d; runtime/src/frame_between.h and
smooth_clock.h, roadmap 4.9).

tools/tests/cpp/frame_between_test.cpp checks, on made-up 3D frames, that each object is followed by what
it is and not by its place in the list (characters passing each other, shadows all alike, a new step of
a walk, a character turning round), that a new object, one that is gone, one sent elsewhere, another
place and a camera cut never slide; and, against a simulated display at 75 to 240 Hz a little faster or
slower than it says, that every refresh shows a picture exactly one step further than the one before
while the game keeps its pace, that hiccups are made up, and that a PC too slow gives the pictures up.
Needs a C++20 compiler.
"""
import os
import subprocess
import tempfile
import unittest
from pathlib import Path

try:
    from tests.test_frame_pacer import ROOT, _compiler
except ImportError:
    from test_frame_pacer import ROOT, _compiler


@unittest.skipUnless(_compiler(), "no C++ compiler")
class FrameBetweenTest(unittest.TestCase):
    def test_between(self):
        with tempfile.TemporaryDirectory() as tmp:
            exe = Path(tmp) / ("frame_between_test.exe" if os.name == "nt" else "frame_between_test")
            build = subprocess.run(
                [_compiler(), "-std=c++20", "-O2", "-Wall", "-Wextra", "-Werror", "-I", ROOT / "runtime" / "src",
                 ROOT / "tools" / "tests" / "cpp" / "frame_between_test.cpp", "-o", exe],
                capture_output=True, text=True)
            self.assertEqual(build.returncode, 0, build.stderr)
            run = subprocess.run([exe], capture_output=True, text=True, timeout=120)
            self.assertEqual(run.returncode, 0, run.stdout + run.stderr)


if __name__ == "__main__":
    unittest.main()
