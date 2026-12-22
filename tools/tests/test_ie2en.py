"""Inazuma Eleven 2's European cartridges (config/ie2en): Firestorm (BEEP) and Blizzard (BEBP), in English.

The config checks need no game. The game test plays the save route of test_ie2_save.py (new game,
the street, the field menu's save) on build/cmake-rel-ie2en/game/ie2en(.exe) with its
ie2firestorm-en.pak, with a fake Discord (test_ie2_discord.py): the intro video, the title screen,
the story, the place's English name, a save with the game code BEEP that tools/ie2_save.py reads,
then a second launch that continues from it. A third, short run plays the Blizzard package
(ie2blizzard-en.pak, when made) to its title screen. Skipped without the build or its package
(python3 tools/extract.py --game ie2en <dump>, then python3 tools/build.py --game ie2en).
About three minutes.
"""
import json
import os
import re
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path

from .test_ie2_discord import FakeDiscord
from .test_ie2_newgame import colours, read_bmp
from .test_ie2_save import reload_route, save_route

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "tools"))
CONFIG = ROOT / "config" / "ie2en"
FR = ROOT / "config" / "ie2fr"
GAME = ROOT / "build" / "cmake-rel-ie2en" / "game"
EXE = GAME / ("ie2en.exe" if os.name == "nt" else "ie2en")
PAK = GAME / "ie2firestorm-en.pak"
BLIZZARD = GAME / "ie2blizzard-en.pak"

TITLE_FRAME, STREET_FRAME, SAVED_FRAME, SAVE_EXIT = 2990, 18990, 24300, 24500
LOADED_FRAME, RELOAD_EXIT = 4800, 5000
SHIFT = 0x620  # the bss and the overlays of the European cartridges load this much lower


def header_defines(path: Path) -> dict[str, int]:
    """The addresses of a header. NTR_BP_SHIFT is a distance (test_button_play checks its value)."""
    return {m[1]: int(m[2], 16) for m in re.finditer(r"#define (NTR_(?!BP_SHIFT)\w+) (0x[0-9A-Fa-f]+)u", path.read_text(encoding="utf-8"))}


# Measured on the French cartridge only, left out of the other IE2 headers on purpose: the play
# screen's heap object (the other cartridges read it through NTR_MATCH_PLAY_MANAGER_PTR, the heap
# is not laid out the same) and the match statistics (speedrun_game.cpp: French IE2 for now).
FR_ONLY = re.compile(r"NTR_MATCH_PLAY_MANAGER|NTR_STATS_\w+")


def fr_header_defines() -> dict[str, int]:
    fr = header_defines(ROOT / "runtime/src/game_ie2fr.h")
    return {name: address for name, address in fr.items() if not FR_ONLY.fullmatch(name)}


class Ie2enConfigTest(unittest.TestCase):
    def test_dumps(self):
        cat = json.loads((CONFIG / "dumps.json").read_text(encoding="utf-8"))
        self.assertEqual((cat["game_code"], cat["short_name"], cat["ui_language"]), ("BEEP", "ie2en", "en"))
        self.assertEqual([(d["game_code"], d["stem"], d["region"], d["languages"], d["title"]) for d in cat["dumps"]],
                         [("BEEP", "ie2firestorm-en", "EUR", ["en"], "Inazuma Eleven 2: Firestorm"),
                          ("BEBP", "ie2blizzard-en", "EUR", ["en"], "Inazuma Eleven 2: Blizzard")])
        header = (ROOT / "runtime" / "src" / "known_dumps_ie2en.h").read_text(encoding="utf-8")
        self.assertIn('#define NTR_UI_LANGUAGE "en"', header)  # the pause menu in English by default
        self.assertIn('{"BEBP", "ie2blizzard-en", "Inazuma Eleven 2: Blizzard"', header)

    def test_tools_know_the_language(self):
        from ntr.games import game_of_rom, language, localize, mod_games
        self.assertEqual((language("BEEP"), language("BEBP"), language("BEEF")), ("en", "en", "fr"))
        self.assertEqual(game_of_rom("BEBP"), "ie2en")
        self.assertEqual(localize("data_iz/logic/fr/item.dat", "en"), "data_iz/logic/en/item.dat")
        self.assertEqual(localize("data_iz/font/FONT12.NFTR", "en"), "data_iz/font/FONT12.NFTR")
        self.assertEqual(mod_games("ie2en"), "BEEP, BEBP")
        self.assertIn("game = BEEP, BEBP", (CONFIG / "mods" / "TexteHD-en" / "mod.ini").read_text(encoding="utf-8"))

    def test_code_variants(self):
        rows = [line.split("\t") for line in (CONFIG / "code_variants.tsv").read_text(encoding="utf-8").splitlines()
                if line and not line.startswith("#")]
        self.assertEqual(sum(r[1] == "stub" for r in rows), 18)
        self.assertEqual(sum(r[1] == "call" for r in rows), 14)  # 10 in main, 4 in overlay 14, as BEBF's
        self.assertTrue(all(r[0] == "BEBP" for r in rows))

    def test_same_names_as_ie2fr(self):
        def names(game):
            return sorted(line.split("\t")[2] for line in (ROOT / "config" / game / "names.tsv").read_text(encoding="utf-8").splitlines()
                          if line and not line.startswith("#"))
        self.assertEqual(names("ie2en"), names("ie2fr"))

    def test_same_host_functions_as_ie2fr(self):
        # Every function ie2fr replaces on the host (widescreen touch and bag included) is replaced here too.
        def hle(game):
            return sorted(line.split("\t")[1] for line in (ROOT / "config" / game / "hle.tsv").read_text(encoding="utf-8").splitlines()
                          if line and not line.startswith("#"))
        self.assertEqual(hle("ie2en"), hle("ie2fr"))

    def test_addresses_follow_ie2fr(self):
        fr, en = fr_header_defines(), header_defines(ROOT / "runtime/src/game_ie2en.h")
        self.assertEqual(set(fr), set(en))
        for name, address in fr.items():
            with self.subTest(name=name):
                if address < 0x020A0604:  # code: the same addresses
                    self.assertEqual(en[name], address)
                elif address >= 0x020BAF60:  # the bss and the overlays: 0x620 lower
                    self.assertEqual(en[name], address - SHIFT)
                else:  # the static data moves by a few bytes
                    self.assertLess(abs(en[name] - address), 0x100)

    def test_dsprot_follows_overlay_97(self):
        def rows(game):
            return [line.split("\t") for line in (ROOT / "config" / game / "dsprot.tsv").read_text(encoding="utf-8").splitlines()
                    if line.startswith("ov097")]
        self.assertEqual([int(r[1], 16) + SHIFT for r in rows("ie2en")], [int(r[1], 16) for r in rows("ie2fr")])


def play(pak: Path, tmp: Path, name: str, inputs: str, exit_frame: int, frames: tuple[int, ...], extra=None):
    env = dict(os.environ, NTR_HEADLESS="1", NTR_FAST="1", NTR_MUTE="1", NTR_EXIT_FRAME=str(exit_frame),
               NTR_INPUT=inputs, NTR_SCREENSHOT_FRAMES=",".join(map(str, frames)),
               NTR_SCREENSHOT=str(tmp / f"{name}-%d.bmp"), NTR_SAVE=str(tmp / f"{name}.sav"), **(extra or {}))
    env.pop("NTR_CONFIG", None)
    run = subprocess.run([str(EXE), str(pak)], capture_output=True, text=True, encoding="utf-8",
                         errors="replace", env=env, timeout=1200, cwd=GAME)
    return run.returncode, run.stdout + run.stderr


class Ie2enBotTest(unittest.TestCase):
    """The match bot on the English cartridges (drive.py "bot N ie2en"): the ball and the camera are in
    the bss, 0x620 lower; the players are on the heap, found through the pointer at 0x020E8D58."""

    def test_players_through_the_pointer(self):
        try:
            import PIL  # noqa: F401
        except ImportError:
            self.skipTest("Pillow (PIL) is not installed")
        sys.path.insert(0, str(ROOT / "tools" / "bot"))
        import ie2_match
        saved = ie2_match.PLAYERS, ie2_match.BALL, ie2_match.CAMERA, ie2_match.PLAYERS_PTR
        try:
            ie2_match.use_ie2en()
            self.assertEqual((ie2_match.BALL, ie2_match.CAMERA), (0x020C4320, 0x020C414C))

            class Mem:
                ptr = 0x02269D20  # wherever the heap put them

                def read(self, addr, n):
                    return (self.ptr.to_bytes(4, "little") if addr == 0x020E8D58 else bytes(n))[:n]

            mem = Mem()
            self.assertEqual(ie2_match.players(mem), 0x02269D20)
            mem.ptr = 0x4100  # not a pointer (outside a match): the usual place
            self.assertEqual(ie2_match.players(mem), 0x02269CE0)
        finally:
            ie2_match.PLAYERS, ie2_match.BALL, ie2_match.CAMERA, ie2_match.PLAYERS_PTR = saved


@unittest.skipUnless(os.name != "nt" and EXE.exists() and PAK.exists(), f"{EXE} or its ie2firestorm-en.pak missing")
class Ie2enGameTest(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.tmp = tempfile.TemporaryDirectory()
        tmp = Path(cls.tmp.name)
        cls.discord = FakeDiscord(tmp / "discord-ipc-0")
        cls.discord.start()
        cls.code, cls.out = play(PAK, tmp, "firestorm", save_route(), SAVE_EXIT,
                                 (TITLE_FRAME, STREET_FRAME, SAVED_FRAME),
                                 {"NTR_DISCORD_TEST": "1", "XDG_RUNTIME_DIR": str(tmp)})
        cls.discord.join(timeout=10)
        (tmp / "reload.sav").write_bytes((tmp / "firestorm.sav").read_bytes())
        cls.code2, cls.out2 = play(PAK, tmp, "reload", reload_route(), RELOAD_EXIT, (LOADED_FRAME,))

    @classmethod
    def tearDownClass(cls):
        cls.discord.server.close()
        cls.tmp.cleanup()

    def shot(self, name: str, frame: int):
        _, height, rows = read_bmp(Path(self.tmp.name) / f"{name}-{frame}.bmp")
        return rows[:height // 2], rows[height // 2:]

    def test_plays_without_unhandled_code(self):
        for code, out in ((self.code, self.out), (self.code2, self.out2)):
            self.assertEqual(code, 0, out[-2000:])
            self.assertNotIn("unhandled at", out)

    def test_title_and_field(self):
        top, bottom = self.shot("firestorm", TITLE_FRAME)
        self.assertGreater(colours(top), 200)
        top, bottom = self.shot("firestorm", STREET_FRAME)
        self.assertGreater(colours(bottom), 500)  # the 3D street

    def test_save_is_beep_and_reloads(self):
        import ie2_save
        data = (Path(self.tmp.name) / "firestorm.sav").read_bytes()
        self.assertEqual(data[4:18], b"INAZUMA2_12_EU")
        self.assertEqual(data[0x14:0x18], b"BEEP")
        info = ie2_save.info(data, ie2_save.Game.load(PAK))
        self.assertEqual(info["place"]["name"], "Mark's Street")
        # "Continue" puts Mark back in the street where he saved: the map above as before the menu.
        # (a few rows differ: the blinking marks of the map)
        loaded, street = self.shot("reload", LOADED_FRAME)[0], self.shot("firestorm", STREET_FRAME)[0]
        self.assertGreater(sum(a == b for a, b in zip(loaded, street)), len(street) * 0.8)

    def test_discord_in_english(self):
        states = [a.get("state") for a in self.discord.activities]
        for state in ("Watching a cutscene", "Title screen", "Story mode"):
            self.assertIn(state, states, states)
        details = [a.get("details", "") for a in self.discord.activities]
        self.assertTrue(any(d.endswith(" · Tokyo · Mark's Street") for d in details), details)
        self.assertTrue(self.discord.activities[-1]["assets"]["small_image"].endswith("/ie2firestorm.png"))


@unittest.skipUnless(os.name != "nt" and EXE.exists() and PAK.exists(), f"{EXE} or its ie2firestorm-en.pak missing")
class Ie2enMenuTest(unittest.TestCase):
    """The pause menu and the settings file in English: ui_language of the version played."""

    def test_settings_in_english(self):
        for pak, stem in ((PAK, "ie2firestorm-en"), (BLIZZARD, "ie2blizzard-en")):
            if not pak.exists():
                continue
            with self.subTest(stem=stem), tempfile.TemporaryDirectory() as tmp:
                tmp = Path(tmp)
                env = dict(os.environ, SDL_VIDEO_DRIVER="offscreen", NTR_FAST="1", NTR_MUTE="1", NTR_DATA_DIR=str(tmp),
                           NTR_CONFIG=str(tmp / "test.ini"), NTR_UI_PAGE="general",
                           NTR_MENU_SHOT=f"300:{tmp / 'menu.png'}")
                subprocess.run([str(EXE), str(pak)], capture_output=True, env=env, timeout=300, cwd=GAME)
                self.assertTrue((tmp / "menu.png").exists())
                ini = (tmp / "test.ini").read_text(encoding="utf-8")
                self.assertTrue(ini.startswith("; Settings of the Inazuma Eleven 2: "), ini[:200])
                self.assertIn("\nlanguage = en\n", ini)
                self.assertIn(f"\nsave = {stem}.sav\n", ini)


@unittest.skipUnless(os.name != "nt" and EXE.exists() and PAK.exists() and BLIZZARD.exists(),
                     f"{EXE}, ie2firestorm-en.pak or ie2blizzard-en.pak missing")
class Ie2enBlizzardTest(unittest.TestCase):
    def test_title_screen(self):
        with tempfile.TemporaryDirectory() as tmp:
            tmp = Path(tmp)
            code, out = play(BLIZZARD, tmp, "blizzard", "2400-2410:A", TITLE_FRAME + 10, (TITLE_FRAME,))
            self.assertEqual(code, 0, out[-2000:])
            self.assertIn("Inazuma Eleven 2: Blizzard (BEBP)", out)
            _, height, rows = read_bmp(tmp / f"blizzard-{TITLE_FRAME}.bmp")
            code, out = play(PAK, tmp, "firestorm", "2400-2410:A", TITLE_FRAME + 10, (TITLE_FRAME,))
            _, _, fire = read_bmp(tmp / f"firestorm-{TITLE_FRAME}.bmp")
            self.assertGreater(colours(rows[:height // 2]), 200)
            self.assertNotEqual(rows[:height // 2], fire[:height // 2])  # the logos differ


if __name__ == "__main__":
    unittest.main()
