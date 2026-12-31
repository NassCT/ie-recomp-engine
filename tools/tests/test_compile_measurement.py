"""Pure game-free DS measured compile counters; no translator/LLVM build."""
import shutil
import subprocess
import tempfile
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]


@unittest.skipUnless(shutil.which("c++"), "C++ compiler required")
class CompileMeasurementTest(unittest.TestCase):
    def test_exact_completed_units_and_bytes(self):
        with tempfile.TemporaryDirectory() as work:
            exe = Path(work) / "measurement"
            compile = subprocess.run(
                ["c++", "-std=c++20", "-Wall", "-Wextra", "-Werror",
                 f"-I{ROOT / 'android/compiler'}",
                 str(ROOT / "tools/tests/cpp/compile_measurement_test.cpp"), "-o", str(exe)],
                capture_output=True, text=True)
            self.assertEqual(compile.returncode, 0, compile.stderr)
            result = subprocess.run([exe], capture_output=True, text=True, timeout=10)
            self.assertEqual(result.returncode, 0, result.stderr)
            self.assertIn("measured units OK", result.stdout)
