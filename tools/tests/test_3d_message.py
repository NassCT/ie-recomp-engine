"""The result of the 3D test, ready to paste in one message (runtime/src/test_3d_message.h)."""
import os
import subprocess
import tempfile
import unittest
from pathlib import Path

from .test_perf_warning import _compiler

ROOT = Path(__file__).resolve().parents[2]


@unittest.skipUnless(_compiler(), "no C++ compiler")
class Test3dMessageTest(unittest.TestCase):
    def test_one_message(self):
        with tempfile.TemporaryDirectory() as tmp:
            exe = Path(tmp) / ("test_3d_message_test.exe" if os.name == "nt" else "test_3d_message_test")
            build = subprocess.run(
                [_compiler(), "-std=c++20", "-O2", "-Wall", "-Wextra", "-Werror", "-I", ROOT / "runtime" / "src",
                 ROOT / "tools" / "tests" / "cpp" / "test_3d_message_test.cpp", "-o", exe],
                capture_output=True, text=True)
            self.assertEqual(build.returncode, 0, build.stderr)
            run = subprocess.run([exe], capture_output=True, text=True, timeout=60)
            self.assertEqual((run.returncode, run.stdout.strip()), (0, "ok"), run.stdout + run.stderr)


if __name__ == "__main__":
    unittest.main()
