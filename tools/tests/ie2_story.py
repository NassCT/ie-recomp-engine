"""IE2's story after test_ie2_chapter1.py, played once for the tests of its stages (tools/bot/story.py).

test_ie2_umbrella, test_ie2_station, test_ie2_team and test_ie2_caravan each ask for the end of their stage: the game is
started by the first one and goes on for the next, so a run of the four plays the way once. The first part is
test_ie2_chapter1.py's route (keys written down in advance), kept in a savestate; the rest looks at the game.
Skipped without build/cmake-rel-ie2fr/game/ie2, its ie2firestorm.pak or Pillow, and on Windows (drive.py's pipes).
"""
import atexit
import importlib.util
import os
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path

from .test_ie2_chapter1 import CHALLENGE, route as chapter1_route
from .test_ie2_newgame import EXE, GAME

sys.path[:0] = [str(Path(__file__).resolve().parents[1] / "bot")]
PAK = GAME / "ie2firestorm.pak"
needs_game = unittest.skipUnless(EXE.exists() and PAK.exists() and importlib.util.find_spec("PIL") and hasattr(os, "mkfifo"),
                                 f"{EXE}, its ie2firestorm.pak or Pillow missing, or no named pipes")
_play = None  # the game being played, for every test of this process
_failed = None  # why it could not start


def chapter1_state(folder: Path) -> Path:
    env = dict(os.environ, NTR_HEADLESS="1", NTR_FAST="1", NTR_MUTE="1", NTR_EXIT_FRAME=str(CHALLENGE + 1),
               NTR_INPUT=chapter1_route(), NTR_SAVE=str(folder / "chapter1.sav"), NTR_DATA_DIR=str(folder),
               NTR_RTC="2026-12-08 01:00:00", NTR_LIGHT_FRAMES=f"1-{CHALLENGE}", NTR_STATE_SAVE=str(CHALLENGE))
    run = subprocess.run([str(EXE)], capture_output=True, text=True, encoding="utf-8", errors="replace", env=env,
                         timeout=5400, cwd=GAME)
    state = folder / "savestates" / "ie2firestorm-slot1.state"
    if run.returncode or not state.exists():
        raise AssertionError(f"chapter 1: exit {run.returncode}, no savestate\n{run.stdout[-2000:]}")
    return state


def start():
    import story
    tmp = tempfile.TemporaryDirectory(ignore_cleanup_errors=True)
    atexit.register(tmp.cleanup)
    folder = Path(tmp.name)
    (folder / "chapter1").mkdir()
    (folder / "story").mkdir()
    play = story.Story(EXE, PAK, folder / "story", chapter1_state(folder / "chapter1"))
    atexit.register(play.close)
    return play


def reach(stage: str):
    """The game at the end of a stage (or further, when a later one was already asked for)."""
    global _play, _failed
    if _failed is not None:
        raise AssertionError(f"the game did not start: {_failed}")
    if _play is None:
        try:
            _play = start()
        except Exception as e:
            _failed = e
            raise
    _play.reach(stage)
    return _play


class StageTest(unittest.TestCase):
    """What every stage checks; STAGE is given by the test files."""
    STAGE = ""

    @classmethod
    def setUpClass(cls):
        cls.play = reach(cls.STAGE)
        cls.end = cls.play.ends[cls.STAGE]

    def test_no_unhandled_code(self):
        self.assertNotIn("unhandled at", self.play.log())
