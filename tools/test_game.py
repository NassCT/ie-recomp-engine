#!/usr/bin/env python3
"""Runs every test, the ones that play the game included (roadmap 1.9.c).

  python3 tools/test_game.py            # all tests; fails if a game test could not run
  python3 tools/test_game.py -k match1  # only the tests whose name contains "match1"
  python3 tools/test_game.py --quick    # without the long game tests (the Python tests of GitHub)

The game tests need what GitHub does not have: the game built from the dump
(build/cmake-rel-ie2fr/game/ie2, from tools/build.py --game ie2fr) and its ie2firestorm.pak next to
it. Without them they are skipped, and on GitHub that is expected; here it is an error, so
that "all tests passed" means they really ran. A game test may still be skipped for another
reason than the game (a window test without Xvfb or xdotool, on Windows for instance): that is
said, not an error. The long ones together take about 17 minutes.
"""
import argparse
import sys
import time
import unittest
from pathlib import Path

TOOLS = Path(__file__).resolve().parent
ROOT = TOOLS.parent
GAME = ROOT / "build" / "cmake-rel-ie2fr" / "game"
# The tests that play the game: the modules skipped without the game data package. A new one
# is found by itself, without a list to keep up to date.
GAME_TESTS = tuple(sorted(p.stem for p in (TOOLS / "tests").glob("test_*.py")
                          if '"ie2firestorm.pak").exists()' in p.read_text(encoding="utf-8")))


def tests_in(suite):
    for item in suite:
        if isinstance(item, unittest.TestSuite):
            yield from tests_in(item)
        else:
            yield item


def main() -> int:
    ap = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    ap.add_argument("-k", dest="pattern", help="only the tests whose id contains this text")
    ap.add_argument("--quick", action="store_true", help="leave out the tests that play the game")
    args = ap.parse_args()

    sys.path.insert(0, str(TOOLS))
    suite = unittest.defaultTestLoader.discover(str(TOOLS / "tests"), top_level_dir=str(TOOLS))
    chosen = [t for t in tests_in(suite)
              if (not args.pattern or args.pattern in t.id())
              and not (args.quick and t.id().split(".")[1] in GAME_TESTS)]
    if not chosen:
        print("no test matches", file=sys.stderr)
        return 2
    exe = GAME / ("ie2.exe" if sys.platform == "win32" else "ie2")
    wants_game = any(t.id().split(".")[1] in GAME_TESTS for t in chosen)
    if wants_game and not (exe.exists() and (GAME / "ie2firestorm.pak").exists()):
        print(f"error: {exe} or its ie2firestorm.pak is missing: build the game first "
              "(python3 tools/extract.py <dump>.nds, then python3 tools/build.py --game ie2fr)", file=sys.stderr)
        return 2

    start = time.monotonic()
    result = unittest.TextTestRunner(verbosity=1).run(unittest.TestSuite(chosen))
    minutes = (time.monotonic() - start) / 60
    skipped = [(t, why) for t, why in result.skipped if t.id().split(".")[1] in GAME_TESTS]
    game_skips = [(t, why) for t, why in skipped if "missing" in why]  # the game or its package
    for test, why in skipped:
        if "missing" not in why:
            print(f"note: skipped here: {test.id()}: {why}", file=sys.stderr)
    for test, why in game_skips:
        print(f"error: game test skipped: {test.id()}: {why}", file=sys.stderr)
    print(f"{result.testsRun} tests in {minutes:.1f} min, {len(result.failures)} failed, "
          f"{len(result.errors)} errors, {len(result.skipped)} skipped")
    return 0 if result.wasSuccessful() and not game_skips else 1


if __name__ == "__main__":
    sys.exit(main())
