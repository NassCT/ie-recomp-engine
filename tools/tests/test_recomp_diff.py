"""Differential execution harness: ntr-recomp generated C++ vs runtime/src/interp.cpp (TEST-02).

Assembles ARMv5TE and Thumb-1 test routines covering ALU ops, shifts, NZCV/Q flags, CLZ,
saturating/DSP ops, MUL/MLA/UMULL/UMLAL/SMULL/SMLAL, LDR/STR/LDRB/STRB/LDRH/STRH/LDRSB/
LDRSH/LDRD/STRD/SWP, PC-relative loads from rodata vs mutable data/bss (PIP-01), LDM/STM,
conditional branches, backward loops, BL calls, switch tables (branch table, indexed LDR PC
tables with LS/LO/HS/GE bounds, Duff's device with MSR), exception returns (ARM-03/09), and
Thumb-1 + Thumb->ARM BLX interworking.

Translates every routine with the real ntr-recomp binary, compiles all generated C++ with
`-std=c++20 -O2 -Wall -Wextra -Werror` alongside the real runtime/src/cpu.cpp,
runtime/src/interp.cpp, and runtime/src/dispatch.cpp, executes both sides from identical
initial Cpu + RAM states, and asserts exact equality of r0..r14, CPSR (N/Z/C/V/Q/I/F/T/mode),
SPSR, and every modified RAM word.
"""
import os
import shutil
import struct
import subprocess
import tempfile
import unittest
from pathlib import Path

from .test_recomp_semantics import c_compiler, generated_inputs
from .test_recomp_switch import find_recompiler

ROOT = Path(__file__).resolve().parents[2]
BASE = 0x02000000
RODATA_ADDR = 0x02002000
DATA_ADDR = 0x02002100
BSS_ADDR = 0x02002200
SCRATCH_ADDR = 0x02040000
STACK_TOP = 0x02080000
STOP_LR = 0x020F0000

# ARM condition codes.
EQ, NE, CS, CC, MI, PL, VS, VC, HI, LS, GE, LT, GT, LE, AL = range(15)
HS, LO = CS, CC

# ARM ALU opcodes.
AND, EOR, SUB, RSB, ADD, ADC, SBC, RSC, TST, TEQ, CMP, CMN, ORR, MOV, BIC, MVN = range(16)

# Shift types.
LSL, LSR, ASR, ROR = range(4)


# ---------------------------------------------------------------------------
# ARMv5TE instruction encoders

def arm_dp_imm(op: int, rd: int, rn: int, imm8: int, rot4: int = 0, s: int = 0, cond: int = AL) -> int:
    return ((cond << 28) | (1 << 25) | (op << 21) | (s << 20) |
            (rn << 16) | (rd << 12) | ((rot4 & 0xF) << 8) | (imm8 & 0xFF))


def arm_dp_reg(op: int, rd: int, rn: int, rm: int, shift: int = LSL, amount: int = 0,
               s: int = 0, cond: int = AL) -> int:
    return ((cond << 28) | (op << 21) | (s << 20) | (rn << 16) | (rd << 12) |
            ((amount & 0x1F) << 7) | ((shift & 3) << 5) | (rm & 0xF))


def arm_dp_reg_shift(op: int, rd: int, rn: int, rm: int, shift: int, rs: int,
                     s: int = 0, cond: int = AL) -> int:
    return ((cond << 28) | (op << 21) | (s << 20) | (rn << 16) | (rd << 12) |
            ((rs & 0xF) << 8) | ((shift & 3) << 5) | (1 << 4) | (rm & 0xF))


def arm_clz(rd: int, rm: int, cond: int = AL) -> int:
    return (cond << 28) | 0x016F0F10 | (rd << 12) | rm


def arm_mul(rd: int, rm: int, rs: int, rn: int = 0, acc: int = 0, s: int = 0, cond: int = AL) -> int:
    return ((cond << 28) | (acc << 21) | (s << 20) | (rd << 16) | (rn << 12) |
            (rs << 8) | 0x90 | rm)


def arm_mull(rdhi: int, rdlo: int, rm: int, rs: int, signed: int = 0, acc: int = 0,
             s: int = 0, cond: int = AL) -> int:
    return ((cond << 28) | (1 << 23) | (signed << 22) | (acc << 21) | (s << 20) |
            (rdhi << 16) | (rdlo << 12) | (rs << 8) | 0x90 | rm)


def arm_qop(op2: int, rd: int, rm: int, rn: int, cond: int = AL) -> int:
    return (cond << 28) | 0x01000050 | (op2 << 21) | (rn << 16) | (rd << 12) | rm


def arm_dsp(op2: int, rd: int, rn: int, rs: int, rm: int, x: int = 0, y: int = 0, cond: int = AL) -> int:
    return ((cond << 28) | 0x01000080 | (op2 << 21) | (rd << 16) | (rn << 12) |
            (rs << 8) | (y << 6) | (x << 5) | rm)


def arm_ldr_str_imm(load: int, byte: int, rd: int, rn: int, imm12: int,
                    pre: int = 1, up: int = 1, wb: int = 0, cond: int = AL) -> int:
    return ((cond << 28) | (1 << 26) | (pre << 24) | (up << 23) | (byte << 22) |
            (wb << 21) | (load << 20) | (rn << 16) | (rd << 12) | (imm12 & 0xFFF))


def arm_ldr_str_reg(load: int, byte: int, rd: int, rn: int, rm: int, shift: int = LSL,
                    amount: int = 0, pre: int = 1, up: int = 1, wb: int = 0, cond: int = AL) -> int:
    return ((cond << 28) | (3 << 25) | (pre << 24) | (up << 23) | (byte << 22) |
            (wb << 21) | (load << 20) | (rn << 16) | (rd << 12) |
            ((amount & 0x1F) << 7) | ((shift & 3) << 5) | rm)


def arm_half_imm(load: int, sh: int, rd: int, rn: int, imm8: int,
                 pre: int = 1, up: int = 1, wb: int = 0, cond: int = AL) -> int:
    return ((cond << 28) | (pre << 24) | (up << 23) | (1 << 22) | (wb << 21) |
            (load << 20) | (rn << 16) | (rd << 12) | (((imm8 >> 4) & 0xF) << 8) |
            (1 << 7) | (sh << 5) | (1 << 4) | (imm8 & 0xF))


def arm_half_reg(load: int, sh: int, rd: int, rn: int, rm: int,
                 pre: int = 1, up: int = 1, wb: int = 0, cond: int = AL) -> int:
    return ((cond << 28) | (pre << 24) | (up << 23) | (wb << 21) | (load << 20) |
            (rn << 16) | (rd << 12) | (1 << 7) | (sh << 5) | (1 << 4) | rm)


def arm_swp(byte: int, rd: int, rm: int, rn: int, cond: int = AL) -> int:
    return (cond << 28) | 0x01000090 | (byte << 22) | (rn << 16) | (rd << 12) | rm


def arm_ldm_stm(load: int, rn: int, reg_mask: int, pre: int = 0, up: int = 1,
                user: int = 0, wb: int = 0, cond: int = AL) -> int:
    return ((cond << 28) | (4 << 25) | (pre << 24) | (up << 23) | (user << 22) |
            (wb << 21) | (load << 20) | (rn << 16) | (reg_mask & 0xFFFF))


def arm_b(offset_words: int, link: int = 0, cond: int = AL) -> int:
    return (cond << 28) | (5 << 25) | (link << 24) | (offset_words & 0xFFFFFF)


def arm_bx(rm: int, link: int = 0, cond: int = AL) -> int:
    return (cond << 28) | (0x012FFF30 if link else 0x012FFF10) | rm


def arm_mrs(rd: int, spsr: int = 0, cond: int = AL) -> int:
    return (cond << 28) | 0x010F0000 | (spsr << 22) | (rd << 12)


def arm_msr_imm(mask4: int, imm8: int, rot4: int = 0, spsr: int = 0, cond: int = AL) -> int:
    return ((cond << 28) | 0x0320F000 | (spsr << 22) | ((mask4 & 0xF) << 16) |
            ((rot4 & 0xF) << 8) | (imm8 & 0xFF))


def arm_msr_reg(mask4: int, rm: int, spsr: int = 0, cond: int = AL) -> int:
    return (cond << 28) | 0x0120F000 | (spsr << 22) | ((mask4 & 0xF) << 16) | rm


# ---------------------------------------------------------------------------
# Thumb-1 instruction encoders

def th_shift_imm(op2: int, rd: int, rs: int, imm5: int) -> int:
    return (op2 << 11) | ((imm5 & 0x1F) << 6) | ((rs & 7) << 3) | (rd & 7)


def th_add_sub(sub: int, is_imm: int, rd: int, rs: int, rn_or_imm: int) -> int:
    return 0x1800 | (is_imm << 10) | (sub << 9) | ((rn_or_imm & 7) << 6) | ((rs & 7) << 3) | (rd & 7)


def th_imm8(op2: int, rd: int, imm8: int) -> int:
    return 0x2000 | (op2 << 11) | ((rd & 7) << 8) | (imm8 & 0xFF)


def th_alu(op4: int, rd: int, rs: int) -> int:
    return 0x4000 | (op4 << 6) | ((rs & 7) << 3) | (rd & 7)


def th_hi(op2: int, hd: int, hm: int) -> int:
    return 0x4400 | (op2 << 8) | ((hd >> 3) << 7) | ((hm & 0xF) << 3) | (hd & 7)


def th_bx(rm: int, link: int = 0) -> int:
    return 0x4700 | (link << 7) | ((rm & 0xF) << 3)


def th_ldr_pc(rd: int, word_off: int) -> int:
    return 0x4800 | ((rd & 7) << 8) | (word_off & 0xFF)


def th_ldst_reg(op3: int, rd: int, rb: int, ro: int) -> int:
    return 0x5000 | (op3 << 9) | ((ro & 7) << 6) | ((rb & 7) << 3) | (rd & 7)


def th_ldst_imm(byte: int, load: int, rd: int, rb: int, imm5: int) -> int:
    return 0x6000 | (byte << 12) | (load << 11) | ((imm5 & 0x1F) << 6) | ((rb & 7) << 3) | (rd & 7)


def th_ldst_h_imm(load: int, rd: int, rb: int, imm5: int) -> int:
    return 0x8000 | (load << 11) | ((imm5 & 0x1F) << 6) | ((rb & 7) << 3) | (rd & 7)


def th_ldst_sp(load: int, rd: int, word_off: int) -> int:
    return 0x9000 | (load << 11) | ((rd & 7) << 8) | (word_off & 0xFF)


def th_add_pc_sp(sp: int, rd: int, word_off: int) -> int:
    return 0xA000 | (sp << 11) | ((rd & 7) << 8) | (word_off & 0xFF)


def th_add_sp(sub: int, word_off: int) -> int:
    return 0xB000 | (sub << 7) | (word_off & 0x7F)


def th_push(reg_mask: int, lr: int = 0) -> int:
    return 0xB400 | (lr << 8) | (reg_mask & 0xFF)


def th_pop(reg_mask: int, pc: int = 0) -> int:
    return 0xBC00 | (pc << 8) | (reg_mask & 0xFF)


def th_ldmia(rb: int, reg_mask: int) -> int:
    return 0xC800 | ((rb & 7) << 8) | (reg_mask & 0xFF)


def th_stmia(rb: int, reg_mask: int) -> int:
    return 0xC000 | ((rb & 7) << 8) | (reg_mask & 0xFF)


def th_b_cond(cond: int, off_halfs: int) -> int:
    return 0xD000 | ((cond & 0xF) << 8) | (off_halfs & 0xFF)


def th_b(off_halfs: int) -> int:
    return 0xE000 | (off_halfs & 0x7FF)


def th_bl_pair(src_addr: int, target_addr: int, to_arm: bool = False) -> list[int]:
    if to_arm:
        # Target is word-aligned; decode_thumb masks low 2 bits after adding to pc = src_addr + 4.
        delta = (target_addr & ~3) - ((src_addr + 4) & ~3)
        second_base = 0xE800
    else:
        delta = target_addr - (src_addr + 4)
        second_base = 0xF800
    hi = (delta >> 12) & 0x7FF
    lo = (delta >> 1) & 0x7FF
    return [0xF000 | hi, second_base | lo]


# ---------------------------------------------------------------------------
# Program builder

class ProgramBuilder:
    def __init__(self):
        self.buf = bytearray()
        self.funcs: list[tuple[int, int, str, str]] = []  # (addr, size, mode, name)
        self.addrs: dict[str, int] = {}

    def align(self, n: int = 4) -> int:
        while len(self.buf) % n:
            self.buf.append(0)
        return BASE + len(self.buf)

    def add_arm(self, name: str, words: list[int]) -> int:
        addr = self.align(4)
        self.addrs[name] = addr
        raw = b"".join(struct.pack("<I", w & 0xFFFFFFFF) for w in words)
        self.buf += raw
        self.funcs.append((addr, len(raw), "arm", name))
        return addr

    def add_thumb(self, name: str, halves: list[int]) -> int:
        addr = self.align(4)
        self.addrs[name] = addr
        raw = b"".join(struct.pack("<H", h & 0xFFFF) for h in halves)
        self.buf += raw
        self.funcs.append((addr, len(raw), "thumb", name))
        return addr


def _build_program() -> tuple[bytes, dict[str, int], list[tuple[int, int, str, str]]]:
    p = ProgramBuilder()

    # Helper ARM routine called via BL (ARM) and BLX (Thumb):
    #   stmfd sp!, {r4, lr}
    #   eor r4, r0, r1
    #   add r0, r4, r2, lsl #1
    #   ldmfd sp!, {r4, pc}
    helper_arm_addr = p.add_arm("arm_helper", [
        arm_ldm_stm(0, 13, (1 << 4) | (1 << 14), pre=1, up=0, wb=1),
        arm_dp_reg(EOR, 4, 0, 1),
        arm_dp_reg(ADD, 0, 4, 2, LSL, 1),
        arm_ldm_stm(1, 13, (1 << 4) | (1 << 15), pre=0, up=1, wb=1),
    ])

    # Helper ARM target for exception return (MOVS pc, r0 / LDMIA ^):
    #   add r0, r0, #0x33
    #   eor r1, r1, r2
    #   bx lr
    exc_target_addr = p.add_arm("arm_exc_target", [
        arm_dp_imm(ADD, 0, 0, 0x33),
        arm_dp_reg(EOR, 1, 1, 2),
        arm_bx(14),
    ])

    # Helper Thumb routine called via BL from Thumb:
    #   push {r4, lr}
    #   add r4, r0, r1
    #   lsl r0, r4, #2
    #   pop {r4, pc}
    helper_thumb_addr = p.add_thumb("thumb_helper", [
        th_push(1 << 4, lr=1),
        th_add_sub(0, 0, 4, 0, 1),
        th_shift_imm(0, 0, 4, 2),
        th_pop(1 << 4, pc=1),
    ])

    # Trivial 1-instruction routines ensure generated C++ compiles cleanly under -Werror (-Wunused-parameter).
    p.add_arm("arm_trivial_ret", [arm_bx(14)])
    p.add_thumb("thumb_trivial_ret", [th_bx(14)])

    # 1) ARM ALU + NZCV flags (stores intermediate CPSR snapshots to [r10]!).
    def record_cpsr(words: list[int], scratch_reg: int = 10, tmp: int = 11):
        words.append(arm_mrs(tmp))
        words.append(arm_ldr_str_imm(0, 0, tmp, scratch_reg, 4, pre=0, up=1, wb=0))

    w: list[int] = []
    # r10 = scratch output pointer, r0..r3 = varying test inputs.
    w.append(arm_dp_reg(AND, 4, 0, 1, s=1)); record_cpsr(w)
    w.append(arm_dp_reg(EOR, 5, 0, 1, s=1)); record_cpsr(w)
    w.append(arm_dp_reg(SUB, 6, 0, 1, s=1)); record_cpsr(w)
    w.append(arm_dp_reg(RSB, 7, 0, 1, s=1)); record_cpsr(w)
    w.append(arm_dp_reg(ADD, 8, 0, 1, s=1)); record_cpsr(w)
    w.append(arm_dp_reg(ADC, 9, 8, 2, s=1)); record_cpsr(w)
    w.append(arm_dp_reg(SBC, 4, 4, 2, s=1)); record_cpsr(w)
    w.append(arm_dp_reg(RSC, 5, 5, 2, s=1)); record_cpsr(w)
    w.append(arm_dp_imm(TST, 0, 0, 0x81, rot4=1, s=1)); record_cpsr(w)   # rotated imm -> bit31=1
    w.append(arm_dp_imm(TEQ, 0, 1, 0x42, rot4=2, s=1)); record_cpsr(w)   # rotated imm -> bit31=0
    w.append(arm_dp_reg(CMP, 0, 0, 1, s=1)); record_cpsr(w)
    w.append(arm_dp_reg(CMN, 0, 0, 1, s=1)); record_cpsr(w)
    w.append(arm_dp_reg(ORR, 6, 6, 3, s=1)); record_cpsr(w)
    w.append(arm_dp_imm(MOV, 7, 0, 0xFF, rot4=4, s=1)); record_cpsr(w)   # 0xFF000000 -> C=1
    w.append(arm_dp_reg(BIC, 8, 8, 3, s=1)); record_cpsr(w)
    w.append(arm_dp_reg(MVN, 9, 0, 2, s=1)); record_cpsr(w)
    # Overflow & borrow edge cases:
    w.append(arm_dp_imm(ADD, 0, 0, 1, s=1)); record_cpsr(w)
    w.append(arm_dp_imm(SUB, 1, 1, 1, s=1)); record_cpsr(w)
    w.append(arm_bx(14))
    p.add_arm("arm_alu_flags", w)

    # 2) ARM immediate and register shifts (all edge amounts 0, 1, 15, 31, 32, 33, 64, 255 + RRX).
    w = []
    for sh, amt in ((LSL, 0), (LSL, 5), (LSL, 31), (LSR, 0), (LSR, 7), (LSR, 31),
                    (ASR, 0), (ASR, 11), (ASR, 31), (ROR, 0), (ROR, 13), (ROR, 31)):
        w.append(arm_dp_reg(MOV, 4, 0, 0, sh, amt, s=1))
        w.append(arm_ldr_str_imm(0, 0, 4, 10, 4, pre=0, up=1))
        record_cpsr(w)
    for amt_imm in (0, 1, 15, 31, 32, 33, 64, 255):
        w.append(arm_dp_imm(MOV, 5, 0, amt_imm))
        for sh in (LSL, LSR, ASR, ROR):
            w.append(arm_dp_reg_shift(MOV, 4, 0, 1, sh, 5, s=1))
            w.append(arm_ldr_str_imm(0, 0, 4, 10, 4, pre=0, up=1))
            record_cpsr(w)
            w.append(arm_dp_reg_shift(ADD, 6, 2, 1, sh, 5, s=0))
            w.append(arm_ldr_str_imm(0, 0, 6, 10, 4, pre=0, up=1))
    w.append(arm_bx(14))
    p.add_arm("arm_shifts", w)

    # 3) ARM CLZ, saturating arithmetic (QADD/QSUB/QDADD/QDSUB), and DSP multiplies.
    w = []
    w.append(arm_clz(4, 0))
    w.append(arm_clz(5, 1))
    w.append(arm_dp_imm(MOV, 6, 0, 0))
    w.append(arm_clz(6, 6))                                    # CLZ(0) == 32
    w.append(arm_dp_imm(MOV, 7, 0, 1))
    w.append(arm_clz(7, 7))                                    # CLZ(1) == 31
    w.append(arm_qop(0, 8, 0, 1))                              # QADD
    w.append(arm_ldr_str_imm(0, 0, 8, 10, 4, pre=0, up=1)); record_cpsr(w)
    w.append(arm_qop(1, 9, 0, 1))                              # QSUB
    w.append(arm_ldr_str_imm(0, 0, 9, 10, 4, pre=0, up=1)); record_cpsr(w)
    w.append(arm_qop(2, 8, 2, 3))                              # QDADD
    w.append(arm_ldr_str_imm(0, 0, 8, 10, 4, pre=0, up=1)); record_cpsr(w)
    w.append(arm_qop(3, 9, 2, 3))                              # QDSUB
    w.append(arm_ldr_str_imm(0, 0, 9, 10, 4, pre=0, up=1)); record_cpsr(w)
    # DSP multiplies: SMULBB/BT/TB/TT, SMLAxy, SMLAWy, SMULWy, SMLALxy
    w.append(arm_dsp(3, 8, 0, 1, 0, x=0, y=0))                 # SMULBB
    w.append(arm_ldr_str_imm(0, 0, 8, 10, 4, pre=0, up=1))
    w.append(arm_dsp(3, 8, 0, 1, 0, x=1, y=1))                 # SMULTT
    w.append(arm_ldr_str_imm(0, 0, 8, 10, 4, pre=0, up=1))
    w.append(arm_dsp(0, 8, 2, 1, 0, x=0, y=1))                 # SMLABT
    w.append(arm_ldr_str_imm(0, 0, 8, 10, 4, pre=0, up=1)); record_cpsr(w)
    w.append(arm_dsp(1, 8, 2, 1, 0, x=0, y=0))                 # SMLAWB
    w.append(arm_ldr_str_imm(0, 0, 8, 10, 4, pre=0, up=1)); record_cpsr(w)
    w.append(arm_dsp(1, 8, 0, 1, 0, x=1, y=1))                 # SMULWT
    w.append(arm_ldr_str_imm(0, 0, 8, 10, 4, pre=0, up=1))
    w.append(arm_dsp(2, 3, 2, 1, 0, x=1, y=0))                 # SMLALTB (rdhi=r3, rdlo=r2)
    w.append(arm_bx(14))
    p.add_arm("arm_clz_sat_dsp", w)

    # 4) ARM MUL / MLA / UMULL / UMLAL / SMULL / SMLAL (with S=0 and S=1).
    w = []
    w.append(arm_mul(4, 0, 1, s=1)); record_cpsr(w)
    w.append(arm_mul(5, 0, 1, rn=2, acc=1, s=1)); record_cpsr(w)
    w.append(arm_mull(7, 6, 0, 1, signed=0, acc=0, s=1)); record_cpsr(w)     # UMULLS
    w.append(arm_ldr_str_imm(0, 0, 6, 10, 4, pre=0, up=1))
    w.append(arm_ldr_str_imm(0, 0, 7, 10, 4, pre=0, up=1))
    w.append(arm_mull(7, 6, 2, 3, signed=0, acc=1, s=1)); record_cpsr(w)     # UMLALS
    w.append(arm_ldr_str_imm(0, 0, 6, 10, 4, pre=0, up=1))
    w.append(arm_ldr_str_imm(0, 0, 7, 10, 4, pre=0, up=1))
    w.append(arm_mull(9, 8, 0, 1, signed=1, acc=0, s=1)); record_cpsr(w)     # SMULLS
    w.append(arm_ldr_str_imm(0, 0, 8, 10, 4, pre=0, up=1))
    w.append(arm_ldr_str_imm(0, 0, 9, 10, 4, pre=0, up=1))
    w.append(arm_mull(9, 8, 2, 3, signed=1, acc=1, s=1)); record_cpsr(w)     # SMLALS
    w.append(arm_bx(14))
    p.add_arm("arm_multiplies", w)

    # 5) ARM loads/stores: LDR/STR/LDRB/STRB/LDRH/STRH/LDRSB/LDRSH/LDRD/STRD/SWP/SWPB
    #    + unaligned LDR rotation + PC-relative rodata vs mutable .data (PIP-01)!
    arm_ls_base = p.align(4)
    w = []
    # r10 = scratch buffer
    w.append(arm_ldr_str_imm(0, 0, 0, 10, 0))                  # str r0, [r10, #0]
    w.append(arm_ldr_str_imm(0, 0, 1, 10, 4, pre=1, up=1, wb=1))  # str r1, [r10, #4]! (r10 += 4)
    w.append(arm_ldr_str_imm(0, 1, 2, 10, 4, pre=0, up=1))     # strb r2, [r10], #4 (r10 += 4)
    w.append(arm_ldr_str_imm(1, 0, 4, 10, 8, pre=1, up=0))     # ldr r4, [r10, #-8] (reads word 0)
    w.append(arm_ldr_str_imm(1, 0, 5, 10, 7, pre=1, up=0))     # ldr r5, [r10, #-7] (unaligned +1 rotate!)
    w.append(arm_ldr_str_imm(1, 0, 6, 10, 6, pre=1, up=0))     # ldr r6, [r10, #-6] (unaligned +2 rotate!)
    w.append(arm_ldr_str_imm(1, 1, 7, 10, 5, pre=1, up=0))     # ldrb r7, [r10, #-5]
    # Shifted register offset STR/LDR:
    w.append(arm_dp_imm(MOV, 3, 0, 3))
    w.append(arm_ldr_str_reg(0, 0, 0, 10, 3, LSL, 2))          # str r0, [r10, r3, lsl #2]
    w.append(arm_ldr_str_reg(1, 0, 8, 10, 3, LSL, 2))          # ldr r8, [r10, r3, lsl #2]
    # Halfword / signed byte / signed halfword:
    w.append(arm_half_imm(0, 1, 1, 10, 0x10))                  # strh r1, [r10, #0x10]
    w.append(arm_half_imm(1, 1, 9, 10, 0x10))                  # ldrh r9, [r10, #0x10]
    w.append(arm_half_imm(1, 2, 11, 10, 0x10))                 # ldrsb r11, [r10, #0x10]
    w.append(arm_half_imm(1, 3, 12, 10, 0x10))                 # ldrsh r12, [r10, #0x10]
    # Store negative bytes/halfwords and test LDRSB/LDRSH via reg offset:
    w.append(arm_dp_imm(MVN, 2, 0, 0x55))                      # r2 = 0xFFFFFFAA
    w.append(arm_half_imm(0, 1, 2, 10, 0x14))                  # strh r2, [r10, #0x14]
    w.append(arm_dp_imm(MOV, 3, 0, 0x14))
    w.append(arm_half_reg(1, 2, 2, 10, 3))                     # ldrsb r2, [r10, r3] -> 0xFFFFFFAA
    w.append(arm_half_reg(1, 3, 3, 10, 3))                     # ldrsh r3, [r10, r3] -> 0xFFFFFFAA
    # LDRD / STRD (even regs r4/r5 -> r6/r7) with pre-index writeback & post-index:
    w.append(arm_half_imm(0, 3, 4, 10, 0x20, pre=1, up=1, wb=1))  # strd r4, [r10, #0x20]!
    w.append(arm_half_imm(1, 2, 6, 10, 0x08, pre=0, up=1))        # ldrd r6, [r10], #8
    # SWP and SWPB:
    w.append(arm_swp(0, 8, 5, 10))                             # swp r8, r5, [r10]
    w.append(arm_swp(1, 9, 4, 10))                             # swpb r9, r4, [r10]
    # PIP-01 live test: load PC-relative address of DATA_ADDR from literal pool, mutate DATA_ADDR,
    # then read DATA_ADDR via PC-relative LDR (must see mutated runtime value, NOT initial static bytes!).
    # Calculate exact offset from this instruction to DATA_ADDR:
    # We'll place the PC-relative rodata load & data load using a small local literal pool or exact offset.
    # Let's check distance to RODATA_ADDR / DATA_ADDR: arm_ls_base < 0x02001000, DATA_ADDR = 0x02002100 ->
    # offset > 0xFFF! Put a tiny sub-function right before RODATA_ADDR later for PIP-01 PC-relative test!
    w.append(arm_bx(14))
    p.add_arm("arm_loads_stores", w)

    # 6) ARM LDM / STM (IA, IB, DA, DB, writeback, base-in-list ARMv5 rule).
    w = []
    # r10 = scratch buffer base (aligned, plenty of space before and after: start at r10 + 0x40).
    w.append(arm_dp_imm(ADD, 10, 10, 0x40))
    w.append(arm_ldm_stm(0, 10, 0x001F, pre=0, up=1, wb=1))    # stmia r10!, {r0-r4}
    w.append(arm_ldm_stm(0, 10, 0x000F, pre=1, up=1, wb=1))    # stmib r10!, {r0-r3}
    w.append(arm_ldm_stm(1, 10, 0x00F0, pre=0, up=0, wb=1))    # ldmda r10!, {r4-r7}
    w.append(arm_ldm_stm(1, 10, 0x03C0, pre=1, up=0, wb=1))    # ldmdb r10!, {r6-r9}
    # ARMv5 rule: LDM with base register in list and writeback keeps the loaded base value!
    w.append(arm_ldr_str_imm(0, 0, 1, 10, 0))                  # [r10] = r1
    w.append(arm_ldr_str_imm(0, 0, 2, 10, 4))                  # [r10+4] = r2
    w.append(arm_dp_reg(MOV, 11, 0, 10))                       # r11 = r10
    w.append(arm_ldm_stm(1, 11, (1 << 11) | (1 << 12), pre=0, up=1, wb=1))  # ldmia r11!, {r11, r12}
    w.append(arm_bx(14))
    p.add_arm("arm_ldm_stm", w)

    # 7) ARM conditional branches, backward loop (polling), and BL to arm_helper.
    br_base = p.align(4)
    w = []
    # Save {r4-r7, lr} on stack:
    w.append(arm_ldm_stm(0, 13, 0x40F0, pre=1, up=0, wb=1))    # 0: stmfd sp!, {r4-r7, lr}
    w.append(arm_dp_imm(MOV, 4, 0, 0))                         # 1: r4 = accumulator
    w.append(arm_dp_imm(MOV, 5, 0, 12))                        # 2: r5 = loop count (12 iterations)
    # loop (idx 3):
    w.append(arm_dp_reg(ADD, 4, 4, 5))                         # 3: r4 += r5
    w.append(arm_dp_imm(TST, 0, 5, 1, s=1))                    # 4: tst r5, #1
    w.append(arm_b(1, cond=EQ))                                # 5: beq +1 -> idx 8 (skip 6, 7)
    w.append(arm_dp_reg(ADD, 4, 4, 0))                         # 6: odd: r4 += r0
    w.append(arm_b(0, cond=AL))                                # 7: b +0 -> idx 9 (skip 8)
    w.append(arm_dp_reg(EOR, 4, 4, 1))                         # 8: even: r4 ^= r1
    w.append(arm_dp_imm(SUB, 5, 5, 1, s=1))                    # 9: subs r5, r5, #1
    w.append(arm_b(-8, cond=NE))                               # 10: bne loop (10 + 2 - 8 = 4? wait: 3 - 10 - 2 = -9!)
    w[-1] = arm_b(3 - 10 - 2, cond=NE)                         # 10: bne idx 3 (backward loop!)
    # Exercise all remaining condition predicates via conditional MOV/ADD:
    w.append(arm_dp_reg(CMP, 0, 0, 1, s=1))                    # 11: cmp r0, r1
    for cond_code in (EQ, NE, CS, CC, MI, PL, VS, VC, HI, LS, GE, LT, GT, LE):
        w.append(arm_dp_imm(ADD, 4, 4, cond_code + 1, cond=cond_code))
    # Call arm_helper(r0=r4, r1=r1, r2=r2):
    w.append(arm_dp_reg(MOV, 0, 0, 4))
    bl_addr = br_base + len(w) * 4
    w.append(arm_b((helper_arm_addr - (bl_addr + 8)) >> 2, link=1))
    w.append(arm_ldm_stm(1, 13, 0x80F0, pre=0, up=1, wb=1))    # ldmfd sp!, {r4-r7, pc}
    p.add_arm("arm_branches_loops_bl", w)

    # 8a) ARM switch table: addls pc, pc, r0, lsl #2 (with branch + return slot!).
    sw1_base = p.align(4)
    w = [
        arm_dp_imm(CMP, 0, 0, 2, s=1),                         # 0: cmp r0, #2
        arm_dp_reg(ADD, 15, 15, 0, LSL, 2, cond=LS),           # 1: addls pc, pc, r0, lsl #2 (PC=idx 3)
        arm_b(6 - 2 - 2),                                      # 2: b default (idx 6)
        arm_b(8 - 3 - 2),                                      # 3: case 0 (idx 8)
        arm_bx(14),                                            # 4: case 1: direct bx lr return!
        arm_b(10 - 5 - 2),                                     # 5: case 2 (idx 10)
        arm_dp_imm(MOV, 0, 0, 0x99), arm_bx(14),               # 6..7: default
        arm_dp_imm(MOV, 0, 0, 0x11), arm_bx(14),               # 8..9: case 0
        arm_dp_imm(MOV, 0, 0, 0x22), arm_bx(14),               # 10..11: case 2
    ]
    p.add_arm("arm_switch_addls", w)

    # 8b) ARM switch table (CFG-02): cmp #4 + ldrlo pc, [pc, r0, lsl #2] (exclusive LO/CC bound!).
    sw2_base = p.align(4)
    w = [
        arm_dp_imm(CMP, 0, 0, 4, s=1),                         # 0: cmp r0, #4
        (LO << 28) | 0x079FF100,                               # 1: ldrlo pc, [pc, r0, lsl #2] (PC=idx 3)
        arm_b(7 - 2 - 2),                                      # 2: b default (idx 7)
        sw2_base + 9 * 4,                                      # 3: case 0
        sw2_base + 11 * 4,                                     # 4: case 1
        sw2_base + 13 * 4,                                     # 5: case 2
        sw2_base + 15 * 4,                                     # 6: case 3
        arm_dp_imm(MOV, 0, 0, 0xEE), arm_bx(14),               # 7..8: default
        arm_dp_imm(MOV, 0, 0, 0xA0), arm_bx(14),               # 9..10: case 0
        arm_dp_imm(MOV, 0, 0, 0xA1), arm_bx(14),               # 11..12: case 1
        arm_dp_imm(MOV, 0, 0, 0xA2), arm_bx(14),               # 13..14: case 2
        arm_dp_imm(MOV, 0, 0, 0xA3), arm_bx(14),               # 15..16: case 3
    ]
    p.add_arm("arm_switch_ldrlo", w)

    # 8c) ARM switch table (CFG-02): cmp #4 + bhs default + ldr pc, [pc, r0, lsl #2].
    sw3_base = p.align(4)
    w = [
        arm_dp_imm(CMP, 0, 0, 4, s=1),                         # 0: cmp r0, #4
        arm_b(8 - 1 - 2, cond=HS),                             # 1: bhs default (idx 8)
        0xE79FF100,                                            # 2: ldr pc, [pc, r0, lsl #2] (PC=idx 4)
        arm_dp_reg(MOV, 0, 0, 0),                              # 3: nop (skipped)
        sw3_base + 10 * 4,                                     # 4: case 0
        sw3_base + 12 * 4,                                     # 5: case 1
        sw3_base + 14 * 4,                                     # 6: case 2
        sw3_base + 16 * 4,                                     # 7: case 3
        arm_dp_imm(MOV, 0, 0, 0xDD), arm_bx(14),               # 8..9: default
        arm_dp_imm(MOV, 0, 0, 0xB0), arm_bx(14),               # 10..11: case 0
        arm_dp_imm(MOV, 0, 0, 0xB1), arm_bx(14),               # 12..13: case 1
        arm_dp_imm(MOV, 0, 0, 0xB2), arm_bx(14),               # 14..15: case 2
        arm_dp_imm(MOV, 0, 0, 0xB3), arm_bx(14),               # 16..17: case 3
    ]
    p.add_arm("arm_switch_bhs_ldr", w)

    # 8c2) ARM switch table (CFG-02): signed bounds (cmp #0; blt default; cmp #4; bge default; ldr pc).
    sw3b_base = p.align(4)
    w = [
        arm_dp_imm(CMP, 0, 0, 0, s=1),                         # 0: cmp r0, #0
        arm_b(10 - 1 - 2, cond=LT),                            # 1: blt default (idx 10)
        arm_dp_imm(CMP, 0, 0, 4, s=1),                         # 2: cmp r0, #4
        arm_b(10 - 3 - 2, cond=GE),                            # 3: bge default (idx 10)
        0xE79FF100,                                            # 4: ldr pc, [pc, r0, lsl #2] (PC=idx 6)
        arm_dp_reg(MOV, 0, 0, 0),                              # 5: nop (skipped)
        sw3b_base + 12 * 4,                                    # 6: case 0
        sw3b_base + 14 * 4,                                    # 7: case 1
        sw3b_base + 16 * 4,                                    # 8: case 2
        sw3b_base + 18 * 4,                                    # 9: case 3
        arm_dp_imm(MOV, 0, 0, 0xCC), arm_bx(14),               # 10..11: default
        arm_dp_imm(MOV, 0, 0, 0xC0), arm_bx(14),               # 12..13: case 0
        arm_dp_imm(MOV, 0, 0, 0xC1), arm_bx(14),               # 14..15: case 1
        arm_dp_imm(MOV, 0, 0, 0xC2), arm_bx(14),               # 16..17: case 2
        arm_dp_imm(MOV, 0, 0, 0xC3), arm_bx(14),               # 18..19: case 3
    ]
    p.add_arm("arm_switch_bge_ldr", w)

    # 8d) ARM unrolled Duff's device containing MSR (CFG-04):
    w = [
        arm_dp_reg(ADD, 15, 15, 0, LSL, 2),                    # 0: add pc, pc, r0, lsl #2 (PC=idx 2)
        arm_dp_reg(MOV, 0, 0, 0),                              # 1: nop
        arm_dp_imm(ADD, 1, 1, 1),                              # 2: case 0
        arm_msr_imm(8, 0),                                     # 3: case 1: msr cpsr_f, #0 (NOT an exit!)
        arm_dp_imm(ADD, 1, 1, 4),                              # 4: case 2
        arm_dp_imm(ADD, 1, 1, 8),                              # 5: case 3
        arm_bx(14),                                            # 6: case 4: bx lr
    ]
    p.add_arm("arm_duff_msr", w)

    # 9) ARM exception returns (ARM-03 / ARM-09):
    #   9a) movs_lr: sets SPSR in IRQ mode, clears/sets NZCV, then MOVS pc, lr (returns to caller)
    w = [
        arm_msr_reg(0xF, 3, spsr=1),                           # msr spsr_cxsf, r3
        arm_dp_imm(ADD, 0, 0, 7, s=1),                         # adds r0, r0, #7 (diff flags from spsr)
        arm_dp_reg(MOV, 15, 0, 14, s=1),                       # movs pc, lr
    ]
    p.add_arm("arm_exc_movs_lr", w)

    #   9b) movs_target: sets SPSR in IRQ mode, then MOVS pc, r4 -> dispatches to arm_exc_target!
    w = [
        arm_msr_reg(0xF, 3, spsr=1),                           # msr spsr_cxsf, r3
        arm_dp_reg(MOV, 15, 0, 4, s=1),                        # movs pc, r4 (r4 = exc_target_addr)
    ]
    p.add_arm("arm_exc_movs_r4", w)

    #   9c) ldm_exc_target: loads {r1, r2, pc}^ from [r10], restoring SPSR -> CPSR and dispatching!
    w = [
        arm_msr_reg(0xF, 3, spsr=1),                           # msr spsr_cxsf, r3
        arm_ldm_stm(1, 10, (1 << 1) | (1 << 2) | (1 << 15), pre=0, up=1, user=1, wb=0),
    ]
    p.add_arm("arm_exc_ldm_target", w)

    # 10) Thumb-1 ALU, shifts, flags, hi-registers:
    t: list[int] = [
        th_shift_imm(0, 4, 0, 3),                              # lsl r4, r0, #3
        th_shift_imm(1, 5, 1, 5),                              # lsr r5, r1, #5
        th_shift_imm(2, 6, 2, 7),                              # asr r6, r2, #7
        th_add_sub(0, 0, 4, 4, 5),                             # add r4, r4, r5
        th_add_sub(1, 1, 4, 4, 5),                             # sub r4, r4, #5
        th_imm8(2, 4, 0x2A),                                   # add r4, #0x2A
        th_imm8(3, 5, 0x11),                                   # sub r5, #0x11
        th_alu(0, 4, 6),                                       # and r4, r6
        th_alu(1, 4, 0),                                       # eor r4, r0
        th_imm8(0, 7, 13),                                     # mov r7, #13
        th_alu(2, 4, 7),                                       # lsl r4, r7
        th_imm8(0, 7, 32),                                     # mov r7, #32 (edge shift!)
        th_alu(3, 5, 7),                                       # lsr r5, r7 (0, carry = bit 31)
        th_alu(5, 4, 6),                                       # adc r4, r6 (uses carry from lsr #32!)
        th_alu(6, 4, 1),                                       # sbc r4, r1
        th_imm8(0, 7, 5),                                      # mov r7, #5
        th_alu(7, 4, 7),                                       # ror r4, r7
        th_alu(9, 6, 2),                                       # neg r6, r2
        th_alu(12, 4, 6),                                      # orr r4, r6
        th_alu(13, 4, 3),                                      # mul r4, r3
        th_alu(14, 4, 5),                                      # bic r4, r5
        th_alu(15, 5, 4),                                      # mvn r5, r4
        th_hi(2, 8, 4),                                        # mov r8, r4
        th_hi(0, 8, 5),                                        # add r8, r5
        th_hi(1, 8, 0),                                        # cmp r8, r0
        th_alu(8, 4, 5),                                       # tst r4, r5
        th_alu(11, 4, 6),                                      # cmn r4, r6
        th_bx(14),                                             # bx lr
    ]
    p.add_thumb("thumb_alu_shifts", t)

    # 11) Thumb-1 memory, stack PUSH/POP, LDMIA/STMIA, signed/halfword loads:
    t = [
        th_push(0x70, lr=1),                                   # push {r4-r6, lr}
        th_add_sp(1, 4),                                       # sub sp, #16
        th_ldst_sp(0, 0, 0),                                   # str r0, [sp, #0]
        th_ldst_sp(0, 1, 1),                                   # str r1, [sp, #4]
        th_ldst_sp(1, 4, 0),                                   # ldr r4, [sp, #0]
        th_ldst_sp(1, 5, 1),                                   # ldr r5, [sp, #4]
        th_add_pc_sp(1, 6, 2),                                 # add r6, sp, #8
        th_ldst_imm(0, 0, 4, 3, 0),                            # str r4, [r3, #0]
        th_ldst_imm(1, 0, 5, 3, 4),                            # strb r5, [r3, #4]
        th_ldst_h_imm(0, 2, 3, 3),                             # strh r2, [r3, #6]
        th_ldst_imm(0, 1, 0, 3, 0),                            # ldr r0, [r3, #0]
        th_ldst_imm(1, 1, 1, 3, 4),                            # ldrb r1, [r3, #4]
        th_ldst_h_imm(1, 2, 3, 3),                             # ldrh r2, [r3, #6]
        th_imm8(0, 7, 4),                                      # mov r7, #4
        th_ldst_reg(3, 4, 3, 7),                               # ldrsb r4, [r3, r7]
        th_imm8(0, 7, 6),                                      # mov r7, #6
        th_ldst_reg(7, 5, 3, 7),                               # ldrsh r5, [r3, r7]
        # STMIA / LDMIA (including base-in-list rule):
        th_add_sub(0, 1, 6, 3, 0),                             # add r6, r3, #0
        th_imm8(2, 6, 16),                                     # add r6, #16
        th_stmia(6, 0x07),                                     # stmia r6!, {r0, r1, r2}
        th_imm8(3, 6, 12),                                     # sub r6, #12
        th_ldmia(6, 0x47),                                     # ldmia r6!, {r0, r1, r2, r6} (r6 overwritten!)
        th_add_sp(0, 4),                                       # add sp, #16
        th_pop(0x70, pc=1),                                    # pop {r4-r6, pc}
    ]
    p.add_thumb("thumb_mem_stack", t)

    # 12) Thumb-1 branches, backward loop, BL (Thumb->Thumb) and BLX (Thumb->ARM interworking):
    th_br_base = p.align(4)
    t = [
        th_push(0x30, lr=1),                                   # 0: push {r4, r5, lr}
        th_imm8(0, 4, 0),                                      # 1: mov r4, #0
        th_imm8(0, 5, 8),                                      # 2: mov r5, #8
        # loop (idx 3):
        th_add_sub(0, 0, 4, 4, 5),                             # 3: add r4, r4, r5
        th_imm8(1, 5, 4),                                      # 4: cmp r5, #4
        th_b_cond(LE, 1),                                      # 5: ble +1 -> idx 8 (5 + 2 + 1 = 8)
        th_add_sub(0, 0, 4, 4, 0),                             # 6: add r4, r4, r0
        th_b(0),                                               # 7: b +0 -> idx 9 (7 + 2 + 0 = 9)
        th_alu(1, 4, 1),                                       # 8: eor r4, r1
        th_imm8(3, 5, 1),                                      # 9: sub r5, #1
        th_b_cond(NE, 3 - 10 - 2),                             # 10: bne idx 3 (backward loop!)
        th_add_sub(0, 1, 0, 4, 0),                             # 11: mov r0, r4 (add r0, r4, #0)
    ]
    t += th_bl_pair(th_br_base + len(t) * 2, helper_thumb_addr, to_arm=False)  # 12..13: bl thumb_helper
    t += th_bl_pair(th_br_base + len(t) * 2, helper_arm_addr, to_arm=True)     # 14..15: blx arm_helper (ARM!)
    t.append(th_pop(0x30, pc=1))                                               # 16: pop {r4, r5, pc}
    p.add_thumb("thumb_branches_bl", t)

    # 13) PIP-01 live differential test: place right before RODATA_ADDR (0x02002000) so PC-relative
    #     offsets reach RODATA_ADDR (0x2000), DATA_ADDR (0x2100), and BSS_ADDR (0x2200) directly!
    assert BASE + len(p.buf) <= RODATA_ADDR - 0x80
    p.buf += bytes((RODATA_ADDR - 0x40) - (BASE + len(p.buf)))

    # 13a) ARM PIP-01 at 0x02001FC0:
    #   0x1FC0: str r0, [r1]          ; r1 = DATA_ADDR, mutates .data at runtime!
    #   0x1FC4: str r2, [r3]          ; r3 = BSS_ADDR, mutates .bss at runtime!
    #   0x1FC8: ldr r4, [pc, #0x30]   ; pc=0x1FD0 -> 0x2000 (RODATA_ADDR -> folded)
    #   0x1FCC: ldr r5, [pc, #0x12C]  ; pc=0x1FD4 -> 0x2100 (DATA_ADDR -> live RAM!)
    #   0x1FD0: ldr r6, [pc, #0x228]  ; pc=0x1FD8 -> 0x2200 (BSS_ADDR -> live RAM!)
    #   0x1FD4: bx lr
    p.add_arm("arm_pip01_mutable_pc_rel", [
        arm_ldr_str_imm(0, 0, 0, 1, 0),
        arm_ldr_str_imm(0, 0, 2, 3, 0),
        arm_ldr_str_imm(1, 0, 4, 15, RODATA_ADDR - (0x02001FC8 + 8)),
        arm_ldr_str_imm(1, 0, 5, 15, DATA_ADDR - (0x02001FCC + 8)),
        arm_ldr_str_imm(1, 0, 6, 15, BSS_ADDR - (0x02001FD0 + 8)),
        arm_bx(14),
    ])

    # 13b) Thumb PIP-01 at 0x02001FE0:
    #   0x1FE0: str r0, [r1, #0]      ; r1 = DATA_ADDR
    #   0x1FE2: str r2, [r3, #0]      ; r3 = BSS_ADDR
    #   0x1FE4: ldr r4, [pc, #0x18]   ; (0x1FE8 & ~3) + 0x18 = 0x2000 (RODATA_ADDR)
    #   0x1FE6: ldr r5, [pc, #0x118]  ; (0x1FEA & ~3) + 0x118 = 0x2100 (DATA_ADDR)
    #   0x1FE8: ldr r6, [pc, #0x214]  ; (0x1FEC & ~3) + 0x214 = 0x2200 (BSS_ADDR)
    #   0x1FEA: bx lr
    p.buf += bytes((RODATA_ADDR - 0x20) - (BASE + len(p.buf)))
    p.add_thumb("thumb_pip01_mutable_pc_rel", [
        th_ldst_imm(0, 0, 0, 1, 0),
        th_ldst_imm(0, 0, 2, 3, 0),
        th_ldr_pc(4, (RODATA_ADDR - 0x02001FE8) // 4),
        th_ldr_pc(5, (DATA_ADDR - 0x02001FE8) // 4),
        th_ldr_pc(6, (BSS_ADDR - 0x02001FEC) // 4),
        th_bx(14),
    ])

    # Pad up to RODATA_ADDR, DATA_ADDR, BSS_ADDR + initial static words:
    p.buf += bytes(RODATA_ADDR - (BASE + len(p.buf)))
    p.buf += struct.pack("<I", 0xC0DEC0DE)                     # RODATA_ADDR
    p.buf += bytes(DATA_ADDR - (BASE + len(p.buf)))
    p.buf += struct.pack("<I", 0x11112222)                     # DATA_ADDR (initial static bytes)
    p.buf += bytes(BSS_ADDR - (BASE + len(p.buf)))
    p.buf += struct.pack("<I", 0x33334444)                     # BSS_ADDR (nonzero in bin to catch folding!)
    p.buf += bytes(0xFC)                                       # end of bss section at 0x02002300

    return bytes(p.buf), p.addrs, p.funcs


def _driver_cpp(addrs: dict[str, int]) -> str:
    return f"""// Differential test driver: ntr-recomp generated C++ vs runtime/src/interp.cpp & Thumb-1 reference.
#include <ntr/registry.h>
#include "cpu_state.h"
#include "runtime.h"

#include <bit>
#include <cstdio>
#include <cstring>
#include <vector>

namespace ntr {{

uint8_t* g_read_pages[1u << 20];
uint8_t* g_write_pages[1u << 20];

static constexpr uint32_t kRamBase = 0x02000000u;
static constexpr uint32_t kRamSize = 0x00100000u;  // 1 MiB covering code, data, scratch, stack
static std::vector<uint8_t> g_ram(kRamSize);
static int g_polls = 0;

uint32_t slow_read32(uint32_t) {{ return 0; }}
uint16_t slow_read16(uint32_t) {{ return 0; }}
uint8_t slow_read8(uint32_t) {{ return 0; }}
void slow_write32(uint32_t, uint32_t) {{}}
void slow_write16(uint32_t, uint16_t) {{}}
void slow_write8(uint32_t, uint8_t) {{}}
void swi(Cpu&, uint32_t) {{}}
void poll(Cpu& c) {{
    g_polls++;
    c.budget = 64;
}}
void log_printf(const char*, ...) {{}}
void session_event(const char*, ...) {{}}
void session_end(const char*) {{}}
void discord_overlay_loaded() {{}}

}}  // namespace ntr

namespace {{

using namespace ntr;

constexpr uint32_t kStopLr = {STOP_LR:#010x}u;
constexpr uint32_t kScratch = {SCRATCH_ADDR:#010x}u;
constexpr uint32_t kStack = {STACK_TOP:#010x}u;
constexpr uint32_t kDataAddr = {DATA_ADDR:#010x}u;
constexpr uint32_t kBssAddr = {BSS_ADDR:#010x}u;
constexpr uint32_t kExcTarget = {addrs['arm_exc_target']:#010x}u;

std::vector<uint8_t> g_code_image;
int g_failures = 0;
int g_arm_runs = 0;
int g_thumb_runs = 0;

void map_ram() {{
    std::memset(g_read_pages, 0, sizeof g_read_pages);
    std::memset(g_write_pages, 0, sizeof g_write_pages);
    for (uint32_t page = 0; page < kRamSize / 4096u; page++) {{
        uint8_t* p = g_ram.data() + page * 4096u;
        g_read_pages[(kRamBase >> 12) + page] = p;
        g_write_pages[(kRamBase >> 12) + page] = p;
    }}
}}

void reset_machine(const std::vector<uint8_t>& init_ram, const Cpu& init_cpu) {{
    g_cpu_shadow = CpuShadow{{}};
    g_cpu_shadow.cpu = init_cpu;
    // Pre-populate System bank r14 = kStopLr so returning from IRQ->SYS restores kStopLr.
    g_cpu_shadow.banks[0x1F].r13 = kStack;
    g_cpu_shadow.banks[0x1F].r14 = kStopLr;
    g_ram = init_ram;
    g_polls = 0;
}}

// Independent Thumb-1 reference interpreter (delegates BLX-to-ARM to runtime/src/interp.cpp).
class ThumbRefInterpreter {{
public:
    explicit ThumbRefInterpreter(Cpu& c) : c_(c) {{}}

    void run(uint32_t entry) {{
        const uint32_t stop = c_.r[14] & ~1u;
        uint32_t pc = entry & ~1u;
        while (pc != stop) {{
            const uint16_t op = rd16(pc);
            const uint32_t pc4 = pc + 4;
            uint32_t next_pc = pc + 2;
            const uint32_t lo0 = op & 7u, lo3 = (op >> 3) & 7u, r8 = (op >> 8) & 7u;

            switch (op >> 13) {{
                case 0: {{
                    const uint32_t sub = (op >> 11) & 3u;
                    if (sub != 3u) {{
                        const uint32_t imm = (op >> 6) & 31u;
                        const uint32_t v = c_.r[lo3];
                        uint32_t res = 0;
                        if (sub == 0u) {{
                            res = v << imm;
                            if (imm) c_.c = (v >> (32u - imm)) & 1u;
                        }} else if (sub == 1u) {{
                            res = imm ? (v >> imm) : 0u;
                            c_.c = imm ? ((v >> (imm - 1u)) & 1u) : (v >> 31);
                        }} else {{
                            res = uint32_t(int32_t(v) >> (imm ? imm : 31u));
                            c_.c = imm ? ((v >> (imm - 1u)) & 1u) : (v >> 31);
                        }}
                        c_.r[lo0] = res;
                        set_nz(c_, res);
                    }} else {{
                        const uint32_t rhs = (op & (1u << 10)) ? ((op >> 6) & 7u) : c_.r[(op >> 6) & 7u];
                        c_.r[lo0] = (op & (1u << 9)) ? sub_flags(c_, c_.r[lo3], rhs) : add_flags(c_, c_.r[lo3], rhs);
                    }}
                    break;
                }}
                case 1: {{
                    const uint32_t imm = op & 0xFFu;
                    switch ((op >> 11) & 3u) {{
                        case 0: c_.r[r8] = imm; set_nz(c_, imm); break;
                        case 1: sub_flags(c_, c_.r[r8], imm); break;
                        case 2: c_.r[r8] = add_flags(c_, c_.r[r8], imm); break;
                        default: c_.r[r8] = sub_flags(c_, c_.r[r8], imm); break;
                    }}
                    break;
                }}
                case 2: {{
                    if (op < 0x4400u) {{
                        const uint32_t alu = (op >> 6) & 0xFu;
                        const uint32_t a = c_.r[lo0], b = c_.r[lo3];
                        switch (alu) {{
                            case 0: c_.r[lo0] = a & b; set_nz(c_, c_.r[lo0]); break;
                            case 1: c_.r[lo0] = a ^ b; set_nz(c_, c_.r[lo0]); break;
                            case 2: c_.r[lo0] = lsl_reg_c(c_, a, b); set_nz(c_, c_.r[lo0]); break;
                            case 3: c_.r[lo0] = lsr_reg_c(c_, a, b); set_nz(c_, c_.r[lo0]); break;
                            case 4: c_.r[lo0] = asr_reg_c(c_, a, b); set_nz(c_, c_.r[lo0]); break;
                            case 5: c_.r[lo0] = add_flags(c_, a, b, c_.c); break;
                            case 6: c_.r[lo0] = sub_flags(c_, a, b, c_.c); break;
                            case 7: c_.r[lo0] = ror_reg_c(c_, a, b); set_nz(c_, c_.r[lo0]); break;
                            case 8: set_nz(c_, a & b); break;
                            case 9: c_.r[lo0] = sub_flags(c_, 0u, b); break;
                            case 10: sub_flags(c_, a, b); break;
                            case 11: add_flags(c_, a, b); break;
                            case 12: c_.r[lo0] = a | b; set_nz(c_, c_.r[lo0]); break;
                            case 13: c_.r[lo0] = a * b; set_nz(c_, c_.r[lo0]); break;
                            case 14: c_.r[lo0] = a & ~b; set_nz(c_, c_.r[lo0]); break;
                            default: c_.r[lo0] = ~b; set_nz(c_, c_.r[lo0]); break;
                        }}
                    }} else if (op < 0x4800u) {{
                        const uint32_t hd = lo0 | (((op >> 7) & 1u) << 3);
                        const uint32_t hm = (op >> 3) & 0xFu;
                        const uint32_t vm = hm == 15u ? pc4 : c_.r[hm];
                        switch ((op >> 8) & 3u) {{
                            case 0: c_.r[hd] = (hd == 15u ? pc4 : c_.r[hd]) + vm; break;
                            case 1: sub_flags(c_, hd == 15u ? pc4 : c_.r[hd], vm); break;
                            case 2: c_.r[hd] = vm; break;
                            default:
                                if (op & (1u << 7)) c_.r[14] = (pc + 2u) | 1u;
                                next_pc = vm & ~1u;
                                break;
                        }}
                    }} else if (op < 0x5000u) {{
                        c_.r[r8] = rd32((pc4 & ~3u) + (op & 0xFFu) * 4u);
                    }} else {{
                        const uint32_t addr = c_.r[lo3] + c_.r[(op >> 6) & 7u];
                        switch ((op >> 9) & 7u) {{
                            case 0: wr32(addr, c_.r[lo0]); break;
                            case 1: wr16(addr, uint16_t(c_.r[lo0])); break;
                            case 2: wr8(addr, uint8_t(c_.r[lo0])); break;
                            case 3: c_.r[lo0] = uint32_t(int32_t(int8_t(rd8(addr)))); break;
                            case 4: c_.r[lo0] = ldr32(addr); break;
                            case 5: c_.r[lo0] = rd16(addr); break;
                            case 6: c_.r[lo0] = rd8(addr); break;
                            default: c_.r[lo0] = uint32_t(int32_t(int16_t(rd16(addr)))); break;
                        }}
                    }}
                    break;
                }}
                case 3: {{
                    const bool byte = (op & (1u << 12)) != 0;
                    const uint32_t addr = c_.r[lo3] + (((op >> 6) & 31u) * (byte ? 1u : 4u));
                    if (op & (1u << 11)) c_.r[lo0] = byte ? rd8(addr) : ldr32(addr);
                    else if (byte) wr8(addr, uint8_t(c_.r[lo0]));
                    else wr32(addr, c_.r[lo0]);
                    break;
                }}
                case 4: {{
                    if (!(op & (1u << 12))) {{
                        const uint32_t addr = c_.r[lo3] + (((op >> 6) & 31u) * 2u);
                        if (op & (1u << 11)) c_.r[lo0] = rd16(addr);
                        else wr16(addr, uint16_t(c_.r[lo0]));
                    }} else {{
                        const uint32_t addr = c_.r[13] + (op & 0xFFu) * 4u;
                        if (op & (1u << 11)) c_.r[r8] = ldr32(addr);
                        else wr32(addr, c_.r[r8]);
                    }}
                    break;
                }}
                case 5: {{
                    if (!(op & (1u << 12))) {{
                        const uint32_t base = (op & (1u << 11)) ? c_.r[13] : (pc4 & ~3u);
                        c_.r[r8] = base + (op & 0xFFu) * 4u;
                    }} else if ((op & 0xFF00u) == 0xB000u) {{
                        const uint32_t imm = (op & 0x7Fu) * 4u;
                        c_.r[13] = (op & 0x80u) ? (c_.r[13] - imm) : (c_.r[13] + imm);
                    }} else if ((op & 0xF600u) == 0xB400u) {{
                        const bool pop = (op & (1u << 11)) != 0;
                        const bool extra = (op & (1u << 8)) != 0;
                        uint16_t list = op & 0xFFu;
                        if (!pop) {{
                            if (extra) list |= 1u << 14;
                            uint32_t a = c_.r[13] - 4u * uint32_t(std::popcount(list));
                            c_.r[13] = a;
                            for (uint32_t k = 0; k < 15; k++) {{
                                if (list & (1u << k)) {{ wr32(a, c_.r[k]); a += 4; }}
                            }}
                        }} else {{
                            uint32_t a = c_.r[13];
                            for (uint32_t k = 0; k < 8; k++) {{
                                if (list & (1u << k)) {{ c_.r[k] = rd32(a); a += 4; }}
                            }}
                            if (extra) {{ next_pc = rd32(a) & ~1u; a += 4; }}
                            c_.r[13] = a;
                        }}
                    }}
                    break;
                }}
                case 6: {{
                    if (!(op & (1u << 12))) {{
                        const uint16_t list = op & 0xFFu;
                        uint32_t a = c_.r[r8];
                        if (op & (1u << 11)) {{
                            c_.r[r8] = a + 4u * uint32_t(std::popcount(list));
                            for (uint32_t k = 0; k < 8; k++) {{
                                if (list & (1u << k)) {{ c_.r[k] = rd32(a); a += 4; }}
                            }}
                        }} else {{
                            for (uint32_t k = 0; k < 8; k++) {{
                                if (list & (1u << k)) {{ wr32(a, c_.r[k]); a += 4; }}
                            }}
                            c_.r[r8] = a;
                        }}
                    }} else {{
                        const uint32_t cond = (op >> 8) & 0xFu;
                        bool holds = false;
                        switch (cond >> 1) {{
                            case 0: holds = c_.z; break;
                            case 1: holds = c_.c; break;
                            case 2: holds = c_.n; break;
                            case 3: holds = c_.v; break;
                            case 4: holds = c_.c && !c_.z; break;
                            case 5: holds = c_.n == c_.v; break;
                            case 6: holds = !c_.z && c_.n == c_.v; break;
                            default: holds = true; break;
                        }}
                        if (cond & 1u) holds = !holds;
                        if (holds) next_pc = pc4 + uint32_t(int32_t(int8_t(op & 0xFFu)) * 2);
                    }}
                    break;
                }}
                default: {{
                    if ((op & 0xF800u) == 0xE000u) {{
                        const int32_t off = (int32_t(op & 0x7FFu) << 21) >> 20;
                        next_pc = pc4 + uint32_t(off);
                    }} else if ((op & 0xF800u) == 0xF000u) {{
                        const uint16_t next = rd16(pc + 2u);
                        const int32_t hi = (int32_t(op & 0x7FFu) << 21) >> 9;
                        uint32_t target = pc4 + uint32_t(hi) + (next & 0x7FFu) * 2u;
                        c_.r[14] = (pc + 4u) | 1u;
                        if ((next & 0xF800u) == 0xE800u) {{
                            // BLX to ARM: invoke real runtime/src/interp.cpp!
                            interpret_arm(c_, target & ~3u);
                            next_pc = pc + 4u;
                        }} else {{
                            next_pc = target & ~1u;
                        }}
                    }}
                    break;
                }}
            }}
            if (next_pc != stop && next_pc <= pc && --c_.budget < 0) poll(c_);
            pc = next_pc;
        }}
    }}

private:
    Cpu& c_;
}};

void compare_run(const char* name, int vec, uint32_t entry, bool thumb,
                 const Cpu& init_cpu, const std::vector<uint8_t>& init_ram) {{
    reset_machine(init_ram, init_cpu);
    call_address(g_cpu_shadow.cpu, entry | (thumb ? 1u : 0u));
    const Cpu recomp_cpu = g_cpu_shadow.cpu;
    const uint32_t recomp_cpsr = cpsr_read(recomp_cpu);
    const std::vector<uint8_t> recomp_ram = g_ram;
    const int recomp_polls = g_polls;

    reset_machine(init_ram, init_cpu);
    if (thumb) {{
        ThumbRefInterpreter(g_cpu_shadow.cpu).run(entry);
        g_thumb_runs++;
    }} else {{
        interpret_arm(g_cpu_shadow.cpu, entry);
        g_arm_runs++;
    }}
    const Cpu interp_cpu = g_cpu_shadow.cpu;
    const uint32_t interp_cpsr = cpsr_read(interp_cpu);
    const std::vector<uint8_t>& interp_ram = g_ram;
    const int interp_polls = g_polls;

    bool ok = true;
    for (int r = 0; r < 15; r++) {{
        if (recomp_cpu.r[r] != interp_cpu.r[r]) {{
            std::printf("DIFF %s[%d] r%d: recomp=%08X interp=%08X\\n",
                        name, vec, r, recomp_cpu.r[r], interp_cpu.r[r]);
            ok = false;
        }}
    }}
    if (recomp_cpsr != interp_cpsr) {{
        std::printf("DIFF %s[%d] CPSR: recomp=%08X interp=%08X\\n", name, vec, recomp_cpsr, interp_cpsr);
        ok = false;
    }}
    if (recomp_cpu.spsr != interp_cpu.spsr) {{
        std::printf("DIFF %s[%d] SPSR: recomp=%08X interp=%08X\\n", name, vec, recomp_cpu.spsr, interp_cpu.spsr);
        ok = false;
    }}
    if (recomp_polls != interp_polls) {{
        std::printf("DIFF %s[%d] polls: recomp=%d interp=%d\\n", name, vec, recomp_polls, interp_polls);
        ok = false;
    }}
    for (uint32_t off = 0; off < kRamSize; off += 4u) {{
        uint32_t rw = 0, iw = 0;
        std::memcpy(&rw, recomp_ram.data() + off, 4);
        std::memcpy(&iw, interp_ram.data() + off, 4);
        if (rw != iw) {{
            std::printf("DIFF %s[%d] RAM[%08X]: recomp=%08X interp=%08X\\n",
                        name, vec, kRamBase + off, rw, iw);
            ok = false;
            break;
        }}
    }}
    if (!ok) g_failures++;
}}

Cpu make_cpu(uint32_t r0, uint32_t r1, uint32_t r2, uint32_t r3, uint32_t flags_nibble = 0, uint32_t mode = 0x1Fu) {{
    Cpu c{{}};
    c.r[0] = r0;
    c.r[1] = r1;
    c.r[2] = r2;
    c.r[3] = r3;
    c.r[4] = 0x11223344u;
    c.r[5] = 0x55667788u;
    c.r[6] = 0x99AABBCCu;
    c.r[7] = 0xDDEEFF00u;
    c.r[8] = 0x01020304u;
    c.r[9] = 0xF0E0D0C0u;
    c.r[10] = kScratch;
    c.r[11] = 0x00FF00FFu;
    c.r[12] = 0xCAFEBABEu;
    c.r[13] = kStack;
    c.r[14] = kStopLr;
    c.n = (flags_nibble >> 3) & 1u;
    c.z = (flags_nibble >> 2) & 1u;
    c.c = (flags_nibble >> 1) & 1u;
    c.v = flags_nibble & 1u;
    c.mode = mode;
    c.budget = 4;  // intentionally low so loops trigger poll()
    return c;
}}

}}  // namespace

int main(int argc, char** argv) {{
    if (argc != 2) return 2;
    std::FILE* f = std::fopen(argv[1], "rb");
    if (!f) return 2;
    std::fseek(f, 0, SEEK_END);
    const long sz = std::ftell(f);
    std::fseek(f, 0, SEEK_SET);
    g_code_image.resize(size_t(sz));
    if (std::fread(g_code_image.data(), 1, g_code_image.size(), f) != g_code_image.size()) return 2;
    std::fclose(f);

    map_ram();
    std::vector<uint8_t> base_ram(kRamSize, 0);
    std::memcpy(base_ram.data(), g_code_image.data(), g_code_image.size());
    // Seed scratch area with deterministic non-zero pattern for load/store tests.
    for (uint32_t i = 0; i < 0x400u; i += 4u) {{
        const uint32_t pat = 0xA5000000u ^ (i * 0x01010101u);
        std::memcpy(base_ram.data() + (kScratch - kRamBase) + i, &pat, 4);
    }}

    struct Vec {{ uint32_t r0, r1, r2, r3, flags; }};
    const Vec vectors[] = {{
        {{0x00000000u, 0x00000000u, 0x00000000u, 0x00000000u, 0x0u}},
        {{0x7FFFFFFFu, 0x00000001u, 0x80000000u, 0xFFFFFFFFu, 0xFu}},
        {{0x80000000u, 0x00000001u, 0x12345678u, 0x87654321u, 0x5u}},
        {{0xDEADBEEFu, 0xCAFEBABEu, 0x00FF8001u, 0x8000FFFFu, 0xAu}},
        {{0x00018000u, 0xFFFF8000u, 0x7FFF7FFFu, 0x80008000u, 0x2u}},
        {{0x13579BDFu, 0x2468ACE0u, 0x0F0F0F0Fu, 0xF0F0F0F0u, 0x8u}},
    }};

    for (int i = 0; i < int(sizeof(vectors) / sizeof(vectors[0])); i++) {{
        const Vec& v = vectors[i];
        compare_run("arm_alu_flags", i, {addrs['arm_alu_flags']:#010x}u, false,
                    make_cpu(v.r0, v.r1, v.r2, v.r3, v.flags), base_ram);
        compare_run("arm_shifts", i, {addrs['arm_shifts']:#010x}u, false,
                    make_cpu(v.r0, v.r1, v.r2, v.r3, v.flags), base_ram);
        compare_run("arm_clz_sat_dsp", i, {addrs['arm_clz_sat_dsp']:#010x}u, false,
                    make_cpu(v.r0, v.r1, v.r2, v.r3, v.flags), base_ram);
        compare_run("arm_multiplies", i, {addrs['arm_multiplies']:#010x}u, false,
                    make_cpu(v.r0, v.r1, v.r2, v.r3, v.flags), base_ram);
        compare_run("arm_loads_stores", i, {addrs['arm_loads_stores']:#010x}u, false,
                    make_cpu(v.r0, v.r1, v.r2, v.r3, v.flags), base_ram);
        compare_run("arm_ldm_stm", i, {addrs['arm_ldm_stm']:#010x}u, false,
                    make_cpu(v.r0, v.r1, v.r2, v.r3, v.flags), base_ram);
        compare_run("arm_branches_loops_bl", i, {addrs['arm_branches_loops_bl']:#010x}u, false,
                    make_cpu(v.r0, v.r1, v.r2, v.r3, v.flags), base_ram);
        compare_run("thumb_alu_shifts", i, {addrs['thumb_alu_shifts']:#010x}u, true,
                    make_cpu(v.r0, v.r1, v.r2, v.r3, v.flags), base_ram);
        compare_run("thumb_mem_stack", i, {addrs['thumb_mem_stack']:#010x}u, true,
                    make_cpu(v.r0, v.r1, v.r2, kScratch, v.flags), base_ram);
        compare_run("thumb_branches_bl", i, {addrs['thumb_branches_bl']:#010x}u, true,
                    make_cpu(v.r0, v.r1, v.r2, v.r3, v.flags), base_ram);
    }}

    // Trivial routines (checks -Werror unused-parameter hygiene).
    compare_run("arm_trivial_ret", 0, {addrs['arm_trivial_ret']:#010x}u, false, make_cpu(1, 2, 3, 4), base_ram);
    compare_run("thumb_trivial_ret", 0, {addrs['thumb_trivial_ret']:#010x}u, true, make_cpu(1, 2, 3, 4), base_ram);

    // Switch tables across all valid cases + out-of-range default cases.
    for (uint32_t idx = 0; idx <= 5; idx++) {{
        compare_run("arm_switch_addls", int(idx), {addrs['arm_switch_addls']:#010x}u, false,
                    make_cpu(idx, 0, 0, 0, 0), base_ram);
        compare_run("arm_switch_ldrlo", int(idx), {addrs['arm_switch_ldrlo']:#010x}u, false,
                    make_cpu(idx, 0, 0, 0, 0), base_ram);
        compare_run("arm_switch_bhs_ldr", int(idx), {addrs['arm_switch_bhs_ldr']:#010x}u, false,
                    make_cpu(idx, 0, 0, 0, 0), base_ram);
        compare_run("arm_switch_bge_ldr", int(idx), {addrs['arm_switch_bge_ldr']:#010x}u, false,
                    make_cpu(idx, 0, 0, 0, 0), base_ram);
    }}
    compare_run("arm_switch_bge_ldr_neg", 0, {addrs['arm_switch_bge_ldr']:#010x}u, false,
                make_cpu(0xFFFFFFFFu, 0, 0, 0, 0), base_ram);
    for (uint32_t idx = 0; idx <= 4; idx++) {{
        compare_run("arm_duff_msr", int(idx), {addrs['arm_duff_msr']:#010x}u, false,
                    make_cpu(idx, 100u, 0, 0, 0xFu), base_ram);
    }}

    // Exception returns (ARM-03 / ARM-09): IRQ -> System mode restoring flags, banks, and dispatching.
    {{
        Cpu c = make_cpu(0x10u, 0x20u, 0x30u, 0xA000001Fu, 0x5u, 0x12u);
        compare_run("arm_exc_movs_lr", 0, {addrs['arm_exc_movs_lr']:#010x}u, false, c, base_ram);

        c = make_cpu(0x10u, 0x20u, 0x30u, 0x6000001Fu, 0x9u, 0x12u);
        c.r[4] = kExcTarget;
        compare_run("arm_exc_movs_r4", 0, {addrs['arm_exc_movs_r4']:#010x}u, false, c, base_ram);
        if (g_cpu_shadow.cpu.r[0] != 0x43u) {{
            std::printf("FAIL arm_exc_movs_r4 did not execute target (r0=%08X)\\n", g_cpu_shadow.cpu.r[0]);
            g_failures++;
        }}

        std::vector<uint8_t> exc_ram = base_ram;
        const uint32_t frame[3] = {{0x44440001u, 0x000000FFu, kExcTarget}};
        std::memcpy(exc_ram.data() + (kScratch - kRamBase), frame, sizeof frame);
        c = make_cpu(0x10u, 0u, 0u, 0x9000001Fu, 0x6u, 0x12u);
        compare_run("arm_exc_ldm_target", 0, {addrs['arm_exc_ldm_target']:#010x}u, false, c, exc_ram);
        if (g_cpu_shadow.cpu.r[0] != 0x43u || g_cpu_shadow.cpu.r[1] != 0x444400FEu) {{
            std::printf("FAIL arm_exc_ldm_target did not execute target\\n");
            g_failures++;
        }}
    }}

    // PIP-01: runtime mutation of .data/.bss followed by PC-relative LDR (ARM and Thumb).
    {{
        Cpu c = make_cpu(0xFACEB00Cu, kDataAddr, 0x98765432u, kBssAddr, 0);
        compare_run("arm_pip01_mutable_pc_rel", 0, {addrs['arm_pip01_mutable_pc_rel']:#010x}u, false, c, base_ram);
        if (g_cpu_shadow.cpu.r[4] != 0xC0DEC0DEu || g_cpu_shadow.cpu.r[5] != 0xFACEB00Cu ||
            g_cpu_shadow.cpu.r[6] != 0x98765432u) {{
            std::printf("FAIL arm_pip01 live data/bss mismatch\\n");
            g_failures++;
        }}
        compare_run("thumb_pip01_mutable_pc_rel", 0, {addrs['thumb_pip01_mutable_pc_rel']:#010x}u, true, c, base_ram);
        if (g_cpu_shadow.cpu.r[4] != 0xC0DEC0DEu || g_cpu_shadow.cpu.r[5] != 0xFACEB00Cu ||
            g_cpu_shadow.cpu.r[6] != 0x98765432u) {{
            std::printf("FAIL thumb_pip01 live data/bss mismatch\\n");
            g_failures++;
        }}
    }}

    if (g_failures) {{
        std::printf("FAILED: %d differential mismatch(es)\\n", g_failures);
        return 1;
    }}
    std::printf("diff ok: %d ARM runs (vs runtime/src/interp.cpp), %d Thumb runs (vs Thumb-1 ref), 0 mismatches\\n",
                g_arm_runs, g_thumb_runs);
    return 0;
}}
"""


def _compiler() -> str | None:
    for name in (os.environ.get("CXX"), "g++", "c++", "clang++"):
        if name and shutil.which(name):
            return shutil.which(name)
    return None


class RecompDifferentialTest(unittest.TestCase):
    def test_recompiled_matches_interpreter_armv5te_and_thumb(self):
        self._compare()

    def test_recompiled_c_matches_interpreter_armv5te_and_thumb(self):
        """The same in C (ntr-recomp --emit-c)."""
        if not c_compiler():
            self.skipTest("no C compiler")
        self._compare("--emit-c")

    def _compare(self, *options: str):
        recomp = find_recompiler()
        if not recomp or not recomp.exists():
            self.skipTest("ntr-recomp is not built")
        cxx = _compiler()
        if not cxx:
            self.skipTest("no C++ compiler")

        code_bytes, addrs, funcs = _build_program()
        with tempfile.TemporaryDirectory() as tmp:
            work = Path(tmp)
            code_bin = work / "code.bin"
            code_bin.write_bytes(code_bytes)

            manifest_lines = [
                f"module\tmain\t{BASE:#010x}\t{code_bin}",
                f"section\t{BASE:#010x}\t{RODATA_ADDR:#010x}\tcode",
                f"section\t{RODATA_ADDR:#010x}\t{DATA_ADDR:#010x}\trodata",
                f"section\t{DATA_ADDR:#010x}\t{BSS_ADDR:#010x}\tdata",
                f"section\t{BSS_ADDR:#010x}\t{BSS_ADDR + 0x100:#010x}\tbss",
            ]
            for addr, size, mode, name in funcs:
                manifest_lines.append(f"func\t{addr:#010x}\t{size:#x}\t{mode}\t{name}")
            manifest = work / "manifest.tsv"
            manifest.write_text("\n".join(manifest_lines) + "\n")

            gen = work / "gen"
            recomp_proc = subprocess.run([str(recomp), *options, str(manifest), str(gen)],
                                         capture_output=True, text=True)
            self.assertEqual(recomp_proc.returncode, 0, recomp_proc.stderr)
            self.assertIn("unhandled 0\n", (gen / "stats.txt").read_text())

            driver = work / "diff_driver.cpp"
            driver.write_text(_driver_cpp(addrs))

            exe = work / ("diff_runner.exe" if os.name == "nt" else "diff_runner")
            src = ROOT / "runtime" / "src"
            gen_inputs = generated_inputs(gen, work, "-O2", "-Wall", "-Wextra", "-Werror")
            cmd = [
                cxx, "-std=c++20", "-O2", "-Wall", "-Wextra", "-Werror",
                f"-I{ROOT / 'runtime' / 'include'}",
                f"-I{src}",
                f"-I{gen}",
                *gen_inputs,
                str(src / "cpu.cpp"),
                str(src / "interp.cpp"),
                str(src / "dispatch.cpp"),
                str(driver),
                "-o", str(exe),
            ]
            build = subprocess.run(cmd, capture_output=True, text=True)
            self.assertEqual(build.returncode, 0, f"compile failed:\n{build.stderr}")

            run = subprocess.run([str(exe), str(code_bin)], capture_output=True, text=True, timeout=60)
            self.assertEqual(run.returncode, 0, f"differential test failed:\n{run.stdout}\n{run.stderr}")
            self.assertIn("diff ok:", run.stdout)
            self.assertIn("0 mismatches", run.stdout)


if __name__ == "__main__":
    unittest.main()
