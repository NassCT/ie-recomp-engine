"""ntr-recomp: what translated code does, checked on random ARM and Thumb routines.

tools/tests/recomp/random_code.py writes a program of random routines (fixed seed),
ntr-recomp translates it, and tools/tests/recomp/harness.cpp runs every routine from six
start states with a stand-in runtime. The hash of all the results must not change: it was
taken when the translator was rewritten (roadmap 6.4) and is the same for the old
translator and the new one. A change to the generated code that changes what a routine
does changes the hash. If such a change is wanted, explain it in the commit and update
EXPECTED.

Needs ntr-recomp built (any build directory) and a C++20 compiler; about 15 seconds.
"""
import hashlib
import os
import shutil
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path

from .test_recomp_switch import find_recompiler

ROOT = Path(__file__).resolve().parents[2]
HERE = Path(__file__).resolve().parent / "recomp"
SEED, ROUTINES = 2026, 300
EXPECTED = "3c10cf04b2048aa4f3db979375c669a7ad33e0332299151b400171b4a9dceace"


def compiler():
    for name in (os.environ.get("CXX"), "c++", "g++", "clang++"):
        if name and shutil.which(name):
            return shutil.which(name)
    return None


def outcome(recomp: Path, cxx: str, work: Path) -> str:
    sys.path.insert(0, str(HERE))
    try:
        import random_code
    finally:
        sys.path.pop(0)
    manifest = random_code.write(SEED, ROUTINES, work)
    gen = work / "gen"
    subprocess.run([str(recomp), str(manifest), str(gen)], check=True, capture_output=True)
    exe = work / ("harness.exe" if os.name == "nt" else "harness")
    subprocess.run([cxx, "-std=c++20", "-O1", "-w", "-DNTR_TRACE", f"-I{ROOT / 'runtime' / 'include'}", f"-I{gen}",
                    "-o", str(exe), *map(str, sorted(gen.glob("*.cpp"))), str(HERE / "harness.cpp")],
                   check=True, capture_output=True)
    out = subprocess.run([str(exe)], check=True, capture_output=True, text=True).stdout
    return hashlib.sha256(out.encode()).hexdigest()


class RecompSemanticsTest(unittest.TestCase):
    def test_random_routines_do_what_they_always_did(self):
        recomp, cxx = find_recompiler(), compiler()
        if not recomp or not recomp.exists():
            self.skipTest("ntr-recomp is not built")
        if not cxx:
            self.skipTest("no C++ compiler")
        with tempfile.TemporaryDirectory() as tmp:
            self.assertEqual(outcome(recomp, cxx, Path(tmp)), EXPECTED)


if __name__ == "__main__":  # print the hash for a given ntr-recomp: test_recomp_semantics.py <ntr-recomp>
    with tempfile.TemporaryDirectory() as tmp:
        print(outcome(Path(sys.argv[1]), compiler(), Path(tmp)))
