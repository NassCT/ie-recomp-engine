"""Inazuma Eleven 2 Blizzard (Tempête de Glace, BEBF) runs on the same executable as Fire Storm
(Tempête de Feu, BEEF): the version is the one of the package played (ie2blizzard.pak), and the player's files
of each version stay apart (ie2blizzard.ini, saves/ie2blizzard.sav, savestates/ie2blizzard-slot1.state).
A third, short run finds them under the names of older releases (saves/ie2glace.sav,
savestates/ie2glace-slot1.state) when only those exist.

One run of the new game's route (test_ie2_newgame.py) to Mark's room, 8 100 frames, with a fake Discord (test_ie2_discord.py) and two mods: one made for both versions,
one for Tempête de Feu only. The title screen is compared with Tempête de Feu's at the same
frame (a second, shorter run): the logos differ.

Integration test, optional: it needs build/cmake-rel-ie2fr/game/ie2(.exe) and, beside it,
ie2firestorm.pak and ie2blizzard.pak, the package made from a Tempête de Glace cartridge (python
tools/extract.py <blizzard.nds> --no-files, then python tools/build.py: it is placed there).
Skipped without them. About 40 seconds.
"""
import os
import shutil
import subprocess
import tempfile
import unittest
from pathlib import Path

from .test_ie2_discord import FakeDiscord
from .test_ie2_newgame import EXE, GAME, TITLE_FRAME, colours, read_bmp, route

DIALOGUE_FRAME = 8000  # Mark's room: "Laisse-moi dormir, maman..."
EXIT_FRAME = 8100
BLIZZARD = GAME / "ie2blizzard.pak"


def run_game(pak: Path, tmp: Path, exit_frame: int, frames: tuple[int, ...], extra: dict | None = None):
    env = dict(os.environ, NTR_HEADLESS="1", NTR_FAST="1", NTR_MUTE="1", NTR_EXIT_FRAME=str(exit_frame),
               NTR_INPUT=route(), NTR_DATA_DIR=str(tmp) + "/", NTR_SCREENSHOT_FRAMES=",".join(map(str, frames)),
               NTR_SCREENSHOT=str(tmp / "shot-%d.bmp"), **(extra or {}))
    env.pop("NTR_SAVE", None)  # the version's own save in tmp/saves/
    env.pop("NTR_CONFIG", None)
    run = subprocess.run([str(EXE), str(pak)], capture_output=True, text=True, encoding="utf-8",
                         errors="replace", env=env, timeout=600, cwd=GAME)
    return run.returncode, run.stdout + run.stderr


@unittest.skipUnless(EXE.exists() and (GAME / "ie2firestorm.pak").exists() and BLIZZARD.exists() and os.name != "nt",
                     f"optional: no {BLIZZARD.name} (Tempête de Glace) beside {EXE}")
class Ie2BlizzardTest(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.tmp = tempfile.TemporaryDirectory()
        tmp = Path(cls.tmp.name)
        cls.blizzard, cls.fire = tmp / "blizzard", tmp / "fire"
        for folder in (cls.blizzard, cls.fire):
            folder.mkdir()
        # Two mods that change nothing the game reads: what counts is whether they are taken.
        for name, game in (("both", "BEEF, BEBF"), ("fireonly", "BEEF")):
            mod = cls.blizzard / "mods" / name
            (mod / "files").mkdir(parents=True)
            (mod / "mod.ini").write_text(f"[mod]\nname = {name}\nversion = 1\ngame = {game}\n", encoding="utf-8")
        cls.discord = FakeDiscord(cls.blizzard / "discord-ipc-0")
        cls.discord.start()
        cls.code, cls.out = run_game(BLIZZARD, cls.blizzard, EXIT_FRAME, (TITLE_FRAME, DIALOGUE_FRAME), {
            "NTR_DISCORD_TEST": "1", "XDG_RUNTIME_DIR": str(cls.blizzard), "NTR_MODS": "both,fireonly",
            "NTR_STATE_SAVE": str(DIALOGUE_FRAME)})
        cls.discord.join(timeout=10)
        cls.fire_code, cls.fire_out = run_game(GAME / "ie2firestorm.pak", cls.fire, TITLE_FRAME + 10, (TITLE_FRAME,))
        # The files of the first run under their old names, as an older release left them.
        cls.old = tmp / "old"
        for folder, new, old in (("saves", "ie2blizzard.sav", "ie2glace.sav"),
                                 ("savestates", "ie2blizzard-slot1.state", "ie2glace-slot1.state")):
            (cls.old / folder).mkdir(parents=True)
            if (cls.blizzard / folder / new).is_file():
                shutil.copy(cls.blizzard / folder / new, cls.old / folder / old)
        cls.old_code, cls.old_out = run_game(BLIZZARD, cls.old, 40, (), {"NTR_STATE_LOAD": "20", "NTR_MODS": "both"})

    @classmethod
    def tearDownClass(cls):
        cls.tmp.cleanup()

    def test_runs_to_the_exit_frame(self):
        self.assertEqual(self.code, 0, self.out[-3000:])
        self.assertIn(f"exiting after {EXIT_FRAME} frames", self.out)

    def test_plays_blizzard(self):
        self.assertIn("[setup] version: Inazuma Eleven 2 - Tempete de Glace (BEBF)", self.out)
        self.assertNotIn("[setup] version:", self.fire_out)  # Tempête de Feu is the first version

    def test_title_screen_is_blizzard(self):
        blizzard = read_bmp(self.blizzard / f"shot-{TITLE_FRAME}.bmp")[2]
        fire = read_bmp(self.fire / f"shot-{TITLE_FRAME}.bmp")[2]
        self.assertGreater(colours(blizzard), 20)  # a picture, not a blank screen
        self.assertNotEqual(blizzard, fire)

    def test_dialogue(self):
        # Mark's room: the map above, the room and the text box below.
        _, height, rows = read_bmp(self.blizzard / f"shot-{DIALOGUE_FRAME}.bmp")
        self.assertGreater(colours(rows[:height // 2]), 10)
        self.assertGreater(colours(rows[height // 2:]), 50)

    def test_files_of_its_own(self):
        states = self.blizzard / "savestates"
        self.assertTrue((states / "ie2blizzard-slot1.state").is_file(), sorted(states.rglob("*")) if states.exists() else None)
        self.assertFalse((states / "ie2firestorm-slot1.state").exists())
        # The default save of Tempête de Glace, never Tempête de Feu's ie2firestorm.sav; the game writes
        # it at the start of a new game, with its game code.
        saves = self.blizzard / "saves"
        self.assertEqual(sorted(p.name for p in saves.glob("*.sav")), ["ie2blizzard.sav"])
        self.assertEqual((saves / "ie2blizzard.sav").read_bytes()[0x14:0x18], b"BEBF")

    def test_reads_the_old_names(self):
        self.assertEqual(self.old_code, 0, self.old_out[-3000:])
        self.assertRegex(self.old_out, r"\[card\] loaded save .*ie2glace\.sav")
        self.assertIn("[state] slot 1 loaded", self.old_out)
        # Nothing is renamed by the game: the launcher does that.
        self.assertTrue((self.old / "saves" / "ie2glace.sav").is_file())

    def test_mods_for_the_version(self):
        self.assertIn("[mods] both v1: 0 files", self.out)
        self.assertIn("[mods] fireonly is off because of the errors above", self.out)
        self.assertRegex(self.out, r"\[mods\] fireonly: error: .*\(BEEF\)")

    def test_discord_says_blizzard(self):
        badges = {a.get("assets", {}).get("small_text") for a in self.discord.activities}
        self.assertIn("Inazuma Eleven 2 - Tempête de Glace", badges, self.discord.activities[-3:])


if __name__ == "__main__":
    unittest.main()
