"""The warning when the PC does not keep up with the 3D resolution (runtime/src/perf_warning.h,
roadmap 1.8.b, owner's decision of 2026-12-20).

tools/tests/cpp/perf_warning_test.cpp simulates sessions one second at a time (late frames,
sound gaps, the shown frames' work as rest + cost * scale²) and checks when the player is told:
once, after the first 20 s and 8 slow seconds out of 10, with the highest lower scale that fits
(at least one step down, never below x2); never at x2 or x1, on a PC that keeps up, during
the loading at the start, for short scene loads, when the 3D resolution is not the cause, when
the pause menu keeps starting the window over, nor a second time. Then the host's side: the
notice, the menu's question and its log lines, which must not read as faults in RecompLauncher.
Under a second; needs a C++20 compiler. In the game: test_ie2_perf_warning.py.
"""
import os
import re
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
class SlowWarningTest(unittest.TestCase):
    def test_detection(self):
        with tempfile.TemporaryDirectory() as tmp:
            exe = Path(tmp) / ("perf_warning_test.exe" if os.name == "nt" else "perf_warning_test")
            build = subprocess.run(
                [_compiler(), "-std=c++20", "-O2", "-Wall", "-Wextra", "-Werror", "-I", ROOT / "runtime" / "src",
                 ROOT / "tools" / "tests" / "cpp" / "perf_warning_test.cpp", "-o", exe],
                capture_output=True, text=True)
            self.assertEqual(build.returncode, 0, build.stderr)
            run = subprocess.run([exe], capture_output=True, text=True, timeout=120)
            self.assertEqual(run.returncode, 0, run.stdout + run.stderr)
            self.assertIn("ok", run.stdout)


class SlowWarningHostTest(unittest.TestCase):
    """The host's side, read from the sources."""

    def setUp(self):
        self.host = (ROOT / "runtime" / "src" / "host.cpp").read_text(encoding="utf-8")
        self.ui = (ROOT / "runtime" / "ui" / "ui.cpp").read_text(encoding="utf-8")

    def test_log_lines_do_not_read_as_faults(self):
        # RecompLauncher's troubleshooting page takes these words for a fault (AGENTS.md, 2026-12-12).
        lines = re.findall(r'NTR_LOG\("(\[perf\][^"]*)"', self.host)
        self.assertGreaterEqual(len(lines), 3, lines)
        for line in lines:
            for word in ("error", "failed", "missing", "not found"):
                self.assertNotIn(word, line.lower(), line)

    def test_nothing_changes_without_the_player(self):
        # The host never writes resolution_3d for the warning: only the menu's answer does,
        # through the same store() as the Display page.
        self.assertNotRegex(self.host, r'set\("video",\s*"resolution_3d"')
        self.assertIn('store("video", "resolution_3d", std::to_string(lower.to))', self.ui)

    def test_texts_are_translated(self):
        for text in ("The PC is not keeping up at ×%d", "Switch to ×%d", "Keep ×%d"):
            for lang in ("fr", "it", "ja", "es", "de"):
                catalogue = (ROOT / "runtime" / "ui" / "lang" / f"{lang}.tsv").read_text(encoding="utf-8")
                row = next((l for l in catalogue.splitlines() if l.startswith(text + "\t")), "")
                self.assertTrue(row.split("\t", 1)[-1].strip(), f"{lang}: {text}")


if __name__ == "__main__":
    unittest.main()
