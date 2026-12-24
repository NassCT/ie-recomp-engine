"""The match shown by the port's own display (runtime/src/native_match.cpp, runtime/ui/match_hud.h,
docs/features/NATIVE-SCREENS.md): off unless the settings file asks for it, only in widescreen, wired in the engine.

- tools/tests/cpp/match_hud_test.cpp: the states with a choice, the elements, the place of each part of the display.
"""
import re
import subprocess
import tempfile
import unittest
from pathlib import Path

from tests.test_native_team import HOST, ROOT, SRC, compiler

MATCH = (SRC / "native_match.cpp").read_text(encoding="utf-8")


def runs(test: unittest.TestCase, source: str) -> None:
    with tempfile.TemporaryDirectory() as tmp:
        exe = Path(tmp) / "test.exe"
        done = subprocess.run([compiler(), "-std=c++20", "-Wall", "-Wextra", "-Werror", "-I", str(ROOT / "runtime" / "include"),
                               str(ROOT / "tools/tests/cpp" / source), "-o", str(exe)], capture_output=True, text=True)
        test.assertEqual(done.returncode, 0, done.stderr)
        run = subprocess.run([str(exe)], capture_output=True, text=True, timeout=60)
        test.assertEqual(run.returncode, 0, run.stdout + run.stderr)


class NativeMatch(unittest.TestCase):
    def test_wired(self):
        self.assertIn("src/native_match.cpp", (ROOT / "runtime" / "CMakeLists.txt").read_text(encoding="utf-8"))
        self.assertIn("src/native_prematch.cpp", (ROOT / "runtime" / "CMakeLists.txt").read_text(encoding="utf-8"))
        self.assertIn("native_prematch_install_hooks();", (SRC / "mods.cpp").read_text(encoding="utf-8"))
        self.assertIn("src/native_stats.cpp", (ROOT / "runtime" / "CMakeLists.txt").read_text(encoding="utf-8"))
        self.assertIn("native_stats_install_hooks();", (SRC / "mods.cpp").read_text(encoding="utf-8"))
        self.assertIn("src/native_order.cpp", (ROOT / "runtime" / "CMakeLists.txt").read_text(encoding="utf-8"))
        self.assertIn("native_order_install_hooks();", (SRC / "mods.cpp").read_text(encoding="utf-8"))
        self.assertIn("src/native_gains.cpp", (ROOT / "runtime" / "CMakeLists.txt").read_text(encoding="utf-8"))
        self.assertIn("native_gains_install_hooks();", (SRC / "mods.cpp").read_text(encoding="utf-8"))
        self.assertIn("native_match_install_hooks();", (SRC / "mods.cpp").read_text(encoding="utf-8"))
        self.assertIn('#include "match_hud.h"', (ROOT / "runtime" / "ui" / "ui.cpp").read_text(encoding="utf-8"))

    def test_only_in_widescreen_when_asked(self):
        self.assertIn("bool g_on = false;", MATCH)
        enable = re.search(r"native_match_enable\((.*?)\);", HOST, re.S).group(1)
        for needed in ("asked", "!g_video.phone", "!online_rules()", "!g_replay.active", "g_video.overlay",
                       "g_video.widescreen > 0", "!g_video.swap"):
            self.assertIn(needed, enable)

    def test_nothing_the_ds_hides(self):
        """The commands both sides have chosen and the results worked out before their scene are not read."""
        for secret in ("0x021319C8", "0x021319CA", "0x02130BC8", "0x02130BCA"):  # IE2, IE1
            self.assertNotIn(secret, MATCH)
        for offset in ("0x13u", "0x14u"):  # a duel's results
            self.assertNotIn(f"rd8(at + {offset})", MATCH)
            self.assertNotIn(f"rd8(duel + {offset})", MATCH)

    def test_writes_only_its_own_stack(self):
        body = MATCH[MATCH.index("class Question"):MATCH.index("MatchBar bar_of")]
        outside = MATCH.replace(body, "")
        self.assertEqual(re.findall(r"\bwr(?:8|16|32)\([^;]*;", outside), ["wr32(why, 0);"])

    @unittest.skipUnless(compiler(), "no C++ compiler")
    def test_compiles(self):
        for game in ("ie1", "ie1en", "ie1es", "ie1it", "ie2fr", "ie2en", "ie2es", "ie2it", "ie1jp"):
            with self.subTest(game):
                done = subprocess.run(
                    [compiler(), "-std=c++20", "-fsyntax-only", "-Wall", "-Wextra", "-Werror",
                     f'-DNTR_GAME_HEADER="game_{game}.h"', "-I", str(ROOT / "runtime" / "include"), "-I", str(SRC),
                     str(SRC / "native_match.cpp"), str(SRC / "native_prematch.cpp"),
                     str(SRC / "native_stats.cpp"), str(SRC / "native_order.cpp"), str(SRC / "native_gains.cpp")], capture_output=True, text=True)
                self.assertEqual(done.returncode, 0, done.stderr)

    @unittest.skipUnless(compiler(), "no C++ compiler")
    def test_logic(self):
        runs(self, "match_hud_test.cpp")

    @unittest.skipUnless(compiler(), "no C++ compiler")
    def test_who_meets_whom(self):
        runs(self, "prematch_rules_test.cpp")


if __name__ == "__main__":
    unittest.main()
