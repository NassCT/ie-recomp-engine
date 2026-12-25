"""Mods in a .zip as players make them (docs/modding/MODS.md), read by the game itself.

The mod can be at the top of the .zip or in one folder, with something beside that folder: a
readme, what a Mac adds (__MACOSX/). A .zip with several mods says that it has no mod.ini.
Skipped without build/cmake-rel-ie2fr/game/ie2(.exe) and its ie2firestorm.pak. A few seconds.
"""
import os
import subprocess
import tempfile
import unittest
import zipfile
from pathlib import Path

from .test_ie2_newgame import EXE, GAME

INI = "[mod]\nname = Test\nversion = 7\n"
ZIPS = {
    "top.zip": ["mod.ini", "music/readme.txt"],
    "folder.zip": ["Mod/mod.ini", "Mod/music/readme.txt"],
    "mac.zip": ["Mod/mod.ini", "Mod/music/readme.txt", "__MACOSX/Mod/._mod.ini", "__MACOSX/mod.ini"],
    "beside.zip": ["README.md", "Pictures/a.png", "Mod/Mod.ini", "Mod/music/readme.txt"],
    "windows.zip": ["Mod\\mod.ini", "Mod\\music\\readme.txt", "note.txt"],
    "several.zip": ["A/mod.ini", "B/mod.ini"],
}


@unittest.skipUnless(EXE.exists() and (GAME / "ie2firestorm.pak").exists(), f"{EXE} or its ie2firestorm.pak missing")
class Ie2ModZipsTest(unittest.TestCase):
    def test_where_the_mod_is(self):
        with tempfile.TemporaryDirectory() as tmp:
            data = Path(tmp)
            (data / "mods").mkdir()
            for name, files in ZIPS.items():
                with zipfile.ZipFile(data / "mods" / name, "w") as z:
                    for f in files:
                        z.writestr(f, INI if f.lower().endswith("mod.ini") else "x")
            env = dict(os.environ, NTR_HEADLESS="1", NTR_FAST="1", NTR_MUTE="1", NTR_EXIT_FRAME="2",
                       NTR_DATA_DIR=tmp, NTR_SAVE=str(data / "t.sav"), NTR_MODS=",".join(ZIPS))
            run = subprocess.run([str(EXE)], capture_output=True, text=True, encoding="utf-8", errors="replace",
                                 env=env, timeout=120, cwd=GAME)
            out = run.stdout + run.stderr
            self.assertEqual(run.returncode, 0, out[-2000:])
            for name in ZIPS:
                if name == "several.zip":
                    self.assertNotIn(f"{name} v7", out)
                    self.assertRegex(out, r"several\.zip.*mod\.ini")
                else:
                    self.assertIn(f"[mods] {name} v7: 0 files", out)


if __name__ == "__main__":
    unittest.main()
