"""Match difficulty (roadmap 4.1.d, runtime/src/match_ai.cpp, docs/modding/MATCH-AI.md).

tools/tests/cpp/match_ai_test.cpp compiles match_ai.cpp with memory.cpp and io.cpp against IE2's
addresses (game_ie2fr.h), then IE1's (game_ie1.h) and IE1 Japan's (game_ie1jp.h), and checks, in a fake match, that normal changes nothing, that hard and
expert move only the rivals' orders in open play, that MatchStats_Reset scales only the rivals'
base stats and that the rivals' decisions (shots, pass receivers) follow the level. The other
checks are static: the setting's default, the pause menu (hidden online), the runtime's hooks,
the European cartridges' addresses (IE2 and IE1) and the six languages.
"""
import os
import subprocess
import tempfile
import unittest
from pathlib import Path

from .test_sound_mixer import ROOT, _compiler


@unittest.skipUnless(_compiler(), "no C++ compiler")
class MatchAiCppTest(unittest.TestCase):
    def test_fake_match(self):
        self.fake_match("game_ie2fr.h")

    def test_fake_match_ie1(self):
        self.fake_match("game_ie1.h")

    def test_fake_match_ie1_japan(self):
        self.fake_match("game_ie1jp.h")

    def fake_match(self, header):
        src = ROOT / "runtime" / "src"
        with tempfile.TemporaryDirectory() as tmp:
            exe = Path(tmp) / ("match_ai_test.exe" if os.name == "nt" else "match_ai_test")
            build = subprocess.run(
                [_compiler(), "-std=c++20", "-O1", "-Wall", "-Wextra", "-Werror",
                 f"-DNTR_GAME_HEADER=\"{header}\"",
                 "-I", ROOT / "runtime" / "include", "-I", src,
                 src / "memory.cpp", src / "io.cpp", src / "match_ai.cpp",
                 ROOT / "tools" / "tests" / "cpp" / "match_ai_test.cpp", "-o", exe],
                capture_output=True, text=True)
            self.assertEqual(build.returncode, 0, build.stderr)
            run = subprocess.run([exe], capture_output=True, text=True, timeout=60)
            self.assertEqual(run.returncode, 0, run.stdout + run.stderr)
            self.assertIn("ok", run.stdout)


class MatchAiStaticTest(unittest.TestCase):
    def test_default_is_normal_in_both_templates(self):
        text = (ROOT / "runtime" / "src" / "config.cpp").read_text(encoding="utf-8")
        self.assertEqual(text.count("\nmatch_difficulty = normal\n"), 2)

    def test_pause_menu_hides_it_online(self):
        ui = (ROOT / "runtime" / "ui" / "ui.cpp").read_text(encoding="utf-8")
        features = ui[ui.index("void general_port_features()"):ui.index("void general_page()")]
        self.assertIn('"match_difficulty", {"normal", "hard", "expert"}', features)
        self.assertIn("if (!g_session.options.online) general_port_features();", ui)
        host = (ROOT / "runtime" / "src" / "host.cpp").read_text(encoding="utf-8")
        self.assertIn("match_ai_set_level(online_rules() ? 0 :", host)

    def test_hooks_on_ie2(self):
        # The runtime hooks the game's routines itself (match_ai_hooks.cpp, mod_hooks.h), installed
        # before the native mods; MatchStats_Reset is no longer a generated hle hook.
        self.assertNotIn("match_stats_reset", (ROOT / "config" / "ie2fr" / "hle.tsv").read_text(encoding="utf-8"))
        names = (ROOT / "config" / "ie2fr" / "names.tsv").read_text(encoding="utf-8")
        self.assertIn("main\t0x02083760\tMatchStats_Reset\t", names)
        mods = (ROOT / "runtime" / "src" / "mods.cpp").read_text(encoding="utf-8")
        apply = mods[mods.index("void mods_apply() {"):]
        self.assertLess(apply.index("match_ai_install_hooks();"), apply.index("apply_mods();"))
        hooks = (ROOT / "runtime" / "src" / "match_ai_hooks.cpp").read_text(encoding="utf-8")
        for name in ("STATS_RESET", "SHOT_ZONE", "SHOT_CHANCE", "PASS_SCORE", "PASS_TARGET"):
            self.assertIn(f"add(NTR_MATCH_FN_{name},", hooks)
        self.assertIn("src/match_ai_hooks.cpp",
                      (ROOT / "runtime" / "CMakeLists.txt").read_text(encoding="utf-8"))

    def test_european_cartridges_are_ported(self):
        # ie2fr's addresses moved by each cartridge's bss/overlay shift (tools/port_addresses.py
        # agreed on every reference); main's routines stay where they are.
        shifts = {"ie2en": 0x620, "ie2it": 0x3C0, "ie2es": 0x1E0}
        fr = (ROOT / "runtime" / "src" / "game_ie2fr.h").read_text(encoding="utf-8")
        for game, shift in shifts.items():
            text = (ROOT / "runtime" / "src" / f"game_{game}.h").read_text(encoding="utf-8")
            for name, address in (("NTR_MATCH_ROSTER", 0x020E0300), ("NTR_MATCH_BALL", 0x020C4940),
                                  ("NTR_MATCH_PLAY_CLASS", 0x0212A908), ("NTR_MATCH_PLAY_MANAGER_PTR", 0x020C44F0)):
                self.assertIn(f"#define {name} 0x{address - shift:08X}u", text, f"{game} {name}")
                self.assertIn(f"#define {name} 0x{address:08X}u", fr)
            self.assertIn(f'#define NTR_MATCH_FN_SHOT_ZONE "ov094:0x{0x02182CE8 - shift:08x}"', text)
            for routine in ('"0x02083760"', '"0x020700a4"', '"0x0206866c"', '"0x02068294"', "0x0207B470u"):
                self.assertIn(routine, text)

    def test_ie1_cartridges_are_ported(self):
        # The French IE1 (measured in a match) moved by each cartridge's bss/overlay shift
        # (tools/port_addresses.py --from ie1, every reference agreeing); ShotZone is in overlay 87.
        shifts = {"ie1": 0, "ie1en": 0x560, "ie1it": 0x200, "ie1es": 0x120}
        for game, shift in shifts.items():
            text = (ROOT / "runtime" / "src" / f"game_{game}.h").read_text(encoding="utf-8")
            for name, address in (("NTR_MATCH_ROSTER", 0x020E09E0), ("NTR_MATCH_BALL", 0x020C4E80),
                                  ("NTR_MATCH_PLAY_CLASS", 0x02129AF4), ("NTR_MATCH_PLAY_MANAGER", 0x02197960)):
                self.assertIn(f"#define {name} 0x{address - shift:08X}u", text, f"{game} {name}")
            self.assertIn(f'#define NTR_MATCH_FN_SHOT_ZONE "ov087:0x{0x0217EDD8 - shift:08x}"', text)
            for routine in ('"0x02081b44"', '"0x0206f09c"', '"0x020678d0"', '"0x020674f8"', "0x02079E90u"):
                self.assertIn(routine, text)
            self.assertIn("#define NTR_MATCH_KEEPER_FLAG 0x80u", text)

    def test_six_languages(self):
        for lang in ("fr", "it", "ja", "es", "de"):
            rows = dict(line.split("\t", 1) for line in
                        (ROOT / "runtime" / "ui" / "lang" / f"{lang}.tsv").read_text(encoding="utf-8").splitlines()
                        if "\t" in line and not line.startswith("#"))
            for key in ("Match difficulty", "Hard", "Expert"):
                self.assertTrue(rows.get(key, "").strip(), f"{lang}: {key}")
        fr = (ROOT / "runtime" / "ui" / "lang" / "fr.tsv").read_text(encoding="utf-8")
        self.assertIn("Match difficulty\tDifficulté des matchs", fr)


if __name__ == "__main__":
    unittest.main()
