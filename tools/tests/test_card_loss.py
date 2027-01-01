"""A graphics card that stops answering (runtime/src/card_loss.h): how it is recognised, and what the next start does.

tools/bot/card_loss.py loses the card in the whole game.
"""
import os
import subprocess
import tempfile
import unittest
from pathlib import Path

from .test_android import _compiler, _sanitizer_flags

ROOT = Path(__file__).resolve().parents[2]


@unittest.skipUnless(_compiler(), "no C++ compiler")
class CardLossTest(unittest.TestCase):
    def test_recognised_and_told_to_the_next_start(self):
        with tempfile.TemporaryDirectory() as tmp:
            exe = Path(tmp) / ("card_loss_test.exe" if os.name == "nt" else "card_loss_test")
            build = subprocess.run(
                [_compiler(), "-std=c++20", "-O2", "-Wall", "-Wextra", "-Werror", *_sanitizer_flags(),
                 "-I", ROOT / "runtime" / "src", ROOT / "tools" / "tests" / "cpp" / "card_loss_test.cpp", "-o", exe],
                capture_output=True, text=True)
            self.assertEqual(build.returncode, 0, build.stderr)
            run = subprocess.run([exe], capture_output=True, text=True, timeout=60)
            self.assertEqual(run.returncode, 0, run.stdout + run.stderr)
            self.assertIn("ok", run.stdout)
