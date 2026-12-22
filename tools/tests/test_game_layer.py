"""The game layer (runtime/game): the tables made from layout/*.tsv and symbols.tsv are up to date and
sound, the save file and the vault keep every byte (tools/tests/cpp/save_file_test.cpp,
save_vault_test.cpp, game_state_test.cpp, on made-up data, standard and ASan/UBSan), and the names
carried between the cartridges agree with what is committed.

IE_RECOMP_SAVES=<folder> also takes every real .sav of a folder there and back (none is in the
repository; skipped without it)."""
from __future__ import annotations

import os
import re
import subprocess
import tempfile
import unittest
from pathlib import Path

import carry_names
import game_layout
import release

from .test_save_store import _asan_works, _compiler

ROOT = Path(__file__).resolve().parents[2]
LAYER = ROOT / "runtime" / "game"
CPP = ROOT / "tools" / "tests" / "cpp"
EUROPEAN = ("ie1", "ie1en", "ie1it", "ie1es", "ie2fr", "ie2en", "ie2it", "ie2es")


def build(test: str, exe: Path, flags: tuple[str, ...] = ()) -> None:
    sources = [LAYER / f"{n}.cpp" for n in ("layout", "save_file", "save_vault", "state") if n != "save_vault" or "vault" in test]
    done = subprocess.run([_compiler(), "-std=c++20", "-O1", "-g", "-Wall", "-Wextra", "-Werror", *flags,
                           "-I", str(ROOT / "runtime" / "include"), str(CPP / test), *map(str, sources),
                           str(ROOT / "runtime" / "src" / "json.cpp"), "-o", str(exe)], capture_output=True, text=True)
    if done.returncode:
        raise AssertionError(done.stderr)


@unittest.skipUnless(_compiler(), "no C++ compiler")
class GameLayerCppTest(unittest.TestCase):
    def _suite(self, test: str, *args: str) -> None:
        for flags in ((), ("-fsanitize=address,undefined", "-fno-sanitize-recover=all")):
            if flags and not _asan_works(_compiler()):
                continue
            with self.subTest(flags=flags), tempfile.TemporaryDirectory() as tmp:
                exe = Path(tmp) / ("suite.exe" if os.name == "nt" else "suite")
                build(test, exe, flags)
                run = subprocess.run([str(exe), *(a.replace("TMP", tmp) for a in args)], capture_output=True, text=True,
                                     encoding="utf-8", timeout=600)
                self.assertEqual((run.returncode, run.stdout.strip()), (0, "ok"), run.stdout + run.stderr)

    def test_save_file(self) -> None:
        self._suite("save_file_test.cpp")

    def test_save_vault(self) -> None:
        self._suite("save_vault_test.cpp", "TMP/vault")

    def test_state(self) -> None:
        self._suite("game_state_test.cpp")

    @unittest.skipUnless(os.environ.get("IE_RECOMP_SAVES"), "IE_RECOMP_SAVES not set")
    def test_real_saves(self) -> None:
        saves = sorted(Path(os.environ["IE_RECOMP_SAVES"]).rglob("*.sav"))
        self.assertTrue(saves)
        with tempfile.TemporaryDirectory() as tmp:
            exe = Path(tmp) / "suite"
            build("save_file_test.cpp", exe)
            for save in saves:
                run = subprocess.run([str(exe), "roundtrip", str(save)], capture_output=True, text=True, timeout=60)
                self.assertTrue(run.stdout.startswith("same "), save.name)


class KitTest(unittest.TestCase):
    def test_the_kit_finds_the_layer(self) -> None:
        """In the players' kit the sources are laid out otherwise (tools/release.py): every file is there
        once, and every #include "../game/..." finds its header."""
        names = [p.name for folder in ("src", "game") for p in (ROOT / "runtime" / folder).glob("*.cpp")]
        self.assertEqual(len(names), len(set(names)), "two sources of the kit's runtime/ have the same name")
        with tempfile.TemporaryDirectory() as tmp:
            sdk = Path(tmp)
            for src, dst, patterns in release.SDK_SOURCES:
                release.copy_tree(ROOT / src, sdk / dst, patterns)
            found = 0
            for source in [*(sdk / "runtime").iterdir(), *(sdk / "game").rglob("*.h")]:
                for header in re.findall(r'^#include "([^"]+)"', source.read_text(encoding="utf-8"), re.M):
                    if header.startswith("../game/") or source.parent != sdk / "runtime":
                        self.assertTrue((source.parent / header).exists(), f"{source.name}: {header}")
                        found += 1
            self.assertGreater(found, 20)


class LayoutTest(unittest.TestCase):
    def test_layouts_are_sound(self) -> None:
        for game in game_layout.GAMES:
            layout = game_layout.read_layout(game)  # checks sizes, overlaps, the order of the blocks
            s = game_layout.share(layout)
            self.assertLess(s["unknown"], 16, game)  # every byte's origin is known
            self.assertGreater(s["confirmed"], 6000, game)

    def test_the_two_games_name_the_same_things_alike(self) -> None:
        one, two = ({f.path: f for f in game_layout.read_layout(g).fields} for g in game_layout.GAMES)
        for path in one.keys() & two.keys():
            self.assertEqual((one[path].type, one[path].count), (two[path].type, two[path].count), path)
        self.assertLessEqual(set(two) - set(one), {"header.unlocked", "options.volume_a", "options.volume_b", "sound.effects",
                                                   "sound.music_number", "players_away"})

    def test_a_wrong_table_is_refused(self) -> None:
        text = (LAYER / "layout" / "ie1.tsv").read_text(encoding="utf-8")
        for old, new in (("profile.money\t0x04D4", "profile.money\t0x04D5"), ("u32\t1\tconfirmed\t1/60", "u33\t1\tconfirmed\t1/60"),
                         ("block\ttail\t0x7DD4\t0x30", "block\ttail\t0x7DD4\t0x31")):
            self.assertIn(old, text)
            with tempfile.TemporaryDirectory() as tmp:
                path = Path(tmp) / "ie1.tsv"
                path.write_text(text.replace(old, new), encoding="utf-8")
                with self.assertRaises(game_layout.LayoutError):
                    game_layout.read_layout("ie1", path)

    def test_places_move_with_the_cartridge(self) -> None:
        """The four IE1 cartridges differ by a constant shift of their data (docs/online/IE1-HOOKS.md)."""
        french = game_layout.place_macros("ie1")
        self.assertEqual(french["NTR_PLACE_MAP"], 0x020D4808)
        self.assertEqual(game_layout.place_macros("ie2fr")["NTR_MATCH_GOALS"], 0x020FA078)
        for config, shift in (("ie1en", 0x560), ("ie1it", 0x200), ("ie1es", 0x120)):
            self.assertEqual(game_layout.place_macros(config), {n: a - shift for n, a in french.items()}, config)

    def test_generated_tables_are_up_to_date(self) -> None:
        for path, text in game_layout.outputs().items():
            self.assertEqual(path.read_text(encoding="utf-8"), text, f"run tools/game_layout.py gen ({path.name})")


class CarryNamesTest(unittest.TestCase):
    @classmethod
    def setUpClass(cls) -> None:
        cls.games, cls.matchers = carry_names.load((("ie1", "ie2fr"), ("ie1", "ie1en")))

    def test_functions_named_by_hand_in_both_games_are_paired(self) -> None:
        """The names given one by one long before this tool are its check: no pair contradicts them."""
        names = {g: carry_names.read_names(g) for g in self.games}
        for (a, b), matcher in self.matchers.items():
            where = {n: k for k, n in names[b].items()}
            agree = 0
            for key, name in names[a].items():
                m = matcher.matches.get(key)
                if m and m.confidence == "certain" and name in where and not name.startswith("blob_"):
                    self.assertEqual(m.dst, where[name], f"{a} -> {b}: {name}")
                    agree += 1
            self.assertGreater(agree, 380, f"{a} -> {b}")

    def test_most_functions_are_paired(self) -> None:
        for (a, b), least in ((("ie1", "ie2fr"), 11000), (("ie1", "ie1en"), 13000)):
            certain = sum(m.confidence == "certain" for m in self.matchers[(a, b)].matches.values())
            self.assertGreater(certain, least, f"{a} -> {b}")

    def test_accessor(self) -> None:
        pool = 0x020CB100
        get = [0xE59F0004, 0xE5900010, 0xE12FFF1E, pool]  # ldr r0, [pc, #4]; ldr r0, [r0, #16]; bx lr
        self.assertEqual(carry_names.accessor(get), ("Get", pool + 16, 4))
        self.assertEqual(carry_names.accessor([0xE59F0004, 0xE5C01003, 0xE12FFF1E, pool]), ("Set", pool + 3, 1))
        self.assertEqual(carry_names.accessor([0xE59F0004, 0xE1D001B2, 0xE12FFF1E, pool]), ("Get", pool + 0x12, 2))
        self.assertIsNone(carry_names.accessor([0xE59F0004, 0xE5910010, 0xE12FFF1E, pool]))  # another register
        self.assertIsNone(carry_names.accessor([0xE59F0004, 0xE5900010, 0xE1A00000, pool]))  # does not return
        self.assertEqual(carry_names.field_name("profile.play_frames"), "PlayFrames")
        self.assertEqual(carry_names.field_name("options.b_button"), "OptionsBButton")

    def test_the_save_chip_is_hooked_everywhere(self) -> None:
        wanted = {"SaveChip_IsPresent": "save_chip_present", "SaveChip_IsDone": "save_chip_done",
                  "SaveChip_Read": "save_chip_read", "SaveChip_Write": "save_chip_write",
                  "SaveChip_WriteAsync": "save_chip_write"}
        for game in EUROPEAN:
            hooks = dict(line.split("\t")[:2] for line in
                         (ROOT / "config" / game / "hle.tsv").read_text(encoding="utf-8").splitlines()
                         if line and not line.startswith("#"))
            names = carry_names.read_names(game)
            for name, hook in wanted.items():
                self.assertEqual(hooks.get(name), hook, game)
                self.assertIn(name, names.values(), game)


if __name__ == "__main__":
    unittest.main()
