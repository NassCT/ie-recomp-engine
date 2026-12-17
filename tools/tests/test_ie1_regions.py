"""The English (config/ie1en, YEEP), Italian (config/ie1it, YEEI), Spanish (config/ie1es, YEES),
and Japanese (config/ie1jp, YEEJ) Inazuma Eleven 1 cartridges play: the intro video (overlay 88 on
EU, overlay 4 with embedded Mobiclip in main on JP), the title screen, a new game up to the school
grounds, a save from the game's menu, and a second launch that loads it.

First launch, the same inputs on the EU cartridges (the frames of a session played with
tools/bot/drive.py on the English one):
  600         the intro video, overlay 88 loaded
  1000        touch: the video stops, the title screen (overlay 3)
  1605        touch "New Game" ("Nuova partita"), 1759 A: the save file's name keyboard
  1914-1988   two letters, a third touch, "Confirm"
  2114-8228   A every 43 frames: the opening, its video and the first talks, up to the school grounds
  8274-8467   X opens the menu, DOWN five times, A; 8590-8778 the same again: the save screen
  8931-9396   A every 155 frames: the slot, the confirmations, "Save complete."
Second launch, on that save: 1000 touch, 1700 A ("Continue", chosen when a save exists), 2000
and 2300 A: the slot and "Loading complete.", then the school grounds again.

Also: the save starts with the game's header and the cartridge's game code, and the pause menu
takes its language from the settings (Italian on the Italian cartridge, Spanish on the Spanish
one, Japanese on the English one, German on the Japanese one: runtime/ui/lang/{it,es,ja,de}.tsv
and the Japanese font) and draws its General page in it.

Integration test: skipped for a cartridge without build/cmake-rel-<game>/game/<game>(.exe) and
its <game>.pak (python tools/extract.py --game ie1en <dump>, then python tools/build.py --game
ie1en). About a minute per cartridge.
"""

import os
import subprocess
import tempfile
import unittest
from pathlib import Path

from .test_ie2_newgame import colours, read_bmp

ROOT = Path(__file__).resolve().parents[2]
GAMES = {"ie1en": "YEEP", "ie1it": "YEEI", "ie1es": "YEES", "ie1jp": "YEEJ"}
# The pause menu's language each run sets: Italian/Spanish on their cartridges, Japanese on
# English, German on Japanese so every non-default UI catalogue gets live screenshot coverage.
MENU_LANGUAGE = {"ie1en": "ja", "ie1it": "it", "ie1es": "es", "ie1jp": "de"}
VIDEO, TITLE, GROUNDS, SAVED, SAVE_EXIT = 600, 1600, 8200, 9500, 9520
LOAD_TITLE, LOADED, LOAD_EXIT = 1600, 3400, 3410


def exe(game: str) -> Path:
    return ROOT / "build" / f"cmake-rel-{game}" / "game" / (f"{game}.exe" if os.name == "nt" else game)


def press(frame: int, key: str, hold: int = 3) -> str:
    return f"{frame}-{frame + hold}:{key}"


def new_game_and_save(game: str = "ie1en") -> str:
    if game == "ie1jp":
        steps = [
            "1001-1005:TOUCH@128,96",
            press(1605, "A", 5),
            press(1760, "A", 5),
            press(1960, "A", 4),
            press(1985, "RIGHT", 4),
            press(2005, "A", 4),
            "2030-2034:TOUCH@88,178",
            press(2110, "A", 4),
            press(2180, "A", 4),
        ]
        steps += [press(f, "A", 2) for f in range(2240, 8200, 43)]
        steps += [
            "8240-8320:DOWN",
            "8330-8400:RIGHT",
            press(8460, "X", 4),
        ]
        steps += [press(8560 + 20 * k, "DOWN", 2) for k in range(5)]
        steps += [press(f, "A", 3) for f in range(8680, 9481, 160)]
        return ";".join(steps)

    steps = ["1001-1004:TOUCH@128,96", "1605-1608:TOUCH@128,98", press(1759, "A", 2)]
    steps += [f"{f}-{f + 3}:TOUCH@{x},105" for f, x in ((1914, 46), (1938, 63), (1962, 79))]
    steps += ["1988-1991:TOUCH@80,165", press(2114, "A", 2)]
    steps += [press(f, "A", 2) for f in range(2239, 8229, 43)]
    for menu in (8274, 8590):  # X, DOWN to "Save", A (the first time closes the menu)
        steps.append(press(menu, "X"))
        if menu == 8274:
            steps.append("8370-8373:TOUCH@40,302")  # what the session sent: off the screen
        first = menu + 101 if menu == 8274 else menu + 94
        steps += [press(first + 18 * k, "DOWN", 2) for k in range(5)]
        steps.append(press(first + 90 if menu == 8274 else first + 92, "A", 2))
    steps += [press(f, "A", 2) for f in range(8931, 9397, 155)]
    return ";".join(steps)


def run(game: str, data: Path, frames: str, exit_frame: int, inputs: str, extra: dict | None = None) -> str:
    env = dict(os.environ, NTR_HEADLESS="1", NTR_FAST="1", NTR_MUTE="1", NTR_EXIT_FRAME=str(exit_frame),
               NTR_RTC="2026-12-08 01:00:00", NTR_SAVE=str(data / "test.sav"), NTR_DATA_DIR=str(data),
               NTR_CONFIG=str(data / "test.ini"), NTR_INPUT=inputs, NTR_SCREENSHOT_FRAMES=frames,
               NTR_SCREENSHOT=str(data / "shot-%d.bmp"), **(extra or {}))
    done = subprocess.run([str(exe(game))], capture_output=True, text=True, encoding="utf-8",
                          errors="replace", env=env, timeout=600, cwd=exe(game).parent)
    return f"exit {done.returncode}\n" + done.stdout + done.stderr


class _Cartridge:
    GAME = ""
    INTRO_OVERLAY = 88
    SAVE_MAGIC = b"INAZUMA_11_EU"

    @classmethod
    def setUpClass(cls):
        cls.tmp = tempfile.TemporaryDirectory()
        cls.data = Path(cls.tmp.name)
        (cls.data / "test.ini").write_text(f"[ui]\nlanguage = {MENU_LANGUAGE[cls.GAME]}\n", encoding="utf-8")
        cls.out = run(cls.GAME, cls.data, f"{VIDEO},{TITLE},{GROUNDS},{SAVED}", SAVE_EXIT,
                      new_game_and_save(cls.GAME))
        cls.save = (cls.data / "test.sav").read_bytes() if (cls.data / "test.sav").exists() else b""
        cls.reload = run(cls.GAME, cls.data, f"{LOAD_TITLE},{LOADED}", LOAD_EXIT,
                         "1000-1004:TOUCH@128,96;1700-1704:A;2000-2004:A;2300-2304:A;2600-2604:A")
        # The pause menu's General page (the language choice) over the title screen, in English
        # and in the run's language.
        cls.menus = {}
        for lang in ("en", MENU_LANGUAGE[cls.GAME]):
            (cls.data / "menu.ini").write_text(f"[ui]\nlanguage = {lang}\n", encoding="utf-8")
            out = cls.data / f"menu-{lang}.png"
            env = dict(os.environ, SDL_VIDEO_DRIVER="offscreen", NTR_FAST="1", NTR_MUTE="1",
                       NTR_DATA_DIR=str(cls.data), NTR_CONFIG=str(cls.data / "menu.ini"), NTR_UI_PAGE="general",
                       NTR_INPUT="1000-1004:TOUCH@128,96", NTR_MENU_SHOT=f"1300:{out}")
            subprocess.run([str(exe(cls.GAME))], capture_output=True, env=env, timeout=300, cwd=exe(cls.GAME).parent)
            cls.menus[lang] = out.read_bytes() if out.exists() else b""

    @classmethod
    def tearDownClass(cls):
        cls.tmp.cleanup()

    def shot(self, frame: int) -> tuple[list[bytes], list[bytes]]:
        width, height, rows = read_bmp(self.data / f"shot-{frame}.bmp")
        # The screenshots follow the settings' 3D resolution: brought back to the DS's pixels.
        k = width // 256
        self.assertEqual((width, height), (256 * k, 384 * k))
        rows = [b"".join(row[x * 3:x * 3 + 3] for x in range(0, width, k)) for row in rows[::k]]
        return rows[:192], rows[192:]

    def test_runs_to_the_exit_frame(self):
        for out in (self.out, self.reload):
            self.assertTrue(out.startswith("exit 0\n"), out[-2000:])
            self.assertNotIn("was not recompiled", out)
            self.assertNotIn("unhandled", out)

    def test_intro_video_and_title(self):
        self.assertIn(f"[ovl] overlay {self.INTRO_OVERLAY} active", self.out)
        top, bottom = self.shot(VIDEO)
        self.assertEqual(colours(top), 1)
        self.assertGreater(colours(bottom), 200)
        self.assertIn("[ovl] overlay 3 active", self.out)
        top, bottom = self.shot(TITLE)
        self.assertGreater(colours(top), 100)

    def test_new_game_reaches_the_school_grounds(self):
        self.assertIn("[ovl] overlay 0 active", self.out)  # the field
        top, bottom = self.shot(GROUNDS)
        self.assertGreater(colours(top), 30)  # the map
        self.assertGreater(colours(bottom), 100)  # the field

    def test_save_has_the_cartridge_code(self):
        self.assertEqual(len(self.save), 0x10000)
        self.assertEqual(self.save[4:4 + len(self.SAVE_MAGIC)], self.SAVE_MAGIC)
        self.assertEqual(self.save[0x14:0x18], GAMES[self.GAME].encode())

    def test_second_launch_loads_the_save(self):
        self.assertIn("[ovl] overlay 0 active", self.reload)
        top, bottom = self.shot(LOADED)
        self.assertGreater(colours(bottom), 100)

    def test_menu_language_accepted(self):
        self.assertNotIn("is not en", self.out)

    def test_menu_drawn_in_its_language(self):
        lang = MENU_LANGUAGE[self.GAME]
        for data in self.menus.values():
            self.assertTrue(data.startswith(b"\x89PNG"))
            self.assertGreater(len(data), 20000)
        self.assertNotEqual(self.menus["en"], self.menus[lang])


@unittest.skipUnless(exe("ie1en").exists() and (exe("ie1en").parent / "ie1en.pak").exists(), "ie1en not built")
class Ie1EnglishTest(_Cartridge, unittest.TestCase):
    GAME = "ie1en"


@unittest.skipUnless(exe("ie1it").exists() and (exe("ie1it").parent / "ie1it.pak").exists(), "ie1it not built")
class Ie1ItalianTest(_Cartridge, unittest.TestCase):
    GAME = "ie1it"


@unittest.skipUnless(exe("ie1es").exists() and (exe("ie1es").parent / "ie1es.pak").exists(), "ie1es not built")
class Ie1SpanishTest(_Cartridge, unittest.TestCase):
    GAME = "ie1es"


@unittest.skipUnless(exe("ie1jp").exists() and (exe("ie1jp").parent / "ie1jp.pak").exists(), "ie1jp not built")
class Ie1JapaneseTest(_Cartridge, unittest.TestCase):
    GAME = "ie1jp"
    INTRO_OVERLAY = 4
    SAVE_MAGIC = b"INAZUMA_ELEVEN\x00\x00"


if __name__ == "__main__":
    unittest.main()
