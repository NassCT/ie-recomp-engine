"""The team's "Players" screen as one page of the window (runtime/src/native_game.cpp and native_team.cpp,
runtime/ui/native_kit.h and team_page.h, docs/features/NATIVE-SCREENS.md): off unless the settings file asks for it, wired in the engine, compiling for the games without it.

- tools/tests/cpp/game_text_test.cpp: the game's letters as Unicode (runtime/src/game_text.h).
- tools/tests/cpp/team_rules_test.cpp: who may change place, the swap, the sorts, the buttons (runtime/src/team_rules.h).
"""
import os
import shutil
import subprocess
import tempfile
import unittest
from pathlib import Path


ROOT = Path(__file__).resolve().parents[2]
SRC = ROOT / "runtime" / "src"
HOST = (SRC / "host.cpp").read_text(encoding="utf-8")


def compiler():
    return next((c for c in ("c++", "g++", "clang++") if shutil.which(c)), None)


class NativeTeamTest(unittest.TestCase):
    def test_off_by_default(self):
        cmake = (ROOT / "runtime" / "CMakeLists.txt").read_text(encoding="utf-8")
        for file in ("src/native_game.cpp", "src/native_team.cpp"):
            self.assertIn(file, cmake)
        config = (SRC / "config.cpp").read_text(encoding="utf-8")
        self.assertEqual(config.count("native_screens = false"), 2)  # the English and the French settings file
        self.assertIn("bool g_on = false;", (SRC / "native_game.cpp").read_text(encoding="utf-8"))
        self.assertIn('get_bool("video", "native_screens")', HOST)
        # In the menus, where a game without a page says so instead of offering a switch that does nothing.
        self.assertIn('"video", "native_screens", !pages);', (ROOT / "runtime" / "ui" / "ui.cpp").read_text(encoding="utf-8"))

    def test_wired(self):
        self.assertIn("native_pages_install_hooks();", (SRC / "mods.cpp").read_text(encoding="utf-8"))
        view = HOST[HOST.index("bool page_view("):HOST.index("void draw_page(")]
        for kept in ("g_replay.active", "card_over_game()"):
            self.assertIn("!" + kept, view)
        self.assertIn("asked && !g_video.phone && !online_rules()", HOST)  # these keep the game's own screens

    def test_captures_show_the_page(self):
        """The bot's "shot" and the tests' BMPs: the page when it is open, never the DS screens it replaces unsaid."""
        captures = HOST[HOST.index("void write_captures("):HOST.index("// A screenshot asked for is taken")]
        captures = captures[:captures.index("\n}\n")]
        self.assertEqual(captures.count("save_shown_bmp("), 3)
        self.assertNotIn(" save_bmp(", captures)
        shown = HOST[HOST.index("void save_shown_bmp("):HOST.index("void write_captures(")]
        self.assertLess(shown.index("if (save_page_bmp(path)) return;"), shown.index(" save_bmp("))
        self.assertLess(shown.index("match_surface()"), shown.index(" save_bmp("))
        page = HOST[HOST.index("bool save_page_bmp("):HOST.index("void write_captures(")]
        self.assertIn("page_view(view)", page)  # not g_page.shown alone: a frame that is not presented leaves it behind
        self.assertIn("only a window can draw it", page)

    def test_clicks_are_recorded(self):
        self.assertIn("PAGE@%d", (SRC / "diag.cpp").read_text(encoding="utf-8"))
        self.assertIn('"PAGE@%d", &span.area', HOST)
        self.assertIn("native_page_clicked()", HOST)

    @unittest.skipUnless(compiler(), "no C++ compiler")
    def test_compiles(self):
        for game, file in ((g, f) for g in ("ie1", "ie1en", "ie1es", "ie1it", "ie2fr", "ie2en", "ie2es", "ie2it", "ie1jp") for f in ("native_game.cpp", "native_team.cpp")):
            with self.subTest(game=game, file=file):
                done = subprocess.run(
                    [compiler(), "-std=c++20", "-fsyntax-only", "-Wall", "-Wextra", "-Werror",
                     f'-DNTR_GAME_HEADER="game_{game}.h"', "-I", str(ROOT / "runtime" / "include"), "-I", str(SRC),
                     str(SRC / file)], capture_output=True, text=True)
                self.assertEqual(done.returncode, 0, done.stderr)

    @unittest.skipUnless(compiler(), "no C++ compiler")
    def test_game_text(self):
        self.run_cpp("game_text_test")

    @unittest.skipUnless(compiler(), "no C++ compiler")
    def test_rules(self):
        self.run_cpp("team_rules_test")

    def run_cpp(self, name):
        with tempfile.TemporaryDirectory() as tmp:
            exe = Path(tmp) / (name + ".exe" if os.name == "nt" else name)
            done = subprocess.run([compiler(), "-std=c++20", "-Wall", "-Wextra", "-Werror", '-DNTR_GAME_HEADER="game_ie2fr.h"',
                                   "-I", str(ROOT / "runtime" / "include"), "-I", str(SRC),
                                   str(ROOT / f"tools/tests/cpp/{name}.cpp"), "-o", str(exe)], capture_output=True, text=True)
            self.assertEqual(done.returncode, 0, done.stderr)
            run = subprocess.run([str(exe)], capture_output=True, text=True, timeout=60)
            self.assertEqual(run.returncode, 0, run.stdout + run.stderr)


if __name__ == "__main__":
    unittest.main()
