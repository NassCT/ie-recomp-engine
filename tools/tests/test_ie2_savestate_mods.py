"""Savestate slots and mods (roadmap 1.7.c-10): each set of mods has its own slots.

A savestate is only valid with the mods it was made with, so the slots of a set of mods that
changes the game's files live in savestates/mods-<fingerprint>/. The game test makes two mods in a
temporary folder (one replaces ROM_TIME.TXT with a text of ours, the other carries the game's own
INAZUMA.INI, copied there by tools/mod.py unpack, so nothing of the game stays) and checks that:
a state saved with A,B loads with B,A (the order changes nothing when no file is disputed); A
alone has an empty slot; the game without mods uses savestates/ itself; going back to A,B finds
the state again; a mod with only HD textures uses the slots of the game without mods; the folder of a
set names its mods (mods.txt). Roadmap 1.7.c-19: the slots follow what the files hold, not their
dates nor the mods' folder names, so a file written again with the same bytes (the launcher's editor
saving, a kit copying its mods) or a mod put back under another name finds its slots. Skipped
without build/cmake-rel-ie2fr/game/ie2(.exe) and its ie2firestorm.pak.
"""
import os
import shutil
import subprocess
import tempfile
import time
import unittest
from pathlib import Path

from .test_ie2_newgame import EXE, GAME

TOOLS = Path(__file__).resolve().parents[1]


@unittest.skipUnless(EXE.exists() and (GAME / "ie2firestorm.pak").exists(), "the IE2 build or ie2firestorm.pak is missing")
class SavestateModsTest(unittest.TestCase):
    def run_game(self, data: Path, mods: str, **env) -> str:
        e = dict(os.environ, NTR_HEADLESS="1", NTR_FAST="1", NTR_MUTE="1", NTR_DATA_DIR=str(data),
                 NTR_SAVE=str(data / "t.sav"), NTR_MODS=mods, **{k: str(v) for k, v in env.items()})
        r = subprocess.run([str(EXE)], cwd=GAME, env=e, capture_output=True, text=True, errors="replace", timeout=600)
        return r.stdout + r.stderr

    def mod(self, data: Path, name: str) -> Path:
        folder = data / "mods" / name
        (folder / "files" / "data_iz").mkdir(parents=True)
        (folder / "mod.ini").write_text(f"[mod]\nname = {name}\nversion = 1.0\ngame = BEEF\n")
        return folder

    def test_slots_follow_the_mods(self):
        with tempfile.TemporaryDirectory() as t:
            data = Path(t)
            a = self.mod(data, "A")
            (a / "files" / "data_iz" / "ROM_TIME.TXT").write_text("2026/12/08 13:00\n")
            b = self.mod(data, "B")
            subprocess.run(["python3", str(TOOLS / "mod.py"), "unpack", str(GAME / "ie2firestorm.pak"), str(data / "orig"),
                            "--only", "data_iz/INAZUMA.INI"], check=True, capture_output=True)
            ini = next((data / "orig").rglob("INAZUMA.INI"))
            (b / "files" / "data_iz" / "INAZUMA.INI").write_bytes(ini.read_bytes())
            c = data / "mods" / "C"
            (c / "hd" / "textures").mkdir(parents=True)
            (c / "mod.ini").write_text("[mod]\nname = C\nversion = 1.0\ngame = BEEF\n")

            out = self.run_game(data, "A,B", NTR_STATE_SAVE=300, NTR_EXIT_FRAME=320)
            self.assertIn("slot 1 saved", out)
            states = data / "savestates"
            modded = [p for p in states.glob("mods-*/ie2firestorm-slot1.state")]
            self.assertEqual(len(modded), 1)
            self.assertFalse((states / "ie2firestorm-slot1.state").exists())

            self.assertIn("slot 1 loaded", self.run_game(data, "B,A", NTR_STATE_LOAD=10, NTR_EXIT_FRAME=30))
            self.assertNotIn("slot 1 loaded", self.run_game(data, "A", NTR_STATE_LOAD=10, NTR_EXIT_FRAME=30))

            self.assertIn("slot 1 saved", self.run_game(data, "", NTR_STATE_SAVE=200, NTR_EXIT_FRAME=220))
            self.assertTrue((states / "ie2firestorm-slot1.state").exists())
            self.assertIn("slot 1 loaded", self.run_game(data, "C", NTR_STATE_LOAD=10, NTR_EXIT_FRAME=30))
            self.assertIn("slot 1 loaded", self.run_game(data, "A,B", NTR_STATE_LOAD=10, NTR_EXIT_FRAME=30))
            self.assertEqual(len(list(states.glob("mods-*/ie2firestorm-slot1.state"))), 1)
            self.assertEqual(modded[0].with_name("mods.txt").read_text().split("\n"), ["A v1.0", "B v1.0", ""])

            # The same bytes written again later, and A put back under another folder name.
            time.sleep(1.1)
            ini_file = b / "files" / "data_iz" / "INAZUMA.INI"
            ini_file.write_bytes(ini_file.read_bytes())
            shutil.move(a, data / "mods" / "A-2")
            self.assertIn("slot 1 loaded", self.run_game(data, "B,A-2", NTR_STATE_LOAD=10, NTR_EXIT_FRAME=30))
            # Other bytes: another set.
            (data / "mods" / "A-2" / "files" / "data_iz" / "ROM_TIME.TXT").write_text("2026/12/08 14:00\n")
            self.assertNotIn("slot 1 loaded", self.run_game(data, "A-2,B", NTR_STATE_LOAD=10, NTR_EXIT_FRAME=30))


if __name__ == "__main__":
    unittest.main()
