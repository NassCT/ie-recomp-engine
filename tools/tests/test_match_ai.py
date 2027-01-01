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
from concurrent.futures import ThreadPoolExecutor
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
                 src / "memory.cpp", src / "io.cpp", src / "match_ai.cpp", src / "match_brain.cpp",
                 ROOT / "tools" / "tests" / "cpp" / "match_ai_test.cpp", "-o", exe],
                capture_output=True, text=True)
            self.assertEqual(build.returncode, 0, build.stderr)
            run = subprocess.run([exe], capture_output=True, text=True, timeout=60)
            self.assertEqual(run.returncode, 0, run.stdout + run.stderr)
            self.assertIn("ok", run.stdout)

    def test_duel_hooks_ie2(self):
        self.duel_hooks("game_ie2fr.h")

    def test_duel_hooks_ie1(self):
        self.duel_hooks("game_ie1.h")

    def duel_hooks(self, header):
        # The hooks themselves, on a fake game whose routines answer from tables.
        src = ROOT / "runtime" / "src"
        with tempfile.TemporaryDirectory() as tmp:
            exe = Path(tmp) / ("match_duels_test.exe" if os.name == "nt" else "match_duels_test")
            build = subprocess.run(
                [_compiler(), "-std=c++20", "-O1", "-Wall", "-Wextra", "-Werror",
                 f"-DNTR_GAME_HEADER=\"{header}\"", "-I", ROOT / "runtime" / "include", "-I", src,
                 src / "memory.cpp", src / "io.cpp", src / "match_ai.cpp", src / "match_brain.cpp", src / "match_ai_hooks.cpp",
                 ROOT / "tools" / "tests" / "cpp" / "match_duels_test.cpp", "-o", exe],
                capture_output=True, text=True)
            self.assertEqual(build.returncode, 0, build.stderr)
            run = subprocess.run([exe], capture_output=True, text=True, timeout=60)
            self.assertEqual(run.returncode, 0, run.stdout + run.stderr)
            self.assertIn("ok", run.stdout)

    def test_changed_rules(self):
        # match_rules.cpp on a fake game; with a word in the command line, without the setting.
        src = ROOT / "runtime" / "src"
        with tempfile.TemporaryDirectory() as tmp:
            exe = Path(tmp) / ("match_rules_test.exe" if os.name == "nt" else "match_rules_test")
            build = subprocess.run(
                [_compiler(), "-std=c++20", "-O1", "-Wall", "-Wextra", "-Werror",
                 "-DNTR_GAME_HEADER=\"game_ie1.h\"", "-I", ROOT / "runtime" / "include", "-I", src,
                 src / "memory.cpp", src / "io.cpp", src / "match_rules.cpp",
                 ROOT / "tools" / "tests" / "cpp" / "match_rules_test.cpp", "-o", exe],
                capture_output=True, text=True)
            self.assertEqual(build.returncode, 0, build.stderr)
            plain = {k: v for k, v in os.environ.items() if k != "NTR_MATCH_RULES"}
            for args, env in (([], {**plain, "NTR_MATCH_RULES": "luck 50"}), (["off"], plain)):
                run = subprocess.run([exe, *args], capture_output=True, text=True, timeout=60, env=env)
                self.assertEqual(run.returncode, 0, run.stdout + run.stderr)
                self.assertEqual(run.stdout, "ok\n")

    def test_chained_shots(self):
        # The list of techniques and the line of a shot, without a game (docs/modding/MATCH-AI.md "Chained shots").
        src = ROOT / "runtime" / "src"
        with tempfile.TemporaryDirectory() as tmp:
            exe = Path(tmp) / ("match_chain_test.exe" if os.name == "nt" else "match_chain_test")
            build = subprocess.run(
                [_compiler(), "-std=c++20", "-O1", "-Wall", "-Wextra", "-Werror", "-I", ROOT / "runtime" / "include", "-I", src,
                 "-DNTR_GAME_HEADER=\"game_ie1jp.h\"", "-DNTR_GAME_ID=\"ie1jp\"",
                 ROOT / "tools" / "tests" / "cpp" / "match_chain_test.cpp", "-o", exe],
                capture_output=True, text=True)
            self.assertEqual(build.returncode, 0, build.stderr)
            run = subprocess.run([exe], capture_output=True, text=True, timeout=60)
            self.assertEqual(run.stdout, "ok\n", run.stderr)

    def test_hooks_compile_for_every_game(self):
        # A cartridge without some of the addresses (the Japanese IE1 has no duel command yet) must still build,
        # with and without the trials of duels.
        src = ROOT / "runtime" / "src"
        games = sorted(p.name for p in (ROOT / "config").iterdir() if (p / "dumps.json").is_file())
        self.assertIn("ie1jp", games)

        def check(task):
            game, extra = task
            done = subprocess.run(
                [_compiler(), "-std=c++20", "-fsyntax-only", "-Wall", "-Wextra", "-Werror", *extra,
                 f"-DNTR_GAME_HEADER=\"game_{game}.h\"", f"-DNTR_GAME_ID=\"{game}\"",
                 "-I", ROOT / "runtime" / "include", "-I", src, src / "match_ai_hooks.cpp", src / "match_chain.cpp"],
                capture_output=True, text=True)
            return f"{game} {extra}: {done.stderr}" if done.returncode else ""

        tasks = [(game, extra) for game in games for extra in ([], ["-DNTR_MATCH_TRIAL"])]
        with ThreadPoolExecutor(os.cpu_count() or 2) as pool:
            self.assertEqual([m for m in pool.map(check, tasks) if m], [])


class MatchAiStaticTest(unittest.TestCase):
    def test_default_is_normal_in_both_templates(self):
        text = (ROOT / "runtime" / "src" / "config.cpp").read_text(encoding="utf-8")
        self.assertEqual(text.count("\nmatch_difficulty = normal\n"), 2)

    def test_pause_menu_hides_it_online(self):
        ui = (ROOT / "runtime" / "ui" / "ui.cpp").read_text(encoding="utf-8")
        features = ui[ui.index("void match_difficulty_row("):ui.index("void game_page()")]
        self.assertIn('"match_difficulty", {"normal", "hard", "expert"}', features)
        self.assertIn("if (g_session.options.match_difficulty) match_difficulty_row();", ui)
        host = (ROOT / "runtime" / "src" / "host.cpp").read_text(encoding="utf-8")
        self.assertIn("match_ai_set_level(online_rules() || versus_on() || wm_link() != nullptr ? 0 :", host)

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

    def test_duel_commands_are_ported(self):
        # The three routines that pick a rival's command and what they ask: main's sit at the same place on
        # every cartridge of a game, overlay 15's and the work area move with the bss.
        games = {
            "ie2fr": (0, 0x020E8720, 0x02144D18, 0x02145F58, 0xC1C, 0xC28, 0x119CE, "0x02076058"),
            "ie2en": (0x620, 0x020E8720, 0x02144D18, 0x02145F58, 0xC1C, 0xC28, 0x119CE, "0x02076058"),
            "ie2it": (0x3C0, 0x020E8720, 0x02144D18, 0x02145F58, 0xC1C, 0xC28, 0x119CE, "0x02076058"),
            "ie2es": (0x1E0, 0x020E8720, 0x02144D18, 0x02145F58, 0xC1C, 0xC28, 0x119CE, "0x02076058"),
            "ie1": (0, 0x020E8E00, 0x02143500, 0x02144758, 0xBB8, 0xBC4, 0x11902, "0x02074f90"),
            "ie1en": (0x560, 0x020E8E00, 0x02143500, 0x02144758, 0xBB8, 0xBC4, 0x11902, "0x02074f90"),
            "ie1it": (0x200, 0x020E8E00, 0x02143500, 0x02144758, 0xBB8, 0xBC4, 0x11902, "0x02074f90"),
            "ie1es": (0x120, 0x020E8E00, 0x02143500, 0x02144758, 0xBB8, 0xBC4, 0x11902, "0x02074f90"),
        }
        for game, (shift, state, shot, keeper, commands, types, story, duel) in games.items():
            text = (ROOT / "runtime" / "src" / f"game_{game}.h").read_text(encoding="utf-8")
            asked = ((0x020750A8, 0x0206A130, 0x0207749C, 0x0207B888) if game.startswith("ie2") else
                     (0x02074210, 0x02069394, 0x0207620C, 0x0207A2A8))
            for name, address in zip(("TECHNIQUES", "POWER", "DUEL", "KEEPER_OF"), asked):
                self.assertIn(f"#define NTR_MATCH_FN_{name} 0x{address:08X}u", text, game)
            for line in (f"#define NTR_MATCH_STATE 0x{state - shift:08X}u",
                         f'#define NTR_MATCH_FN_SHOT_COMMAND "ov015:0x{shot - shift:08x}"',
                         f'#define NTR_MATCH_FN_KEEPER_COMMAND "ov015:0x{keeper - shift:08x}"',
                         f'#define NTR_MATCH_FN_DUEL_COMMAND "{duel}"',
                         f"#define NTR_MATCH_COMMANDS 0x{commands:X}u", f"#define NTR_MATCH_DUEL_TYPES 0x{types:X}u",
                         f"#define NTR_MATCH_STORY_SHOT 0x{story:X}u", "#define NTR_MATCH_KEEPER_FLAG 0x80u"):
                self.assertIn(line, text, game)

    def test_changed_rules_are_ported(self):
        # The five routines of match_rules.cpp: main's stay where they are, the overlays' move with the bss.
        for game, shift in (("ie1", 0), ("ie1en", 0x560), ("ie1it", 0x200), ("ie1es", 0x120),
                            ("ie2fr", 0), ("ie2en", 0x620), ("ie2it", 0x3C0), ("ie2es", 0x1E0)):
            power, bonus, resolve, reach, tired = (
                (0x0206A130, 0x0206CE8C, 0x0217DA60, 0x021445C8, 0x0207B974) if game.startswith("ie2") else
                (0x02069394, 0x0206C0C0, 0x02179B58, 0x02142DB0, 0x0207A394))
            overlay = "ov094" if game.startswith("ie2") else "ov087"
            text = (ROOT / "runtime" / "src" / f"game_{game}.h").read_text(encoding="utf-8")
            for line in (f'#define NTR_MATCH_FN_POWER_HOOK "0x{power:08x}"', f'#define NTR_MATCH_FN_BONUS "0x{bonus:08x}"',
                         f'#define NTR_MATCH_FN_RESOLVE "{overlay}:0x{resolve - shift:08x}"',
                         f'#define NTR_MATCH_FN_RANGE_HOOK "ov015:0x{reach - shift:08x}"',
                         f"#define NTR_MATCH_FN_TIRED 0x{tired:08X}u"):
                self.assertIn(line, text, game)

    def test_duel_commands_leave_the_story_alone(self):
        hooks = (ROOT / "runtime" / "src" / "match_ai_hooks.cpp").read_text(encoding="utf-8")
        for name in ("DUEL", "SHOT", "KEEPER"):
            self.assertIn(f"add(NTR_MATCH_FN_{name}_COMMAND, IE_HOOK_POST,", hooks)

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
