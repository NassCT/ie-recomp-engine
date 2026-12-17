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
    patterns = (f"*/recompiler/{exe}", f"*/recompiler/*/{exe}")
    found = sorted(
        (p for pat in patterns for p in (ROOT / "build").glob(pat)),
        key=lambda p: p.stat().st_mtime,
    )
    return found[-1] if found else None


def _translate_arm(recomp: Path, words: list[int]) -> str:
    with tempfile.TemporaryDirectory() as tmp:
        tmp = Path(tmp)
        raw = b"".join(struct.pack("<I", w) for w in words)
        (tmp / "code.bin").write_bytes(raw)
        (tmp / "manifest.tsv").write_text(
            f"module\tmain\t0x02000000\t{tmp / 'code.bin'}\n"
            f"section\t0x02000000\t{0x02000000 + len(raw):#x}\tcode\n"
            f"func\t0x02000000\t{len(raw):#x}\tarm\tfunc_02000000\n")
        (tmp / "gen").mkdir()
        subprocess.run([str(recomp), str(tmp / "manifest.tsv"), str(tmp / "gen")],
                       check=True, capture_output=True)
        return "".join(p.read_text() for p in sorted((tmp / "gen").glob("main_*.cpp")))


def _b(cond: int, src_idx: int, dst_idx: int) -> int:
    off = (dst_idx - src_idx - 2) & 0xFFFFFF
    return (cond << 28) | 0x0A000000 | off


class RecompSwitchTest(unittest.TestCase):
    def _need_recomp(self) -> Path:
        recomp = find_recompiler()
        if not recomp or not recomp.exists():
            self.skipTest("ntr-recomp is not built")
        return recomp

    def test_return_entries_keep_the_cases_after_them(self):
        recomp = self._need_recomp()
        code = _translate_arm(recomp, WORDS)
        self.assertIn("case 1: goto L_02000014;", code)
        self.assertIn("case 2: goto L_02000018;", code)
        self.assertNotIn("case 3:", code)  # the nop after the table is not a case
        self.assertIn("L_02000030:", code)  # case 2's code is translated
        self.assertNotIn("default: break;", code)
        self.assertIn('default: unhandled(c, 0x02000008u, "switch index out of range");', code)

    def test_ldr_pc_indexed_table_with_exclusive_and_inclusive_bounds(self):
        recomp = self._need_recomp()
        base = 0x02000000
        # Test conditional dispatch (LS=9 inclusive #2, LO/CC=3 exclusive #3, LT=0xB exclusive #3)
        # Layout:
        #   0: cmp r0, #bound
        #   1: ldr<cond> pc, [pc, r0, lsl #2]  ; PC = base + 0x0C
        #   2: b default (idx 6)
        #   3..5: .word case0 (idx 8), case1 (idx 10), case2 (idx 12)
        #   6..7: default: mov r0, #99 ; bx lr
        #   8..9: case0: mov r0, #10 ; bx lr
        #  10..11: case1: mov r0, #20 ; bx lr
        #  12..13: case2: mov r0, #30 ; bx lr
        for name, cond, bound in (("LS", 0x9, 2), ("LE", 0xD, 2), ("LO/CC", 0x3, 3), ("LT", 0xB, 3)):
            with self.subTest(dispatch=name):
                words = [
                    0xE3500000 | bound,          # cmp r0, #bound
                    (cond << 28) | 0x079FF100,   # ldr<cond> pc, [pc, r0, lsl #2]
                    _b(0xE, 2, 6),               # b default
                    base + 8 * 4,                # case 0
                    base + 10 * 4,               # case 1
                    base + 12 * 4,               # case 2
                    0xE3A00063, 0xE12FFF1E,      # default: mov r0, #99; bx lr
                    0xE3A0000A, 0xE12FFF1E,      # case 0
                    0xE3A00014, 0xE12FFF1E,      # case 1
                    0xE3A0001E, 0xE12FFF1E,      # case 2
                ]
                code = _translate_arm(recomp, words)
                self.assertIn("switch (c.r[0])", code)
                self.assertIn("case 0: goto L_02000020;", code)
                self.assertIn("case 1: goto L_02000028;", code)
                self.assertIn("case 2: goto L_02000030;", code)
                self.assertNotIn("case 3:", code)
                self.assertIn("L_02000018:", code)  # default reachable via b default

        # Test guarded unconditional dispatch (HI=8 #2, GT=0xC #2, HS/CS=2 #3, GE=0xA #3)
        # Layout:
        #   0: cmp r0, #bound
        #   1: b<exit_cond> default (idx 7)
        #   2: ldr pc, [pc, r0, lsl #2]          ; PC = base + 0x10
        #   3: nop
        #   4..6: .word case0 (idx 9), case1 (idx 11), case2 (idx 13)
        #   7..8: default
        #   9..14: case0..case2
        for name, exit_cond, bound in (("HI", 0x8, 2), ("GT", 0xC, 2), ("HS/CS", 0x2, 3), ("GE", 0xA, 3)):
            with self.subTest(guard=name):
                words = [
                    0xE3500000 | bound,          # cmp r0, #bound
                    _b(exit_cond, 1, 7),         # b<exit_cond> default
                    0xE79FF100,                  # ldr pc, [pc, r0, lsl #2]
                    0xE1A00000,                  # nop (skipped by PC+8)
                    base + 9 * 4,                # case 0
                    base + 11 * 4,               # case 1
                    base + 13 * 4,               # case 2
                    0xE3A00063, 0xE12FFF1E,      # default
                    0xE3A0000A, 0xE12FFF1E,      # case 0
                    0xE3A00014, 0xE12FFF1E,      # case 1
                    0xE3A0001E, 0xE12FFF1E,      # case 2
                ]
                code = _translate_arm(recomp, words)
                self.assertIn("switch (c.r[0])", code)
                self.assertIn("case 0: goto L_02000024;", code)
                self.assertIn("case 1: goto L_0200002c;", code)
                self.assertIn("case 2: goto L_02000034;", code)
                self.assertNotIn("case 3:", code)

    def test_unrolled_entries_does_not_treat_msr_as_terminator(self):
        recomp = self._need_recomp()
        # Duff's device with MSR imm and MSR reg inside the unrolled body before BX LR:
        #   0: add pc, pc, r0, lsl #2   ; PC = 0x02000008
        #   1: nop
        #   2: add r1, r1, #1           ; case 0 (0x08)
        #   3: msr cpsr_f, #0           ; case 1 (0x0C) - MUST NOT end unrolled_entries!
        #   4: msr cpsr_f, r2           ; case 2 (0x10) - MUST NOT end unrolled_entries!
        #   5: add r1, r1, #2           ; case 3 (0x14)
        #   6: bx lr                    ; case 4 (0x18) - actual unconditional exit
        words = [
            0xE08FF100,  # add pc, pc, r0, lsl #2
            0xE1A00000,  # nop
            0xE2811001,  # add r1, r1, #1
            0xE328F000,  # msr cpsr_f, #0
            0xE128F002,  # msr cpsr_f, r2
            0xE2811002,  # add r1, r1, #2
            0xE12FFF1E,  # bx lr
        ]
        code = _translate_arm(recomp, words)
        self.assertIn("switch (c.r[0])", code)
        self.assertIn("case 0: goto L_02000008;", code)
        self.assertIn("case 1: goto L_0200000c;", code)
        self.assertIn("case 2: goto L_02000010;", code)
        self.assertIn("case 3: goto L_02000014;", code)
        self.assertIn("case 4: goto L_02000018;", code)
        self.assertIn("cpsr_write(c, 0x00000000u, 0xFF000000u);", code)
        self.assertIn("cpsr_write(c, c.r[2], 0xFF000000u);", code)


if __name__ == "__main__":
    unittest.main()
