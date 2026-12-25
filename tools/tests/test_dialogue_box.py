"""Our dialogue box (runtime/src/dialogue_view.cpp, runtime/ui/dialogue_box.h, docs/features/DIALOGUE-BOX.md): wired in
the engine, off where the game's own must stay, compiling for the games without it."""
import shutil
import subprocess
import unittest
from pathlib import Path


ROOT = Path(__file__).resolve().parents[2]
SRC = ROOT / "runtime" / "src"
HOST = (SRC / "host.cpp").read_text(encoding="utf-8")
VIEW = (SRC / "dialogue_view.cpp").read_text(encoding="utf-8")


def compiler():
    return next((c for c in ("c++", "g++", "clang++") if shutil.which(c)), None)


class DialogueBoxTest(unittest.TestCase):
    def test_wired(self):
        self.assertIn("src/dialogue_view.cpp", (ROOT / "runtime" / "CMakeLists.txt").read_text(encoding="utf-8"))
        self.assertIn("dialogue_view_install_hooks();", (SRC / "mods.cpp").read_text(encoding="utf-8"))
        self.assertIn("    apply_dialogue_box(jumped);", HOST)

    def test_the_game_keeps_its_own(self):
        """Where ours is not drawn, the game's must not be left out of the picture either."""
        start = HOST.index("void apply_dialogue_box(")
        rule = HOST[start:HOST.index("\n}\n", start)]
        for kept in ("!g_app.headless", "!g_video.phone", "!g_video.second_window", "!g_replay.active", "!online_rules()"):
            self.assertIn(kept, rule)

    def test_only_the_cartridges_tried(self):
        self.assertIn("#ifdef NTR_EUROPEAN", VIEW)  # game_address.h: where the four languages have it; not the Japanese one

    def test_both_renderers_leave_it_out(self):
        gpu3d = (SRC / "gpu3d.cpp").read_text(encoding="utf-8")
        for build in ("lift_polygons(gx.frozen, margin);", "lift_polygons(list, margin);"):
            self.assertIn(build, gpu3d)
        self.assertIn("p.count < 3 || p.lifted", gpu3d)

    def test_marked_when_the_game_sends_it(self):
        """What is left out never depends on the game's memory at the time the picture is made: its own box would flash."""
        gpu3d = (SRC / "gpu3d.cpp").read_text(encoding="utf-8")
        self.assertIn("p.lifted = g_lift && p.piece && p.count >= 3 && g_lift(p.piece);", gpu3d)
        rule = VIEW[VIEW.index("bool lifts("):]
        rule = rule[:rule.index("\n")]
        self.assertNotIn("rd32", rule)
        self.assertNotIn("read_kinds", rule)
        for hook in ("IE_HOOK_PRE, sprites_before", "IE_HOOK_POST, sprites_after"):
            self.assertIn(hook, VIEW)

    def test_the_audit_sees_every_picture(self):
        """tools/bot/interface_audit.py: the frame's own picture and those in between."""
        self.assertEqual(HOST.count("    audit_present();\n"), 2)

    def test_the_badge_follows_the_game(self):
        start = VIEW.index("== Piece::Arrow) {")
        read = VIEW[start:VIEW.index("}", start)]
        self.assertIn("out.waiting = true;", read)
        self.assertIn("out.beat =", read)

    @unittest.skipUnless(compiler(), "no C++ compiler")
    def test_compiles(self):
        for game in ("ie1", "ie1en", "ie1es", "ie1it", "ie1jp", "ie2fr", "ie2en", "ie2es", "ie2it"):
            with self.subTest(game=game):
                done = subprocess.run(
                    [compiler(), "-std=c++20", "-fsyntax-only", "-Wall", "-Wextra", "-Werror",
                     f'-DNTR_GAME_HEADER="game_{game}.h"', "-I", str(ROOT / "runtime" / "include"), "-I", str(SRC),
                     str(SRC / "dialogue_view.cpp")], capture_output=True, text=True)
                self.assertEqual(done.returncode, 0, done.stderr)


if __name__ == "__main__":
    unittest.main()
