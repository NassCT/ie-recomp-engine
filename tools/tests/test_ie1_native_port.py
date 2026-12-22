"""The native port on the French Inazuma Eleven 1 (config/ie1, YEEF; roadmap 4.9): the native stylus
point and the game's file layer, played without a window over the start of a new game (the inputs of
test_ie1_regions.py, saved from the game's menu).

- NTR_NATIVE_TOUCH=check: the SDK's conversion of every column and row is compared with the host pixel
  (measured: one pixel off for most of them, never more), and the run stays the same as without it.
- NTR_NATIVE_TOUCH=1 with every scripted touch moved to the pixel the SDK made of it before: the same
  save, byte for byte, as the run on the old path. The native point is the old one without the
  sensor's rounding.
- NTR_GAME_FILES: loose files replace the game's (any case in the path), files the game does not have
  are reported, and the game opens them from there.

Integration test: skipped without build/cmake-rel-ie1/game/ie1(.exe) and its ie1.pak
(python tools/build.py --game ie1). About a minute per run, three runs.
"""
import hashlib
import os
import re
import subprocess
import tempfile
import unittest
from pathlib import Path

from mod import load_image

from .test_ie1_regions import new_game_and_save

ROOT = Path(__file__).resolve().parents[2]
GAME = ROOT / "build" / "cmake-rel-ie1" / "game"
EXE = GAME / ("ie1.exe" if os.name == "nt" else "ie1")
SAVED_EXIT = 9520
# Host pixel of each scripted touch -> the point the SDK made of it (YEEF, its calibration).
SDK_POINTS = {(128, 96): (127, 95), (128, 98): (127, 97), (40, 302): (39, 190), (46, 105): (45, 104),
              (63, 105): (62, 104), (79, 105): (78, 104), (80, 165): (79, 164)}


def run(data: Path, inputs: str, **extra: str) -> str:
    env = dict(os.environ, NTR_HEADLESS="1", NTR_FAST="1", NTR_MUTE="1", NTR_EXIT_FRAME=str(SAVED_EXIT),
               NTR_RTC="2026-12-08 01:00:00", NTR_SAVE=str(data / "saves" / "test.sav"), NTR_DATA_DIR=str(data),
               NTR_INPUT=inputs, NTR_LOG_FILE=str(data / "log.txt"), **extra)
    done = subprocess.run([str(EXE)], capture_output=True, text=True, encoding="utf-8", errors="replace",
                          env=env, timeout=900, cwd=GAME)
    log = (data / "log.txt").read_text(encoding="utf-8", errors="replace") if (data / "log.txt").exists() else ""
    return f"exit {done.returncode}\n" + done.stdout + done.stderr + log


def save_digest(data: Path) -> str:
    return hashlib.sha1((data / "saves" / "test.sav").read_bytes()).hexdigest()


def moved_touches(inputs: str) -> str:
    def to_sdk(m: re.Match) -> str:
        x, y = SDK_POINTS[(int(m.group(1)), int(m.group(2)))]
        return f"TOUCH@{x},{y}"
    return re.sub(r"TOUCH@(\d+),(\d+)", to_sdk, inputs)


@unittest.skipUnless(EXE.exists() and (GAME / "ie1.pak").exists(), f"{EXE} or its ie1.pak missing")
class Ie1NativePortTest(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.tmp = tempfile.TemporaryDirectory()
        root = Path(cls.tmp.name)
        cls.dirs = {name: root / name for name in ("check", "native", "loose")}
        inputs = new_game_and_save("ie1")
        cls.logs = {"check": run(cls.dirs["check"], inputs, NTR_NATIVE_TOUCH="check"),
                    "native": run(cls.dirs["native"], moved_touches(inputs), NTR_NATIVE_TOUCH="1")}
        # The game's own team file, byte for byte, as a loose file (its path in capitals): the game
        # reads it from there and plays the same.
        loose = root / "files"
        rom = load_image(GAME / "ie1.pak")
        team = dict((path.lower(), fid) for path, fid in rom.files())["data_iz/logic/fr/team.pkb"]
        (loose / "DATA_IZ" / "LOGIC" / "FR").mkdir(parents=True)
        (loose / "DATA_IZ" / "LOGIC" / "FR" / "TEAM.PKB").write_bytes(rom.file_data(team))
        (loose / "data_iz").mkdir(exist_ok=True)
        (loose / "data_iz" / "nothere.bin").write_bytes(b"x")
        cls.team_id = team
        cls.logs["loose"] = run(cls.dirs["loose"], inputs, NTR_GAME_FILES=str(loose))

    @classmethod
    def tearDownClass(cls):
        cls.tmp.cleanup()

    def test_check_measures_the_sdk_rounding_and_changes_nothing(self):
        log = self.logs["check"]
        found = re.search(r"\[tp\] native touch check: (\d+) of 256 columns and (\d+) of 192 rows differ "
                          r"from the SDK's \(at most (\d+) px\)", log)
        self.assertIsNotNone(found, log[-3000:])
        self.assertLessEqual(int(found.group(3)), 1)
        self.assertIn("game save complete", log)

    def test_native_point_is_the_old_one_without_the_rounding(self):
        self.assertIn("game save complete", self.logs["native"], self.logs["native"][-3000:])
        self.assertEqual(save_digest(self.dirs["native"]), save_digest(self.dirs["check"]))


    def test_loose_files_replace_the_game_s(self):
        log = self.logs["loose"]
        self.assertIn("[files] 1 loose files replace the game's (NTR_GAME_FILES)", log, log[-3000:])
        self.assertIn("[files] data_iz/nothere.bin is not in the game (ignored)", log)
        self.assertIn(f"[fs] open file id {self.team_id} from files:data_iz/logic/fr/team.pkb", log)
        self.assertEqual(save_digest(self.dirs["loose"]), save_digest(self.dirs["check"]))


if __name__ == "__main__":
    unittest.main()
