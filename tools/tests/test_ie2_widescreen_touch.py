"""Widescreen touch in IE2's field (roadmap 1.7.c-15, wide_touch.cpp).

With widescreen on, the game hooks of config/ie2fr/hle.tsv hand the stylus's wide x to the
field: the bag icon dragged into the right widened columns stays there (its place, kept by the
game at 0x020D3B60 + 0x938, goes past the DS's 224, up to 249), and a touch in the left widened
columns reaches the field as a point left of the 4:3 part. With widescreen off, the same drag
stops at 224, as on a DS. Played with tools/bot/drive.py from the in-game save of the regress
suite (build/checkpoints/story3-ehime-arrivee.sav, Ehime west street).
Integration test: skipped without build/cmake-rel-ie2fr/game/ie2(.exe), its ie2firestorm.pak or
the save. Two runs of about two minutes each.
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

GAME = ROOT / "build" / "cmake-rel-ie2fr" / "game"
EXE = GAME / ("ie2.exe" if os.name == "nt" else "ie2")
SAVE = ROOT / "build" / "checkpoints" / "story3-ehime-arrivee.sav"
BOOT = "w 600;k START 6 200;k A 6 200;t 128 96 6 200;k A 6 200;k A 6 300"  # regress_cases.json
BAG_PLACE = 0x020D3B60 + 0x938


def play(widescreen: str) -> tuple[int, str]:
    """The bag's place after dragging it to the right, and the game's log."""
    with tempfile.TemporaryDirectory() as tmp:
        ini = Path(tmp) / "settings.ini"
        ini.write_text(f"[video]\nwidescreen = {widescreen}\n", encoding="utf-8")
        sav = Path(tmp) / "game.sav"
        shutil.copyfile(SAVE, sav)
        env = {"NTR_MODS": "", "NTR_RTC": "2026-01-01 12:00:00", "NTR_CONFIG": str(ini), "NTR_WIDE_LOG": "1"}
        g = drive.Game(str(EXE), tmp, str(sav), env)
        try:
            for c in (BOOT + ";drag 247 21 330 30 20 40;t -60 96 20 20").split(";"):
                g.run(c)
            place = int.from_bytes(g.read(BAG_PLACE, 2), "little")
        finally:
            g.send("quit")
            g.p.wait(timeout=60)
        return place, (Path(tmp) / "log").read_text(encoding="utf-8", errors="replace")


@unittest.skipUnless(EXE.exists() and (GAME / "ie2firestorm.pak").exists() and SAVE.exists(),
                     f"{EXE}, its ie2firestorm.pak or {SAVE.name} missing")
class WidescreenTouchTest(unittest.TestCase):
    def test_bag_and_touch_reach_the_widened_columns(self):
        place, log = play("21:9")
        self.assertEqual(place, 249)
        self.assertIn("[wide] touch -60", log)

    def test_off_keeps_the_ds_limits(self):
        place, log = play("off")
        self.assertEqual(place, 224)
        self.assertNotIn("[wide]", log)


if __name__ == "__main__":
    unittest.main()
