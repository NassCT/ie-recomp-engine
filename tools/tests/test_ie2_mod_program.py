"""arm9.bin.bps in the game (roadmap 4.2.a): a mod that changes the main program's data starts, has
its own savestates, is refused when it touches code, and leaves the program alone online.

Integration test, like test_ie2_newgame.py: skipped without build/cmake-rel-ie2fr/game/ie2(.exe)
and its ie2firestorm.pak. The mods are made here from the player's own cartridge data: one byte.
"""
import os
import subprocess
import tempfile
import unittest
from pathlib import Path

import mod
from ntr import bps
from .test_ie2_newgame import EXE, GAME

PAK = GAME / "ie2firestorm.pak"


@unittest.skipUnless(EXE.exists() and PAK.exists(), f"{EXE} or its ie2firestorm.pak missing")
class Ie2ModProgramTest(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        rom = mod.load_image(PAK)
        cls.original = rom.arm9_decompressed()
        cls.end = rom.module_params().autoload_start - rom.header.arm9_ram  # of the program's data

    def setUp(self):
        tmp = tempfile.TemporaryDirectory()
        self.addCleanup(tmp.cleanup)
        self.data = Path(tmp.name)

    def make(self, name: str, at: int) -> None:
        folder = self.data / "mods" / name
        folder.mkdir(parents=True)
        image = bytearray(self.original)
        image[at] ^= 1
        (folder / "mod.ini").write_text(f"[mod]\nname = {name}\ngame = BEEF\n", encoding="utf-8")
        (folder / "arm9.bin.bps").write_bytes(bps.encode(self.original, bytes(image)))

    def run_game(self, mods: str, **env) -> str:
        e = dict(os.environ, NTR_HEADLESS="1", NTR_FAST="1", NTR_MUTE="1", NTR_DATA_DIR=str(self.data),
                 NTR_SAVE=str(self.data / "t.sav"), NTR_MODS=mods, **{k: str(v) for k, v in env.items()})
        r = subprocess.run([str(EXE)], cwd=GAME, env=e, capture_output=True, text=True, errors="replace", timeout=600)
        self.assertEqual(r.returncode, 0, r.stdout + r.stderr)
        return r.stdout + r.stderr

    def test_in_use_with_its_own_savestates(self):
        self.make("text", self.end - 1)
        out = self.run_game("text", NTR_STATE_SAVE=300, NTR_EXIT_FRAME=320)
        self.assertIn("the main program's data comes from text", out)
        self.assertIn(f"[boot] ARM9 02000000..{0x02000000 + len(self.original):08X}", out)
        self.assertIn("slot 1 saved", out)
        self.assertIn("slot 1 loaded", self.run_game("text", NTR_STATE_LOAD=10, NTR_EXIT_FRAME=30))
        self.assertNotIn("slot 1 loaded", self.run_game("", NTR_STATE_LOAD=10, NTR_EXIT_FRAME=30))

    def test_the_later_mod_wins(self):
        self.make("one", self.end - 1)
        self.make("two", self.end - 2)
        out = self.run_game("one,two", NTR_EXIT_FRAME=30)
        self.assertIn("arm9.bin", out)
        self.assertIn("the main program's data comes from two", out)

    def test_code_is_refused_and_the_game_starts_without_the_mod(self):
        self.make("code", 0x20000)
        self.make("itcm", self.end + 0x100)
        out = self.run_game("code,itcm", NTR_EXIT_FRAME=60)
        self.assertIn("0x02020000", out)
        self.assertIn(f"0x{0x02000000 + self.end + 0x100:08X}", out)
        self.assertEqual(out.count("is off because of the errors above"), 2)
        self.assertNotIn("the main program's data comes from", out)

    def test_the_program_stays_the_games_online(self):
        self.make("text", self.end - 1)
        out = self.run_game("text", NTR_EXIT_FRAME=30, NTR_ONLINE_BOOT_TEST=1, NTR_ONLINE_IE2=1)
        self.assertIn("text is off online", out)
        self.assertNotIn("the main program's data comes from", out)


if __name__ == "__main__":
    unittest.main()
