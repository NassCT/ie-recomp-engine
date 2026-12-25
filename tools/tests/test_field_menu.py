"""The field's menu and bag drawn by us (runtime/src/field_menu.cpp, runtime/ui/field_menu.h,
docs/features/FIELD-MENU.md): wired in the engine, off where the game's own must stay, compiling for the games without it."""
import re
import shutil
import subprocess
import unittest
from pathlib import Path


ROOT = Path(__file__).resolve().parents[2]
SRC = ROOT / "runtime" / "src"
HOST = (SRC / "host.cpp").read_text(encoding="utf-8")
MENU = (SRC / "field_menu.cpp").read_text(encoding="utf-8")


def compiler():
    return next((c for c in ("c++", "g++", "clang++") if shutil.which(c)), None)


def body(source, head):
    start = source.index(head)
    return source[start:source.index("\n}\n", start)]


class FieldMenuTest(unittest.TestCase):
    def test_wired(self):
        self.assertIn("src/field_menu.cpp", (ROOT / "runtime" / "CMakeLists.txt").read_text(encoding="utf-8"))
        self.assertIn("field_menu_install_hooks();", (SRC / "mods.cpp").read_text(encoding="utf-8"))
        frame = body(HOST, "void apply_dialogue_box(")
        self.assertIn("field_menu_frame(ours || themed, whole && !themed, jumped, !themed);", frame)
        # [video] theme: not on the phone's layout, in two windows, online, nor in a replay
        self.assertIn("const bool themed = whole && theme_setting() != PageTheme::None && !g_app.headless && g_video.renderer && !g_replay.active;", frame)

    def test_a_click_is_recorded_with_the_frame(self):
        self.assertIn("field_menu_clicked()", body(HOST, "int page_clicked()"))
        self.assertIn("replay_record(g_clock.frame, held_buttons(), pen_down(), g_in.touch_x, g_in.touch_y, page_clicked());", HOST)
        self.assertIn("if (s.area >= 0) press_page(s.area);", HOST)

    def test_a_replay_plays_the_same(self):
        """The game's DS menu is drawn in a replay: what is pressed for the game must not depend on who draws."""
        self.assertNotIn("g_on", body(MENU, "int menu_before("))

    def test_nothing_stays_hidden(self):
        """The sprites left out of the picture are shown again in the same call: a savestate must not keep them hidden."""
        draw = body(MENU, "int draw_instead(")
        self.assertLess(draw.index("hide("), draw.index("modhooks::call_original(call);"))
        self.assertLess(draw.index("modhooks::call_original(call);"), draw.index("wr8(at, opacity)"))

    def test_only_the_cartridges_tried(self):
        self.assertIn("#ifdef NTR_EUROPEAN", MENU)  # game_address.h: where the four languages have it; not the Japanese one

    def test_every_list_opened_is_known(self):
        for part in MENU.split("#if NTR_BP_GAME == 1")[1].split("#endif")[0].split("#else"):
            kinds = {int(k, 16) for k in re.findall(r"^\s*(?:constexpr List kLists\[\] = \{)?\{(0x[0-9A-F]+), k", part, re.M)}
            opened = {int(k, 16) for k in re.findall(r"\{Item::\w+, 0x[0-9A-F]+, \w+, (0x[0-9A-F]+)\}", part)}
            self.assertTrue(opened)
            self.assertEqual(opened, kinds)

    @unittest.skipUnless(compiler(), "no C++ compiler")
    def test_compiles(self):
        for game in ("ie1", "ie1en", "ie1es", "ie1it", "ie1jp", "ie2fr", "ie2en", "ie2es", "ie2it"):
            with self.subTest(game=game):
                done = subprocess.run(
                    [compiler(), "-std=c++20", "-fsyntax-only", "-Wall", "-Wextra", "-Werror",
                     f'-DNTR_GAME_HEADER="game_{game}.h"', "-I", str(ROOT / "runtime" / "include"), "-I", str(SRC),
                     str(SRC / "field_menu.cpp")], capture_output=True, text=True)
                self.assertEqual(done.returncode, 0, done.stderr)


if __name__ == "__main__":
    unittest.main()
