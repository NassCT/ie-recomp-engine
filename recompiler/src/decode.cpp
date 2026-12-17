#include "decode.h"

#include <bit>

namespace xlat {

namespace {

uint32_t bits(uint32_t v, int hi, int lo) { return (v >> lo) & ((1u << (hi - lo + 1)) - 1); }
bool bit(uint32_t v, int n) { return (v >> n) & 1; }
int32_t signed_field(uint32_t v, int width) { return int32_t(v << (32 - width)) >> (32 - width); }

Reg reg(uint32_t n, uint32_t pcv = 0) { return Reg{uint8_t(n), pcv}; }

Insn undefined(Insn i, const char* why) {
    i.kind = Kind::Undefined;
    i.why = why;
    return i;
}

Operand immediate(uint32_t v, bool rotated = false) {
    Operand o;
    o.is_imm = true;
    o.imm = v;
    o.imm_rotated = rotated;
    return o;
}

Operand plain(Reg r) {
    Operand o;
    o.is_imm = false;
    o.rm = r;
    return o;
}

// ---------------------------------------------------------------------------
// ARM

Operand arm_shifter(uint32_t addr, uint32_t raw) {
    if (bit(raw, 25)) {
        uint32_t rot = bits(raw, 11, 8) * 2;
        return immediate(std::rotr(bits(raw, 7, 0), int(rot)), rot != 0);
    }
    Operand o;
    o.is_imm = false;
    o.shift = uint8_t(bits(raw, 6, 5));
    if (bit(raw, 4)) {  // shift by register: pc reads 12 ahead
        o.by_reg = true;
        o.rm = reg(bits(raw, 3, 0), addr + 12);
        o.rs = reg(bits(raw, 11, 8), addr + 12);
    } else {
        o.amount = uint8_t(bits(raw, 11, 7));
        o.rm = reg(bits(raw, 3, 0), addr + 8);
    }
    return o;
}

Insn arm_misc_and_alu(Insn i, uint32_t addr, uint32_t raw) {
    uint32_t r16 = bits(raw, 19, 16), r12 = bits(raw, 15, 12), r8 = bits(raw, 11, 8), r0 = bits(raw, 3, 0);
    if ((raw & 0x0FFFFFF0) == 0x012FFF10 || (raw & 0x0FFFFFF0) == 0x012FFF30) {
        i.kind = Kind::BranchReg;
        i.rm = reg(r0, addr + 8);
        i.link = bit(raw, 5);
        i.ret = addr + 4;
        return i;
    }
    if ((raw & 0x0FFF0FF0) == 0x016F0F10) {
        i.kind = Kind::Clz;
        i.rd = reg(r12);
        i.rm = reg(r0);
        return i;
    }
    if ((raw & 0x0F900FF0) == 0x01000050) {
        i.kind = Kind::Sat;
        i.op = uint8_t(bits(raw, 22, 21));
        i.rd = reg(r12);
        i.rm = reg(r0);
        i.rn = reg(r16);
        return i;
    }
    if ((raw & 0x0F900090) == 0x01000080) {
        static constexpr Kind kDsp[4] = {Kind::SmlaXY, Kind::SmlawY, Kind::SmlalXY, Kind::SmulXY};
        i.kind = kDsp[bits(raw, 22, 21)];
        if (i.kind == Kind::SmlawY && bit(raw, 5)) i.kind = Kind::SmulwY;
        if ((i.kind == Kind::SmulwY || i.kind == Kind::SmulXY) && r12 != 0) return undefined(i, "arm dsp mul sbz");
        i.rd = reg(r16);
        i.rn = reg(r12);
        i.rs = reg(r8);
        i.rm = reg(r0);
        i.op = uint8_t(bit(raw, 5) | bit(raw, 6) << 1);  // bit 0: x (top of rm), bit 1: y (top of rs)
        return i;
    }
    if ((raw & 0x0FC000F0) == 0x00000090 || (raw & 0x0F8000F0) == 0x00800090) {
        i.kind = bit(raw, 23) ? Kind::MulLong : Kind::Mul;
        i.accumulate = bit(raw, 21);
        if (i.kind == Kind::Mul && !i.accumulate && r12 != 0) return undefined(i, "arm mul sbz");
        i.rd = reg(r16);
        i.rn = reg(r12);
        i.rs = reg(r8);
        i.rm = reg(r0);
        i.s = bit(raw, 20);
        i.sign = bit(raw, 22);
        return i;
    }
    if ((raw & 0x0FB00FF0) == 0x01000090) {
        i.kind = Kind::Swap;
        i.width = bit(raw, 22) ? 1 : 4;
        i.rn = reg(r16);
        i.rd = reg(r12);
        i.rm = reg(r0);
        return i;
    }
    if ((raw & 0x0E000090) == 0x00000090) {  // halfword, signed and doubleword transfers
        if (r12 == 15) return undefined(i, "arm halfword transfer with pc");
        uint32_t sh = bits(raw, 6, 5);
        bool load = bit(raw, 20);
        if (sh == 0) return undefined(i, "arm halfword transfer encoding");
        if (!bit(raw, 22) && r8 != 0) return undefined(i, "arm halfword transfer sbz");
        if (!bit(raw, 24) && bit(raw, 21)) return undefined(i, "arm halfword transfer post-index writeback");
        i.pre = bit(raw, 24);
        i.up = bit(raw, 23);
        i.writeback = bit(raw, 21);
        i.rn = reg(r16, addr + 8);
        i.rd = reg(r12);
        i.data = reg(r12, addr + 12);
        i.operand = bit(raw, 22) ? immediate(r8 << 4 | r0) : plain(reg(r0, addr + 8));
        if (load) {
            i.kind = Kind::Load;
            i.width = sh == 1 ? 2 : sh == 2 ? 1 : 2;
            i.sign = sh != 1;
        } else {
            if (sh >= 2 && ((r12 & 1) || r12 >= 14)) return undefined(i, "arm doubleword transfer with odd/r14");
            i.kind = sh == 2 ? Kind::Load : Kind::Store;  // LDRD sits in the store space
            i.width = sh == 1 ? 2 : 8;
        }
        return i;
    }
    if ((raw & 0x0FBF0FFF) == 0x010F0000) {
        i.kind = Kind::Mrs;
        i.rd = reg(r12);
        i.spsr = bit(raw, 22);
        return i;
    }
    if ((raw & 0x0FB0FFF0) == 0x0120F000 || (raw & 0x0FB0F000) == 0x0320F000) {
        i.kind = Kind::Msr;
        i.spsr = bit(raw, 22);
        for (int f = 0; f < 4; f++) {
            if (bit(raw, 16 + f)) i.value |= 0xFFu << (8 * f);
        }
        i.operand = bit(raw, 25) ? immediate(std::rotr(bits(raw, 7, 0), int(bits(raw, 11, 8) * 2))) : plain(reg(r0));
        return i;
    }
    if ((raw & 0x0FF000F0) == 0x01200070) return undefined(i, "arm bkpt");
    uint32_t op = bits(raw, 24, 21);
    bool s = bit(raw, 20);
    if (!s && op >= TST && op <= CMN) return undefined(i, "arm misc undefined");
    if ((op == MOV || op == MVN) && r16 != 0) return undefined(i, "arm mov/mvn sbz");
    if (op >= TST && op <= CMN && r12 != 0) return undefined(i, "arm compare sbz");
    i.kind = Kind::Alu;
    i.op = uint8_t(op);
    i.s = s;
    i.rd = reg(r12);
    i.operand = arm_shifter(addr, raw);
    i.rn = reg(r16, (!bit(raw, 25) && bit(raw, 4)) ? addr + 12 : addr + 8);
    return i;
}

}  // namespace

Insn decode_arm(uint32_t addr, uint32_t raw) {
    Insn i;
    i.addr = addr;
    i.raw = raw;
    i.size = 4;
    i.cond = uint8_t(raw >> 28);
    if (i.cond == 0xF) {
        i.cond = 14;
        if ((raw & 0x0E000000) == 0x0A000000) {  // BLX immediate: always to Thumb
            i.kind = Kind::Branch;
            i.target = addr + 8 + uint32_t(signed_field(raw & 0xFFFFFF, 24) * 4) + (bit(raw, 24) ? 2 : 0);
            i.link = true;
            i.to_thumb = true;
            i.ret = addr + 4;
            return i;
        }
        if ((raw & 0x0D70F000) == 0x0550F000 && !(bit(raw, 25) && bit(raw, 4))) {
            i.kind = Kind::Pld;
            return i;
        }
        return undefined(i, "arm unconditional encoding");
    }
    uint32_t rn = bits(raw, 19, 16), rd = bits(raw, 15, 12);
    switch (bits(raw, 27, 25)) {
        case 0:
        case 1:
            return arm_misc_and_alu(i, addr, raw);
        case 2:
        case 3: {
            if (bit(raw, 25) && bit(raw, 4)) return undefined(i, "arm undefined (ldr/str reg shift)");
            bool load = bit(raw, 20), byte = bit(raw, 22);
            i.kind = load ? Kind::Load : Kind::Store;
            i.width = byte ? 1 : 4;
            i.rotate = load && !byte;
            i.pre = bit(raw, 24);
            i.up = bit(raw, 23);
            i.writeback = bit(raw, 21);
            i.rn = reg(rn, addr + 8);
            i.rd = reg(rd);
            i.data = reg(rd, addr + 12);
            if (bit(raw, 25)) {
                i.operand.is_imm = false;
                i.operand.rm = reg(bits(raw, 3, 0), addr + 8);
                i.operand.shift = uint8_t(bits(raw, 6, 5));
                i.operand.amount = uint8_t(bits(raw, 11, 7));
            } else {
                i.operand = immediate(bits(raw, 11, 0));
            }
            return i;
        }
        case 4: {
            i.list = uint16_t(raw);
            if (i.list == 0) return undefined(i, "arm ldm/stm with empty list");
            i.kind = bit(raw, 20) ? Kind::LoadMulti : Kind::StoreMulti;
            i.pre = bit(raw, 24);
            i.up = bit(raw, 23);
            i.user = bit(raw, 22);
            i.writeback = bit(raw, 21);
            i.rn = reg(rn);
            i.data = reg(15, addr + 12);  // value stored for pc
            return i;
        }
        case 5:
            i.kind = Kind::Branch;
            i.target = addr + 8 + uint32_t(signed_field(raw & 0xFFFFFF, 24) * 4);
            i.link = bit(raw, 24);
            i.ret = addr + 4;
            return i;
        case 6:
            return undefined(i, "arm coprocessor load/store");
        default:
            if (bit(raw, 24)) {
                i.kind = Kind::Swi;
                i.value = bits(raw, 23, 16);
                return i;
            }
            if (!bit(raw, 4)) return undefined(i, "arm cdp");
            i.cp = uint8_t(bits(raw, 11, 8));
            i.op1 = uint8_t(bits(raw, 23, 21));
            i.crn = uint8_t(rn);
            i.crm = uint8_t(bits(raw, 3, 0));
            i.op2 = uint8_t(bits(raw, 7, 5));
            if (bit(raw, 20)) {
                i.kind = Kind::Mrc;
                i.rd = reg(rd);
            } else {
                i.kind = Kind::Mcr;
                i.data = reg(rd, addr + 12);
            }
            return i;
    }
}

// ---------------------------------------------------------------------------
// Thumb

namespace {

Insn alu(Insn i, uint8_t op, bool s, uint32_t rd, Reg rn, Operand o) {
    i.kind = Kind::Alu;
    i.op = op;
    i.s = s;
    i.rd = reg(rd);
    i.rn = rn;
    i.operand = o;
    return i;
}

Insn transfer(Insn i, bool load, uint8_t width, bool sign, uint32_t rd, uint32_t base, Operand off) {
    i.kind = load ? Kind::Load : Kind::Store;
    i.width = width;
    i.sign = sign;
    i.rotate = load && width == 4;
    i.pre = true;
    i.up = true;
    i.rn = reg(base);
    i.rd = reg(rd);
    i.data = reg(rd);
    i.operand = off;
    return i;
}

}  // namespace

Insn decode_thumb(uint32_t addr, uint16_t raw, uint16_t next, bool has_next) {
    Insn i;
    i.addr = addr;
    i.raw = raw;
    i.size = 2;
    i.thumb = true;
    const uint32_t pc = addr + 4;
    const uint32_t lo0 = bits(raw, 2, 0), lo3 = bits(raw, 5, 3), r8 = bits(raw, 10, 8);

    switch (raw >> 13) {
        case 0: {
            if (bits(raw, 12, 11) != 3) {  // lsl/lsr/asr rd, rs, #imm
                Operand o = plain(reg(lo3));
                o.shift = uint8_t(bits(raw, 12, 11));
                o.amount = uint8_t(bits(raw, 10, 6));
                return alu(i, MOV, true, lo0, reg(0), o);
            }
            uint32_t field = bits(raw, 8, 6);  // add/sub rd, rs, rn|#imm3
            Operand o = bit(raw, 10) ? immediate(field) : plain(reg(field));
            return alu(i, bit(raw, 9) ? SUB : ADD, true, lo0, reg(lo3), o);
        }
        case 1: {  // mov/cmp/add/sub rd, #imm8
            static constexpr uint8_t kOps[4] = {MOV, CMP, ADD, SUB};
            return alu(i, kOps[bits(raw, 12, 11)], true, r8, reg(r8), immediate(bits(raw, 7, 0)));
        }
        case 2:
            if (raw < 0x4400) {  // register ALU operations
                Operand rs = plain(reg(lo3));
                uint32_t op = bits(raw, 9, 6);
                switch (op) {
                    case 2: case 3: case 4: case 7: {
                        static constexpr uint8_t kShift[8] = {0, 0, 0, 1, 2, 0, 0, 3};
                        Operand o = plain(reg(lo0));
                        o.by_reg = true;
                        o.shift = kShift[op];
                        o.rs = reg(lo3);
                        return alu(i, MOV, true, lo0, reg(0), o);
                    }
                    case 9:
                        return alu(i, RSB, true, lo0, reg(lo3), immediate(0));
                    case 13:
                        i.kind = Kind::Mul;
                        i.s = true;
                        i.rd = reg(lo0);
                        i.rm = reg(lo0);
                        i.rs = reg(lo3);
                        return i;
                    default: {
                        static constexpr uint8_t kOps[16] = {AND, EOR, 0, 0, 0, ADC, SBC, 0, TST, 0, CMP, CMN, ORR, 0, BIC, MVN};
                        return alu(i, kOps[op], true, lo0, reg(lo0), rs);
                    }
                }
            }
            if (raw < 0x4800) {  // hi registers, bx, blx
                uint32_t hd = lo0 | (bit(raw, 7) << 3), hm = bits(raw, 6, 3);
                Reg m = reg(hm, pc);
                switch (bits(raw, 9, 8)) {
                    case 0:
                    case 2:
                        if (hd == 15) {
                            i.kind = Kind::ThumbPcWrite;
                            i.absolute = bits(raw, 9, 8) == 2;
                            i.rm = m;
                            return i;
                        }
                        return bits(raw, 9, 8) == 0 ? alu(i, ADD, false, hd, reg(hd, pc), plain(m))
                                                    : alu(i, MOV, false, hd, reg(0), plain(m));
                    case 1:
                        return alu(i, CMP, true, 0, reg(hd, pc), plain(m));
                    default:
                        if (lo0 != 0) return undefined(i, "thumb bx/blx sbz");
                        if (bit(raw, 7) && hm == 15) return undefined(i, "thumb blx pc");
                        i.kind = Kind::BranchReg;
                        i.rm = hm == 15 ? reg(15, pc & ~3u) : m;
                        i.link = bit(raw, 7);
                        i.ret = (addr + 2) | 1;
                        return i;
                }
            }
            if (raw < 0x5000) {  // ldr rd, [pc, #imm]
                i.kind = Kind::LoadAbs;
                i.rd = reg(r8);
                i.value = (pc & ~3u) + bits(raw, 7, 0) * 4;
                return i;
            }
            {  // load/store with register offset
                static constexpr uint8_t kWidth[8] = {4, 2, 1, 1, 4, 2, 1, 2};
                uint32_t op = bits(raw, 11, 9);
                return transfer(i, op >= 3, kWidth[op], op == 3 || op == 7, lo0, lo3, plain(reg(bits(raw, 8, 6))));
            }
        case 3: {  // ldr/str/ldrb/strb rd, [rs, #imm]
            bool byte = bit(raw, 12);
            uint32_t off = bits(raw, 10, 6) * (byte ? 1 : 4);
            return transfer(i, bit(raw, 11), byte ? 1 : 4, false, lo0, lo3, immediate(off));
        }
        case 4:
            if (!bit(raw, 12)) return transfer(i, bit(raw, 11), 2, false, lo0, lo3, immediate(bits(raw, 10, 6) * 2));
            return transfer(i, bit(raw, 11), 4, false, r8, 13, immediate(bits(raw, 7, 0) * 4));
        case 5:
            if (!bit(raw, 12)) {  // add rd, pc|sp, #imm
                uint32_t imm = bits(raw, 7, 0) * 4;
                if (bit(raw, 11)) return alu(i, ADD, false, r8, reg(13), immediate(imm));
                i.kind = Kind::Literal;
                i.rd = reg(r8);
                i.value = (pc & ~3u) + imm;
                return i;
            }
            if ((raw & 0xFF00) == 0xB000) {
                return alu(i, bit(raw, 7) ? SUB : ADD, false, 13, reg(13), immediate(bits(raw, 6, 0) * 4));
            }
            if ((raw & 0xF600) == 0xB400) {  // push / pop
                bool pop = bit(raw, 11), extra = bit(raw, 8);
                i.list = uint16_t(raw & 0xFF);
                if (!i.list && !extra) return undefined(i, "thumb push/pop with empty list");
                i.rn = reg(13);
                i.writeback = true;
                if (pop && extra) {
                    i.kind = Kind::ThumbPop;
                    return i;
                }
                if (extra) i.list |= 1u << 14;
                i.kind = pop ? Kind::LoadMulti : Kind::StoreMulti;
                i.pre = !pop;
                i.up = pop;
                return i;
            }
            return undefined(i, "thumb misc encoding");
        case 6:
            if (!bit(raw, 12)) {  // ldmia / stmia
                i.list = uint16_t(raw & 0xFF);
                if (!i.list) return undefined(i, "thumb ldm/stm with empty list");
                bool load = bit(raw, 11);
                i.kind = load ? Kind::LoadMulti : Kind::StoreMulti;
                i.rn = reg(r8);
                i.pre = false;
                i.up = true;
                i.writeback = !load || !(i.list & (1u << r8));
                return i;
            }
            {
                uint32_t cond = bits(raw, 11, 8);
                if (cond == 0xF) {
                    i.kind = Kind::Swi;
                    i.value = bits(raw, 7, 0);
                    return i;
                }
                if (cond == 0xE) return undefined(i, "thumb undefined");
                i.kind = Kind::Branch;
                i.cond = uint8_t(cond);
                i.target = pc + uint32_t(signed_field(bits(raw, 7, 0), 8) * 2);
                i.to_thumb = true;
                return i;
            }
        default:
            if (!bit(raw, 12) && !bit(raw, 11)) {  // b
                i.kind = Kind::Branch;
                i.target = pc + uint32_t(signed_field(bits(raw, 10, 0), 11) * 2);
                i.to_thumb = true;
                return i;
            }
            if ((raw & 0xF800) == 0xF000) {  // bl / blx prefix
                if (!has_next || (next & 0xE800) != 0xE800) return undefined(i, "thumb isolated bl/blx prefix");
                const bool to_thumb = (next & 0xF800) != 0xE800;
                if (!to_thumb && (next & 1u) != 0) return undefined(i, "thumb blx odd target");
                i.size = 4;
                i.raw = uint32_t(raw) | uint32_t(next) << 16;
                i.kind = Kind::Branch;
                i.link = true;
                i.ret = (addr + 4) | 1;
                i.target = pc + uint32_t(signed_field(bits(raw, 10, 0), 11) << 12) + bits(next, 10, 0) * 2;
                i.to_thumb = to_thumb;
                if (!i.to_thumb) i.target &= ~3u;
                return i;
            }
            return undefined(i, "thumb isolated bl/blx suffix");
    }
}

}  // namespace xlat
