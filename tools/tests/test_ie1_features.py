"""The player features of the engine work in Inazuma Eleven 1 (config/ie1) too: the pause menu,
music mods, achievements and the Discord presence.

  - pause menu: NTR_MENU_SHOT opens it over the title screen; every page is drawn and differs
    from the others (as test_pause_menu.py for IE2);
  - music mod: a mod whose music/TITLE.wav is a test signal of its own (no game audio) plays
    in place of the title theme (stream TITLE.SAD), by the log of NTR_LOG_MUSIC and the
    recording (NTR_WAV);
  - achievements: config/ie1/achievements is placed next to the game and loaded;
  - Discord presence: a fake Discord (test_ie2_discord.py) gets the intro video, then the
    title screen (overlays 88 and 3 of game_ie1.h).

Integration test: skipped without build/cmake-rel-ie1/game/ie1(.exe) and its ie1.pak
(python tools/extract.py --game ie1 <dump>, then python tools/build.py --game ie1). About a
minute and a half.
"""
import array
import os
import subprocess
import sys
import tempfile
import unittest
import wave
from pathlib import Path

from .test_ie1_boot import EXE, GAME
from .test_ie2_discord import FakeDiscord
from .test_ie2_music_mod import make_test_wav, tone_share

PAGES = ["states", "achievements", "game", "display", "sound", "controls", "accessibility", "mods"]
# The intro video is skipped by a touch at frame 1000; the title screen and its theme follow.
SKIP_VIDEO = "1000-1004:TOUCH@128,96"
TITLE_EXIT = 1700
# The Discord test: the video skipped later and the title screen kept longer (see there).
PRESENCE_SKIP_VIDEO = "2500-2504:TOUCH@128,96"
PRESENCE_EXIT = 5500


@unittest.skipUnless(EXE.exists() and (GAME / "ie1.pak").exists(), f"{EXE} or its ie1.pak missing")
class Ie1PauseMenuTest(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.tmp = tempfile.TemporaryDirectory()
        tmp = Path(cls.tmp.name)
        cls.shots = {}
        for page in PAGES:
            out = tmp / f"{page}.png"
            env = dict(os.environ, SDL_VIDEO_DRIVER="offscreen", NTR_FAST="1", NTR_MUTE="1", NTR_DATA_DIR=str(tmp),
                       NTR_INTERFACE="original", NTR_CONFIG=str(tmp / "test.ini"), NTR_UI_PAGE=page, NTR_INPUT=SKIP_VIDEO,
                       NTR_MENU_SHOT=f"1300:{out}")
            subprocess.run([str(EXE)], capture_output=True, env=env, timeout=300, cwd=GAME)
            cls.shots[page] = out.read_bytes() if out.exists() else b""

    @classmethod
    def tearDownClass(cls):
        cls.tmp.cleanup()

    def test_every_page_is_drawn(self):
        for page, data in self.shots.items():
            self.assertTrue(data.startswith(b"\x89PNG"), f"{page}: no picture")
            self.assertGreater(len(data), 20000, f"{page}: nearly empty")

    def test_pages_differ(self):
        seen = {}
        for page, data in self.shots.items():
            self.assertNotIn(data, seen, f"{page} looks like {seen.get(data)}")
            seen[data] = page


@unittest.skipUnless(EXE.exists() and (GAME / "ie1.pak").exists(), f"{EXE} or its ie1.pak missing")
class Ie1MusicModTest(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.tmp = tempfile.TemporaryDirectory()
        data = Path(cls.tmp.name)
        mod = data / "mods" / "TestMusic"
        (mod / "music").mkdir(parents=True)
        (mod / "mod.ini").write_text("[mod]\nname = Test music\nversion = 1\n", encoding="utf-8")
        make_test_wav(mod / "music" / "TITLE.wav", 6)
        env = dict(os.environ, NTR_HEADLESS="1", NTR_FAST="1", NTR_EXIT_FRAME=str(TITLE_EXIT), NTR_INPUT=SKIP_VIDEO,
                   NTR_DATA_DIR=str(data), NTR_SAVE=str(data / "t.sav"), NTR_MODS="TestMusic",
                   NTR_LOG_MUSIC="1", NTR_WAV=str(data / "sound.wav"))
        env.pop("NTR_MUTE", None)
        run = subprocess.run([str(EXE)], capture_output=True, text=True, encoding="utf-8", errors="replace",
                             env=env, timeout=600, cwd=GAME)
        cls.code, cls.out = run.returncode, run.stdout + run.stderr
        with wave.open(str(data / "sound.wav")) as w:
            cls.rate = w.getframerate()
            cls.samples = array.array("h", w.readframes(w.getnframes()))
        if sys.byteorder == "big":
            cls.samples.byteswap()

    @classmethod
    def tearDownClass(cls):
        cls.tmp.cleanup()

    def test_log(self):
        self.assertEqual(self.code, 0, self.out[-2000:])
        self.assertIn("[mods] TestMusic: 1 music tracks", self.out)
        self.assertIn("[music] title: stream, replaced by a mod", self.out)
        self.assertIn("[music] title: the mod's track starts", self.out)

    def test_the_mod_plays_instead_of_the_title_theme(self):
        # the last seconds of the run, on the title screen
        count = self.rate // 2
        end = len(self.samples) // 2
        shares = [(tone_share(self.samples, 0, end - k * count, count, self.rate, 440),
                   tone_share(self.samples, 1, end - k * count, count, self.rate, 660)) for k in (2, 4, 6)]
        for left, right in shares:
            self.assertGreater(left, 0.98, shares)
            self.assertGreater(right, 0.98, shares)


@unittest.skipUnless(os.name != "nt" and EXE.exists() and (GAME / "ie1.pak").exists(), f"{EXE} or its ie1.pak missing")
class Ie1DiscordAndAchievementsTest(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.tmp = tempfile.TemporaryDirectory()
        tmp = Path(cls.tmp.name)
        cls.discord = FakeDiscord(tmp / "discord-ipc-0")
        cls.discord.start()
        # The presence goes out at most every 4 seconds (discord.cpp, kSendGapNs): the video
        # and the title screen are each given more frames than the other tests give them
        # (a few seconds of a fast run), or one of the two states may never be sent.
        # The presence speaks the interface's language, English by default: French here.
        (tmp / "test.ini").write_text("[ui]\nlanguage = fr\n", encoding="utf-8")
        env = dict(os.environ, NTR_HEADLESS="1", NTR_FAST="1", NTR_MUTE="1", NTR_EXIT_FRAME=str(PRESENCE_EXIT),
                   NTR_INPUT=PRESENCE_SKIP_VIDEO, NTR_SAVE=str(tmp / "test.sav"), NTR_DATA_DIR=str(tmp),
                   NTR_DISCORD_TEST="1", XDG_RUNTIME_DIR=str(tmp), NTR_INTERFACE="original", NTR_CONFIG=str(tmp / "test.ini"))
        run = subprocess.run([str(EXE)], capture_output=True, text=True, encoding="utf-8",
                             errors="replace", env=env, timeout=600, cwd=GAME)
        cls.code, cls.out = run.returncode, run.stdout + run.stderr
        cls.discord.join(timeout=10)

    @classmethod
    def tearDownClass(cls):
        cls.discord.server.close()
        cls.tmp.cleanup()

    def test_achievements_loaded(self):
        self.assertEqual(self.code, 0, self.out[-2000:])
        self.assertIn("[achievements] 22 defined", self.out)

    def test_presence(self):
        self.assertEqual(self.discord.hello["client_id"], "1579259552942260304")
        states = [a.get("state") for a in self.discord.activities]
        self.assertIn("Regarde une cinématique", states, states)
        self.assertIn("Écran titre", states, states)
        self.assertLess(states.index("Regarde une cinématique"), states.index("Écran titre"))
        last = self.discord.activities[-1]
        self.assertTrue(last["assets"]["large_image"].endswith("/logo.png"))


if __name__ == "__main__":
    unittest.main()
