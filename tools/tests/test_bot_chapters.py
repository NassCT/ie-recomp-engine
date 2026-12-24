"""The chapter checks (tools/bot/chapters.py) without the game: saves made up here (only the fields it
reads), which one stands for a chapter, what it says without any, and the lines of its report."""
import contextlib
import io
import os
import struct
import sys
import tempfile
import unittest
import zlib
from pathlib import Path
from unittest import mock

try:
    from PIL import Image
except ImportError:  # Pillow is not installed (the GitHub runners): the bot's tools need it
    raise unittest.SkipTest("Pillow (PIL) is not installed")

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

    def test_a_save_changes_language(self):
        for language, codes in C.LANGUAGES.items():
            for french, code in codes.items():
                with self.subTest(code=code):
                    source = made_up(self.folder / "fr.sav", 4, 1000, code=french)
                    to = self.folder / "other.sav"
                    C.copy_save(source, to, language)
                    data = to.read_bytes()
                    self.assertEqual(data[0x14:0x18].decode(), code)
                    self.assertEqual(struct.unpack_from("<I", data)[0], zlib.crc32(data[4:0x40]))
                    self.assertEqual(data[0x18:], source.read_bytes()[0x18:])
                    self.assertIsNone(C.read_save(to))  # not one of the French cartridges
                    self.assertEqual(C.read_save(to, C.CARTRIDGES | C.OTHERS)["chapter"], 4)
                    C.copy_save(source, to)
                    self.assertEqual(to.read_bytes(), source.read_bytes())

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

    def test_the_squad_in_another_order(self):
        """The Players page of the DS puts the eleven in the order of the pitch and numbers them again."""
        size = C.ie2_save.PLAYER_SIZE
        a, b = (bytearray([n]) * size for n in (1, 2))
        a[0x58], b[0x58] = 1, 2
        before = bytes(a + b)
        a[0x58], b[0x58] = 2, 1
        self.assertEqual(C.squad(before), C.squad(bytes(b + a)))
        a[0x4A] += 1  # another level: not the same players any more
        self.assertNotEqual(C.squad(before), C.squad(bytes(b + a)))

    def test_the_reserve_is_not_the_team(self):
        size = C.ie2_save.PLAYER_SIZE
        players = bytearray(size * 14)
        for i in range(12):
            players[size * i + 0x57] = i + 1
        self.assertEqual(C.team_size(bytes(players)), 12)

    def test_pages_come_back_with_b(self):
        """B closes each page, one press at a time: A, on the Players page, would take a player again."""
        walker = mock.Mock(**{"world.game": "ie1", "leave_menus.return_value": True})
        walker.walking.side_effect = [w for line in C.PAGES["ie1"] for w in [False] * (3 if line < 3 else 2) + [True]]
        game = mock.Mock()
        with mock.patch.object(C, "opened", return_value=True):
            C.pages(walker, game)
        sent = [c.args[0] for c in walker.send.call_args_list]
        self.assertEqual(sent.count("k B 6 90"), 2 * len(C.PAGES["ie1"]))
        self.assertEqual([c.args[0] for c in game.shot.call_args_list][:2], ["page_0", "page_0_in"])
        walker.walking.side_effect, walker.leave_menus.return_value = None, False
        walker.walking.return_value = False
        with mock.patch.object(C, "opened", return_value=True), self.assertRaisesRegex(C.Failed, "back from the menu's line 1 "):
            C.pages(walker, game)
        with mock.patch.object(C, "opened", return_value=False), self.assertRaisesRegex(C.Failed, "opens no page"):
            C.pages(walker, game)

    @unittest.skipIf(os.name == "nt", "named pipes")
    def test_a_game_that_does_not_start_is_said(self):
        with self.assertRaises(EOFError):
            C.drive.Game(sys.executable, self.tmp.name, "no.sav", {"PAK": str(Path(self.tmp.name) / "none")})

    def test_a_dead_process_does_not_lose_the_others(self):
        made_up(self.folder / "a.sav", 4, 100)
        work = self.folder / "work"
        with mock.patch.object(C, "game_of", return_value=(Path(sys.executable), Path(sys.executable))), \
                mock.patch.object(C, "check", lambda: None):  # (not a function another process can be given)
            code, out = run("--saves", str(self.folder), "--work", str(work))
        self.assertEqual(code, 1)
        self.assertIn("0 passed, 1 failed", out)
        self.assertTrue((work / "report.json").exists())

    def test_a_page_is_another_picture(self):
        (self.folder / "shots").mkdir()
        menu = Image.new("RGB", (40, 30), (10, 20, 60))
        menu.save(self.folder / "shots" / "menu.bmp")
        for at, colour, there in ((0, (20, 120, 60), True), (1, (10, 20, 60), False)):
            page = menu.copy()
            page.paste((250, 210, 60), (0, 0, 20, 5))  # another line lit: still the menu
            page.paste(colour, (0, 5, 40, 30))
            page.save(self.folder / "shots" / f"page_{at}_in.bmp")
            self.assertEqual(C.opened(self.folder, at), there)


if __name__ == "__main__":
    unittest.main()
