"""The non-regression suite of tools/regress.py, run as a test (roadmap 1.9.b).

Every case of tools/regress_cases.json is played from its in-game save and compared, frame by
frame and pixel by pixel, with the local references recorded by `python3 tools/regress.py record`.
The saves (build/checkpoints) and the references (build/regress/ref) are game data kept out of
git: a case without them is skipped, and the whole test is skipped without the game build and
its ie2firestorm.pak. The pure helpers (PNG writing and reading, the comparison) are tested
everywhere.
"""
import os
import random
import sys
import tempfile
import unittest
from pathlib import Path

TOOLS = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(TOOLS))
import regress  # noqa: E402

EXE = Path(os.environ.get("NTR_REGRESS_EXE", regress.DEFAULT_EXE))
GAME = EXE.parent
SAVES = Path(os.environ.get("NTR_REGRESS_SAVES", regress.DEFAULT_SAVES))
REF = Path(os.environ.get("NTR_REGRESS_REF", regress.DEFAULT_REF))


class HelpersTest(unittest.TestCase):
    def test_png_round_trip(self):
        rng = random.Random(1)
        w, h = 7, 5
        rgb = bytes(rng.randrange(256) for _ in range(w * h * 3))
        with tempfile.TemporaryDirectory() as tmp:
            p = Path(tmp) / "a.png"
            regress.write_png(p, w, h, rgb)
            self.assertEqual(regress.read_png(p), (w, h, rgb))

    def test_compare(self):
        a = (2, 1, bytes([10, 10, 10, 20, 20, 20]))
        self.assertEqual(regress.compare(a, a, 0), (0, None))
        b = (2, 1, bytes([10, 10, 12, 20, 20, 20]))
        count, diff = regress.compare(a, b, 0)
        self.assertEqual(count, 1)
        self.assertEqual(len(diff), 2 * 3 * 3)  # reference | new | mask, one row
        self.assertEqual(diff[12:15], b"\xff\x00\x00")
        self.assertEqual(regress.compare(a, b, 2)[0], 0)  # within the tolerance
        self.assertEqual(regress.compare(a, (1, 2, a[2]), 0)[0], 2)  # another size: every pixel

    def test_cases_file(self):
        cfg = regress.load_cases(regress.CASES)
        names = [c["name"] for c in cfg["cases"]]
        self.assertEqual(len(names), len(set(names)))
        for c in regress.expand(cfg):
            self.assertTrue(c["save"].endswith(".sav"), c["name"])
            self.assertTrue(c["frames"] and c["commands"], c["name"])


@unittest.skipUnless(EXE.exists() and (GAME / "ie2firestorm.pak").exists(), f"{EXE} or its ie2firestorm.pak missing")
class RegressTest(unittest.TestCase):
    def test_cases(self):
        cases = regress.expand(regress.load_cases(regress.CASES))
        ready = [c for c in cases if (SAVES / c["save"]).exists() and (REF / c["name"] / "ref.json").exists()]
        if not ready:
            self.skipTest(f"no local save with its reference (saves in {SAVES}, references in {REF}: "
                          "python3 tools/regress.py record)")
        args = ["check", "--exe", str(EXE), "--saves", str(SAVES), "--ref", str(REF)]
        for c in ready:
            args += ["--case", c["name"]]
        self.assertEqual(regress.main(args), 0, "a case differs from its reference (see above; the new "
                         f"and diff pictures are in {regress.DEFAULT_OUT})")


if __name__ == "__main__":
    unittest.main()
