"""Built-in performance benchmark (runtime/include/ntr/benchmark.h, runtime/src/benchmark.cpp,
roadmap 1.8.b).

Compiles and runs tools/tests/cpp/benchmark_test.cpp standalone against runtime/src/benchmark.cpp:
- Fast PC (sustains 4x -> recommends 4), mid PC (3x p95 spikes -> recommends 2), slow PC
  (1x only -> recommends 1), ultra-slow PC (clamps to min 1).
- Zero-3D / menu-only frames (stays conservative at 2x when sustained, 1x when slow) and
  partial-3D runs.
- Warmup exclusion and stale-scale frame filtering.
- Percentile math (p50, p95, p99) and sustainability thresholds (p95 <= 15.0 ms, mean <= 13.37 ms,
  over-budget <= 5%).
- Cancel mid-run restores original 3D scale cleanly.
- JSON output escaping, schema validation with Python json.loads(), and safe path validation.
- Strict log-hygiene assertions (zero occurrences of RecompLauncher trigger words: missing,
  not found, error, failed).
"""
import json
import os
import re
import shutil
import subprocess
import tempfile
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
FORBIDDEN_LOG_WORDS = ("missing", "not found", "error", "failed")


def _compiler() -> str | None:
    for name in ("c++", "g++", "clang++"):
        if shutil.which(name):
            return name
    return None


class BenchmarkTest(unittest.TestCase):
    @unittest.skipUnless(_compiler(), "no C++ compiler")
    def test_cpp_unit_suite_and_json_output(self):
        with tempfile.TemporaryDirectory() as tmp:
            tmp_path = Path(tmp)
            exe = tmp_path / ("benchmark_test.exe" if os.name == "nt" else "benchmark_test")
            build = subprocess.run(
                [
                    _compiler(),
                    "-std=c++20",
                    "-O2",
                    "-Wall",
                    "-Wextra",
                    "-Werror",
                    "-I",
                    str(ROOT / "runtime" / "include"),
                    str(ROOT / "runtime" / "src" / "benchmark.cpp"),
                    str(ROOT / "tools" / "tests" / "cpp" / "benchmark_test.cpp"),
                    "-o",
                    str(exe),
                ],
                capture_output=True,
                text=True,
            )
            self.assertEqual(build.returncode, 0, build.stderr)

            out_dir = tmp_path / "out"
            out_dir.mkdir()
            run = subprocess.run([str(exe), str(out_dir)], capture_output=True, text=True, timeout=60)
            self.assertEqual(run.returncode, 0, run.stdout + run.stderr)
            self.assertIn("ok", run.stdout)

            report_file = out_dir / "nested" / "report.json"
            self.assertTrue(report_file.is_file(), "benchmark_test should have written nested/report.json")
            doc = json.loads(report_file.read_text(encoding="utf-8"))
            self.assertIs(doc["completed"], True)
            self.assertIs(doc["cancelled"], False)
            self.assertEqual(doc["recommended_scale"], 2)
            self.assertEqual(doc["renderer"], 'SDL_GPU "Vulkan" \\ test')
            self.assertEqual(doc["scene"], 'field\n"Ehime"')
            self.assertEqual(len(doc["scales"]), 2)
            for key in ("scale", "samples", "mean_ms", "p50_ms", "p95_ms", "p99_ms", "max_ms",
                        "mean_3d_ms", "over_budget_pct", "sustainable"):
                self.assertIn(key, doc["scales"][0])

    def test_bench_log_lines_have_no_troubleshoot_trigger_words(self):
        """RecompLauncher Troubleshoot scans session logs for missing/not found/error/failed."""
        host_src = (ROOT / "runtime" / "src" / "host.cpp").read_text(encoding="utf-8")
        bench_lines = re.findall(r'NTR_LOG\([^;]*\[bench\][^;]*\);', host_src)
        self.assertGreaterEqual(len(bench_lines), 3, "expected [bench] NTR_LOG calls in host.cpp")
        for line in bench_lines:
            lower = line.lower()
            for word in FORBIDDEN_LOG_WORDS:
                self.assertNotIn(word, lower, f"forbidden trigger word '{word}' in: {line}")

        bench_cpp = (ROOT / "runtime" / "src" / "benchmark.cpp").read_text(encoding="utf-8")
        # Check format_log_summary body specifically for forbidden trigger words.
        m = re.search(r"BenchmarkReport::format_log_summary\(\) const \{(.*?)\n\}", bench_cpp, re.S)
        self.assertIsNotNone(m, "format_log_summary() not present in benchmark.cpp")
        summary_body = m.group(1).lower()
        for word in FORBIDDEN_LOG_WORDS:
            self.assertNotIn(word, summary_body, f"forbidden trigger word '{word}' in format_log_summary()")


if __name__ == "__main__":
    unittest.main()
