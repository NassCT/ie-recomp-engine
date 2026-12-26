"""A crash in the game's code, on a fiber's stack, leaves its cause, its place and the closing line
(runtime/src/diag.cpp, fiber.cpp)."""
import os
import subprocess
import tempfile
import unittest
from pathlib import Path

from .test_sound_mixer import ROOT, _compiler


@unittest.skipUnless(_compiler(), "no C++ compiler")
class CrashReport(unittest.TestCase):
    def test_crash_and_abort(self):
        src = ROOT / "runtime" / "src"
        with tempfile.TemporaryDirectory() as tmp:
            exe = Path(tmp) / ("crash.exe" if os.name == "nt" else "crash")
            build = subprocess.run(
                [_compiler(), "-std=c++20", "-O1", "-Wall", "-Wextra", "-Werror", "-I", ROOT / "runtime" / "include", "-I", src,
                 src / "diag.cpp", src / "fiber.cpp", ROOT / "tools" / "tests" / "cpp" / "crash_report_test.cpp",
                 "-pthread", *([] if os.name == "nt" else ["-ldl"]), "-o", exe], capture_output=True, text=True)
            self.assertEqual(build.returncode, 0, build.stderr)
            memory = "exception C0000005" if os.name == "nt" else "invalid memory access"
            for args, cause in (([], memory), (["abort"], "abort")):
                run = subprocess.run([exe, *args], cwd=tmp, capture_output=True, text=True, timeout=60)
                self.assertNotEqual(run.returncode, 0)
                logs = Path(tmp) / "logs"
                log = sorted((logs / "sessions").glob("*.log"), key=lambda p: p.stat().st_mtime_ns)[-1].read_text()
                self.assertIn(f"[fatal] {cause}", log)
                self.assertIn("at frame 42; the game stopped", log)
                self.assertIn("reason: crashed", log)
                self.assertIn("reason: crashed", (logs / "history.txt").read_text().splitlines()[-1])
                if not args:
                    self.assertIn("in main 02001000+0x", log)
                    self.assertIn("on the stack: main 02002000+0x", log)


if __name__ == "__main__":
    unittest.main()
