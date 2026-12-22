"""Native saves on the French Inazuma Eleven 1 (config/ie1, YEEF; runtime/src/save_store.cpp,
roadmap 4.4): a new game saved from the game's menu (the inputs of test_ie1_regions.py) is
committed once, as a whole, after the game's own save routine (SaveFile_Write) began.

SaveFile_Write returns once the header and the first page are written; the CARD library's
thread writes the other pages afterwards. The commit must come after the last of them.
Checks that the save file is the chip image with valid checksums, that the history holds a
byte-for-byte copy of it, and that index.json describes it (YEEF, chapter 1, no player name).

With NTR_SAVE_FORMAT=chip, the imitated save chip (our own files: test_game_saves_live.py).

Integration test: skipped without build/cmake-rel-ie1/game/ie1(.exe) and its ie1.pak
(python tools/build.py --game ie1). About a minute per run.
"""
import json
import os
import re
import subprocess
import tempfile
import unittest
import zlib
from pathlib import Path

from .test_ie1_regions import new_game_and_save

ROOT = Path(__file__).resolve().parents[2]
GAME = ROOT / "build" / "cmake-rel-ie1" / "game"
EXE = GAME / ("ie1.exe" if os.name == "nt" else "ie1")
SAVED_EXIT = 9520


def run(data: Path, exit_frame: int) -> str:
    env = dict(os.environ, NTR_HEADLESS="1", NTR_FAST="1", NTR_MUTE="1", NTR_EXIT_FRAME=str(exit_frame),
               NTR_RTC="2026-12-08 01:00:00", NTR_SAVE=str(data / "saves" / "test.sav"), NTR_DATA_DIR=str(data),
               NTR_INPUT=new_game_and_save("ie1"), NTR_LOG_CARD="1", NTR_SAVE_FORMAT="chip")
    done = subprocess.run([str(EXE)], capture_output=True, text=True, encoding="utf-8", errors="replace",
                          env=env, timeout=900, cwd=GAME)
    return f"exit {done.returncode}\n" + done.stdout + done.stderr


def crc_ok(data: bytes, at: int, start: int, size: int) -> bool:
    return int.from_bytes(data[at:at + 4], "little") == zlib.crc32(data[start:start + size])


@unittest.skipUnless(EXE.exists() and (GAME / "ie1.pak").exists(), f"{EXE} or its ie1.pak missing")
class Ie1NativeSaveTest(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.tmp = tempfile.TemporaryDirectory()
        cls.data = Path(cls.tmp.name)
        cls.log = run(cls.data, SAVED_EXIT)

    @classmethod
    def tearDownClass(cls):
        cls.tmp.cleanup()

    def test_one_commit_for_the_whole_save(self):
        self.assertIn("exit 0", self.log.splitlines()[0], self.log[-3000:])
        commits = re.findall(r"\[save\] (game|update|forced) save complete \(commit (\d+)\)", self.log)
        self.assertTrue(commits, self.log[-3000:])
        self.assertEqual(commits[0], ("game", "1"))
        self.assertNotIn("forced", [kind for kind, _ in commits])
        lines = self.log.splitlines()
        commit = next(i for i, line in enumerate(lines) if "[save] game save complete" in line)
        writes = [i for i, line in enumerate(lines) if re.search(r"\[card\] request [78] ", line)]
        self.assertGreater(len(writes), 100, "the game writes its save in many chip writes")
        self.assertGreater(commit, writes[-1], "the commit comes after the last page of the save")
        if (GAME / "achievements" / "achievements.json").exists():
            self.assertIn("achievement unlocked: first_save", self.log)

    def test_save_file_is_the_complete_chip_image(self):
        save = (self.data / "saves" / "test.sav").read_bytes()
        self.assertEqual(len(save), 0x10000)
        self.assertEqual(save[4:17], b"INAZUMA_11_EU")
        self.assertEqual(save[0x14:0x18], b"YEEF")
        self.assertTrue(crc_ok(save, 0x00, 0x04, 0x3C), "header CRC")
        self.assertTrue(crc_ok(save, 0x40, 0x44, 0x7C), "summary CRC")
        size = int.from_bytes(save[0x4C:0x50], "little") - 0x80
        self.assertTrue(crc_ok(save, 0x44, 0xC0, size), "data CRC")

    def test_history_and_index(self):
        history = self.data / "saves" / "history" / "test.sav"
        copies = sorted(history.glob("*.sav"))
        self.assertTrue(copies, list(history.iterdir()) if history.exists() else "no history folder")
        save = (self.data / "saves" / "test.sav").read_bytes()
        self.assertEqual(copies[-1].read_bytes(), save, "the newest copy is the save, byte for byte")
        index = json.loads((history / "index.json").read_text(encoding="utf-8"))
        self.assertEqual(index["format"], 1)
        self.assertEqual(index["game_code"], "YEEF")
        self.assertEqual(index["crc32"], f"{zlib.crc32(save):08x}")
        self.assertEqual(index["history"][-1], copies[-1].name)
        self.assertTrue(index["summary"]["valid"])
        self.assertFalse(index["summary"]["empty"])
        self.assertEqual(index["summary"]["chapter"], 1)
        self.assertNotIn("user", json.dumps(index))


if __name__ == "__main__":
    unittest.main()
