"""The chapter checks (tools/bot/chapters.py) without the game: saves made up here (only the fields it
reads), which one stands for a chapter, what it says without any, and the lines of its report."""
import contextlib
import io
import os
import struct
import sys
import tempfile
import unittest
from pathlib import Path
from unittest import mock

sys.path[:0] = [str(Path(__file__).resolve().parents[1]), str(Path(__file__).resolve().parents[1] / "bot")]
import chapters as C  # noqa: E402


def made_up(path: Path, chapter: int, frames: int, map_name: str = "mr01b01", code: str = "BEEF") -> Path:
    game, _, mod = C.CARTRIDGES[code]
    d = bytearray(0x10000)
    d[4:4 + len(C.MAGIC[game])] = C.MAGIC[game]
    d[0x14:0x18] = code.encode()
    d[mod.S_CHAPTER] = chapter
    struct.pack_into("<I", d, mod.S_FRAMES, frames)
    struct.pack_into("<I", d, mod.B_MONEY, 1200)
    d[mod.MAP:mod.MAP + len(map_name)] = map_name.encode()
    d[mod.ITEMS + 3] = 2
    path.write_bytes(d)
    return path


def run(*argv) -> tuple[int, str]:
    out = io.StringIO()
    with contextlib.redirect_stdout(out), contextlib.redirect_stderr(out):
        code = C.main(list(argv))
    return code, out.getvalue()


class ChaptersTest(unittest.TestCase):
    def setUp(self):
        self.tmp = tempfile.TemporaryDirectory()
        self.folder = Path(self.tmp.name)
        self.addCleanup(self.tmp.cleanup)

    def test_reads_what_a_save_says(self):
        for code in C.CARTRIDGES:
            save = C.read_save(made_up(self.folder / f"{code}.sav", 4, 77, code=code))
            self.assertEqual((save["game"], save["chapter"], save["frames"], save["money"], save["map"]),
                             (C.CARTRIDGES[code][0], 4, 77, 1200, "mr01b01"))
            self.assertEqual(save["items"][3], 2)
        (self.folder / "other.sav").write_bytes(bytes(0x10000))
        self.assertIsNone(C.read_save(self.folder / "other.sav"))

    def test_one_save_per_chapter(self):
        made_up(self.folder / "late.sav", 2, 900)
        made_up(self.folder / "early.sav", 2, 100)
        made_up(self.folder / "other.sav", 3, 100)
        made_up(self.folder / "ie2-ch03-chosen.sav", 3, 900)
        made_up(self.folder / "new-game.sav", 0, 0, "")
        made_up(self.folder / "erased.sav", 255, 1)
        made_up(self.folder / "porteur-100.sav", 5, 1)
        chosen = C.choose(self.folder)
        self.assertEqual({k: v["path"].name for k, v in chosen.items()},
                         {"ie2-ch02": "early.sav", "ie2-ch03": "ie2-ch03-chosen.sav"})
        code, out = run("--saves", str(self.folder), "--list")
        self.assertEqual(code, 0, out)
        self.assertIn("ie2: no save for chapter 1, 4, 5", out)
        self.assertNotIn("porteur", out)

    def test_without_saves_says_what_is_needed(self):
        with mock.patch.dict(os.environ, {C.ENV: ""}):
            code, out = run()
        self.assertEqual(code, 2)
        self.assertIn(C.ENV, out)
        code, out = run("--saves", str(self.folder))
        self.assertEqual(code, 2)
        self.assertIn("no chapter save", out)

    def test_compare_and_report(self):
        save = C.read_save(made_up(self.folder / "a.sav", 2, 1))
        self.assertEqual(C.differences(save, dict(save, money=1, map="mr02b01"), ("map", "money", "items")),
                         ["map", "money"])
        line = C.line_of({"chapter": "ie2-ch02", "save": "a.sav", "ok": False,
                          "steps": {"load": "ok", "walk": "FAIL: the leader does not move"}})
        self.assertEqual(line, "FAIL ie2-ch02 (a.sav) [load] walk FAIL: the leader does not move")


if __name__ == "__main__":
    unittest.main()
