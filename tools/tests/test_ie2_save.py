"""IE2 saves from its own menu, and a second launch continues from that save.

First launch: the new game route of test_ie2_newgame.py up to the street (frame 19 000), then
  19060-22500  A every 50 frames: the talk with Andy ends
  22700        X opens the menu (Joueurs ... Sauvegarde)
  22800-22950  DOWN six times: "Sauvegarde", the last entry
  23100-24100  A every 200 frames: open, choose the slot, confirm, "Sauvegarde effectuée."
Second launch, on the save file written by the first:
  2400 A skips the intro, 3100 A on "Continuer" (chosen when a save exists),
  3500 A on the slot, 3800 A confirms, 4200 A closes "Chargement effectué." -> the street.

The save chip is the 64 KiB EEPROM IE3 already uses (CARD_IdentifyBackup type 0 -> 0x1001):
a 0x40-byte header ("INAZUMA2_12_EU", game code BEEF) then the game's data. The first launch
starts on an erased chip file (all 0xFF): its first write keeps it as test.sav.bak (1.4.c).

With NTR_SAVE_FORMAT=chip, the imitated save chip (our own files: test_game_saves_live.py).

Integration test, like test_ie2_newgame.py: skipped without build/cmake-rel-ie2fr/game/ie2(.exe)
and its ie2firestorm.pak. About a minute and a half: 24 500 + 5 000 frames.
"""

import os
import subprocess
import tempfile
import unittest
from pathlib import Path

from .test_ie2_newgame import EXE, GAME, colours, read_bmp, route as newgame_route

SAVED_FRAME, SAVE_EXIT = 24300, 24500
TITLE_FRAME, LOADED_FRAME, RELOAD_EXIT = 2990, 4800, 5000
HEADER_SIZE = 0x40


def save_route() -> str:
    steps = [newgame_route()]
    steps += [f"{f}-{f + 6}:A" for f in range(19060, 22501, 50)]
    steps += ["22700-22706:X"]
    steps += [f"{f}-{f + 6}:DOWN" for f in range(22800, 22951, 30)]
    steps += [f"{f}-{f + 6}:A" for f in range(23100, 24101, 200)]
    return ";".join(steps)


def reload_route() -> str:
    return ";".join(f"{f}-{f + 6}:A" for f in (2400, 3100, 3500, 3800, 4200))


def play(tmp: Path, name: str, inputs: str, exit_frame: int, frames: tuple[int, ...]):
    env = dict(os.environ, NTR_HEADLESS="1", NTR_FAST="1", NTR_MUTE="1", NTR_LOG_CARD="1", NTR_SAVE_FORMAT="chip",
               NTR_EXIT_FRAME=str(exit_frame), NTR_INPUT=inputs,
               NTR_SCREENSHOT_FRAMES=",".join(map(str, frames)),
               NTR_SCREENSHOT=str(tmp / f"{name}-%d.bmp"), NTR_SAVE=str(tmp / "test.sav"))
    run = subprocess.run([str(EXE)], capture_output=True, text=True, encoding="utf-8",
                         errors="replace", env=env, timeout=900, cwd=GAME)
    return run.returncode, run.stdout + run.stderr


@unittest.skipUnless(EXE.exists() and (GAME / "ie2firestorm.pak").exists(), f"{EXE} or its ie2firestorm.pak missing")
class Ie2SaveTest(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.tmp = tempfile.TemporaryDirectory()
        tmp = Path(cls.tmp.name)
        # An erased chip (all 0xFF) is what the game finds on a new cartridge: it starts a new
        # game, as without a file. The first write must keep that file in test.sav.bak.
        (tmp / "test.sav").write_bytes(b"\xFF" * (64 * 1024))
        cls.save_code, cls.save_out = play(tmp, "save", save_route(), SAVE_EXIT, (SAVED_FRAME,))
        save, bak = tmp / "test.sav", tmp / "test.sav.bak"
        cls.save = save.read_bytes() if save.exists() else b""
        cls.bak = bak.read_bytes() if bak.exists() else b""
        cls.reload_code, cls.reload_out = play(tmp, "reload", reload_route(), RELOAD_EXIT,
                                               (TITLE_FRAME, LOADED_FRAME))

    @classmethod
    def tearDownClass(cls):
        cls.tmp.cleanup()

    def shot(self, name: str, frame: int) -> tuple[list[bytes], list[bytes]]:
        path = Path(self.tmp.name) / f"{name}-{frame}.bmp"
        self.assertTrue(path.exists(), f"no screenshot {name} {frame}")
        _, height, rows = read_bmp(path)
        return rows[:height // 2], rows[height // 2:]

    def test_both_launches_end_without_unhandled_code(self):
        for code, out, exit_frame in ((self.save_code, self.save_out, SAVE_EXIT),
                                      (self.reload_code, self.reload_out, RELOAD_EXIT)):
            with self.subTest(exit_frame=exit_frame):
                self.assertEqual(code, 0, out[-2000:])
                self.assertNotIn("unhandled at", out)
                self.assertIn(f"exit at frame {exit_frame}", out)

    def test_the_game_writes_its_save(self):
        # Request 8 programs the chip; the game writes the header, then the data in 256-byte pages.
        writes = [line for line in self.save_out.splitlines() if "[card] request 8 " in line]
        self.assertGreater(len(writes), 100, self.save_out[-2000:])
        self.assertEqual(len(self.save), 64 * 1024)
        self.assertIn(b"INAZUMA2", self.save[:HEADER_SIZE])
        self.assertIn(b"BEEF", self.save[:HEADER_SIZE])
        # Measured on 2026-12-05: about 32 000 bytes that are not 0xFF (erased).
        self.assertGreater(sum(b != 0xFF for b in self.save[HEADER_SIZE:]), 10000)

    def test_the_save_before_is_kept(self):
        # Roadmap 1.4.c: the save as it was before the session, in <save>.bak.
        self.assertEqual(self.bak, b"\xFF" * (64 * 1024))
        self.assertNotEqual(self.save, self.bak)

    def test_continue_brings_back_the_street(self):
        # Request 6 reads the chip; then the field (overlay 0) with the map and the 3D street.
        self.assertIn("[card] request 6 ", self.reload_out)
        lines = self.reload_out.splitlines()
        start = next(i for i, line in enumerate(lines) if f"screenshot, frame {LOADED_FRAME}," in line)
        overlays = next(line for line in lines[start:] if "active overlays:" in line)
        self.assertIn("0", overlays.split("active overlays:")[1].split())
        top, bottom = self.shot("reload", LOADED_FRAME)
        self.assertGreater(colours(top), 15)
        self.assertGreater(colours(bottom), 500)
        # Not the title screen any more.
        self.assertNotEqual(bottom, self.shot("reload", TITLE_FRAME)[1])


if __name__ == "__main__":
    unittest.main()
