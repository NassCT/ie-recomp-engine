"""IE2's HD text: the game's letters drawn again with the TexteHD mod (roadmap 3.5).

That mod (made by tools/hd_text.py, in no kit) gives a TrueType font for FONT8, FONT12 and
FONT12T; the engine (runtime/src/text_hd.cpp) hooks IE2's draw functions (config/ie2fr/hle.tsv,
addresses in runtime/src/game_ie2fr.h) and draws each letter at the 3D resolution.

The character table needs no game: ASCII, IE2's one-byte letters (config/ie2fr/charset.tsv) and
Shift-JIS. The game test plays test_ie2_newgame.py's route to Mark's house (frame 10 500: the
place's name on the top screen, a dialogue on the bottom one) at 3D resolution 2, without the
mod, with it, and with it but NTR_HD_TEXT=0: the text changes, only inside the name's banner and
the dialogue box, and NTR_HD_TEXT=0 gives the game's letters back. Skipped without
build/cmake-rel-ie2fr/game/ie2(.exe) and its ie2firestorm.pak.
"""
import json
import os
import shutil
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
import hd_text  # noqa: E402  (tools/hd_text.py)

from .test_ie2_newgame import EXE, GAME, read_bmp, route  # noqa: E402

ROOT = Path(__file__).resolve().parents[2]
FRAME = 10500
SCALE = 2


class CharsetTest(unittest.TestCase):
    def test_characters(self):
        one = hd_text.charset("ie2fr")
        c = lambda code: chr(hd_text.character(code, one)) if hd_text.character(code, one) else ""  # noqa: E731
        self.assertEqual([c(x) for x in (0x41, 0xBA, 0xB9, 0xB8, 0xB6, 0xCE, 0xD9, 0xD5)],
                         ["A", "é", "è", "ç", "œ", "€", "É", "Œ"])
        self.assertEqual(c(0x8260), "A")   # full width -> plain
        self.assertEqual(c(0x20), "")      # a blank has no HD letter
        self.assertEqual(c(0x8140), "")
        self.assertEqual(c(0xB0), "")      # no letter there

    def test_mod(self):
        made = hd_text.text_files("ie2fr")
        ini = made["mod.ini"].decode("utf-8")
        self.assertIn("game = BEEF, BEBF", ini)
        self.assertIn("former_names = Texte HD | HD Text", ini)
        self.assertEqual([o["id"] for o in json.loads(made["settings.json"])["settings"][0]["options"]],
                         ["default", "atkinson-hyperlegible", "rubik"])
        for _, _, ttf, licence in hd_text.TTF:
            self.assertTrue(ttf.is_file() and licence.is_file())


@unittest.skipUnless(EXE.exists() and (GAME / "ie2firestorm.pak").exists(), "the IE2 build or ie2firestorm.pak is missing")
class HdTextGameTest(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.tmp = tempfile.TemporaryDirectory()
        t = Path(cls.tmp.name)
        shutil.copy2(EXE, t / EXE.name)  # mods/ is read next to the game
        (t / "ie2firestorm.pak").symlink_to(GAME / "ie2firestorm.pak")
        made = hd_text.files(GAME / "ie2firestorm.pak", "ie2fr")
        # The mod ships with the game's letters; the test picks the first font, as a player would.
        settings = json.loads(made["settings.json"])
        settings["settings"][0]["default"] = "atkinson-hyperlegible"
        made["settings.json"] = json.dumps(settings).encode("utf-8")
        for rel, data in made.items():
            path = t / "mods" / "TexteHD" / rel
            path.parent.mkdir(parents=True, exist_ok=True)
            path.write_bytes(data)
        cls.shots = {}
        procs = {}
        for name, extra in (("game", {"NTR_MODS": ""}), ("hd", {"NTR_MODS": "TexteHD"}),
                            ("off", {"NTR_MODS": "TexteHD", "NTR_HD_TEXT": "0"})):
            env = dict(os.environ, NTR_HEADLESS="1", NTR_FAST="1", NTR_MUTE="1", NTR_EXIT_FRAME=str(FRAME + 1),
                       NTR_INPUT=route(), NTR_SCREENSHOT_FRAMES=str(FRAME), NTR_3D_SCALE=str(SCALE),
                       NTR_SCREENSHOT=str(t / f"{name}-%d.bmp"), NTR_SAVE=str(t / f"{name}.sav"),
                       **extra)
            procs[name] = subprocess.Popen([str(t / EXE.name)], env=env, cwd=t, stdout=subprocess.PIPE,
                                           stderr=subprocess.STDOUT, text=True, errors="replace")
        cls.logs = {name: p.communicate(timeout=900)[0] for name, p in procs.items()}
        for name in procs:
            cls.shots[name] = read_bmp(t / f"{name}-{FRAME}.bmp")

    @classmethod
    def tearDownClass(cls):
        cls.tmp.cleanup()

    def changed(self, a, b) -> list[tuple[int, int]]:
        (wa, ha, ra), (wb, hb, rb) = a, b
        self.assertEqual((wa, ha), (wb, hb))
        return [(x, y) for y in range(ha) if ra[y] != rb[y] for x in range(wa) if ra[y][3 * x:3 * x + 3] != rb[y][3 * x:3 * x + 3]]

    def test_ships_with_the_games_letters(self):
        settings = json.loads(hd_text.files(GAME / "ie2firestorm.pak", "ie2fr")["settings.json"])
        self.assertEqual(settings["settings"][0]["default"], "default")

    def test_mod_loaded(self):
        self.assertIn('TexteHD: HD text "atkinson-hyperlegible"', self.logs["hd"])

    def test_text_redrawn_in_its_boxes(self):
        w, h, _ = self.shots["game"]
        self.assertEqual((w, h), (256 * SCALE, 384 * SCALE))
        diff = self.changed(self.shots["game"], self.shots["hd"])
        self.assertGreater(len(diff), 500, "the HD letters are not drawn")
        s = SCALE
        banner = (0, 0, 100 * s, 20 * s)              # the place's name, top left of the top screen
        dialogue = (0, 192 * s + 100 * s, 256 * s, 384 * s)  # the dialogue box, bottom of the bottom screen
        outside = [(x, y) for x, y in diff if not any(b[0] <= x < b[2] and b[1] <= y < b[3] for b in (banner, dialogue))]
        self.assertEqual(outside[:10], [], "pixels changed outside the text")
        self.assertTrue(any(y < 192 * s for _, y in diff) and any(y >= 192 * s for _, y in diff))

    def test_off_gives_the_game_letters(self):
        self.assertEqual(self.changed(self.shots["game"], self.shots["off"]), [])


if __name__ == "__main__":
    unittest.main()
