"""The menus of IE2 drawn anew for a translation (tools/image.py on the French cartridge, roadmap 4.2.a).

IE2 draws its menus as pictures (data_iz/pic2d, pic3d), in the formats of IE3 (SFP archives, 2D and 3D PAC);
only the names are in small letters (.spf_, .spl, .spd, font12.nftr) and the letters are IE2's (é, à...).
With the game's data package (build/ie2fr.pak, made from the player's own dump): the pictures of the menus
open; an edit on the "Quit?" window writes a patch, read back with the new text and the rest unchanged.
With the build: on the route of test_ie2_newgame.py, the name screen (frame 3 650) shows "Back" in place of
"Retour", and only that button changes.
Nothing of the game is kept: the files are in a temporary folder.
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
import image as imagetool  # noqa: E402

from .test_ie2_newgame import EXE, GAME, read_bmp, route  # noqa: E402

ROOT = Path(__file__).resolve().parents[2]
PAK = ROOT / "build" / "ie2fr.pak"
QUIT = "pic2d/menu/fr/MMQuit.SPF_"


@unittest.skipUnless(PAK.exists(), "build/ie2fr.pak is missing")
class Ie2ImageTest(unittest.TestCase):
    def test_menus_open(self):
        with tempfile.TemporaryDirectory() as t:
            game = imagetool.open_game(PAK, Path(t))
            self.assertTrue(imagetool.is_ie2(game))
            arcs = imagetool.archives(game)
            self.assertIn(QUIT, arcs)
            self.assertIn("pic3d/fr/option", arcs)
            opened = 0
            for arc in arcs:
                if arc.startswith(("pic2d/menu/", "pic3d/fr/")) and not arc.endswith(".pkb"):
                    kind, entries = imagetool.load(game.retail, arc)
                    for name, d in entries:
                        try:
                            imagetool.Picture(d, kind)
                            opened += 1
                        except (imagetool.ImageError, struct.error):
                            pass  # a few entries that are not pictures
            self.assertGreater(opened, 600)
            kind, entries = imagetool.load(game.retail, "pic3d/script/fr/c2t0101.pac_")
            pic = imagetool.Picture(entries[0][1], kind)  # a picture of the story: 256x192 of a 256x256 texture
            self.assertEqual((pic.w, pic.h, pic.bpp), (256, 192, 8))
            self.assertEqual(imagetool.Picture(pic.encode(), kind).rows, pic.rows)

    def test_edit_quit_window(self):
        with tempfile.TemporaryDirectory() as t:
            t = Path(t)
            (t / "tr").mkdir()
            (t / "tr" / "images.json").write_text(json.dumps({QUIT: {"PADN_01.PAC": [
                {"erase": [96, 30, 72, 16], "from": 90},
                {"text": "Quit the game?", "box": [20, 27, 216, 22], "colour": 14, "bold": 1}]}}), encoding="utf-8")
            self.assertEqual(imagetool.check(PAK, t / "mod", t / "tr"), 0)
            self.assertEqual(imagetool.apply(PAK, t / "mod", t / "tr"), 0)
            self.assertTrue((t / "mod" / "files" / "data_iz" / f"{QUIT}.bps").exists())
            game = imagetool.open_game(PAK, t / "mod")
            before = imagetool.Picture(dict(imagetool.load(game.retail, QUIT)[1])["PADN_01.PAC"], "2d")
            after = imagetool.Picture(dict(imagetool.load(game.modded, QUIT)[1])["PADN_01.PAC"], "2d")
            changed = {y for y in range(before.h) if before.rows[y] != after.rows[y]}
            self.assertTrue(changed)
            self.assertTrue(changed <= set(range(27, 49)))  # the title band only
            bad = imagetool.Painter(game).problems(after, {"text": "Quit 😀", "box": [20, 27, 216, 22]})
            self.assertTrue(bad)



@unittest.skipUnless(PAK.exists() and EXE.exists() and (GAME / "ie2firestorm.pak").exists(), "the IE2 build or ie2firestorm.pak is missing")
class InGameTest(unittest.TestCase):
    FRAME = 3650  # the name of the save: keyboard, then "OK" and "Retour" at the bottom

    def test_redrawn_button_shows(self):
        with tempfile.TemporaryDirectory() as t:
            t = Path(t)
            (t / "tr").mkdir()
            (t / "tr" / "images.json").write_text(json.dumps({"pic2d/menu/fr/MMName.SPF_": {"NEDN_I00.PAC": [
                {"erase": [24, 40, 51, 13], "from": 23},
                {"text": "Back", "box": [24, 38, 50, 16], "colour": 7, "shadow": 10, "bold": 1}]}}), encoding="utf-8")
            self.assertEqual(imagetool.apply(PAK, t / "mods" / "English", t / "tr"), 0)
            (t / "mods" / "English" / "mod.ini").write_text("[mod]\nname = English\nversion = 1\ngame = BEEF\n")
            shutil.copy2(EXE, t / EXE.name)
            (t / "ie2firestorm.pak").symlink_to(GAME / "ie2firestorm.pak")
            procs = {}
            for name, mods in (("game", ""), ("english", "English")):
                env = dict(os.environ, NTR_HEADLESS="1", NTR_FAST="1", NTR_MUTE="1", NTR_EXIT_FRAME=str(self.FRAME + 1),
                           NTR_INPUT=route(), NTR_SCREENSHOT_FRAMES=str(self.FRAME), NTR_MODS=mods,
                           NTR_SCREENSHOT=str(t / f"{name}-%d.bmp"), NTR_SAVE=str(t / f"{name}.sav"))
                procs[name] = subprocess.Popen([str(t / EXE.name)], env=env, cwd=t, stdout=subprocess.PIPE,
                                               stderr=subprocess.STDOUT, text=True, errors="replace")
            logs = {name: p.communicate(timeout=900)[0] for name, p in procs.items()}
            self.assertIn("[mods] English", logs["english"])
            w, h, game = read_bmp(t / f"game-{self.FRAME}.bmp")
            _, _, english = read_bmp(t / f"english-{self.FRAME}.bmp")
            changed = [(x, y) for y in range(h) for x in range(w) if game[y][3 * x:3 * x + 3] != english[y][3 * x:3 * x + 3]]
            self.assertTrue(changed)
            xs, ys = [x for x, _ in changed], [y for _, y in changed]
            self.assertGreaterEqual(min(xs), w // 2)  # the right button
            self.assertGreaterEqual(min(ys), h - 40)  # at the bottom of the touch screen


if __name__ == "__main__":
    unittest.main()
