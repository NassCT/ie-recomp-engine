"""The settings or the achievements damaged, or a folder nothing can be written in (runtime/src/safe_file.h).

tools/bot/faults.py does it to the whole game, with what else can go wrong around it.
"""
import os
import subprocess
import tempfile
import unittest
from pathlib import Path

from .test_android import _compiler, _sanitizer_flags

ROOT = Path(__file__).resolve().parents[2]


@unittest.skipUnless(_compiler(), "no C++ compiler")
class SafeFileTest(unittest.TestCase):
    def test_the_last_good_copy_comes_back(self):
        with tempfile.TemporaryDirectory() as tmp:
            exe = Path(tmp) / ("safe_file_test.exe" if os.name == "nt" else "safe_file_test")
            build = subprocess.run(
                [_compiler(), "-std=c++20", "-O2", "-Wall", "-Wextra", "-Werror", *_sanitizer_flags(),
                 "-I", ROOT / "runtime" / "src", ROOT / "tools" / "tests" / "cpp" / "safe_file_test.cpp", "-o", exe],
                capture_output=True, text=True)
            self.assertEqual(build.returncode, 0, build.stderr)
            run = subprocess.run([exe, tmp], capture_output=True, text=True, timeout=60)
            self.assertEqual(run.returncode, 0, run.stdout + run.stderr)
            self.assertIn("ok", run.stdout)
