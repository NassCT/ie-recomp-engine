// ARM-state interpreter (ARMv5TE subset) for guest code the static translator cannot turn
// into host functions: hand-written assembly with computed jumps, or "calls" made by
// loading lr with an address further on and then jumping. Such code is stepped one
// instruction at a time until it reaches the address lr held on entry.
#include <bit>
#include <cstdio>
#include <set>

#include "runtime.h"

namespace ntr {

namespace {

inline uint32_t bits(uint32_t op, int low, int count) { return (op >> low) & ((1u << count) - 1); }
inline bool flag(uint32_t op, int index) { return (op >> index) & 1; }

// Condition field (0x0-0xE); 0xF is decoded separately.
bool condition_holds(const Cpu& c, uint32_t cond) {
    bool holds;
    switch (cond >> 1) {
        case 0: holds = c.z; break;                      // EQ / NE
        case 1: holds = c.c; break;                      // CS / CC
        case 2: holds = c.n; break;                      // MI / PL
        case 3: holds = c.v; break;                      // VS / VC
        case 4: holds = c.c && !c.z; break;              // HI / LS
        case 5: holds = c.n == c.v; break;               // GE / LT
        case 6: holds = !c.z && c.n == c.v; break;       // GT / LE
        default: return true;                            // AL
    }
    return (cond & 1) ? !holds : holds;
}

struct ShifterOut {
    uint32_t value;
    uint32_t carry;
};

// Shift by an amount taken from a register (its low byte, 0-255). An amount of 0 leaves
// both the value and the carry untouched.
ShifterOut shift_by_amount(uint32_t value, uint32_t type, uint32_t amount, uint32_t carry) {
    if (amount == 0) return {value, carry};
    switch (type) {
        case 0:  // LSL
            if (amount < 32) return {value << amount, (value >> (32 - amount)) & 1};
            return {0, amount == 32 ? (value & 1) : 0};
        case 1:  // LSR
            if (amount < 32) return {value >> amount, (value >> (amount - 1)) & 1};
            return {0, amount == 32 ? (value >> 31) : 0};
        case 2:  // ASR
            if (amount < 32) return {uint32_t(int32_t(value) >> amount), (value >> (amount - 1)) & 1};
            return {uint32_t(int32_t(value) >> 31), value >> 31};
        default: {  // ROR
            const uint32_t turn = amount & 31;
            if (turn == 0) return {value, value >> 31};
            return {ror32(value, turn), (value >> (turn - 1)) & 1};
        }
    }
}

// Shift by a 5-bit immediate: LSR #0 and ASR #0 encode #32, ROR #0 encodes RRX.
ShifterOut shift_by_immediate(uint32_t value, uint32_t type, uint32_t imm5, uint32_t carry) {
    if (imm5 == 0) {
        if (type == 3) return {(carry << 31) | (value >> 1), value & 1};  // RRX
        if (type != 0) imm5 = 32;
    }
    return shift_by_amount(value, type, imm5, carry);
}

class ArmInterpreter {
public:
    explicit ArmInterpreter(Cpu& cpu) : cpu_(cpu) {}

    // Runs from `entry` until the address `stop_lr`, the one lr held when the code was called.
    void run(uint32_t entry, uint32_t stop_lr) {
        stop_at_ = stop_lr & ~1u;
        stop_thumb_ = (stop_lr & 1u) != 0;
        done_ = false;
        pc_ = entry & ~3u;
        while (!done_ && pc_ != stop_at_) {
            next_pc_ = pc_ + 4;
            execute(rd32(pc_));
            if (!done_ && next_pc_ != stop_at_ && next_pc_ <= pc_ && --cpu_.budget < 0) poll(cpu_);
            pc_ = next_pc_;
        }
    }

private:
    Cpu& cpu_;
    uint32_t pc_ = 0;       // address of the current instruction
    uint32_t next_pc_ = 0;  // address of the next one
    uint32_t stop_at_ = 0;  // caller return address (bit 0 stripped)
    bool stop_thumb_ = false;
    bool done_ = false;

    [[noreturn]] void fail(const char* what) { unhandled(cpu_, pc_, what); }

    // Register as an operand: r15 reads as the instruction address plus 8 (plus 12 where
    // the instruction also shifts by a register or stores r15).
    uint32_t operand(uint32_t n, uint32_t pc_ahead = 8) const { return n == 15 ? pc_ + pc_ahead : cpu_.r[n]; }

    // Register write; writing r15 jumps. With `interworking`, bit 0 of the address selects
    // Thumb, which this interpreter does not run (except returning directly to a Thumb caller).
    void write_reg(uint32_t n, uint32_t value, bool interworking = false) {
        if (n == 15) {
            if (interworking && (value & 1)) {
                if (stop_thumb_ && (value & ~1u) == stop_at_) {
                    done_ = true;
                    next_pc_ = stop_at_;
                    return;
                }
                fail("interpreter: switch to Thumb");
            }
            next_pc_ = value & ~3u;
        } else {
            cpu_.r[n] = value;
        }
    }

    // MOVS pc / SUBS pc / LDM ^ with pc: CPSR comes back from SPSR.
    void return_from_exception(uint32_t target) {
        exception_return(cpu_);
        if (cpu_.thumb) fail("interpreter: exception return to Thumb");
        next_pc_ = target & ~3u;
    }

    void execute(uint32_t op) {
        const uint32_t cond = op >> 28;
        if (cond == 0xF) return execute_unconditional(op);
        if (!condition_holds(cpu_, cond)) return;

        switch (bits(op, 25, 3)) {
            case 0:
                if (flag(op, 7) && flag(op, 4)) return execute_extra_load_store(op);
                if ((op & 0x0F900000) == 0x01000000) return execute_misc(op);
                return execute_alu(op);
            case 1:
                if ((op & 0x0FB0F000) == 0x0320F000) return execute_psr(op);  // MSR immediate
                if ((op & 0x0F900000) == 0x03000000) fail("interpreter: undefined instruction");
                return execute_alu(op);
            case 2:
                return execute_load_store(op);
            case 3:
                if (flag(op, 4)) fail("interpreter: undefined instruction");
                return execute_load_store(op);
            case 4:
                return execute_block(op);
            case 5: {  // B / BL
                if (flag(op, 24)) cpu_.r[14] = pc_ + 4;
                const int32_t offset = int32_t(op << 8) >> 6;
                next_pc_ = pc_ + 8 + uint32_t(offset);
                return;
            }
            case 6:
                fail("interpreter: coprocessor transfer");
            default:
                if (flag(op, 24)) return swi(cpu_, bits(op, 16, 8));
                return execute_register_transfer(op);
        }
    }

    void execute_unconditional(uint32_t op) {
        if ((op & 0x0E000000) == 0x0A000000) {  // BLX immediate (always to Thumb)
            cpu_.r[14] = pc_ + 4;
            fail("interpreter: BLX to Thumb");
        }
        if ((op & 0x0D70F000) == 0x0550F000) return;  // PLD: a hint
        fail("interpreter: unconditional instruction");
    }

    // Opcodes 8-B without S: BX/BLX, CLZ, saturating arithmetic, DSP multiplies, MRS/MSR, BKPT.
    void execute_misc(uint32_t op) {
        if ((op & 0x0FFFFFD0) == 0x012FFF10) {  // BX / BLX register
            const uint32_t target = operand(bits(op, 0, 4));
            if (flag(op, 5)) cpu_.r[14] = pc_ + 4;
            write_reg(15, target, true);
        } else if ((op & 0x0FFF0FF0) == 0x016F0F10) {
            cpu_.r[bits(op, 12, 4)] = clz32(cpu_.r[bits(op, 0, 4)]);
        } else if ((op & 0x0F900FF0) == 0x01000050) {
            execute_saturating(op);
        } else if ((op & 0x0F900090) == 0x01000080) {
            execute_dsp_multiply(op);
        } else if ((op & 0x0FBF0FFF) == 0x010F0000 || (op & 0x0FB0FFF0) == 0x0120F000) {
            execute_psr(op);
        } else if ((op & 0x0FF000F0) == 0x01200070) {
            fail("interpreter: BKPT");
        } else {
            fail("interpreter: undefined misc instruction");
        }
    }

    void execute_alu(uint32_t op) {
        const uint32_t opcode = bits(op, 21, 4);
        const bool set_flags = flag(op, 20);
        const uint32_t rn = bits(op, 16, 4), rd = bits(op, 12, 4);

        uint32_t lhs;
        ShifterOut rhs;
        if (flag(op, 25)) {
            const uint32_t rotate = bits(op, 8, 4) * 2;
            const uint32_t imm = ror32(bits(op, 0, 8), rotate);
            rhs = {imm, rotate ? imm >> 31 : cpu_.c};
            lhs = operand(rn);
        } else if (flag(op, 4)) {
            const uint32_t amount = cpu_.r[bits(op, 8, 4)] & 0xFF;
            rhs = shift_by_amount(operand(bits(op, 0, 4), 12), bits(op, 5, 2), amount, cpu_.c);
            lhs = operand(rn, 12);
        } else {
            rhs = shift_by_immediate(operand(bits(op, 0, 4)), bits(op, 5, 2), bits(op, 7, 5), cpu_.c);
            lhs = operand(rn);
        }

        // x + y + carry_in, with N Z C V only when the S bit asks for them.
        const auto sum = [&](uint32_t x, uint32_t y, uint32_t carry_in) {
            return set_flags ? add_flags(cpu_, x, y, carry_in) : x + y + carry_in;
        };
        const uint32_t b = rhs.value;
        uint32_t result = 0;
        bool logical = false;
        switch (opcode) {
            case 0x0: result = lhs & b; logical = true; break;          // AND
            case 0x1: result = lhs ^ b; logical = true; break;          // EOR
            case 0x2: result = sum(lhs, ~b, 1); break;                  // SUB
            case 0x3: result = sum(b, ~lhs, 1); break;                  // RSB
            case 0x4: result = sum(lhs, b, 0); break;                   // ADD
            case 0x5: result = sum(lhs, b, cpu_.c); break;              // ADC
            case 0x6: result = sum(lhs, ~b, cpu_.c); break;             // SBC
            case 0x7: result = sum(b, ~lhs, cpu_.c); break;             // RSC
            case 0x8:                                                   // TST
            case 0x9:                                                   // TEQ
                if (set_flags) {
                    set_nz(cpu_, opcode == 0x8 ? (lhs & b) : (lhs ^ b));
                    cpu_.c = rhs.carry;
                }
                return;
            case 0xA: add_flags(cpu_, lhs, ~b, 1); return;              // CMP
            case 0xB: add_flags(cpu_, lhs, b, 0); return;               // CMN
            case 0xC: result = lhs | b; logical = true; break;          // ORR
            case 0xD: result = b; logical = true; break;                // MOV
            case 0xE: result = lhs & ~b; logical = true; break;         // BIC
            default: result = ~b; logical = true; break;                // MVN
        }
        if (logical && set_flags) {
            set_nz(cpu_, result);
            cpu_.c = rhs.carry;
        }
        if (rd == 15 && set_flags) return return_from_exception(result);
        write_reg(rd, result);
    }

    // MRS / MSR.
    void execute_psr(uint32_t op) {
        const bool use_spsr = flag(op, 22);
        if (!flag(op, 21)) {
            cpu_.r[bits(op, 12, 4)] = use_spsr ? spsr_read(cpu_) : cpsr_read(cpu_);
            return;
        }
        const uint32_t value = flag(op, 25) ? ror32(bits(op, 0, 8), bits(op, 8, 4) * 2) : cpu_.r[bits(op, 0, 4)];
        uint32_t byte_mask = 0;
        for (int field_index = 0; field_index < 4; field_index++) {
            if (flag(op, 16 + field_index)) byte_mask |= 0xFFu << (8 * field_index);
        }
        if (use_spsr) spsr_write(cpu_, value, byte_mask);
        else cpsr_write(cpu_, value, byte_mask);
    }

    // QADD, QSUB, QDADD, QDSUB.
    void execute_saturating(uint32_t op) {
        const uint32_t rn = bits(op, 16, 4), rd = bits(op, 12, 4), rm = bits(op, 0, 4);
        uint32_t addend = cpu_.r[rn];
        if (flag(op, 22)) addend = qadd(cpu_, addend, addend);  // doubled, saturating
        cpu_.r[rd] = flag(op, 21) ? qsub(cpu_, cpu_.r[rm], addend) : qadd(cpu_, cpu_.r[rm], addend);
    }

    // Wrapping addition that sets Q on signed overflow (the accumulate of SMLAxy/SMLAWy).
    uint32_t add_setting_q(uint32_t x, uint32_t y) {
        const uint32_t total = x + y;
        if (((x ^ total) & (y ^ total)) >> 31) cpu_.q = 1;
        return total;
    }

    // SMLAxy, SMLAWy, SMULWy, SMLALxy, SMULxy.
    void execute_dsp_multiply(uint32_t op) {
        const uint32_t rd = bits(op, 16, 4), rn = bits(op, 12, 4), rs = bits(op, 8, 4), rm = bits(op, 0, 4);
        const bool top_m = flag(op, 5), top_s = flag(op, 6);
        const auto half = [](uint32_t v, bool top) { return int32_t(int16_t(top ? v >> 16 : v)); };
        switch (bits(op, 21, 2)) {
            case 0:  // SMLAxy
                cpu_.r[rd] = add_setting_q(uint32_t(half(cpu_.r[rm], top_m) * half(cpu_.r[rs], top_s)), cpu_.r[rn]);
                break;
            case 1: {  // SMLAWy, or SMULWy when bit 5 is set
                const int64_t wide = int64_t(int32_t(cpu_.r[rm])) * half(cpu_.r[rs], top_s);
                const uint32_t product = uint32_t(wide >> 16);
                cpu_.r[rd] = top_m ? product : add_setting_q(product, cpu_.r[rn]);
                break;
            }
            case 2: {  // SMLALxy
                const int64_t product = int64_t(half(cpu_.r[rm], top_m)) * half(cpu_.r[rs], top_s);
                const uint64_t total = ((uint64_t(cpu_.r[rd]) << 32) | cpu_.r[rn]) + uint64_t(product);
                cpu_.r[rn] = uint32_t(total);
                cpu_.r[rd] = uint32_t(total >> 32);
                break;
            }
            default:  // SMULxy
                cpu_.r[rd] = uint32_t(half(cpu_.r[rm], top_m) * half(cpu_.r[rs], top_s));
                break;
        }
    }

    // Bits 7 and 4 set: multiplies, SWP, and the halfword / signed / doubleword transfers.
    void execute_extra_load_store(uint32_t op) {
        if ((op & 0x0FC000F0) == 0x00000090 || (op & 0x0F8000F0) == 0x00800090) return execute_multiply(op);
        if ((op & 0x0FB00FF0) == 0x01000090) return execute_swap(op);
        execute_halfword(op);
    }

    // MUL, MLA, UMULL, UMLAL, SMULL, SMLAL.
    void execute_multiply(uint32_t op) {
        const uint32_t rd = bits(op, 16, 4), rn = bits(op, 12, 4), rs = bits(op, 8, 4), rm = bits(op, 0, 4);
        const bool set_flags = flag(op, 20), accumulate = flag(op, 21);
        const uint32_t form = bits(op, 21, 4);
        if (form <= 1) {
            const uint32_t result = cpu_.r[rm] * cpu_.r[rs] + (accumulate ? cpu_.r[rn] : 0);
            cpu_.r[rd] = result;
            if (set_flags) set_nz(cpu_, result);
            return;
        }
        if (form >= 4 && form <= 7) {
            uint64_t result = flag(op, 22) ? uint64_t(int64_t(int32_t(cpu_.r[rm])) * int32_t(cpu_.r[rs]))
                                           : uint64_t(cpu_.r[rm]) * cpu_.r[rs];
            if (accumulate) result += (uint64_t(cpu_.r[rd]) << 32) | cpu_.r[rn];
            cpu_.r[rn] = uint32_t(result);        // low word
            cpu_.r[rd] = uint32_t(result >> 32);  // high word
            if (set_flags) {
                cpu_.n = uint32_t(result >> 63);
                cpu_.z = result == 0;
            }
            return;
        }
        fail("interpreter: multiply form");
    }

    // SWP / SWPB.
    void execute_swap(uint32_t op) {
        const uint32_t address = cpu_.r[bits(op, 16, 4)];
        const uint32_t stored = cpu_.r[bits(op, 0, 4)];
        uint32_t loaded;
        if (flag(op, 22)) {
            loaded = rd8(address);
            wr8(address, uint8_t(stored));
        } else {
            loaded = ldr32(address);
            wr32(address, stored);
        }
        cpu_.r[bits(op, 12, 4)] = loaded;
    }

    // LDR / STR / LDRB / STRB.
    void execute_load_store(uint32_t op) {
        const uint32_t rn = bits(op, 16, 4), rd = bits(op, 12, 4);
        const bool pre = flag(op, 24), up = flag(op, 23), byte = flag(op, 22), writeback = flag(op, 21);
        uint32_t offset = bits(op, 0, 12);
        if (flag(op, 25)) offset = shift_by_immediate(cpu_.r[bits(op, 0, 4)], bits(op, 5, 2), bits(op, 7, 5), cpu_.c).value;
        const uint32_t base = operand(rn);
        const uint32_t indexed = up ? base + offset : base - offset;
        const uint32_t address = pre ? indexed : base;
        const bool update_base = !pre || writeback;

        if (flag(op, 20)) {
            const uint32_t value = byte ? rd8(address) : ldr32(address);
            if (update_base) cpu_.r[rn] = indexed;
            write_reg(rd, value, true);  // a loaded value wins over the base update
        } else {
            const uint32_t value = operand(rd, 12);
            if (byte) wr8(address, uint8_t(value));
            else wr32(address, value);
            if (update_base) cpu_.r[rn] = indexed;
        }
    }

    // LDRH / STRH / LDRSB / LDRSH / LDRD / STRD.
    void execute_halfword(uint32_t op) {
        const uint32_t rn = bits(op, 16, 4), rd = bits(op, 12, 4);
        const bool pre = flag(op, 24), up = flag(op, 23), writeback = flag(op, 21);
        const uint32_t offset = flag(op, 22) ? (bits(op, 8, 4) << 4) | bits(op, 0, 4) : cpu_.r[bits(op, 0, 4)];
        const uint32_t base = operand(rn);
        const uint32_t indexed = up ? base + offset : base - offset;
        const uint32_t address = pre ? indexed : base;
        const bool update_base = !pre || writeback;
        const uint32_t kind = bits(op, 5, 2);
        if (kind == 0) fail("interpreter: undefined extra load/store");

        if (flag(op, 20)) {
            uint32_t value;
            if (kind == 1) value = rd16(address);                                // LDRH
            else if (kind == 2) value = uint32_t(int32_t(int8_t(rd8(address))));  // LDRSB
            else value = uint32_t(int32_t(int16_t(rd16(address))));               // LDRSH
            if (update_base) cpu_.r[rn] = indexed;
            write_reg(rd, value);
            return;
        }
        if (kind == 1) {  // STRH
            wr16(address, uint16_t(operand(rd, 12)));
            if (update_base) cpu_.r[rn] = indexed;
            return;
        }
        if ((rd & 1) || rd >= 14) fail("interpreter: invalid doubleword register");
        if (kind == 2) {  // LDRD (encoded with L clear)
            const uint32_t low = rd32(address);
            const uint32_t high = rd32(address + 4);
            if (update_base) cpu_.r[rn] = indexed;
            cpu_.r[rd] = low;
            cpu_.r[rd + 1] = high;
            return;
        }
        // STRD (kind == 3)
        wr32(address, cpu_.r[rd]);
        wr32(address + 4, cpu_.r[rd + 1]);
        if (update_base) cpu_.r[rn] = indexed;
    }

    // LDM / STM.
    void execute_block(uint32_t op) {
        const uint32_t rn = bits(op, 16, 4), list = bits(op, 0, 16);
        const bool pre = flag(op, 24), up = flag(op, 23), user_bank = flag(op, 22), writeback = flag(op, 21),
                   load = flag(op, 20);
        const bool loads_pc = load && (list & 0x8000);
        if (user_bank && !loads_pc) fail("interpreter: user-bank LDM/STM");
        const uint32_t count = uint32_t(std::popcount(list));
        if (count == 0) fail("interpreter: empty register list");

        // Registers go in ascending order from the lowest address.
        const uint32_t base = cpu_.r[rn];
        const uint32_t final_base = up ? base + 4 * count : base - 4 * count;
        uint32_t address = up ? (pre ? base + 4 : base) : (pre ? final_base : final_base + 4);

        if (!load) {
            for (uint32_t n = 0; n < 16; n++) {
                if (!(list & (1u << n))) continue;
                wr32(address, operand(n, 12));
                address += 4;
            }
            if (writeback) cpu_.r[rn] = final_base;
            return;
        }

        uint32_t new_pc = 0;
        for (uint32_t n = 0; n < 16; n++) {
            if (!(list & (1u << n))) continue;
            const uint32_t value = rd32(address);
            address += 4;
            if (n == 15) new_pc = value;
            else cpu_.r[n] = value;
        }
        // ARMv5: with the base in the list, the loaded value is kept.
        if (writeback && !(list & (1u << rn))) cpu_.r[rn] = final_base;
        if (!loads_pc) return;
        if (user_bank) return_from_exception(new_pc);
        else write_reg(15, new_pc, true);
    }

    // MCR / MRC; other coprocessor operations are not supported.
    void execute_register_transfer(uint32_t op) {
        if ((op & 0x0F000010) != 0x0E000010) fail("interpreter: coprocessor data/transfer");
        const uint32_t cp = bits(op, 8, 4), op1 = bits(op, 21, 3), crn = bits(op, 16, 4), rd = bits(op, 12, 4),
                       crm = bits(op, 0, 4), op2 = bits(op, 5, 3);
        if (!flag(op, 20)) {
            mcr(cpu_, cp, op1, operand(rd), crn, crm, op2);
            return;
        }
        const uint32_t value = mrc(cpu_, cp, op1, crn, crm, op2);
        if (rd != 15) {
            cpu_.r[rd] = value;
            return;
        }
        // MRC to r15 sets N Z C V from the top four bits.
        cpu_.n = value >> 31;
        cpu_.z = (value >> 30) & 1;
        cpu_.c = (value >> 29) & 1;
        cpu_.v = (value >> 28) & 1;
    }
};

}  // namespace

void interpret_arm(Cpu& c, uint32_t entry) {
    if (entry & 1) unhandled(c, entry, "interpreter: Thumb entry");
    ArmInterpreter(c).run(entry, c.r[14]);
}

// A code blob translated whole reached an address its translation does not have. The outcome is
// the same, only slower: each address is told once, so that the search for them can be completed.
void blob_interpret(Cpu& c, uint32_t pc, uint32_t stop) {
    static std::set<uint32_t> told;
    if (told.insert(pc).second) std::fprintf(stderr, "[blob] no translation at %08x: interpreted from there\n", pc);
    ArmInterpreter(c).run(pc, stop);
}

}  // namespace ntr
