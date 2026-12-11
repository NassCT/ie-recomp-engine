"""Widescreen: one setting for the layout and the 3D, and the touch screen over its whole width.

[video] widescreen = auto | 16:9 | 21:9 | off (runtime/src/config.cpp, host.cpp read_layout_settings)
gives the window its shape and widens the 3D at once; it replaced the wide and ultrawide layouts
and their widescreen = true / false. Older files are read as the nearest new setting
(migrate_widescreen): layout = wide or ultrawide becomes 16:9 or 21:9 whatever their
widescreen, a true or false under another layout becomes off. auto, the default since
2026-12-10, picks from the display's shape (host.cpp auto_widescreen): 21:9 from a width 2.05
times the height, 16:9 from 1.5 times, off below; off without a display (headless runs).

Touch (host.cpp touch_reach, host_touch): in widescreen the whole picture of the bottom screen
takes the stylus (mouse, gamepad stylus, scripts), but the game only takes x from 0 to 255: the
SDK's TP_GetCalibratedPoint clamps it, and IE2's field and bag icon read it unsigned. A touch
beside the 4:3 part reaches the game at the nearest point of its border, on the same row:
the game's touch data (IE2: 0x020C44E0, x, y, touch, validity) shows x = 0 for a touch left
of the 4:3 part and the right edge for one right of it (before this, a point left of it read
as 65 500-odd and the bag icon jumped to the right edge).

Checked without the game: the defaults in both languages and the pause menu's choices. With
the game (skipped without build/cmake-rel-ie2fr/game/ie2(.exe) and its ie2firestorm.pak): the
setting each kind of file gives (a few frames each), and touches far left and right on the
title screen (about ten seconds). With the bot's save build/checkpoints/story3-ehime-arrivee.sav
(game data, not in git; skipped without it): the Ehime street in 16:9, the bag icon dragged
from its corner into the left widescreen columns stops at the left border (x = 1, where the
game clamps it) instead of jumping to the right one (about forty seconds).
"""

import os
import re
import shutil
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path

from .test_ie2_newgame import EXE, GAME

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "tools" / "bot"))
import drive  # noqa: E402

TOUCH = 0x020C44E0  # IE2's touch data: u16 x, y, touch, validity (func_0203f1dc copies it there)
BAG_X = 0x020D4498  # the bag icon's saved place (0x020D3B60 + 0x938), clamped by the game to 1..224
SAVE = ROOT / "build" / "checkpoints" / "story3-ehime-arrivee.sav"
BOOT = "w 600;k START 6 200;k A 6 200;t 128 96 6 200;k A 6 200;k A 6 300;w 200"  # tools/regress_cases.json


def defaults(lang: str) -> str:
    text = (ROOT / "runtime" / "src" / "config.cpp").read_text(encoding="utf-8")
    parts = text.split("kDefaultConfigFr")
    return parts[0] if lang == "en" else parts[1]


class WidescreenSettingTest(unittest.TestCase):
    def test_defaults(self):
        for lang in ("en", "fr"):
            video = defaults(lang).split("[video]")[1].split("\n[")[0]
            self.assertIn("\nwidescreen = auto\n", video, lang)
            self.assertNotIn("widescreen = false", video, lang)
            self.assertIn("\nlayout = hybrid\n", video, lang)
            layout_doc = video.split("layout = hybrid")[0].split("widescreen = auto")[1]
            self.assertNotRegex(layout_doc, r";\s+(wide|ultrawide)\s*:", lang)

    def test_pause_menu(self):
        ui = (ROOT / "runtime" / "ui" / "ui.cpp").read_text(encoding="utf-8")
        self.assertIn('"video", "widescreen", {"auto", "16:9", "21:9", "off"}', ui)
        self.assertIn('"video", "layout", {"stacked", "side-by-side", "single", "hybrid"}', ui)
        self.assertNotIn('toggle_row(L("Widescreen 3D")', ui)


def run_settings(ini: str) -> str:
    """The game's log for a few frames with this settings file."""
    with tempfile.TemporaryDirectory() as tmp:
        cfg = Path(tmp) / "test.ini"
        cfg.write_text(ini, encoding="utf-8")
        env = dict(os.environ, NTR_HEADLESS="1", NTR_FAST="1", NTR_MUTE="1", NTR_EXIT_FRAME="3",
                   NTR_CONFIG=str(cfg), NTR_DATA_DIR=tmp, NTR_SAVE=str(Path(tmp) / "test.sav"),
                   NTR_LOG_FILE="")
        out = subprocess.run([str(EXE)], cwd=GAME, env=env, capture_output=True, text=True, timeout=120)
        return out.stdout + out.stderr


@unittest.skipUnless(EXE.exists() and (GAME / "ie2firestorm.pak").exists(), f"{EXE} or its ie2firestorm.pak missing")
class Ie2WidescreenSettingTest(unittest.TestCase):
    CASES = [
        ("", "off"),  # auto, headless: no display
        ("[video]\nwidescreen = auto\n", "off"),
        ("[video]\nwidescreen = 16:9\n", "16:9"),
        ("[video]\nwidescreen = 21:9\nlayout = stacked\n", "21:9"),
        ("[video]\nwidescreen = off\nlayout = single\n", "off"),
        # Older files: the wide and ultrawide layouts, with or without their widescreen 3D.
        ("[video]\nlayout = wide\nwidescreen = true\n", "16:9"),
        ("[video]\nlayout = ultrawide\nwidescreen = false\n", "21:9"),
        ("[video]\nlayout = wide\n", "16:9"),
        ("[video]\nlayout = hybrid\nwidescreen = true\n", "off"),
        # Saved by Notepad with a UTF-8 byte order mark: the first section still counts.
        ("\ufeff[video]\nwidescreen = 21:9\n", "21:9"),
    ]

    def test_each_file(self):
        for ini, shape in self.CASES:
            with self.subTest(ini=ini):
                log = run_settings(ini)
                found = re.findall(r"\[host\] widescreen: (\S+)", log)
                self.assertTrue(found, log[-2000:])
                self.assertEqual(found[-1], shape)
                self.assertNotIn("is not auto, off, 16:9 or 21:9", log)

    def test_auto_follows_the_display(self):
        """In a window (SDL's offscreen driver), auto picks from the display's shape (NTR_DISPLAY_SIZE)."""
        for size, shape in (("1920x1080", "16:9"), ("1280x800", "16:9"), ("2560x1080", "21:9"),
                            ("3440x1440", "21:9"), ("1024x768", "off"), ("1280x1024", "off")):
            with self.subTest(size=size):
                with tempfile.TemporaryDirectory() as tmp:
                    cfg = Path(tmp) / "test.ini"
                    cfg.write_text("[video]\nfullscreen = false\n", encoding="utf-8")
                    env = dict(os.environ, SDL_VIDEO_DRIVER="offscreen", NTR_DISPLAY_SIZE=size, NTR_FAST="1",
                               NTR_MUTE="1", NTR_EXIT_FRAME="3", NTR_CONFIG=str(cfg), NTR_DATA_DIR=tmp,
                               NTR_SAVE=str(Path(tmp) / "test.sav"), NTR_LOG_FILE="")
                    env.pop("NTR_HEADLESS", None)
                    out = subprocess.run([str(EXE)], cwd=GAME, env=env, capture_output=True, text=True, timeout=120)
                found = re.findall(r"\[host\] widescreen: (\S+)", out.stdout + out.stderr)
                self.assertTrue(found, (out.stdout + out.stderr)[-2000:])
                self.assertEqual(found[-1], shape)


def start(tmp: str, sav: str, ini: str) -> "drive.Game":
    cfg = Path(tmp) / "wide.ini"
    cfg.write_text(ini, encoding="utf-8")
    return drive.Game(str(EXE), tmp, sav, {"NTR_RTC": "2026-12-08 01:00:00", "NTR_CONFIG": str(cfg)})


def stop(g: "drive.Game"):
    g.run("quit")
    g.p.wait(timeout=30)
    g.log.close()
    g.inp.close()


def touch_data(g: "drive.Game") -> tuple[int, int, int]:
    raw = g.read(TOUCH, 6)
    return tuple(int.from_bytes(raw[i:i + 2], "little") for i in (0, 2, 4))


@unittest.skipUnless(EXE.exists() and (GAME / "ie2firestorm.pak").exists(), f"{EXE} or its ie2firestorm.pak missing")
class Ie2WidescreenTouchTest(unittest.TestCase):
    def test_touches_beside_the_4_3_part_reach_its_border(self):
        with tempfile.TemporaryDirectory() as tmp:
            g = start(tmp, f"{tmp}/test.sav", "[video]\nwidescreen = 21:9\n")
            try:
                g.run("w 600")
                g.run("t -80 100 3 0")  # far left: in the 21:9 columns (96 on each side)
                x, y, down = touch_data(g)
                self.assertEqual((x, down), (0, 1))
                self.assertIn(y, range(98, 103))
                g.run("w 10")
                g.run("t 330 40 3 0")  # far right
                x, y, down = touch_data(g)
                self.assertEqual(down, 1)
                self.assertIn(x, (254, 255))  # the right edge, through the ADC calibration
                self.assertIn(y, range(38, 43))
            finally:
                stop(g)


@unittest.skipUnless(EXE.exists() and (GAME / "ie2firestorm.pak").exists(), f"{EXE} or its ie2firestorm.pak missing")
@unittest.skipUnless(SAVE.exists(), f"no bot save {SAVE.name} in build/checkpoints (game data, not in git)")
class Ie2WidescreenBagTest(unittest.TestCase):
    def test_bag_dragged_into_the_left_columns_stays_on_the_left(self):
        with tempfile.TemporaryDirectory() as tmp:
            shutil.copy(SAVE, f"{tmp}/test.sav")
            g = start(tmp, f"{tmp}/test.sav", "[video]\nwidescreen = 16:9\n")
            try:
                for c in BOOT.split(";"):
                    g.run(c)
                g.run("shot street")
                bmp = (Path(tmp) / "shots" / "street.bmp").read_bytes()
                self.assertEqual(int.from_bytes(bmp[18:22], "little"), 340)  # the street's 3D is widened
                self.assertEqual(int.from_bytes(g.read(BAG_X, 2), "little"), 224)  # top-right corner
                # Grab the bag (32x32 from 224,2) and drag it into the left columns (16:9: 42 on each side).
                g.run("drag 240 18 -40 100 40 20")
                self.assertEqual(int.from_bytes(g.read(BAG_X, 2), "little"), 1)
            finally:
                stop(g)


if __name__ == "__main__":
    unittest.main()
