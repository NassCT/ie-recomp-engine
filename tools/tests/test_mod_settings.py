"""Mod options stored by the mod's id (runtime/src/mod_settings.cpp, roadmap 3.5).

tools/tests/cpp/mod_settings_test.cpp checks that a choice is stored as "<folder> / <option>",
that the keys older versions used ("<mod.ini name> / <option>", for the current name and the
names of mod.ini's former_names) are still read and moved under the id, that the id wins and
that a new choice clears the old keys. It also checks that the built-in HD text mod lists its
former names, so a font picked under "Texte HD" or "HD Text" is kept. Under a few seconds;
needs a C++20 compiler.
"""
import configparser
import os
import shutil
import subprocess
import tempfile
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]


def _compiler():
    for name in ("c++", "g++", "clang++"):
        if shutil.which(name):
            return name
    return None


class BuiltInModTest(unittest.TestCase):
    def test_hd_text_former_names(self):
        for game, folder in (("ie2fr", "TexteHD"), ("ie2en", "TexteHD-en"),
                             ("ie2it", "TexteHD-it"), ("ie2es", "TexteHD-es")):
            ini = configparser.ConfigParser(interpolation=None)
            ini.read(ROOT / "config" / game / "mods" / folder / "mod.ini", encoding="utf-8")
            former = [n.strip() for n in ini["mod"]["former_names"].split("|")]
            self.assertIn("Texte HD", former, game)
            self.assertIn("HD Text", former, game)


@unittest.skipUnless(_compiler(), "no C++ compiler")
class ModSettingsCppTest(unittest.TestCase):
    def test_mod_settings_cpp(self):
        src = ROOT / "runtime" / "src"
        with tempfile.TemporaryDirectory() as tmp:
            exe = Path(tmp) / ("mod_settings_test.exe" if os.name == "nt" else "mod_settings_test")
            build = subprocess.run(
                [_compiler(), "-std=c++20", "-Wall", "-Wextra", "-Werror", "-I", ROOT / "runtime" / "include",
                 "-I", src, src / "mod_settings.cpp", src / "json.cpp", src / "lang.cpp",
                 ROOT / "tools" / "tests" / "cpp" / "mod_settings_test.cpp", "-o", exe],
                capture_output=True, text=True)
            self.assertEqual(build.returncode, 0, build.stderr)
            run = subprocess.run([exe], capture_output=True, text=True, timeout=60)
            self.assertEqual(run.returncode, 0, run.stdout + run.stderr)


if __name__ == "__main__":
    unittest.main()
