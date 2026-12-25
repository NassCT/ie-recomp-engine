"""The native port, steps 2 and 3 (roadmap 4.9, docs: the native port study): the game's file layer
(runtime/src/game_files.h) and the native stylus point (runtime/src/arm7_input.cpp, native_touch).

Compiles and runs tools/tests/cpp/game_files_test.cpp (FilePlacer: where replaced files are mapped),
checks that the mods, the HD text, the sound streams and the online looks read the game's files
through the layer only, and that every IE1 (European) and IE2 config hooks TP_GetCalibratedPoint.
"""
from __future__ import annotations

import os
import re
import shutil
import subprocess
import tempfile
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
SRC = ROOT / "runtime" / "src"
TOUCH_GAMES = ("ie1", "ie1en", "ie1it", "ie1es", "ie2fr", "ie2en", "ie2it", "ie2es")


def _compiler() -> str | None:
    for name in ("c++", "g++", "clang++"):
        if shutil.which(name):
            return name
    return None


@unittest.skipUnless(_compiler(), "no C++ compiler")
class FilePlacerTest(unittest.TestCase):
    def test_unit_suite(self) -> None:
        with tempfile.TemporaryDirectory() as tmp:
            exe = Path(tmp) / ("game_files.exe" if os.name == "nt" else "game_files")
            cmd = [_compiler(), "-std=c++20", "-O1", "-Wall", "-Wextra", "-Werror", "-I", str(ROOT / "runtime" / "include"),
                   "-I", str(SRC), str(ROOT / "tools" / "tests" / "cpp" / "game_files_test.cpp"), "-o", str(exe)]
            build = subprocess.run(cmd, capture_output=True, text=True)
            self.assertEqual(build.returncode, 0, build.stderr)
            run = subprocess.run([str(exe)], capture_output=True, text=True, timeout=60)
            self.assertEqual(run.returncode, 0, run.stdout + run.stderr)
            self.assertEqual(run.stdout.strip(), "ok")


class FileLayerUseTest(unittest.TestCase):
    def test_only_the_layer_walks_the_file_tables(self) -> None:
        for path in sorted(SRC.glob("*.cpp")):
            if path.name in ("game_files.cpp", "nitro.cpp"):
                continue
            with self.subTest(file=path.name):
                self.assertNotIn("nitro_files(", path.read_text(encoding="utf-8"))

    def test_mods_replace_files_through_the_layer(self) -> None:
        mods = (SRC / "mods.cpp").read_text(encoding="utf-8")
        self.assertIn("game_file_replace(", mods)
        self.assertIn("game_files_commit();", mods)
        self.assertIn("game_files_load_loose(", mods)
        self.assertNotIn("rom_override(fat_offset", mods)  # the FAT copy belongs to the layer

    def test_mods_that_change_the_game_are_off_online(self) -> None:
        # A randomizer changed the online game too (2026-12-22): its mod is a data mod, not a native one.
        mods = (SRC / "mods.cpp").read_text(encoding="utf-8")
        apply = mods[mods.index("AppliedMods apply_mods() {"):]
        self.assertIn("if (online && (!mod.files.empty() || !mod.overlays.empty() || !mod.program.empty() || !mod.data.is_null()))", apply)
        self.assertLess(apply.index("if (online &&"), apply.index("resolve(g_mods"))
        self.assertIn("host_online_session() ? 0 : game_files_load_loose(", apply)

    def test_native_mods_reach_the_layer(self) -> None:
        api = (ROOT / "runtime" / "include" / "ntr" / "ie_mod_api.h").read_text(encoding="utf-8")
        table = api[api.index("typedef struct IeModApi"):api.index("} IeModApi;")]
        # Appended after overlay_at, the last member of version 1.0: older mods keep their layout.
        self.assertLess(table.index("overlay_at"), table.index("(*file_size)"))
        self.assertLess(table.index("(*file_size)"), table.index("(*file_read)"))
        self.assertLess(table.index("(*file_read)"), table.index("(*file_replace)"))
        native = (SRC / "mods_native.cpp").read_text(encoding="utf-8")
        for name in ("file_size", "file_read", "file_replace"):
            self.assertIn(f"a.{name} = api_{name};", native)
        self.assertIn("if (!mod->initialising) return IE_ERR_TOO_LATE;", native[native.index("int32_t api_file_replace"):])

    def test_layer_is_built(self) -> None:
        self.assertIn("src/game_files.cpp", (ROOT / "runtime" / "CMakeLists.txt").read_text(encoding="utf-8"))


class NativeTouchHookTest(unittest.TestCase):
    def test_every_ie1_ie2_config_hooks_the_calibrated_point(self) -> None:
        for game in TOUCH_GAMES:
            with self.subTest(game=game):
                rows = [line.split("\t") for line in
                        (ROOT / "config" / game / "hle.tsv").read_text(encoding="utf-8").splitlines()
                        if line and not line.startswith("#")]
                self.assertEqual({r[0]: r[1] for r in rows if len(r) >= 2}.get("TP_GetCalibratedPoint"), "native_touch")
                self.assertIn("\tTP_GetCalibratedPoint\t", (ROOT / "config" / game / "names.tsv").read_text(encoding="utf-8"))

    def test_hook_is_defined_and_off_by_default(self) -> None:
        text = (SRC / "arm7_input.cpp").read_text(encoding="utf-8")
        self.assertIn("void hle_native_touch(Cpu& c, GuestFn orig)", text)
        body = text[text.index("NativeTouch native_touch_mode()"):]
        body = body[:body.index("}();")]
        self.assertRegex(body, re.compile(r"return NativeTouch::Off;\s*$"))


if __name__ == "__main__":
    unittest.main()
