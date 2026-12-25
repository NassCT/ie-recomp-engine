"""IE2's text as JSON and a translation back into a mod (tools/ie2_text.py, roadmap 4.2.a).

Without the game: a text file of the scripts made up here reads and writes back byte for byte,
a longer line moves the next ones, the padding is the game's (two NULs, then to 4 bytes).
With the game's data package (build/ie2fr.pak, made from the player's own dump): every text file of
evet and mcht writes back unchanged; export finds Mark's mother's first lines; check refuses a lost
"%s" and warns of a row too wide; apply writes .bps patches, read back by export --mod. With the
build: the route of test_ie2_newgame.py shows the translated line in the dialogue box (frame 6 900),
the rest of the picture unchanged. Nothing of the game is kept: the files are in a temporary folder.
"""
import json
import os
import shutil
import struct
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
import ie2_text  # noqa: E402

from .test_ie2_newgame import EXE, GAME, read_bmp, route  # noqa: E402

ROOT = Path(__file__).resolve().parents[2]
PAK = ROOT / "build" / "ie2fr.pak"
WAKE_UP = "evet:22010100:37"  # "MARK! Réveille-toi!", on screen at frame 6 900 of the route
FRAME = 6900


def text_file(*recs) -> bytes:
    body = b""
    for step, kind, extra, text in recs:
        size = (8 + len(text) + 2 + 3) // 4 * 4
        body += struct.pack("<HHHH", step, kind, size, extra) + text + bytes(size - 8 - len(text))
    return struct.pack("<I", len(body)) + body


class RecordsTest(unittest.TestCase):
    def test_round_trip(self):
        d = text_file((3, 2, 0, b"ie0103"), (34, 1, 1, b"Mark!"), (37, 1, 2, b"R\xbaveille-toi!\\nVite!"))
        recs = ie2_text.records(d)
        self.assertEqual([r[:3] for r in recs], [[3, 2, 0], [34, 1, 1], [37, 1, 2]])
        self.assertEqual(ie2_text.decode(recs[2][3]), "Réveille-toi!\\nVite!")
        self.assertEqual(ie2_text.text_file(recs), d)
        recs[1][3] = ie2_text.encode("Mark! Time to get up!")
        longer = ie2_text.text_file(recs)
        self.assertEqual(ie2_text.records(longer)[2][3], recs[2][3])
        self.assertEqual(struct.unpack_from("<H", longer, 4 + 16 + 4)[0], 32)  # 8 + 21 + 2 -> 32
        with self.assertRaises(ie2_text.TextError):
            ie2_text.records(d[:-4])
        with self.assertRaises(ie2_text.TextError):
            ie2_text.encode("😀")


@unittest.skipUnless(PAK.exists(), "build/ie2fr.pak is missing")
class GameTest(unittest.TestCase):
    def test_all_files_write_back(self):
        game = ie2_text.Game(PAK)
        for name in ie2_text.PACKS:
            for key, d in game.pack(name):
                if d:
                    u = ie2_text.unpacked(d)
                    self.assertEqual(ie2_text.text_file(ie2_text.records(u)), u, f"{name}:{key}")

    def test_export_check_apply(self):
        game = ie2_text.Game(PAK)
        found = ie2_text.texts(game)
        self.assertGreater(len(found), 50000)
        self.assertEqual(found[WAKE_UP], "MARK! Réveille-toi!")
        self.assertIn("%s", found["evet:22010100:9"])
        bad = ie2_text.problems(game, {"evet:22010100:9": "You get it!", WAKE_UP: "MARK! " + "WAKE UP! " * 8,
                                       "evet:1:1": "x"})
        self.assertEqual(len(bad), 3)
        self.assertTrue(any("keep %s" in p for p in bad))
        self.assertTrue(any(p.startswith(ie2_text.WARNING) and "pixels" in p for p in bad))
        with tempfile.TemporaryDirectory() as t:
            t = Path(t)
            self.assertEqual(ie2_text.apply(game, {WAKE_UP: found[WAKE_UP]}, t / "same"), 0)
            self.assertFalse((t / "same").exists())
            wanted = {WAKE_UP: "MARK! WAKE UP!", "evet:22010100:9": "You get:\\n”%s”!"}
            self.assertEqual(ie2_text.apply(game, wanted, t / "mod", "en"), 2)
            self.assertIn("type = translation\nlanguage = en\n", (t / "mod" / "mod.ini").read_text(encoding="utf-8"))
            names = sorted(f.name for f in (t / "mod" / "files" / ie2_text.SCRIPT).iterdir())
            self.assertEqual(names, ["evet.pkb.bps", "evet.pkh.bps"])
            again = ie2_text.texts(ie2_text.Game(PAK, t / "mod"))
            self.assertEqual({k: again[k] for k in wanted}, wanted)
            self.assertEqual(again["evet:22010100:39"], found["evet:22010100:39"])

    def test_added_letters(self):
        """The letters the game lacks: drawn in the four fonts of the mod, read back, and measured."""
        from ntr import bps, letters
        from ntr.font import Nftr
        line = "Zażółć gęślą jaźń! ŁŻŚ ßğşőčș"
        game = ie2_text.Game(PAK)
        self.assertEqual([p for p in ie2_text.problems(game, {WAKE_UP: line})], [])
        self.assertIn("not in the game's font", ie2_text.problems(game, {WAKE_UP: "\u0e01"})[0])
        self.assertIn("Ж", ie2_text.problems(game, {WAKE_UP: "Ж"})[0])
        with tempfile.TemporaryDirectory() as t:
            ie2_text.apply(game, {WAKE_UP: line}, Path(t) / "pl")
            self.assertEqual(ie2_text.texts(ie2_text.Game(PAK, Path(t) / "pl"))[WAKE_UP], line)
            for rel in ie2_text.FONTS:
                before = Nftr.read(game.retail(rel))
                after = Nftr.read(bps.apply((Path(t) / "pl/files" / (rel + ".bps")).read_bytes(), game.retail(rel)))
                self.assertEqual({c: after.codes[c] for c in before.codes}, before.codes)
                self.assertEqual(after.glyphs[:len(before.glyphs)], before.glyphs)
                new = {letters.CHARS[c] for c in after.codes if c not in before.codes}
                self.assertEqual(new, ie2_text.added_letters({WAKE_UP: line}))
        # every letter can be drawn, in every size, none empty
        _, back = __import__("ie2_data").letters()
        wanted = [c for c in letters.LATIN if c not in back]
        font = Nftr.read(game.retail(ie2_text.FONT))
        self.assertEqual(len(letters.add(font, wanted, lambda ch: back.get(ch, ord(ch)))), len(wanted))
        self.assertTrue(all(any(font.glyphs[font.codes[letters.CODES[c]]]) for c in wanted))

    def test_tables(self):
        """The tables of records and of lines: the game's text writes back to nothing; changed strings come back."""
        game = ie2_text.Game(PAK)
        found = ie2_text.texts(game)
        self.assertEqual(found["item.dat:48"], "Eau minérale")
        self.assertEqual(found["clearcondition.dat:1"], "Gagner le match, tout simplement!")
        self.assertEqual(found["binderdata_area.dat:4"], "Tokyo")
        self.assertFalse([p for p in ie2_text.problems(game, found) if not p.startswith(ie2_text.WARNING)])
        tables = {k: v for k, v in found.items() if not k.startswith(("evet", "mcht"))}
        with tempfile.TemporaryDirectory() as t:
            t = Path(t)
            self.assertEqual(ie2_text.apply(game, tables, t / "same"), 0)
            wanted = {"item.dat:48": "Mineral water", "shopname.dat:1": "Heroes Outfitter - Inazuma",
                      "blogres.dat:3": "Nothing works!\nBut our blog is still there!"}
            self.assertEqual(ie2_text.apply(game, wanted, t / "mod"), 3)
            again = ie2_text.texts(ie2_text.Game(PAK, t / "mod"))
            self.assertEqual({k: again[k] for k in wanted}, wanted)
            self.assertEqual((again["item.dat:96"], again["shopname.dat:2"]), (found["item.dat:96"], found["shopname.dat:2"]))
        bad = ie2_text.problems(game, {"item.dat:48": "x" * 40, "shopname.dat:1": "two\nrows"})
        self.assertEqual(len(bad), 2)


@unittest.skipUnless(PAK.exists() and EXE.exists() and (GAME / "ie2firestorm.pak").exists(), "the IE2 build or ie2firestorm.pak is missing")
class InGameTest(unittest.TestCase):
    def test_translated_line_shows(self):
        with tempfile.TemporaryDirectory() as t:
            t = Path(t)
            ie2_text.apply(ie2_text.Game(PAK), {WAKE_UP: "MARK! WAKE UP! Training starts today!"}, t / "mods" / "English")
            shutil.copy2(EXE, t / EXE.name)  # mods/ is read next to the game
            (t / "ie2firestorm.pak").symlink_to(GAME / "ie2firestorm.pak")
            procs = {}
            for name, mods in (("game", ""), ("english", "English")):
                env = dict(os.environ, NTR_HEADLESS="1", NTR_FAST="1", NTR_MUTE="1", NTR_EXIT_FRAME=str(FRAME + 1),
                           NTR_INPUT=route(), NTR_SCREENSHOT_FRAMES=str(FRAME), NTR_MODS=mods,
                           NTR_SCREENSHOT=str(t / f"{name}-%d.bmp"), NTR_SAVE=str(t / f"{name}.sav"))
                procs[name] = subprocess.Popen([str(t / EXE.name)], env=env, cwd=t, stdout=subprocess.PIPE,
                                               stderr=subprocess.STDOUT, text=True, errors="replace")
            logs = {name: p.communicate(timeout=900)[0] for name, p in procs.items()}
            self.assertIn("[mods] English", logs["english"])
            w, h, game = read_bmp(t / f"game-{FRAME}.bmp")
            _, _, english = read_bmp(t / f"english-{FRAME}.bmp")
            changed = [y for y in range(h) if game[y] != english[y]]
            self.assertTrue(changed)
            self.assertGreaterEqual(min(changed), h * 3 // 4)  # the dialogue box, at the bottom


if __name__ == "__main__":
    unittest.main()
