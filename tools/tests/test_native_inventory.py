"""The menu's "Items", "Equipment", "Formation" and "Techniques" screens and its players index as pages of the window
(runtime/src/native_items.cpp, native_equipment.cpp, native_formation.cpp, native_techniques.cpp, native_index.cpp,
runtime/ui/items_page.h, equipment_page.h, formation_page.h, techniques_page.h, index_page.h, docs/features/NATIVE-SCREENS.md):
compiling for every game, and their rules.

- tools/tests/cpp/items_rules_test.cpp: who can take what, the order of the players, the buttons (items_rules.h).
- tools/tests/cpp/equipment_rules_test.cpp: what each place takes, what comes off, the buttons (equipment_rules.h).
- tools/tests/cpp/formation_rules_test.cpp: who changes place with whom, the arrows on the pitch (formation_rules.h).
- tools/tests/cpp/techniques_rules_test.cpp: the manuals, the partners, the buttons (techniques_rules.h).
- tools/tests/cpp/shop_rules_test.cpp: how many can be bought or sold, the buttons (shop_rules.h).
- tools/tests/cpp/train_rules_test.cpp: the prices and gains of a training spot, the buttons (train_rules.h).
- tools/tests/cpp/pass_rules_test.cpp: what passing a technique on costs, why it is refused, the buttons (pass_rules.h).
- tools/tests/cpp/scout_rules_test.cpp: the questions before a player found is recruited, the buttons (scout_rules.h).
- tools/tests/cpp/search_rules_test.cpp: what is asked of the search for players, the buttons (search_rules.h).
- tools/tests/cpp/index_rules_test.cpp: who is listed, the letters and the teams, what is new, the search (index_rules.h).
- tools/tests/cpp/blog_rules_test.cpp: the cursor, the posts not read (blog_rules.h).
- tools/tests/cpp/relations_rules_test.cpp: the tree and its links, who can join, the buttons (relations_rules.h).
"""
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
from test_native_team import ROOT, SRC, compiler

PAGES = ("items", "equipment", "formation", "techniques", "shop", "train", "pass", "scout", "search", "index", "blog", "records", "tally", "binder", "bracket", "save", "relations", "emblem", "shirts", "friendly", "join")
NO_RULES = ("records", "tally", "bracket", "emblem", "shirts", "friendly", "join")  # nothing to choose there
THEMED_ONLY = ("results",)  # drawn by runtime/ui/themed_tally.h
FLAGS = ["-std=c++20", "-Wall", "-Wextra", "-Werror", "-I", str(ROOT / "runtime" / "include"), "-I", str(SRC)]


class NativeInventoryTest(unittest.TestCase):
    def test_wired(self):
        cmake = (ROOT / "runtime" / "CMakeLists.txt").read_text(encoding="utf-8")
        ui = (ROOT / "runtime" / "ui" / "ui.cpp").read_text(encoding="utf-8")
        for page in PAGES:
            self.assertIn(f"src/native_{page}.cpp", cmake)
            self.assertIn(f'#include "{page}_page.h"', ui)
        for page in THEMED_ONLY:
            self.assertIn(f"src/native_{page}.cpp", cmake)

    @unittest.skipUnless(compiler(), "no C++ compiler")
    def test_compiles(self):
        for game, page in ((g, p) for g in ("ie1", "ie1en", "ie1es", "ie1it", "ie2fr", "ie2en", "ie2es", "ie2it", "ie1jp") for p in PAGES + THEMED_ONLY):
            with self.subTest(game=game, page=page):
                done = subprocess.run([compiler(), *FLAGS, "-fsyntax-only", f'-DNTR_GAME_HEADER="game_{game}.h"',
                                       str(SRC / f"native_{page}.cpp")], capture_output=True, text=True)
                self.assertEqual(done.returncode, 0, done.stderr)

    @unittest.skipUnless(compiler(), "no C++ compiler")
    def test_rules(self):
        for page in (p for p in PAGES if p not in NO_RULES):
            with self.subTest(page=page), tempfile.TemporaryDirectory() as tmp:
                exe = Path(tmp) / "test.exe"
                done = subprocess.run([compiler(), *FLAGS, '-DNTR_GAME_HEADER="game_ie2fr.h"',
                                       str(ROOT / f"tools/tests/cpp/{page}_rules_test.cpp"), "-o", str(exe)],
                                      capture_output=True, text=True)
                self.assertEqual(done.returncode, 0, done.stderr)
                run = subprocess.run([str(exe)], capture_output=True, text=True, timeout=60)
                self.assertEqual(run.returncode, 0, run.stdout + run.stderr)


if __name__ == "__main__":
    unittest.main()
