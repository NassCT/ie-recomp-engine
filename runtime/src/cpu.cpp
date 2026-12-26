// The ARM9 state that generated code does not keep in registers: processor modes and
// their banked registers, the program status registers and the CP15 system coprocessor.
#include <cstdlib>
#include <cstring>

#include "runtime.h"
#include "cpu_state.h"

namespace ntr {

CpuShadow g_cpu_shadow;

namespace {

// User and System mode share one bank.
CpuShadow::Bank& bank_of(uint32_t mode) { return g_cpu_shadow.banks[mode == 0x10 ? 0x1F : mode & 0x1F]; }

uint32_t cp15_id(uint32_t op2) {
    switch (op2) {
        case 0: return 0x41059461;  // main ID: ARM946E-S
        case 1: return 0x0F0D2112;  // cache type
        case 2: return 0x00140180;  // TCM sizes
        default: return 0;
    }
}

}  // namespace

Cpu& cpu() { return g_cpu_shadow.cpu; }

void cpu_reset(uint32_t mode) {
    Cpu& c = g_cpu_shadow.cpu;
    std::memset(&c, 0, sizeof c);
    c.mode = mode;
    c.irq_off = 1;
    c.fiq_off = 1;
}

uint32_t cpsr_read(const Cpu& c) {
    uint32_t v = c.mode;
    v |= c.thumb << 5;
    v |= c.fiq_off << 6;
    v |= c.irq_off << 7;
    v |= c.q << 27 | c.v << 28 | c.c << 29 | c.z << 30 | c.n << 31;
    return v;
}

void cpsr_write(Cpu& c, uint32_t value, uint32_t mask) {
    const uint32_t v = (cpsr_read(c) & ~mask) | (value & mask);
    auto bit = [v](int n) { return (v >> n) & 1u; };
    c.n = bit(31);
    c.z = bit(30);
    c.c = bit(29);
    c.v = bit(28);
    c.q = bit(27);
    c.irq_off = bit(7);
    c.fiq_off = bit(6);
    c.thumb = bit(5);
    const uint32_t mode = v & 0x1F;
    if (mode == c.mode) return;
    // Switch banks: park sp, lr and SPSR of the old mode, bring in those of the new one.
    CpuShadow::Bank& from = bank_of(c.mode);
    from.r13 = c.r[13];
    from.r14 = c.r[14];
    from.spsr = c.spsr;
    const CpuShadow::Bank& to = bank_of(mode);
    c.r[13] = to.r13;
    c.r[14] = to.r14;
    c.spsr = to.spsr;
    c.mode = mode;
}

uint32_t spsr_read(const Cpu& c) { return c.spsr; }

void spsr_write(Cpu& c, uint32_t value, uint32_t mask) { c.spsr = (c.spsr & ~mask) | (value & mask); }

void exception_return(Cpu& c) { cpsr_write(c, c.spsr, 0xFFFFFFFFu); }

void mcr(Cpu&, uint32_t cp, uint32_t, uint32_t value, uint32_t crn, uint32_t crm, uint32_t op2) {
    if (cp != 15) {
        static LogCap cap;
        if (cap.allow("[cpu]", "coprocessor mcr")) NTR_LOG("[cpu] mcr to coprocessor %u ignored\n", cp);
        return;
    }
    if (crn == 7 && crm == 0 && op2 == 4) return;  // wait for interrupt: nothing to do on the host
    g_cpu_shadow.cp15[crn & 15][crm & 15][op2 & 7] = value;
}

uint32_t mrc(Cpu&, uint32_t cp, uint32_t, uint32_t crn, uint32_t crm, uint32_t op2) {
    if (cp != 15) return 0;
    if (crn == 0 && crm == 0 && op2 <= 2) return cp15_id(op2);
    return g_cpu_shadow.cp15[crn & 15][crm & 15][op2 & 7];
}

[[noreturn]] void unhandled(Cpu& c, uint32_t pc, const char* what) {
    NTR_LOG("\n[cpu] unhandled at %08X: %s\n", pc, what);
    for (int i = 0; i < 16; i++) NTR_LOG("  r%-2d %08X%s", i, c.r[i], i % 4 == 3 ? "\n" : "");
    NTR_LOG("  cpsr %08X\n", cpsr_read(c));
    session_end("crashed (unhandled instruction)");
    std::exit(3);
}

void cpu_state(StateIo& io) {
    // Same order and sizes as savestates have always had.
    io.section("CPU ");
    io.value(g_cpu_shadow.cpu);
    io.value(g_cpu_shadow.banks);
    io.value(g_cpu_shadow.cp15);
    io.value(g_cpu_shadow.overlay_of_block);
}

}  // namespace ntr
