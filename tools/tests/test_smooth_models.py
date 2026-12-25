"""Rounder models, cleaner textures and soft shadows (experiments, off; docs/graphics/SMOOTH-3D.md).

tools/tests/cpp/smooth_models_test.cpp checks, on made-up shapes and pictures, that a box, a floor, a flat
drawing and a shadow stay as they are, that a column of eight sides becomes round without a gap and keeps the
corners of the game; and that a cleaned texture keeps its colors, its details and its empty parts;
and that the foot of a wall gets darker, and nothing else.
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
class SmoothModelsTest(unittest.TestCase):
    def test_smooth_models(self):
        with tempfile.TemporaryDirectory() as tmp:
            exe = Path(tmp) / ("smooth_models_test.exe" if os.name == "nt" else "smooth_models_test")
            build = subprocess.run(
                [_compiler(), "-std=c++20", "-O2", "-Wall", "-Wextra", "-Werror", "-I", ROOT / "runtime" / "src",
                 ROOT / "tools" / "tests" / "cpp" / "smooth_models_test.cpp", "-o", exe],
                capture_output=True, text=True)
            self.assertEqual(build.returncode, 0, build.stderr)
            run = subprocess.run([exe], capture_output=True, text=True, timeout=120)
            self.assertEqual(run.returncode, 0, run.stdout + run.stderr)


if __name__ == "__main__":
    unittest.main()
