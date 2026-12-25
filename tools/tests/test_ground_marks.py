"""What the techniques leave on the pitch (docs/graphics/SKY.md, « The ground »).

tools/tests/cpp/ground_marks_test.cpp checks which technique does what, the trail behind a shot, and that all of it
fades and goes.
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
class GroundMarksTest(unittest.TestCase):
    def test_ground_marks(self):
        with tempfile.TemporaryDirectory() as tmp:
            exe = Path(tmp) / ("ground_marks_test.exe" if os.name == "nt" else "ground_marks_test")
            build = subprocess.run(
                [_compiler(), "-std=c++20", "-O2", "-Wall", "-Wextra", "-Werror", "-I", ROOT / "runtime" / "src",
                 ROOT / "tools" / "tests" / "cpp" / "ground_marks_test.cpp", "-o", exe],
                capture_output=True, text=True)
            self.assertEqual(build.returncode, 0, build.stderr)
            run = subprocess.run([exe], capture_output=True, text=True, timeout=120)
            self.assertEqual(run.returncode, 0, run.stdout + run.stderr)


if __name__ == "__main__":
    unittest.main()
