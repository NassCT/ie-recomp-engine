"""ntr-recomp: jump tables whose entries are not all branches (roadmap 1.7.c-2).

"add pc, pc, rN, lsl #2" jumps into a table of one-instruction entries. A case that only
returns has the return itself in its slot ("ldmfd sp!, {r3, pc}"). The table used to end at
the first entry that was not a "b", so the cases after it were never translated: in IE2,
the touch handler of the keeper duel (match mode 0xD) was lost and the duel waited forever.

The function below is written for this test (it is not game code):

    stmfd   sp!, {r3, lr}
    subs    r3, r0, #11        ; no "cmp r3, #max": the table is counted
    addpl   pc, pc, r3, lsl #2
    b       default
    b       case0              ; table
    ldmfd   sp!, {r3, pc}      ; case 1 only returns
    b       case2
    nop                        ; not an entry: the table ends here
  default: mov r0, #0 ; ldmfd
  case0:   mov r0, #1 ; ldmfd
  case2:   mov r0, #2 ; ldmfd
"""
import os
import struct
import subprocess
import tempfile
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
WORDS = [0xE92D4008, 0xE250300B, 0x508FF103, 0xEA000003, 0xEA000004, 0xE8BD8008, 0xEA000004,
         0xE1A00000, 0xE3A00000, 0xE8BD8008, 0xE3A00001, 0xE8BD8008, 0xE3A00002, 0xE8BD8008]


def find_recompiler():
    if os.environ.get("NTR_RECOMP"):
        return Path(os.environ["NTR_RECOMP"])
    exe = "ntr-recomp.exe" if os.name == "nt" else "ntr-recomp"
    found = sorted((ROOT / "build").glob(f"*/recompiler/{exe}"), key=lambda p: p.stat().st_mtime)
    return found[-1] if found else None


class RecompSwitchTest(unittest.TestCase):
    def test_return_entries_keep_the_cases_after_them(self):
        recomp = find_recompiler()
        if not recomp or not recomp.exists():
            self.skipTest("ntr-recomp is not built")
        with tempfile.TemporaryDirectory() as tmp:
            tmp = Path(tmp)
            (tmp / "code.bin").write_bytes(b"".join(struct.pack("<I", w) for w in WORDS))
            (tmp / "manifest.tsv").write_text(
                f"module\tmain\t0x02000000\t{tmp / 'code.bin'}\n"
                "section\t0x02000000\t0x02000038\tcode\n"
                "func\t0x02000000\t0x38\tarm\tfunc_02000000\n")
            (tmp / "gen").mkdir()
            subprocess.run([str(recomp), str(tmp / "manifest.tsv"), str(tmp / "gen")],
                           check=True, capture_output=True)
            code = "".join(p.read_text() for p in (tmp / "gen").glob("main_*.cpp"))
        self.assertIn("case 1: goto L_02000014;", code)
        self.assertIn("case 2: goto L_02000018;", code)
        self.assertNotIn("case 3:", code)  # the nop after the table is not a case
        self.assertIn("L_02000030:", code)  # case 2's code is translated


if __name__ == "__main__":
    unittest.main()
