"""The names of the techniques over a match's 3D, written as text (runtime/src/text_hd.cpp, roadmap 4.9).

The French names that command.STR cuts short have their whole form in the source, and no other: checked against the
game's own files. Then each game is started for a few frames: it recognises the pictures and writes nearly all of
them again. Skipped without build/cmake-rel-<game>/game/ and its .pak, or without the extracted files.
"""
import os
import re
import subprocess
import tempfile
import unittest
from pathlib import Path

from tests.test_ie1_boot import EXE as IE1
from tests.test_ie2_newgame import EXE as IE2

ROOT = Path(__file__).resolve().parents[2]
SOURCE = (ROOT / "runtime" / "src" / "text_hd.cpp").read_text(encoding="utf-8")
PAKS = {IE1: "ie1.pak", IE2: "ie2firestorm.pak"}


def cut_names(game: str) -> set[int]:
    """The techniques that have a picture and a name with a full stop or in Japanese."""
    logic = ROOT / "build" / f"extract-{game}" / "retail" / "files" / "data_iz" / "logic" / "fr"
    records, names = (logic / "command.dat").read_bytes(), (logic / "command.STR").read_bytes()
    out = set()
    for n in range(101, min(464, len(records) // 28)):
        if 235 <= n <= 250 or n == 218:  # another picture; no picture
            continue
        at = int.from_bytes(records[n * 28 + 0x14:n * 28 + 0x16], "little") * 32
        name = names[at:at + 32].split(b"\0")[0]
        if b"." in name or name[:1] == b"\x83":
            out.add(n)
    return out


class TechniqueNamesTest(unittest.TestCase):
    def test_whole_names(self):
        table = {int(n) for n in re.findall(r'\{"fr", (\d+), U"[^".]+"\}', SOURCE)}
        self.assertEqual(len(table), 9)
        for game in ("ie1", "ie2fr"):
            if not (ROOT / "build" / f"extract-{game}" / "retail" / "files").exists():
                self.skipTest(f"{game}: no extracted files")
            with self.subTest(game=game):
                self.assertEqual(cut_names(game), table)

    def test_games(self):
        ran = 0
        for exe, pak in PAKS.items():
            if not (exe.exists() and (exe.parent / pak).exists()):
                continue
            ran += 1
            with self.subTest(game=exe.name), tempfile.TemporaryDirectory() as folder:
                env = dict(os.environ, NTR_HEADLESS="1", NTR_FAST="1", NTR_MUTE="1", NTR_EXIT_FRAME="3", NTR_NATIVE_SCREENS="1",
                           NTR_DATA_DIR=folder, NTR_SAVE=str(Path(folder) / "t.sav"))
                log = subprocess.run([str(exe), str(exe.parent / pak)], env=env, cwd=folder, timeout=120,
                                     stdout=subprocess.PIPE, stderr=subprocess.STDOUT).stdout.decode("utf-8", "replace")
                found = re.search(r"\[hd\] technique names: (\d+) of (\d+) large pictures", log)
                self.assertTrue(found, log[-2000:])
                written, pictures = map(int, found.groups())
                self.assertGreater(pictures, 200)
                self.assertLessEqual(pictures - written, 8)  # some are the same picture twice
        if not ran:
            self.skipTest("no build of IE1 or IE2 with its .pak")


if __name__ == "__main__":
    unittest.main()
