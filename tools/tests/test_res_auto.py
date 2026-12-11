"""The automatic 3D resolution ([video] resolution_3d = auto, runtime/src/res_auto.h, roadmap 1.8.b).

tools/tests/cpp/res_auto_test.cpp simulates processors whose frames cost rest + cost * scale²
(the 3D and the enlarged pictures grow with the square of the scale) and checks the choices:
a good PC climbs to x4 in two steps and stays there ten minutes; a slow one drops to x1 once x2
has been over budget for 4 s after the first 5 s; a heavy start and short scene loads change nothing,
a longer load one step, never below x2; never below x1 nor above x8 (or the maximum given); a heavy scene steps down at once and
back up after; a wrong prediction (a cost that is not reported) tries the higher scale ever more
rarely (at most 12 changes in ten minutes); screens without 3D never raise it; frames shown at
another scale and the half second after a restart are left out. Under a second; needs a C++20
compiler.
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
class AutoResolutionTest(unittest.TestCase):
    def test_controller(self):
        with tempfile.TemporaryDirectory() as tmp:
            exe = Path(tmp) / ("res_auto_test.exe" if os.name == "nt" else "res_auto_test")
            build = subprocess.run(
                [_compiler(), "-std=c++20", "-O2", "-Wall", "-Wextra", "-Werror", "-I", ROOT / "runtime" / "src",
                 ROOT / "tools" / "tests" / "cpp" / "res_auto_test.cpp", "-o", exe],
                capture_output=True, text=True)
            self.assertEqual(build.returncode, 0, build.stderr)
            run = subprocess.run([exe], capture_output=True, text=True, timeout=120)
            self.assertEqual(run.returncode, 0, run.stdout + run.stderr)
            self.assertIn("ok", run.stdout)


if __name__ == "__main__":
    unittest.main()
