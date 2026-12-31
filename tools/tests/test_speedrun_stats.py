"""Speedrun timer and match statistics (docs/features/SPEEDRUN-STATS.md, roadmap 4.9).

Compiles and runs tools/tests/cpp/speedrun_test.cpp against runtime/src/speedrun.cpp and
runtime/include/ntr/match_stats.h: time format, splits, personal best, best segments, LiveSplit
colours, assisted runs, the JSON splits file and its .lss twin; possession, passes, shots, saves,
balls won, goals and techniques from synthetic match frames. Also checks that the settings,
the pause menu texts and the six catalogues are wired. Needs a C++20 compiler.
"""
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
class SpeedrunStatsUnitsTest(unittest.TestCase):
    def test_units(self):
        src = ROOT / "runtime" / "src"
        with tempfile.TemporaryDirectory() as tmp:
            exe = Path(tmp) / "speedrun_test"
            cmd = [_compiler(), "-std=c++20", "-O1", "-g", "-Wall", "-Wextra", "-Werror",
                   "-DNTR_KNOWN_DUMPS_HEADER=\"known_dumps_ie2fr.h\"", "-DNTR_GAME_HEADER=\"game_ie2fr.h\"",
                   "-I", str(ROOT / "runtime" / "include"), "-I", str(src),
                   str(src / "speedrun.cpp"), str(src / "json.cpp"), str(src / "files.cpp"),
                   str(ROOT / "tools" / "tests" / "cpp" / "speedrun_test.cpp"), "-o", str(exe)]
            build = subprocess.run(cmd, capture_output=True, text=True)
            self.assertEqual(build.returncode, 0, build.stderr)
            work = Path(tmp) / "work"
            work.mkdir()
            run = subprocess.run([str(exe), str(work)], capture_output=True, text=True, timeout=60)
            self.assertEqual(run.returncode, 0, run.stdout + run.stderr)
            self.assertIn("ok", run.stdout)


class SpeedrunStatsWiringTest(unittest.TestCase):
    def test_settings_default(self):
        config = (ROOT / "runtime" / "src" / "config.cpp").read_text(encoding="utf-8")
        # Off by default (Solo only), the card too (not ready: both hidden); in both templates (English, French).
        self.assertEqual(config.count("speedrun_timer = false"), 2)
        self.assertEqual(config.count("speedrun_corner = top_left"), 2)
        self.assertEqual(config.count("match_stats = false"), 2)

    def test_solo_only(self):
        host = (ROOT / "runtime" / "src" / "host.cpp").read_text(encoding="utf-8")
        self.assertIn('speedrun_frame(!online_rules() && g_app.config.get_bool("ui", "speedrun_timer")', host)
        ui = (ROOT / "runtime" / "ui" / "ui.cpp").read_text(encoding="utf-8")
        self.assertIn("if (solo && g_session.options.trials) train_rows(), general_speedrun();", ui)

    def test_training_is_local_trial(self):
        ui = (ROOT / "runtime" / "ui" / "ui.cpp").read_text(encoding="utf-8")
        game = (ROOT / "runtime" / "src" / "speedrun_game.cpp").read_text(encoding="utf-8")
        self.assertIn("!v.training_solo || g_session.options.online || !g_session.options.trials", ui)
        self.assertIn("g.training_interrupted = true", game)
        self.assertIn("g.training_interrupted = false", game)

    def test_translated(self):
        texts = ["Speedrun timer", "Match statistics", "MATCH STATISTICS", "Possession", "Balls won", "ASSISTED", "TP spent", "TRAINING TARGETS", "Target reached", "Budget exceeded",
                 "Win:", "New run"]
        for lang in ("fr", "it", "ja", "es", "de"):
            catalogue = (ROOT / "runtime" / "ui" / "lang" / f"{lang}.tsv").read_text(encoding="utf-8")
            rows = dict(line.split("\t", 1) for line in catalogue.splitlines() if "\t" in line and not line.startswith("#"))
            for text in texts:
                self.assertTrue(rows.get(text, "").strip(), f"{lang}: {text!r} not translated")


if __name__ == "__main__":
    unittest.main()
