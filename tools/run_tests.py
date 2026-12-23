#!/usr/bin/env python3
"""Runs the Python suite (tools/tests), whole or one part of it, so that CI can share it between machines.

    python tools/run_tests.py            # everything
    python tools/run_tests.py --part 1/2 # half of the test files; 2/2 is the other half

Whole files go to a part (their fixtures stay together) and every file is in exactly one part.
"""
import argparse
import sys
import unittest
from pathlib import Path

TOOLS = Path(__file__).resolve().parent
# The files that take minutes (sanitizer builds), shared out first so that no part gets them all.
SLOW = ["test_ie1_online_hooks", "test_online_bridge", "test_game_layer", "test_ie1_discord",
        "test_runtime_safety", "test_cpp_units", "test_gpu2d_audio", "test_mem_bundle_config"]


def files_of(part, parts):
    names = sorted(p.stem for p in (TOOLS / "tests").glob("test*.py"))
    ordered = [n for n in SLOW if n in names] + [n for n in names if n not in SLOW]
    return ordered[part - 1::parts]


def main():
    ap = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    ap.add_argument("--part", default="1/1", help="which part to run, as N/TOTAL")
    ap.add_argument("--list", action="store_true", help="print the files instead of running them")
    args = ap.parse_args()
    part, parts = (int(v) for v in args.part.split("/"))
    if not 1 <= part <= parts:
        ap.error("--part is N/TOTAL with N from 1 to TOTAL")
    files = files_of(part, parts)
    if args.list:
        print("\n".join(files))
        return 0
    sys.path.insert(0, str(TOOLS))
    suite = unittest.TestSuite(
        unittest.defaultTestLoader.discover(str(TOOLS / "tests"), pattern=f"{name}.py", top_level_dir=str(TOOLS))
        for name in files)
    return 0 if unittest.TextTestRunner(verbosity=2).run(suite).wasSuccessful() else 1


if __name__ == "__main__":
    sys.exit(main())
