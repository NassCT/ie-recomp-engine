"""Widescreen touch in IE2's field (roadmap 1.7.c-15, wide_touch.cpp).

With widescreen on, the game hooks of config/ie2fr/hle.tsv hand the stylus's wide x to the
bag icon: dragged into the right widened columns, it stays there (up to x 254, the DS stopping
at 224). Any other touch keeps the nearest point of the 4:3 edge: the field's walk reads x as
8 bits, so a drag from the middle of the screen into the widened columns, given the wide x,
turned Mark around (-4 read as 252); he now keeps walking the same way. The game's place of the bag (0x020D3B60 + 0x938, kept in the save) stays 224, so
the save is one a DS writes. With widescreen off, the same drag stops at 224, as on a DS, and a
bag left in the widened columns (a savestate made at 21:9) comes back to 224. Played with
tools/bot/drive.py from the in-game save of the regress suite
(build/checkpoints/story3-ehime-arrivee.sav, Ehime west street).
Integration test: skipped without build/cmake-rel-ie2fr/game/ie2(.exe), its ie2firestorm.pak or
the save. Eight runs of about two minutes each.
"""
import os
import shutil
import sys
import tempfile
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "tools" / "bot"))
import drive  # noqa: E402

from .test_ie2_newgame import read_bmp  # noqa: E402

GAME = ROOT / "build" / "cmake-rel-ie2fr" / "game"
EXE = GAME / ("ie2.exe" if os.name == "nt" else "ie2")
SAVE = ROOT / "build" / "checkpoints" / "story3-ehime-arrivee.sav"
BOOT = "w 600;k START 6 200;k A 6 200;t 128 96 6 200;k A 6 200;k A 6 300"  # regress_cases.json
BAG_PLACE = 0x020D3B60 + 0x938
MARK_X = 0x020BF45C  # Mark's x on the field (signed word, grows to the right)


def run(tmp: str, widescreen: str, commands: str) -> tuple[int, str]:
    """Plays the commands in the data folder tmp; the bag's place in the game's memory after
    them, and the game's log."""
    ini = Path(tmp) / "settings.ini"
    ini.write_text(f"[video]\nwidescreen = {widescreen}\n", encoding="utf-8")
    sav = Path(tmp) / "game.sav"
    shutil.copyfile(SAVE, sav)
    env = {"NTR_MODS": "", "NTR_RTC": "2026-01-01 12:00:00", "NTR_CONFIG": str(ini), "NTR_WIDE_LOG": "1"}
    g = drive.Game(str(EXE), tmp, str(sav), env)
    try:
        for c in commands.split(";"):
            g.run(c)
        place = int.from_bytes(g.read(BAG_PLACE, 2), "little")
    finally:
        g.send("quit")
        g.p.wait(timeout=60)
    return place, (Path(tmp) / "log").read_text(encoding="utf-8", errors="replace")


def walk(widescreen: str, to_x: int) -> list[int]:
    """Mark's x while the stylus, put down in the middle of the screen, is dragged to to_x
    (beyond the 4:3 part) and held there: one reading every 10 frames."""
    with tempfile.TemporaryDirectory() as tmp:
        ini = Path(tmp) / "settings.ini"
        ini.write_text(f"[video]\nwidescreen = {widescreen}\n", encoding="utf-8")
        sav = Path(tmp) / "game.sav"
        shutil.copyfile(SAVE, sav)
        env = {"NTR_MODS": "", "NTR_RTC": "2026-01-01 12:00:00", "NTR_CONFIG": str(ini)}
        g = drive.Game(str(EXE), tmp, str(sav), env)
        xs = []
        try:
            for c in BOOT.split(";"):
                g.run(c)
            for i in range(81):  # 40 frames of drag, then 40 held beyond the edge
                g.step("-", 128 + (to_x - 128) * min(i, 40) // 40, 120)
                if i % 10 == 0:
                    xs.append(int.from_bytes(g.read(MARK_X, 4), "little", signed=True))
        finally:
            g.send("quit")
            g.p.wait(timeout=60)
        return xs


def menu_shown(widescreen: str, commands: str) -> int:
    """Plays the commands, then counts the orange pixels of the field menu's list (left half of
    the bottom screen) in a capture: none while the field is shown, thousands once the bag's
    menu is open."""
    with tempfile.TemporaryDirectory() as tmp:
        run(tmp, widescreen, commands + ";shot menu")
        width, height, rows = read_bmp(Path(tmp) / "shots" / "menu.bmp")
    return sum(1 for row in rows[height // 2:] for x in range(0, width // 2)
               if row[3 * x + 2] > 200 and 80 < row[3 * x + 1] < 160 and row[3 * x] < 60)


def play(widescreen: str) -> tuple[int, str]:
    """The bag's place after dragging it to the right, and the game's log."""
    with tempfile.TemporaryDirectory() as tmp:
        return run(tmp, widescreen, BOOT + ";drag 247 21 330 30 20 40;t -60 96 20 20")


@unittest.skipUnless(EXE.exists() and (GAME / "ie2firestorm.pak").exists() and SAVE.exists(),
                     f"{EXE}, its ie2firestorm.pak or {SAVE.name} missing")
class WidescreenTouchTest(unittest.TestCase):
    def test_bag_and_touch_reach_the_widened_columns(self):
        place, log = play("21:9")
        self.assertIn("[wide] bag at 254 (place 224)", log)
        self.assertEqual(place, 224, "the game's place (the save) left the DS's range")
        self.assertIn("[wide] touch -60", log)

    def test_a_wide_bag_comes_back_without_widescreen(self):
        # A savestate made with the bag in the widened columns, loaded with widescreen off: the
        # bag comes back to 224, where the 4:3 picture shows it and the stylus can take it.
        with tempfile.TemporaryDirectory() as tmp:
            run(tmp, "21:9", BOOT + ";drag 247 21 330 30 20 40;w 30;ss 1")
            place, log = run(tmp, "off", "w 300;sl 1;w 30;drag 237 20 150 60 20 40;w 30")
        self.assertIn("[wide] bag back at 224 (no widescreen)", log)
        self.assertEqual(place, 133, "the bag shown at 224 was not dragged back into the picture")

    def test_a_drag_beyond_the_edge_keeps_its_way(self):
        # The touch drag of the field (Mark walks towards the stylus): from the middle of the
        # screen to the left widened columns and to the right ones, at 21:9.
        for to_x, sign in ((-80, -1), (336, 1)):
            with self.subTest(to_x=to_x):
                xs = walk("21:9", to_x)
                steps = [sign * (b - a) for a, b in zip(xs[2:], xs[3:])]  # once he has started
                self.assertTrue(all(s > 0 for s in steps), f"Mark turned around: x {xs}")

    def test_a_tap_after_a_drag_past_the_bag_opens_the_menu(self):
        # Owner's test of 2026-12-17: the bag dragged to the right with the stylus let go past the
        # icon (x 330, the icon stopped at 254) left the game's drag flag set, and the next tap on
        # the bag did nothing (a second one opened the menu). The stylus is kept on the icon.
        self.assertGreater(menu_shown("21:9", BOOT + ";drag 247 21 330 30 20 40;w 20;t 268 22 6 60"), 1000)
        self.assertLess(menu_shown("21:9", BOOT + ";drag 247 21 330 30 20 40;w 80"), 1000)

    def test_off_keeps_the_ds_limits(self):
        place, log = play("off")
        self.assertEqual(place, 224)
        self.assertNotIn("[wide]", log)


if __name__ == "__main__":
    unittest.main()
