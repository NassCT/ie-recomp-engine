// One representation for ARM and Thumb instructions.
//
// Thumb instructions are decoded into the ARM operation they stand for (a Thumb "lsl r0,
// r1, #2" is a flag-setting MOV with a shifted operand), so a single emitter handles both
// instruction sets. The few Thumb forms with no ARM twin (hi-register writes to pc, pop of
// pc, literal loads) have their own kinds.
//
// Register reads carry the value pc has when it is read (`pcv`): 8 or 12 bytes ahead in
// ARM, 4 in Thumb. A pcv of 0 means the register file is read as is, which is what the
// translation has always done for the operands where pc is unpredictable anyway.
#pragma once

#include <cstdint>
#include <string>

namespace xlat {

enum class Kind : uint8_t {
    Alu,          // data processing: alu op, s, rd, rn, operand
    Mul,          // MUL/MLA: rd = rm * rs (+ rn)
    MulLong,      // UMULL/UMLAL/SMULL/SMLAL: rdhi=rd, rdlo=rn
    SmlaXY,       // SMLA<x><y>
    SmulwY,       // SMULW<y>
    SmlawY,       // SMLAW<y>
    SmlalXY,      // SMLAL<x><y>
    SmulXY,       // SMUL<x><y>
    Clz,
    Sat,          // QADD, QSUB, QDADD, QDSUB (sat = 0..3)
    Load,         // single transfer, size 1/2/4/8, sign
    Store,
    LoadMulti,
    StoreMulti,
    Swap,
    Branch,       // B / BL / BLX imm: target, link, thumb target
    BranchReg,    // BX / BLX register
    ThumbPcWrite, // Thumb "add pc, rM" / "mov pc, rM"
    ThumbPop,     // Thumb "pop {..., pc}"
    Literal,      // rd = constant (literal pool, Thumb "add rd, pc, #imm")
    LoadAbs,      // Thumb literal outside the module: rd = rd32(address)
    Mrs,
    Msr,
    Swi,
    Mcr,
    Mrc,
    Pld,
    Undefined,
};

enum Alu : uint8_t { AND, EOR, SUB, RSB, ADD, ADC, SBC, RSC, TST, TEQ, CMP, CMN, ORR, MOV, BIC, MVN };

struct Reg {
    uint8_t n = 0;
    uint32_t pcv = 0;  // value of pc when n == 15 (0: read c.r[15])
};

// Second operand of data processing, and the offset of single transfers.
struct Operand {
    bool is_imm = true;
    uint32_t imm = 0;
    bool imm_rotated = false;  // rotation != 0: logical ops take the carry from bit 31
    Reg rm;
    uint8_t shift = 0;         // 0 LSL, 1 LSR, 2 ASR, 3 ROR
    bool by_reg = false;
    uint8_t amount = 0;        // shift by immediate (encoded value: 0 means 32 or RRX)
    Reg rs;
};

struct Insn {
    Kind kind = Kind::Undefined;
    uint32_t addr = 0;
    uint32_t raw = 0;          // ARM word, Thumb halfword, or Thumb BL/BLX pair (first | second << 16)
    uint8_t size = 4;          // instruction width in bytes (4 for ARM and Thumb BL/BLX, 2 for other Thumb)
    bool thumb = false;
    uint8_t cond = 14;         // 14: always

    // Alu and friends
    uint8_t op = 0;
    bool s = false;
    bool accumulate = false;   // MLA, UMLAL, SMLAL
    Reg rd, rn, rm, rs;
    Operand operand;

    // transfers
    uint8_t width = 4;         // 1, 2, 4, 8 (doubleword)
    bool sign = false;
    bool pre = true, up = true, writeback = false;
    bool rotate = false;       // word load through ldr32 (unaligned rotate)
    uint16_t list = 0;
    bool user = false;         // S bit of LDM/STM
    Reg data;                  // stored register (pc reads 12 ahead in ARM)

    // control
    uint32_t target = 0;
    bool link = false;
    bool to_thumb = false;
    uint32_t ret = 0;          // link value
    bool absolute = false;     // ThumbPcWrite: mov (true) or add (false)

    // misc
    uint32_t value = 0;        // Literal value, LoadAbs address, Swi number, Msr field mask
    bool spsr = false;
    uint8_t cp = 0, op1 = 0, crn = 0, crm = 0, op2 = 0;
    const char* why = "";      // Undefined
};

Insn decode_arm(uint32_t addr, uint32_t raw);
// `next` is the following halfword (second half of a contiguous 4-byte Thumb BL/BLX pair).
// When `has_next` is false (end of routine/module), a BL/BLX prefix decodes as Undefined.
Insn decode_thumb(uint32_t addr, uint16_t raw, uint16_t next, bool has_next = true);

}  // namespace xlat
