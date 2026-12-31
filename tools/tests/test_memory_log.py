"""Unmapped-memory and session-log capping plus RecompLauncher log hygiene (roadmap 1.7.c-23).

tools/tests/cpp/memory_log_test.cpp compiles runtime/src/memory.cpp and runtime/src/io.cpp on
their own and verifies that 10,000 unmapped reads/writes (same and distinct addresses, all widths)
and 1,000 distinct unmodeled I/O register accesses stay bounded to 32 detail lines plus one
suppression notice, report exact totals on shutdown, and emit none of the words RecompLauncher's
Troubleshoot scanner treats as problems (missing, not found, error, failed).

tools/tests/cpp/diag_log_limit_test.cpp compiles runtime/src/diag.cpp on its own and verifies
that the per-session log file ceiling (NTR_LOG_MAX_BYTES, default 16 MiB) pauses file output with
one clean notice instead of growing without bound.
"""
import os
import re
import subprocess
import tempfile
import unittest
from pathlib import Path

from .test_sound_mixer import ROOT, _compiler

FORBIDDEN = re.compile(r"\b(missing|not found|error|failed)\b", re.I)


@unittest.skipUnless(_compiler(), "no C++ compiler")
class MemoryLogCapTest(unittest.TestCase):
    def test_unmapped_and_io_cap(self):
        src = ROOT / "runtime" / "src"
        with tempfile.TemporaryDirectory() as tmp:
            exe = Path(tmp) / ("memory_log_test.exe" if os.name == "nt" else "memory_log_test")
            build = subprocess.run(
                [_compiler(), "-std=c++20", "-O1", "-Wall", "-Wextra", "-Werror",
                 "-I", ROOT / "runtime" / "include", "-I", src,
                 src / "memory.cpp", src / "io.cpp",
                 ROOT / "tools" / "tests" / "cpp" / "memory_log_test.cpp", "-o", exe],
                capture_output=True, text=True)
            self.assertEqual(build.returncode, 0, build.stderr)
            run = subprocess.run([exe], capture_output=True, text=True, timeout=60)
            self.assertEqual(run.returncode, 0, run.stdout + run.stderr)
            self.assertIn("ok", run.stdout)

    def test_watch(self):
        """NTR_WATCH logs the accesses to a range of RAM, once per place, and keeps the RAM working."""
        src = ROOT / "runtime" / "src"
        with tempfile.TemporaryDirectory() as tmp:
            exe = Path(tmp) / ("memory_watch_test.exe" if os.name == "nt" else "memory_watch_test")
            build = subprocess.run(
                [_compiler(), "-std=c++20", "-O1", "-Wall", "-Wextra", "-Werror",
                 "-I", ROOT / "runtime" / "include", "-I", src,
                 src / "memory.cpp", src / "io.cpp",
                 ROOT / "tools" / "tests" / "cpp" / "memory_watch_test.cpp", "-o", exe],
                capture_output=True, text=True)
            self.assertEqual(build.returncode, 0, build.stderr)
            run = subprocess.run([exe], capture_output=True, text=True, timeout=60)
            self.assertEqual(run.returncode, 0, run.stdout + run.stderr)
            self.assertIn("ok", run.stdout)

    def test_session_log_file_ceiling(self):
        src = ROOT / "runtime" / "src"
        with tempfile.TemporaryDirectory() as tmp:
            exe = Path(tmp) / ("diag_log_limit_test.exe" if os.name == "nt" else "diag_log_limit_test")
            log_path = Path(tmp) / "session.log"
            build = subprocess.run(
                [_compiler(), "-std=c++20", "-O1", "-Wall", "-Wextra", "-Werror",
                 "-I", ROOT / "runtime" / "include", "-I", src,
                 src / "diag.cpp",
                 ROOT / "tools" / "tests" / "cpp" / "diag_log_limit_test.cpp", "-pthread", "-o", exe],
                capture_output=True, text=True)
            self.assertEqual(build.returncode, 0, build.stderr)
            env = dict(os.environ, NTR_LOG_FILE=str(log_path), NTR_LOG_MAX_BYTES="2048")
            run = subprocess.run([exe], env=env, capture_output=True, text=True, timeout=60)
            self.assertEqual(run.returncode, 0, run.stdout + run.stderr)
            self.assertIn("ok", run.stdout)

            content = log_path.read_text(encoding="utf-8")
            size = log_path.stat().st_size
            lines = content.splitlines()
            stamp = r"^\s*42 \d\d:\d\d:\d\d\| "
            self.assertRegex(lines[0], stamp + r"\[test\] first continued$")
            self.assertRegex(lines[1], stamp + r"$")
            self.assertRegex(lines[2], stamp + r"\[test\] third$")
            self.assertGreaterEqual(size, 2048)
            self.assertLessEqual(size, 4096, f"session log grew past ceiling: {size} bytes")
            notice = "[log] session log file limit (2048 bytes) reached; further file output paused"
            self.assertEqual(content.count(notice), 1, content)
            self.assertTrue(content.rstrip().endswith(notice), content.splitlines()[-3:])
            self.assertIsNone(FORBIDDEN.search(content), f"forbidden word in session log: {content}")


class LogHygieneTest(unittest.TestCase):
    def test_audited_informational_logs_have_no_false_positives(self):
        """Audited non-error log sites never reintroduce RecompLauncher Troubleshoot triggers."""
        hle = (ROOT / "runtime" / "src" / "hle.cpp").read_text(encoding="utf-8")
        self.assertNotIn('(failed)', hle)
        self.assertIn('(absent)', hle)

        nvram = (ROOT / "runtime" / "src" / "arm7_nvram.cpp").read_text(encoding="utf-8")
        self.assertNotIn('command %02X failed', nvram)
        self.assertIn('command %02X rejected (status %u)', nvram)

        host = (ROOT / "runtime" / "src" / "host.cpp").read_text(encoding="utf-8")
        self.assertNotIn('ms missing', host)
        self.assertIn('ms of silence', host)

        for rel in ("runtime/src/memory.cpp", "runtime/src/io.cpp"):
            text = (ROOT / rel).read_text(encoding="utf-8")
            for m in re.finditer(r'NTR_LOG\s*\(\s*"([^"]+)"', text):
                self.assertIsNone(FORBIDDEN.search(m.group(1)), f"{rel}: {m.group(1)}")


if __name__ == "__main__":
    unittest.main()
