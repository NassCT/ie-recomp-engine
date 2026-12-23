"""The small screen of the widescreen layout keeps out of the player's way (runtime/src/small_screen.h).

tools/tests/cpp/small_screen_test.cpp checks the places (up for a dialogue, the 4:3 picture beside it) and
plays frames one by one: it fades out only once it stays empty, stays up between two lines of a scene, does
not move when the player chose its place, and starts at rest after a savestate. Where the text is comes from
the game's memory (game_state_test.cpp) and what is on the sides from the 3D list (widescreen_test.cpp).
Under a second; needs a C++20 compiler.
"""
import os
import subprocess
import tempfile
import unittest
from pathlib import Path

from .test_perf_warning import _compiler

ROOT = Path(__file__).resolve().parents[2]


@unittest.skipUnless(_compiler(), "no C++ compiler")
class SmallScreenTest(unittest.TestCase):
    def test_places_and_motion(self):
        with tempfile.TemporaryDirectory() as tmp:
            exe = Path(tmp) / ("small_screen_test.exe" if os.name == "nt" else "small_screen_test")
            build = subprocess.run(
                [_compiler(), "-std=c++20", "-O2", "-Wall", "-Wextra", "-Werror", "-I", ROOT / "runtime" / "src",
                 ROOT / "tools" / "tests" / "cpp" / "small_screen_test.cpp", "-o", exe],
                capture_output=True, text=True)
            self.assertEqual(build.returncode, 0, build.stderr)
            run = subprocess.run([exe], capture_output=True, text=True, timeout=60)
            self.assertEqual((run.returncode, run.stdout.strip()), (0, "ok"), run.stdout + run.stderr)


if __name__ == "__main__":
    unittest.main()
