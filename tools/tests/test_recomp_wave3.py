"""Wave 3 tests for the ARMv5TE/Thumb static recompiler (recompiler/).

Covers:
  - ARM-11: critical SBZ field checks in ARM and Thumb decoding
  - ARM-12: isolated / non-contiguous Thumb BL/BLX prefixes, suffixes, and routine boundaries
  - CFG-05: instruction-width-aware manual_call in ARM (4 bytes) and Thumb (2 bytes)
  - CFG-06: Thumb mode consistency across direct branches, calls, and fall-throughs
  - CFG-08: Thumb jump tables (CodeWarrior halfword/range-split, GCC inline branch table)
            including strict C++20 compilation (-Werror) and runtime execution
  - PIP-02: filtering obvious data-table pc_references in blob_*
  - PIP-05: C++ unit test compiled directly against recompiler/src/cartridge.cpp for UTF-8
            paths, BLZ bounds, DSProtect bounds, FAT/OVT/autoload overflows, and retarget range
  - PIP-06..07: text_format.h validation, manifest validation, and tools/analyze.py hardening
  - PERF-02 / PERF-05: lightweight incremental discovery equivalence and [[unlikely]] cold paths
  - IDEE-04: --verify CFG audit mode (zero disk writes, summary output, failure exit codes)
"""
import os
import shutil
import struct
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path

from .test_recomp_switch import find_recompiler

ROOT = Path(__file__).resolve().parents[2]
RECOMP_SRC = ROOT / "recompiler" / "src"
RUNTIME_INC = ROOT / "runtime" / "include"
RUNTIME_SRC = ROOT / "runtime" / "src"


def find_cxx() -> str | None:
    for name in (os.environ.get("CXX"), "c++", "g++", "clang++"):
        if name and shutil.which(name):
            return shutil.which(name)
    return None


def translate_single(recomp: Path, words: list[int], thumb: bool = False,
                     name: str = "func_02000000", extra_manifest: str = "",
                     section_kind: str = "code") -> tuple[str, str, str]:
    with tempfile.TemporaryDirectory() as tmp:
        work = Path(tmp)
        fmt = "<H" if thumb else "<I"
        raw = b"".join(struct.pack(fmt, w) for w in words)
        (work / "code.bin").write_bytes(raw)
        end = 0x02000000 + len(raw)
        mode = "thumb" if thumb else "arm"
        (work / "manifest.tsv").write_text(
            f"module\tmain\t0x02000000\t{work / 'code.bin'}\n"
            f"section\t0x02000000\t{end:#x}\t{section_kind}\n"
            f"func\t0x02000000\t{len(raw):#x}\t{mode}\t{name}\n"
            + extra_manifest,
            encoding="utf-8",
        )
        gen = work / "gen"
        subprocess.run([str(recomp), str(work / "manifest.tsv"), str(gen)],
                       check=True, capture_output=True, text=True)
        cpp = "".join(p.read_text(encoding="utf-8") for p in sorted(gen.glob("main_*.cpp")))
        funcs_h = (gen / "funcs.h").read_text(encoding="utf-8")
        stats = (gen / "stats.txt").read_text(encoding="utf-8")
        return cpp, funcs_h, stats


def _thumb_b_cond(cond: int, src_off: int, dst_off: int) -> int:
    delta = (dst_off - (src_off + 4)) // 2
    assert -128 <= delta <= 127
    return 0xD000 | (cond << 8) | (delta & 0xFF)


def _thumb_b(src_off: int, dst_off: int) -> int:
    delta = (dst_off - (src_off + 4)) // 2
    assert -1024 <= delta <= 1023
    return 0xE000 | (delta & 0x7FF)


def _thumb_bl(src_off: int, dst_off: int, blx: bool = False) -> tuple[int, int]:
    if blx:
        base = (src_off + 4) & ~3
        delta = dst_off - base
    else:
        delta = dst_off - (src_off + 4)
    hi = (delta >> 12) & 0x7FF
    lo = (delta >> 1) & 0x7FF
    return 0xF000 | hi, (0xE800 if blx else 0xF800) | lo


class RecompWave3Test(unittest.TestCase):
    def _need_recomp(self) -> Path:
        recomp = find_recompiler()
        if not recomp or not recomp.exists():
            self.skipTest("ntr-recomp is not built")
        return recomp

    def _need_cxx(self) -> str:
        cxx = find_cxx()
        if not cxx:
            self.skipTest("no C++ compiler")
        return cxx

    # ---- ARM-11: SBZ field validation ---------------------------------------

    def test_arm11_sbz_fields_decode_as_undefined(self):
        recomp = self._need_recomp()
        arm_bad = (
            (0xE0001293, "arm mul sbz"),                         # MUL r0, r3, r2 with Rn=1 (SBZ)
            (0xE1601283, "arm dsp mul sbz"),                     # SMULBB r0, r3, r2 with Rn=1 (SBZ)
            (0xE12012A3, "arm dsp mul sbz"),                     # SMULWB r0, r3, r2 with Rn=1 (SBZ)
            (0xE19101B2, "arm halfword transfer sbz"),           # LDRH r0, [r1, r2] with bits[11:8]=1
            (0xE0B100B2, "arm halfword transfer post-index writeback"),  # LDRH post-index with W=1
            (0xE3A10005, "arm mov/mvn sbz"),                     # MOV r0, #5 with Rn=1 (SBZ)
            (0xE3E20005, "arm mov/mvn sbz"),                     # MVN r0, #5 with Rn=2 (SBZ)
            (0xE3501005, "arm compare sbz"),                     # CMP r0, #5 with Rd=1 (SBZ)
            (0xE310F001, "arm compare sbz"),                     # TST r0, #1 with Rd=15 (SBZ)
            (0xF7D0F011, "arm unconditional encoding"),          # PLD reg-offset with bit 4 set
        )
        for word, reason in arm_bad:
            with self.subTest(arm=f"{word:#010x}"):
                cpp, _, _ = translate_single(recomp, [word, 0xE12FFF1E], thumb=False)
                self.assertIn(f'unhandled(c, 0x02000000u, "{reason}")', cpp)

        # Valid counterparts must still translate cleanly with 0 unhandled:
        # MLA r0, r3, r2, r1; SMLABB r0, r3, r2, r1; SMLAWB r0, r3, r2, r1;
        # LDRH r0, [r1, r2]; LDRH r0, [r1], r2; MOV r0, #5; CMP r0, #5; PLD [r0, r1]; BX LR
        arm_good = [0xE0201293, 0xE1001283, 0xE1201283, 0xE19100B2, 0xE09100B2,
                    0xE3A00005, 0xE3500005, 0xF7D0F001, 0xE12FFF1E]
        cpp, _, stats = translate_single(recomp, arm_good, thumb=False)
        self.assertIn("unhandled 0\n", stats)
        self.assertNotIn("unhandled(", cpp)

        # Thumb SBZ cases:
        #   0x4701 = BX r0 with lo0=1 (SBZ)
        #   0x4782 = BLX r0 with lo0=2 (SBZ)
        #   0x47F8 = BLX PC (unpredictable)
        #   0xF000, 0xE801 = BLX imm with odd bit 0 (ARMv5TE UNDEFINED)
        for seq, reason in (
            ([0x4701, 0x4770], "thumb bx/blx sbz"),
            ([0x4782, 0x4770], "thumb bx/blx sbz"),
            ([0x47F8, 0x4770], "thumb blx pc"),
            ([0xF000, 0xE801, 0x4770], "thumb blx odd target"),
        ):
            with self.subTest(thumb=[hex(x) for x in seq]):
                cpp, _, _ = translate_single(recomp, seq, thumb=True)
                self.assertIn(f'unhandled(c, 0x02000000u, "{reason}")', cpp)

    # ---- ARM-12: Isolated / non-contiguous Thumb BL/BLX ---------------------

    def test_arm12_isolated_bl_prefix_suffix_and_routine_boundary(self):
        recomp = self._need_recomp()
        # Isolated prefix followed by a normal instruction (mov r0, #1 = 0x2001).
        cpp, _, _ = translate_single(recomp, [0xF000, 0x2001, 0x4770], thumb=True)
        self.assertIn('unhandled(c, 0x02000000u, "thumb isolated bl/blx prefix")', cpp)
        self.assertNotIn("0x00000001u", cpp)

        # Lone suffix without a prefix.
        for suffix in (0xF800, 0xE800):
            with self.subTest(suffix=hex(suffix)):
                cpp, _, _ = translate_single(recomp, [suffix, 0x4770], thumb=True)
                self.assertIn('unhandled(c, 0x02000000u, "thumb isolated bl/blx suffix")', cpp)

        # Prefix at the very end of fn_a must NOT pair with 0xF800 at the start of fn_b!
        with tempfile.TemporaryDirectory() as tmp:
            work = Path(tmp)
            raw = struct.pack("<HHHH", 0x2001, 0xF000, 0xF800, 0x4770)
            (work / "code.bin").write_bytes(raw)
            (work / "manifest.tsv").write_text(
                f"module\tmain\t0x02000000\t{work / 'code.bin'}\n"
                "func\t0x02000000\t0x4\tthumb\tfn_a\n"
                "func\t0x02000004\t0x4\tthumb\tfn_b\n",
                encoding="utf-8",
            )
            gen = work / "gen"
            subprocess.run([str(recomp), str(work / "manifest.tsv"), str(gen)],
                           check=True, capture_output=True)
            cpp = (gen / "main_0.cpp").read_text(encoding="utf-8")
            self.assertIn('unhandled(c, 0x02000002u, "thumb isolated bl/blx prefix")', cpp)
            self.assertIn('unhandled(c, 0x02000004u, "thumb isolated bl/blx suffix")', cpp)

    # ---- CFG-05: Width-aware manual_call (Thumb 2 bytes, ARM 4 bytes) -------

    def test_cfg05_manual_call_arm_and_thumb_and_boundary(self):
        recomp, cxx = self._need_recomp(), self._need_cxx()
        # ARM manual call: mov lr, pc; bx r4; mov r0, #0x2A; bx lr
        arm_cpp, _, arm_stats = translate_single(
            recomp, [0xE1A0E00F, 0xE12FFF14, 0xE3A0002A, 0xE12FFF1E], thumb=False)
        self.assertIn("unhandled 0\n", arm_stats)
        self.assertIn("{ call_indirect(c, c.r[4]); }", arm_cpp)
        self.assertIn("0x0000002Au", arm_cpp)

        # Thumb manual call (BX r4 and MOV pc, r4):
        #   0x00: mov lr, pc (0x46FE)
        #   0x02: bx r4      (0x4720)  -> returns to 0x04 (width = 2)
        #   0x04: add r0, #5 (0x3005)
        #   0x06: mov lr, pc (0x46FE)
        #   0x08: mov pc, r5 (0x46AF)  -> returns to 0x0A (width = 2)
        #   0x0A: add r0, #7 (0x3007)
        #   0x0C: bx lr      (0x4770)
        #   0x0E: nop        (0x46C0)
        #   0x10 (callee_a): add r0, #10 (0x300A); bx lr (0x4770)
        #   0x14 (callee_b): add r0, #20 (0x3014); bx lr (0x4770)
        with tempfile.TemporaryDirectory() as tmp:
            work = Path(tmp)
            halves = [
                0x46FE, 0x4720, 0x3005, 0x46FE, 0x46AF, 0x3007, 0x4770, 0x46C0,
                0x300A, 0x4770, 0x3014, 0x4770,
                # Boundary test: prev ends with mov lr, pc; next starts with bx r4 (NOT manual_call!)
                0x46FE, 0x4770, 0x4720, 0x2063,
            ]
            (work / "code.bin").write_bytes(b"".join(struct.pack("<H", h) for h in halves))
            (work / "manifest.tsv").write_text(
                f"module\tmain\t0x02000000\t{work / 'code.bin'}\n"
                "func\t0x02000000\t0x10\tthumb\tcaller\n"
                "func\t0x02000010\t0x4\tthumb\tcallee_a\n"
                "func\t0x02000014\t0x4\tthumb\tcallee_b\n"
                "func\t0x02000018\t0x4\tthumb\tprev_fn\n"
                "func\t0x0200001c\t0x4\tthumb\tnext_fn\n",
                encoding="utf-8",
            )
            gen = work / "gen"
            subprocess.run([str(recomp), str(work / "manifest.tsv"), str(gen)],
                           check=True, capture_output=True)
            cpp = (gen / "main_0.cpp").read_text(encoding="utf-8")
            # Boundary check: 0x0200001E (mov r0, #0x63) after next_fn's bx r4 must NOT be reached.
            self.assertNotIn("0x00000063u", cpp)
            self.assertIn("{ call_indirect(c, c.r[4]); }", cpp)
            self.assertIn("{ call_indirect(c, c.r[5] | 1u); }", cpp)

            # Execute caller against real runtime dispatch.cpp to confirm return to addr+2 works!
            driver = work / "driver.cpp"
            driver.write_text(
                '#include "funcs.h"\n'
                '#include "runtime.h"\n'
                '#include <cstdio>\n'
                'namespace ntr {\n'
                'uint8_t* g_read_pages[1u << 20]; uint8_t* g_write_pages[1u << 20];\n'
                'uint32_t slow_read32(uint32_t) { return 0; }\n'
                'uint16_t slow_read16(uint32_t) { return 0; }\n'
                'uint8_t slow_read8(uint32_t) { return 0; }\n'
                'void slow_write32(uint32_t, uint32_t) {}\n'
                'void slow_write16(uint32_t, uint16_t) {}\n'
                'void session_end(const char*) {}\n'
                'void slow_write8(uint32_t, uint8_t) {}\n'
                'void swi(Cpu&, uint32_t) {} void poll(Cpu&) {}\n'
                'void log_printf(const char*, ...) {} void session_event(const char*, ...) {}\n'
                'void discord_overlay_loaded() {}\n'
                '}\n'
                'int main() {\n'
                '    ntr::Cpu c{};\n'
                '    c.r[0] = 1;\n'
                '    c.r[4] = 0x02000011u;\n'
                '    c.r[5] = 0x02000014u;\n'
                '    fn_main_02000000(c);\n'
                '    if (c.r[0] != 1u + 10u + 5u + 20u + 7u) return 1;\n'
                '    std::printf("ok\\n");\n'
                '    return 0;\n'
                '}\n',
                encoding="utf-8",
            )
            exe = work / ("driver.exe" if os.name == "nt" else "driver")
            build = subprocess.run(
                [cxx, "-std=c++20", "-O2", "-Wall", "-Wextra", "-Werror",
                 f"-I{RUNTIME_INC}", f"-I{RUNTIME_SRC}", f"-I{gen}",
                 str(gen / "main_0.cpp"), str(gen / "registry.cpp"),
                 str(RUNTIME_SRC / "cpu.cpp"), str(RUNTIME_SRC / "dispatch.cpp"), str(driver), "-o", str(exe)],
                capture_output=True, text=True,
            )
            self.assertEqual(build.returncode, 0, build.stderr)
            run = subprocess.run([str(exe)], capture_output=True, text=True, timeout=30)
            self.assertEqual(run.returncode, 0, run.stdout + run.stderr)
            self.assertIn("ok", run.stdout)

    # ---- CFG-06: Thumb mode consistency -------------------------------------

    def test_cfg06_thumb_mode_consistency_on_branches_and_fallthrough(self):
        recomp = self._need_recomp()
        with tempfile.TemporaryDirectory() as tmp:
            work = Path(tmp)
            # 0x00 (thumb): b 0x04 -> targets ARM routine! (mismatch)
            # 0x02 (thumb): nop
            # 0x04 (arm):   bx lr
            # 0x08 (thumb): mov r0, #1 -> falls through into ARM routine at 0x0C! (mismatch)
            # 0x0A (thumb): nop
            # 0x0C (arm):   bx lr
            # 0x10 (thumb): blx 0x04 -> valid interworking to ARM!
            # 0x14 (thumb): bx lr
            blx_hi, blx_lo = _thumb_bl(0x10, 0x04, blx=True)
            raw = struct.pack("<HHIHHIHHH",
                              _thumb_b(0x00, 0x04), 0x46C0,
                              0xE12FFF1E,
                              0x2001, 0x46C0,
                              0xE12FFF1E,
                              blx_hi, blx_lo, 0x4770)
            (work / "code.bin").write_bytes(raw)
            (work / "manifest.tsv").write_text(
                f"module\tmain\t0x02000000\t{work / 'code.bin'}\n"
                "func\t0x02000000\t0x4\tthumb\tbad_branch\n"
                "func\t0x02000004\t0x4\tarm\tarm_target\n"
                "func\t0x02000008\t0x4\tthumb\tbad_fallthrough\n"
                "func\t0x0200000c\t0x4\tarm\tarm_after\n"
                "func\t0x02000010\t0x6\tthumb\tgood_blx\n",
                encoding="utf-8",
            )
            gen = work / "gen"
            subprocess.run([str(recomp), str(work / "manifest.tsv"), str(gen)],
                           check=True, capture_output=True)
            cpp = (gen / "main_0.cpp").read_text(encoding="utf-8")
            # bad_branch must NOT emit a direct call to arm_target; falls back to call_indirect.
            bad_fn = cpp.split("// arm_target")[0]
            self.assertNotIn("fn_main_02000004(c);", bad_fn)
            self.assertIn("call_indirect(c, 0x02000005u);", bad_fn)
            # bad_fallthrough must NOT directly call arm_after across Thumb/ARM boundary.
            ft_fn = cpp.split("// bad_fallthrough")[1].split("// arm_after")[0]
            self.assertNotIn("fn_main_0200000c(c);", ft_fn)
            self.assertIn("fell off function end", ft_fn)
            # good_blx MUST emit a direct call to arm_target.
            good_fn = cpp.split("// good_blx")[1]
            self.assertIn("fn_main_02000004(c);", good_fn)

            # --verify must fail and report both thumb_mismatch issues.
            ver = subprocess.run([str(recomp), "--verify", str(work / "manifest.tsv")],
                                 capture_output=True, text=True)
            self.assertNotEqual(ver.returncode, 0)
            self.assertIn("verify fail", ver.stdout)
            self.assertIn("cfg_issue [thumb_mismatch]", ver.stderr)

    # ---- CFG-08: Thumb jump tables (CodeWarrior & GCC) ----------------------

    def test_cfg08_thumb_jump_tables_translate_and_execute(self):
        recomp, cxx = self._need_recomp(), self._need_cxx()
        with tempfile.TemporaryDirectory() as tmp:
            work = Path(tmp)
            # Routine 1 (0x0000): CodeWarrior signed halfword table with bhi + duplicate targets
            #   0x00: cmp r0, #3           (0x2803)
            #   0x02: bhi default (0x26)
            #   0x04: add r0, r0, r0       (0x1800)
            #   0x06: add r0, pc           (0x4478)  pc = 0x0A
            #   0x08: ldrh r0, [r0, #6]    (0x88C0)  table_base = 0x10
            #   0x0A: lsl r0, r0, #16      (0x0400)
            #   0x0C: asr r0, r0, #16      (0x1400)
            #   0x0E: add pc, r0           (0x4487)  pc = 0x12
            #   0x10..0x17: int16 offsets relative to 0x12 -> case0(0x18)=+6, case1(0x1C)=+10,
            #               case2(0x1C)=+10 (dup!), case3(0x20)=+14
            #   0x18: mov r0, #11; bx lr
            #   0x1C: mov r0, #22; bx lr
            #   0x20: mov r0, #33; bx lr
            #   0x24: nop
            #   0x26: mov r0, #99; bx lr   (default)
            rt1 = [
                0x2803, _thumb_b_cond(0x8, 0x02, 0x26),
                0x1800, 0x4478, 0x88C0, 0x0400, 0x1400, 0x4487,
                0x0006, 0x000A, 0x000A, 0x000E,
                0x200B, 0x4770,
                0x2016, 0x4770,
                0x2021, 0x4770,
                0x46C0,
                0x2063, 0x4770,
                0x46C0,
            ]
            assert len(rt1) * 2 == 0x2C

            # Routine 2 (0x002C): CodeWarrior signed range-split + bls/b-default guard
            #   0x00: cmp r0, #12          (0x280C)
            #   0x02: bgt default (0x24)
            #   0x04: mov r1, r0           (0x1C01)
            #   0x06: sub r1, #10          (0x390A)  valid 10..12 -> 0..2
            #   0x08: bmi default (0x24)
            #   0x0A: add r1, r1, r1       (0x1849)
            #   0x0C: add r1, pc           (0x4479)  pc = 0x10
            #   0x0E: ldrh r1, [r1, #6]    (0x88C9)  table_base = 0x16
            #   0x10: lsl r1, r1, #16      (0x0409)
            #   0x12: asr r1, r1, #16      (0x1409)
            #   0x14: add pc, r1           (0x448F)  pc = 0x18
            #   0x16..0x1B: offsets from 0x18 -> 0x1C (+4), 0x20 (+8), 0x24 (+12)
            #   0x1C: mov r0, #100; bx lr
            #   0x20: mov r0, #101; bx lr
            #   0x24: mov r0, #102; bx lr  (also default)
            rt2 = [
                0x280C, _thumb_b_cond(0xC, 0x02, 0x24),
                0x1C01, 0x390A, _thumb_b_cond(0x4, 0x08, 0x24),
                0x1849, 0x4479, 0x88C9, 0x0409, 0x1409, 0x448F,
                0x0004, 0x0008, 0x000C,
                0x2064, 0x4770,
                0x2065, 0x4770,
                0x2066, 0x4770,
            ]
            assert len(rt2) * 2 == 0x28

            # Routine 3 (0x0054): GCC Thumb inline branch table (lsl #1 + add pc, r0)
            #   0x00: cmp r0, #2           (0x2802)
            #   0x02: bls 0x06
            #   0x04: b default (0x16)
            #   0x06: lsl r0, r0, #1       (0x0040)
            #   0x08: add pc, r0           (0x4487)  pc = 0x0C
            #   0x0A: nop                  (0x46C0)
            #   0x0C: b case0 (0x12)
            #   0x0E: bx lr                (0x4770)  case1 returns r0 unchanged (= 2!)
            #   0x10: b case2 (0x16)
            #   0x12: mov r0, #55; bx lr
            #   0x16: mov r0, #77; bx lr
            rt3 = [
                0x2802, _thumb_b_cond(0x9, 0x02, 0x06), _thumb_b(0x04, 0x16),
                0x0040, 0x4487, 0x46C0,
                _thumb_b(0x0C, 0x12), 0x4770, _thumb_b(0x10, 0x16),
                0x2037, 0x4770,
                0x204D, 0x4770,
                0x46C0,
            ]
            assert len(rt3) * 2 == 0x1C

            raw = b"".join(struct.pack("<H", h) for h in (rt1 + rt2 + rt3))
            (work / "code.bin").write_bytes(raw)
            (work / "manifest.tsv").write_text(
                f"module\tmain\t0x02000000\t{work / 'code.bin'}\n"
                f"section\t0x02000000\t{0x02000000 + len(raw):#x}\tcode\n"
                "func\t0x02000000\t0x2c\tthumb\tsw_cw_bhi\n"
                "func\t0x0200002c\t0x28\tthumb\tsw_cw_range\n"
                "func\t0x02000054\t0x1c\tthumb\tsw_gcc_bt\n",
                encoding="utf-8",
            )
            ver = subprocess.run([str(recomp), "--verify", str(work / "manifest.tsv")],
                                 capture_output=True, text=True, check=True)
            self.assertIn("verify ok\n", ver.stdout)
            self.assertIn("switches_thumb 3\n", ver.stdout)
            self.assertIn("cfg_issues 0\n", ver.stdout)

            gen = work / "gen"
            subprocess.run([str(recomp), str(work / "manifest.tsv"), str(gen)],
                           check=True, capture_output=True)
            cpp = (gen / "main_0.cpp").read_text(encoding="utf-8")
            self.assertEqual(cpp.count("switch (t)"), 3)
            self.assertIn("[[unlikely]] default: call_indirect(c, t | 1u); return;", cpp)

            # Compile with -Wall -Wextra -Werror and execute every case!
            driver = work / "driver.cpp"
            driver.write_text(
                '#include "funcs.h"\n'
                '#include <cstdio>\n'
                '#include <cstdlib>\n'
                'namespace ntr {\n'
                'uint8_t* g_read_pages[1u << 20]; uint8_t* g_write_pages[1u << 20];\n'
                'static const uint8_t kCode[] = {' + ",".join(str(b) for b in raw) + '};\n'
                'uint16_t slow_read16(uint32_t a) {\n'
                '    uint32_t off = a - 0x02000000u;\n'
                '    return uint16_t(kCode[off] | (kCode[off + 1] << 8));\n'
                '}\n'
                'uint32_t slow_read32(uint32_t) { return 0; }\n'
                'uint8_t slow_read8(uint32_t) { return 0; }\n'
                'void slow_write32(uint32_t, uint32_t) {} void slow_write16(uint32_t, uint16_t) {}\n'
                'void slow_write8(uint32_t, uint8_t) {} void swi(Cpu&, uint32_t) {} void poll(Cpu&) {}\n'
                'void call_indirect(Cpu&, uint32_t) { std::abort(); }\n'
                '[[noreturn]] void unhandled(Cpu&, uint32_t, const char*) { std::abort(); }\n'
                'uint8_t g_mod_hook_flags[64];\n'  # native mod hooks (NTR_HOOK_GATE): none here
                'void mod_hook_dispatch(Cpu& c, uint32_t, GuestFn inner) { inner(c); }\n'
                '}\n'
                'int main() {\n'
                '    auto run1 = [](uint32_t x) { ntr::Cpu c{}; c.r[0] = x; fn_main_02000000(c); return c.r[0]; };\n'
                '    if (run1(0) != 11 || run1(1) != 22 || run1(2) != 22 || run1(3) != 33 || run1(4) != 99) return 1;\n'
                '    auto run2 = [](uint32_t x) { ntr::Cpu c{}; c.r[0] = x; fn_main_0200002c(c); return c.r[0]; };\n'
                '    if (run2(9) != 102 || run2(10) != 100 || run2(11) != 101 || run2(12) != 102 || run2(13) != 102) return 2;\n'
                '    auto run3 = [](uint32_t x) { ntr::Cpu c{}; c.r[0] = x; fn_main_02000054(c); return c.r[0]; };\n'
                '    if (run3(0) != 55 || run3(1) != 2 || run3(2) != 77 || run3(3) != 77) return 3;\n'
                '    std::printf("ok\\n");\n'
                '    return 0;\n'
                '}\n',
                encoding="utf-8",
            )
            exe = work / ("driver.exe" if os.name == "nt" else "driver")
            build = subprocess.run(
                [cxx, "-std=c++20", "-O2", "-Wall", "-Wextra", "-Werror",
                 f"-I{RUNTIME_INC}", f"-I{gen}",
                 str(gen / "main_0.cpp"), str(driver), "-o", str(exe)],
                capture_output=True, text=True,
            )
            self.assertEqual(build.returncode, 0, build.stderr)
            run = subprocess.run([str(exe)], capture_output=True, text=True, timeout=30)
            self.assertEqual(run.returncode, 0, run.stdout + run.stderr)
            self.assertIn("ok", run.stdout)

        # Safety check: if the jump table lies in a mutable data section, do NOT emit static switch.
        cpp_mut, _, _ = translate_single(recomp, rt1, thumb=True, section_kind="data")
        self.assertNotIn("switch (t)", cpp_mut)

    # ---- PIP-02: Filter data-table pc_references in blob_* ------------------

    def test_pip02_blob_pc_references_filters_data_tables(self):
        recomp = self._need_recomp()
        # Layout in blob_main_02000000:
        #   0x00: add r4, pc, #0x1C  -> 0x24 (data table!)
        #   0x04: ldrb r4, [r4, r6]  -> uses r4 as Load base -> FILTERED OUT
        #   0x08: add r5, pc, #0x14  -> 0x24 (2-step address!)
        #   0x0C: add r5, r5, #0x100 -> chained ADD on r5 -> FILTERED OUT
        #   0x10: add r6, pc, #0x0D  -> 0x25 (unaligned!) -> FILTERED OUT
        #   0x14: add lr, pc, #0x10  -> 0x2C (real code return target!) -> KEPT
        #   0x18: bx r0
        #   0x1C..0x23: nop, nop
        #   0x24..0x2B: data table bytes (0x0C080401, 0x0E0D0B03 = would be arm cdp/coproc!)
        #   0x2C: mov r0, #1; bx lr  -> real inner entry discovered!
        words = [
            0xE28F401C,  # 0x00: add r4, pc, #0x1c -> 0x24
            0xE7D44006,  # 0x04: ldrb r4, [r4, r6]
            0xE28F5014,  # 0x08: add r5, pc, #0x14 -> 0x24
            0xE2855C01,  # 0x0C: add r5, r5, #0x100
            0xE28F600D,  # 0x10: add r6, pc, #0x0d -> 0x25
            0xE28FE010,  # 0x14: add lr, pc, #0x10 -> 0x2c
            0xE12FFF10,  # 0x18: bx r0
            0xE1A00000,  # 0x1C: nop
            0xE1A00000,  # 0x20: nop
            0x0C080401,  # 0x24: data word (coprocessor load/store if disassembled!)
            0x0E0D0B03,  # 0x28: data word (arm cdp if disassembled!)
            0xE3A00001,  # 0x2C: real code entry
            0xE12FFF1E,  # 0x30: bx lr
        ]
        cpp, funcs_h, stats = translate_single(recomp, words, thumb=False, name="blob_main_02000000")
        self.assertIn("unhandled 0\n", stats)
        self.assertIn("void fn_main_0200002c(ntr::Cpu& c);", funcs_h)
        self.assertNotIn("fn_main_02000024", funcs_h)
        self.assertNotIn("arm cdp", cpp)

    # ---- PERF-02 & PERF-05: Multi-pass discovery & [[unlikely]] -------------

    def test_perf02_and_perf05_multipass_discovery_and_unlikely_annotations(self):
        recomp, cxx = self._need_recomp(), self._need_cxx()
        with tempfile.TemporaryDirectory() as tmp:
            work = Path(tmp)
            # 3-pass chain of inner entries + backward loop + SMLAxy DSP op:
            #   0x00 (fn_a): b 0x14 (inner in fn_b -> pass 1)
            #   0x04..0x0C: unused padding
            #   0x10 (fn_b): mov r0, #0; bx lr
            #   0x14 (pass 1): b 0x24 (inner in fn_c -> pass 2)
            #   0x18 (fn_b end = 0x18)
            #   0x18 (fn_c): mov r0, #0; bx lr
            #   0x20: nop
            #   0x24 (pass 2):
            #     0x24: smlabb r0, r1, r2, r3  (0xE1003281) -> [[unlikely]] c.q = 1
            #     0x28: subs r0, r0, #1        (0xE2500001)
            #     0x2C: bne 0x24               (0x1AFFFFFC) -> [[unlikely]] poll(c)
            #     0x30: bx lr                  (0xE12FFF1E)
            def arm_b(cond: int, src: int, dst: int) -> int:
                return (cond << 28) | 0x0A000000 | (((dst - src - 8) >> 2) & 0xFFFFFF)

            words = [
                arm_b(0xE, 0x00, 0x14),  # 0x00 (fn_a): jumps into middle of fn_b -> pass 1 discovers 0x14
                0xE12FFF1E,              # 0x04
                0xE1A00000,              # 0x08
                0xE1A00000,              # 0x0C
                0xE12FFF1E,              # 0x10 (fn_b): returns immediately so 0x14 is unreached in pass 1
                arm_b(0xE, 0x14, 0x24),  # 0x14 (discovered in pass 1): jumps into middle of fn_c -> pass 2
                0xE3A00000,              # 0x18 (fn_c)
                0xE12FFF1E,              # 0x1C
                0xE1A00000,              # 0x20
                0xE1003281,              # 0x24 (discovered in pass 2): smlabb
                0xE2500001,              # 0x28: subs r0, r0, #1
                arm_b(0x1, 0x2C, 0x24),  # 0x2C: bne 0x24
                0xE12FFF1E,              # 0x30: bx lr
            ]
            (work / "code.bin").write_bytes(b"".join(struct.pack("<I", w) for w in words))
            (work / "manifest.tsv").write_text(
                f"module\tmain\t0x02000000\t{work / 'code.bin'}\n"
                "func\t0x02000000\t0x10\tarm\tfn_a\n"
                "func\t0x02000010\t0x8\tarm\tfn_b\n"
                "func\t0x02000018\t0x1c\tarm\tfn_c\n",
                encoding="utf-8",
            )
            ver = subprocess.run([str(recomp), "--verify", str(work / "manifest.tsv")],
                                 capture_output=True, text=True, check=True)
            self.assertIn("verify ok\n", ver.stdout)
            self.assertIn("discovery_rounds 2\n", ver.stdout)
            self.assertIn("discovered_entries 2\n", ver.stdout)

            gen = work / "gen"
            run = subprocess.run([str(recomp), str(work / "manifest.tsv"), str(gen)],
                                 check=True, capture_output=True, text=True)
            self.assertIn("pass 1: 1 entries found inside functions", run.stdout)
            self.assertIn("pass 2: 1 entries found inside functions", run.stdout)
            cpp = (gen / "main_0.cpp").read_text(encoding="utf-8")
            self.assertIn("if (--c.budget < 0) [[unlikely]] poll(c);", cpp)
            self.assertIn("if (s != int32_t(s)) [[unlikely]] c.q = 1;", cpp)

            # Verify strict C++20 compilation with -Werror.
            obj = work / "main_0.o"
            build = subprocess.run(
                [cxx, "-std=c++20", "-O2", "-Wall", "-Wextra", "-Werror",
                 f"-I{RUNTIME_INC}", f"-I{gen}", "-c", str(gen / "main_0.cpp"), "-o", str(obj)],
                capture_output=True, text=True,
            )
            self.assertEqual(build.returncode, 0, build.stderr)

    # ---- IDEE-04: --verify mode writes zero files and catches invariants ----

    def test_idee04_verify_writes_no_files_and_detects_violations(self):
        recomp = self._need_recomp()
        with tempfile.TemporaryDirectory() as tmp:
            work = Path(tmp)
            # Valid clean manifest (both argument orders: --verify M and M --verify).
            (work / "code.bin").write_bytes(struct.pack("<II", 0xE3A00001, 0xE12FFF1E))
            manifest = work / "manifest.tsv"
            manifest.write_text(
                f"module\tmain\t0x02000000\t{work / 'code.bin'}\n"
                "func\t0x02000000\t0x8\tarm\tfn_ok\n",
                encoding="utf-8",
            )
            before = sorted(p.name for p in work.iterdir())
            for argv in ([str(recomp), "--verify", str(manifest)],
                         [str(recomp), str(manifest), "--verify"]):
                res = subprocess.run(argv, capture_output=True, text=True)
                self.assertEqual(res.returncode, 0, res.stderr)
                self.assertIn("verify ok\n", res.stdout)
                self.assertIn("cfg_issues 0\n", res.stdout)
            self.assertEqual(sorted(p.name for p in work.iterdir()), before)

            # Mid-BL branch target in Thumb:
            #   0x00: beq 0x06 (branches into second halfword of 4-byte BL at 0x04, while fallthrough executes 0x04!)
            #   0x02: nop
            #   0x04..0x07: bl 0x08 (0xF000, 0xF800)
            #   0x08: bx lr
            bl_hi, bl_lo = _thumb_bl(0x04, 0x08, blx=False)
            (work / "midbl.bin").write_bytes(
                struct.pack("<HHHHH", _thumb_b_cond(0x0, 0x00, 0x06), 0x46C0, bl_hi, bl_lo, 0x4770))
            mid_manifest = work / "midbl.tsv"
            mid_manifest.write_text(
                f"module\tmain\t0x02000000\t{work / 'midbl.bin'}\n"
                "func\t0x02000000\t0xa\tthumb\tfn_midbl\n",
                encoding="utf-8",
            )
            res = subprocess.run([str(recomp), "--verify", str(mid_manifest)],
                                 capture_output=True, text=True)
            self.assertNotEqual(res.returncode, 0)
            self.assertIn("verify fail\n", res.stdout)
            self.assertIn("thumb_mid_bl_target", res.stderr)

            # Misaligned ARM entry.
            mis_manifest = work / "misaligned.tsv"
            mis_manifest.write_text(
                f"module\tmain\t0x02000000\t{work / 'code.bin'}\n"
                "func\t0x02000002\t0x4\tarm\tfn_misaligned\n",
                encoding="utf-8",
            )
            res2 = subprocess.run([str(recomp), "--verify", str(mis_manifest)],
                                  capture_output=True, text=True)
            self.assertNotEqual(res2.returncode, 0)
            self.assertIn("misaligned_entry", res2.stderr)

    # ---- PIP-05 & PIP-06..07: C++ unit test on cartridge.cpp & text_format.h

    def test_pip05_cartridge_and_text_format_cpp_units(self):
        cxx = self._need_cxx()
        with tempfile.TemporaryDirectory() as tmp:
            work = Path(tmp)
            test_cpp = work / "cartridge_unit.cpp"
            test_cpp.write_text(r'''
#include "cartridge.h"
#include "text_format.h"

#include <cstdint>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <limits>
#include <stdexcept>
#include <string>
#include <vector>

namespace fs = std::filesystem;

static void put32(std::vector<uint8_t>& b, size_t at, uint32_t v) {
    for (int i = 0; i < 4; i++) b[at + i] = static_cast<uint8_t>(v >> (8 * i));
}

static void write_bin(const fs::path& p, const std::vector<uint8_t>& data) {
    std::ofstream out(p, std::ios::binary | std::ios::trunc);
    out.write(reinterpret_cast<const char*>(data.data()), static_cast<std::streamsize>(data.size()));
}

static void write_txt(const fs::path& p, const std::string& text) {
    std::ofstream out(p, std::ios::binary | std::ios::trunc);
    out.write(text.data(), static_cast<std::streamsize>(text.size()));
}

// Build a minimal valid DS ROM with one uncompressed ARM9 + ITCM autoload + one overlay.
static std::vector<uint8_t> make_rom(const std::vector<uint8_t>& ov0_bytes, uint32_t ov0_packed = 0,
                                     uint32_t arm9_comp_end = 0) {
    std::vector<uint8_t> rom(0x2000, 0);
    // Game code "YEEF" at 0x0C..0x0F.
    std::memcpy(rom.data() + 0x0C, "YEEF", 4);
    const uint32_t arm9_off = 0x0400, arm9_ram = 0x02000000, arm9_size = 0x0200;
    put32(rom, 0x20, arm9_off);
    put32(rom, 0x28, arm9_ram);
    put32(rom, 0x2C, arm9_size);

    // ARM9 layout:
    //   0x000..0x01B: module params (7 words)
    //   0x01C..0x023: marker DEC00621 2106C0DE
    //   0x040..0x04B: 1 autoload entry (ITCM at 0x01FF8000, size 0x10)
    //   0x080..0x083: stub at 0x02000080 (bx lr)
    //   0x090..0x093: BL from 0x02000090 to 0x02000080 (offset = (0x80 - 0x98)/4 = -6)
    //   0x100..0x10F: autoload data (16 bytes)
    put32(rom, arm9_off + 0x00, arm9_ram + 0x40);  // list
    put32(rom, arm9_off + 0x04, arm9_ram + 0x4C);  // list_end
    put32(rom, arm9_off + 0x08, arm9_ram + 0x100); // autoload start
    put32(rom, arm9_off + 0x14, arm9_comp_end);    // compressed_end
    put32(rom, arm9_off + 0x1C, 0xDEC00621u);
    put32(rom, arm9_off + 0x20, 0x2106C0DEu);
    put32(rom, arm9_off + 0x40, 0x01FF8000u);      // ITCM ram addr
    put32(rom, arm9_off + 0x44, 0x10u);            // ITCM size
    put32(rom, arm9_off + 0x80, 0xE12FFF1Eu);      // stub body
    put32(rom, arm9_off + 0x90, 0xEBFFFFFAu);      // BL 0x02000080
    for (int i = 0; i < 16; i++) rom[arm9_off + 0x100 + i] = static_cast<uint8_t>(0xA0 + i);

    // FAT at 0x0800 (1 entry = 8 bytes), OVT at 0x0900 (1 entry = 32 bytes), ov0 at 0x0A00.
    const uint32_t fat_off = 0x0800, ovt_off = 0x0900, ov0_off = 0x0A00;
    put32(rom, 0x48, fat_off);
    put32(rom, 0x4C, 8);
    put32(rom, 0x50, ovt_off);
    put32(rom, 0x54, 32);
    put32(rom, fat_off + 0, ov0_off);
    put32(rom, fat_off + 4, ov0_off + static_cast<uint32_t>(ov0_bytes.size()));
    put32(rom, ovt_off + 0x00, 0);                 // id 0
    put32(rom, ovt_off + 0x04, 0x02100000u);       // ram
    put32(rom, ovt_off + 0x18, 0);                 // file id 0
    put32(rom, ovt_off + 0x1C, ov0_packed);
    if (ov0_off + ov0_bytes.size() > rom.size()) rom.resize(ov0_off + ov0_bytes.size(), 0);
    std::memcpy(rom.data() + ov0_off, ov0_bytes.data(), ov0_bytes.size());
    return rom;
}

template <class Fn>
static bool throws_runtime(Fn&& fn) {
    try {
        fn();
        return false;
    } catch (const std::runtime_error&) {
        return true;
    }
}

template <class Fn>
static bool throws_logic(Fn&& fn) {
    try {
        fn();
        return false;
    } catch (const std::logic_error&) {
        return true;
    }
}

int main(int argc, char** argv) {
    if (argc < 2) return 99;
    fs::path dir(std::u8string_view(reinterpret_cast<const char8_t*>(argv[1]), std::strlen(argv[1])));

    // 1. Valid UTF-8 accented path + valid BLZ-compressed overlay (8 literal bytes, footer=8, extra=0 -> grows 8..16).
    //    Encode 4 bytes {0x11, 0x22, 0x33, 0x44} as 1 flag byte (0x00 = 8 literals) + 4 raw bytes?
    //    Simpler valid BLZ stream: 1 flag byte 0x00 + 8 literals before footer (enc = 17, footer = 8, extra = 0? No, src moves 9, dst moves 8 => extra = 0 fails dst < src; wait: dst = n+extra, src = n-8, after 1 flag + 8 lit: src = n-17, dst = n+extra-8. To land at dst == limit (n-17): extra = 8 - 17 = nope, extra >= 0! With 1 pair copying 3 bytes: 2 bytes input -> 3 bytes output!).
    //    Valid minimal BLZ stream with 1 flag byte (0x00) + 1 literal + 1 back-reference?
    //    Let's make an exact valid BLZ stream:
    //      Uncompressed payload: 12 bytes = {0x41,0x41,0x41,0x41, 0x41,0x41,0x41,0x41, 0x41,0x41,0x41,0x41}
    //      Compressed stream (backwards from end):
    //        limit = 0, out.size = 12.
    //        Want 1 flag byte (0x10 = bit 3 set -> 3 literals then 1 pair of len 9, dist 3):
    //        Wait: flag bit 0x80 first:
    //          bit 0 (0): literal 'A' (dst=11)
    //          bit 1 (0): literal 'A' (dst=10)
    //          bit 2 (0): literal 'A' (dst=9)
    //          bit 3 (1): pair len=9 ((6<<12)|0 = 0x6000 -> len=9, dist=3) (dst=9->0, reads dst-1+3 = 11..3)
    //        Input bytes before footer (reverse order of reading from src):
    //          bytes[0..1] = pair 0x6000 -> {0x00, 0x60}
    //          bytes[2..4] = 3 literals -> {'A', 'A', 'A'}
    //          bytes[5]    = flags = 0x10
    //        Footer (8 bytes): info = (8 << 24) | 14 (enc = 14 = 6 + 8), extra = 0?
    //        Wait: n = 14, extra = 0 -> out.size = 14, limit = 0: dst starts 14 -> 14 - 3 - 9 = 2!
    //        So pair len = 11 ((8<<12)|0 = 0x8000): dst 14 -> 11 -> 0! out = 14 bytes of 'A'!
    std::vector<uint8_t> good_blz = {0x00, 0x80, 'A', 'A', 'A', 0x10, 14, 0, 0, 8, 0, 0, 0, 0};
    const std::string utf8_name = "Temp\xC3\xAAte_\xC3\xA9\xC3\xA0\xC3\xBC.nds";
    fs::path rom_u8 = dir / fs::path(std::u8string_view(reinterpret_cast<const char8_t*>(utf8_name.data()), utf8_name.size()));
    const std::string out_u8_name = "out_\xC3\xA9";
    fs::path out_u8 = dir / fs::path(std::u8string_view(reinterpret_cast<const char8_t*>(out_u8_name.data()), out_u8_name.size()));
    write_bin(rom_u8, make_rom(good_blz, (1u << 24) | static_cast<uint32_t>(good_blz.size())));
    xlat::extract_cartridge(rom_u8, out_u8, {});
    {
        std::ifstream ov(out_u8 / "arm9_overlays" / "ov000.bin", std::ios::binary);
        std::string content((std::istreambuf_iterator<char>(ov)), {});
        if (content != std::string(14, 'A')) { std::fprintf(stderr, "bad BLZ decode len=%zu\n", content.size()); return 1; }
    }

    // 2. Malformed BLZ tests (too short, footer<8, footer>enc, enc>n, extra=0xFFFFFFFF bomb, truncated pair, bad dist).
    auto check_bad_blz = [&](const std::vector<uint8_t>& bad, int code) {
        fs::path p = dir / ("bad_blz_" + std::to_string(code) + ".nds");
        write_bin(p, make_rom(bad, (1u << 24) | static_cast<uint32_t>(bad.size())));
        if (!throws_runtime([&] { xlat::extract_cartridge(p, dir / "out_bad", {}); })) {
            std::fprintf(stderr, "malformed BLZ case %d did not throw\n", code);
            std::exit(code);
        }
    };
    check_bad_blz({1, 2, 3, 4}, 10);                                                      // < 8 bytes
    check_bad_blz({0, 0, 0, 0, 8, 0, 0, 0, 0, 0, 0, 0}, 11);                              // footer == 0 (< 8)
    check_bad_blz({0, 0, 0, 0, 8, 0, 0, 4, 0, 0, 0, 0}, 12);                              // footer == 4 (< 8)
    check_bad_blz({0, 0, 0, 0, 8, 0, 0, 12, 0, 0, 0, 0}, 13);                             // footer > enc
    check_bad_blz({0, 0, 0, 0, 99, 0, 0, 8, 0, 0, 0, 0}, 14);                             // enc > n
    check_bad_blz({0, 0, 0, 0, 8, 0, 0, 8, 0xFF, 0xFF, 0xFF, 0xFF}, 15);                  // extra bomb (4 GiB)
    check_bad_blz({0x00, 0x80, 10, 0, 0, 8, 0, 0, 0, 0}, 16);                             // truncated pair
    check_bad_blz({0xFF, 0x0F, 0x80, 11, 0, 0, 8, 16, 0, 0, 0}, 17);                      // dist out of bounds

    // 3. Malformed ROM header / FAT / OVT / autoload bounds (no UB or integer wraparound).
    {
        fs::path tiny = dir / "tiny.nds";
        write_bin(tiny, std::vector<uint8_t>(64, 0));
        if (!throws_runtime([&] { xlat::extract_cartridge(tiny, dir / "out_bad", {}); })) return 20;

        // compressed_end < arm9_ram (underflow guard)
        fs::path comp_under = dir / "comp_under.nds";
        write_bin(comp_under, make_rom({0, 0, 0, 0}, 0, 0x01000000u));
        if (!throws_runtime([&] { xlat::extract_cartridge(comp_under, dir / "out_bad", {}); })) return 21;

        // OVT file id = 0xFFFFFFFF (32-bit overflow in (file + 1) * 8!)
        auto ovf_rom = make_rom({0, 0, 0, 0});
        put32(ovf_rom, 0x0900 + 0x18, 0xFFFFFFFFu);
        fs::path ovf_path = dir / "ovf_file.nds";
        write_bin(ovf_path, ovf_rom);
        if (!throws_runtime([&] { xlat::extract_cartridge(ovf_path, dir / "out_bad", {}); })) return 22;

        // Autoload list inverted (list_end < list)
        auto bad_list = make_rom({0, 0, 0, 0});
        put32(bad_list, 0x0400 + 0x00, 0x02000060u);
        put32(bad_list, 0x0400 + 0x04, 0x02000040u);
        fs::path bad_list_path = dir / "bad_list.nds";
        write_bin(bad_list_path, bad_list);
        if (!throws_runtime([&] { xlat::extract_cartridge(bad_list_path, dir / "out_bad", {}); })) return 23;
    }

    // 4. DSProtect & Variants bounds (32-bit size overflow, missing fields, out-of-range BL retarget).
    {
        fs::path good_rom = dir / "base.nds";
        write_bin(good_rom, make_rom(std::vector<uint8_t>(16, 0)));

        // DSProtect size overflow (0xFFFFFFFC)
        fs::path dsp_ovf = dir / "dsp_ovf.tsv";
        write_txt(dsp_ovf, "version 2.03\nov000 0x02100000 0xFFFFFFFC unkeyed\n");
        if (!throws_runtime([&] { xlat::extract_cartridge(good_rom, dir / "out_bad", dsp_ovf); })) return 30;

        // DSProtect missing key on keyed line
        fs::path dsp_nokey = dir / "dsp_nokey.tsv";
        write_txt(dsp_nokey, "version 2.03\nov000 0x02100000 0x10 keyed\n");
        if (!throws_runtime([&] { xlat::extract_cartridge(good_rom, dir / "out_bad", dsp_nokey); })) return 31;

        // Variants: stub size overflow
        fs::path var_ovf = dir / "var_ovf.tsv";
        write_txt(var_ovf, "YEEF stub 0x02000080 0x020000A0 0xFFFFFFFC\n");
        if (!throws_runtime([&] { xlat::extract_cartridge(good_rom, dir / "out_bad", {}, var_ovf); })) return 32;

        // Variants: valid retarget of BL 0x02000080 -> 0x020000A0 succeeds
        fs::path var_ok = dir / "var_ok.tsv";
        write_txt(var_ok, "YEEF stub 0x02000080 0x020000A0 4\nYEEF call main 0x02000090\n");
        xlat::extract_cartridge(good_rom, dir / "out_var_ok", {}, var_ok);
    }

    // 5. text_format.h validation (PIP-06..07).
    {
        if (xlat::fmt("{:08x} {} {1} {0:X}", 0x2Au, "hi") != "0000002a hi hi 2A") return 40;
        if (xlat::fmt("{}", std::numeric_limits<int64_t>::min()) != "-9223372036854775808") return 41;
        if (!throws_logic([] { (void)xlat::fmt("{foo}", 1); })) return 42;
        if (!throws_logic([] { (void)xlat::fmt("{-1}", 1); })) return 43;
        if (!throws_logic([] { (void)xlat::fmt("{:999999x}", 1); })) return 44;
        if (!throws_logic([] { (void)xlat::fmt("{:x}", "str"); })) return 45;
        if (!throws_logic([] { (void)xlat::fmt("{", 1); })) return 46;
        if (!throws_logic([] { (void)xlat::fmt("}", 1); })) return 47;
    }

    std::printf("ok\n");
    return 0;
}
''', encoding="utf-8")
            exe = work / ("cartridge_unit.exe" if os.name == "nt" else "cartridge_unit")
            build = subprocess.run(
                [cxx, "-std=c++20", "-O2", "-Wall", "-Wextra", "-Werror",
                 f"-I{RECOMP_SRC}", str(RECOMP_SRC / "cartridge.cpp"), str(RECOMP_SRC / "rom_file.cpp"), str(test_cpp), "-o", str(exe)],
                capture_output=True, text=True,
            )
            self.assertEqual(build.returncode, 0, build.stderr)
            run = subprocess.run([str(exe), str(work)], capture_output=True, text=True, timeout=30)
            self.assertEqual(run.returncode, 0, run.stdout + run.stderr)
            self.assertIn("ok", run.stdout)

    # ---- PIP-06..07: Manifest validation & tools/analyze.py -----------------

    def test_pip06_07_manifest_and_analyze_validation(self):
        recomp = self._need_recomp()
        with tempfile.TemporaryDirectory() as tmp:
            work = Path(tmp)
            (work / "code.bin").write_bytes(struct.pack("<I", 0xE12FFF1E))
            bad_manifests = (
                f"module\tmain\t0x02000000\t{work / 'code.bin'}\nfunc\t0x02000000\t0x4\tmips\tfn\n",
                f"module\tmain\t0x02000000\t{work / 'code.bin'}\nsection\t0x02000010\t0x02000004\tcode\n",
                f"module\tmain\t0x02000000\t{work / 'code.bin'}\nfunc\t0xFFFFFFFC\t0x10\tarm\tfn\n",
                f"module\tmain\t0x02000000\t{work / 'code.bin'}\nfunc\t-4\t0x4\tarm\tfn\n",
            )
            for idx, body in enumerate(bad_manifests):
                with self.subTest(manifest=idx):
                    m = work / f"bad_{idx}.tsv"
                    m.write_text(body, encoding="utf-8")
                    res = subprocess.run([str(recomp), "--verify", str(m)],
                                         capture_output=True, text=True)
                    self.assertNotEqual(res.returncode, 0)
                    self.assertIn("error:", res.stderr)

            # tools/analyze.py module_rows handles comments, blank lines, and extra fields after addr:.
            sys.path.insert(0, str(ROOT / "tools"))
            try:
                import analyze
            finally:
                sys.path.pop(0)
            (work / "delinks.txt").write_text(
                "# comment\n\n    .text start:0x02000000 end:0x02000010 kind:code align:4\n",
                encoding="utf-8",
            )
            sym = work / "symbols.txt"
            sym.write_text(
                "\n# comment\n"
                "fn_a kind:function(thumb,size=0x8) addr:0x02000000 local\n"
                "lbl_b kind:label(arm,local) addr:0x02000008\n",
                encoding="utf-8",
            )
            rows = analyze.module_rows("main", "0x02000000", "code.bin", sym)
            self.assertIn("func\t0x02000000\t0x8\tthumb\tfn_a", rows)
            self.assertIn("entry\t0x02000008\tarm\tlbl_b", rows)

            # Invalid routine mode rejected cleanly.
            sym.write_text("bad kind:function(mips,size=0x4) addr:0x02000000\n", encoding="utf-8")
            with self.assertRaises(SystemExit):
                analyze.module_rows("main", "0x02000000", "code.bin", sym)

            # Inverted section range rejected cleanly.
            (work / "delinks.txt").write_text(
                "    .text start:0x02000020 end:0x02000010 kind:code align:4\n",
                encoding="utf-8",
            )
            with self.assertRaises(SystemExit):
                analyze.read_sections(work / "delinks.txt")


if __name__ == "__main__":
    unittest.main()
