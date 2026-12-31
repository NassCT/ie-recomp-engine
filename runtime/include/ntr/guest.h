// What translated code may use: the guest CPU state, guest memory, and the runtime
// services behind system instructions and indirect calls.
//
// Every translated routine is `void fn(ntr::Cpu&)`. Generated code reaches registers,
// flags and memory only through this header, so the runtime can change everything else.
#pragma once

#include <bit>
#include <cstdint>
#include <cstring>

namespace ntr {

// ARM9 state. Flags are separate 0/1 words so generated code can use them in arithmetic.
// The layout is part of savestates: append, never reorder.
struct Cpu {
    uint32_t r[16];
    uint32_t n, z, c, v, q;
    uint32_t mode;     // CPSR bits 0-4
    uint32_t thumb;    // CPSR bit 5
    uint32_t irq_off;  // CPSR bit 7
    uint32_t fiq_off;  // CPSR bit 6
    uint32_t spsr;
    int32_t budget;    // counts down on backward branches; poll() runs below zero
};

using GuestFn = void (*)(Cpu&);

// --- memory -----------------------------------------------------------------
// Guest memory is mapped in 4 KiB pages. A page with a host pointer is plain RAM; a
// null page (I/O registers, unmapped space, watched memory) goes through the slow path.

extern uint8_t* g_read_pages[1u << 20];
extern uint8_t* g_write_pages[1u << 20];

uint32_t slow_read32(uint32_t addr);
uint16_t slow_read16(uint32_t addr);
uint8_t slow_read8(uint32_t addr);
void slow_write32(uint32_t addr, uint32_t value);
void slow_write16(uint32_t addr, uint16_t value);
void slow_write8(uint32_t addr, uint8_t value);

namespace detail {
inline uint8_t* page_ptr(uint8_t* const* pages, uint32_t addr) {
    uint8_t* page = pages[addr >> 12];
    return page ? page + (addr & 0xFFFu) : nullptr;
}
}  // namespace detail

// Halfword and word accesses ignore the low address bits, as the ARM9 bus does.
inline uint32_t rd32(uint32_t addr) {
    addr &= ~3u;
    if (uint8_t* p = detail::page_ptr(g_read_pages, addr)) {
        uint32_t value;
        std::memcpy(&value, p, sizeof value);
        return value;
    }
    return slow_read32(addr);
}

inline uint16_t rd16(uint32_t addr) {
    addr &= ~1u;
    if (uint8_t* p = detail::page_ptr(g_read_pages, addr)) {
        uint16_t value;
        std::memcpy(&value, p, sizeof value);
        return value;
    }
    return slow_read16(addr);
}

inline uint8_t rd8(uint32_t addr) {
    if (uint8_t* p = detail::page_ptr(g_read_pages, addr)) return *p;
    return slow_read8(addr);
}

inline void wr32(uint32_t addr, uint32_t value) {
    addr &= ~3u;
    if (uint8_t* p = detail::page_ptr(g_write_pages, addr)) std::memcpy(p, &value, sizeof value);
    else slow_write32(addr, value);
}

inline void wr16(uint32_t addr, uint16_t value) {
    addr &= ~1u;
    if (uint8_t* p = detail::page_ptr(g_write_pages, addr)) std::memcpy(p, &value, sizeof value);
    else slow_write16(addr, value);
}

inline void wr8(uint32_t addr, uint8_t value) {
    if (uint8_t* p = detail::page_ptr(g_write_pages, addr)) *p = value;
    else slow_write8(addr, value);
}

inline uint32_t ror32(uint32_t v, uint32_t s) {
    s &= 31;
    return (v >> s) | (v << ((32 - s) & 31));
}

// LDR of a word at an unaligned address: the aligned word, rotated (ARMv5).
inline uint32_t ldr32(uint32_t addr) { return ror32(rd32(addr), (addr & 3) * 8); }

// --- arithmetic and flags ---------------------------------------------------

inline void set_nz(Cpu& c, uint32_t res) {
    c.n = res >> 31;
    c.z = res == 0 ? 1 : 0;
}

// a + b + carry_in, setting N Z C V.
inline uint32_t add_flags(Cpu& c, uint32_t a, uint32_t b, uint32_t carry_in = 0) {
    uint64_t sum = uint64_t(a) + uint64_t(b) + uint64_t(carry_in);
    uint32_t res = uint32_t(sum);
    c.c = uint32_t(sum >> 32);
    c.v = (((a ^ res) & (b ^ res)) >> 31) & 1;
    set_nz(c, res);
    return res;
}

// a - b - (1 - carry_in), setting N Z C V; C set means no borrow.
inline uint32_t sub_flags(Cpu& c, uint32_t a, uint32_t b, uint32_t carry_in = 1) {
    return add_flags(c, a, ~b, carry_in);
}

// Shifts by a register: the amount is the low byte of the register. The *_c forms also
// set the carry flag to the last bit shifted out (unchanged for an amount of 0).
inline uint32_t lsl_reg(uint32_t v, uint32_t s) {
    s &= 0xFF;
    return s < 32 ? v << s : 0;
}
inline uint32_t lsr_reg(uint32_t v, uint32_t s) {
    s &= 0xFF;
    return s < 32 ? v >> s : 0;
}
inline uint32_t asr_reg(uint32_t v, uint32_t s) {
    s &= 0xFF;
    return uint32_t(int32_t(v) >> (s < 32 ? s : 31));
}
inline uint32_t ror_reg(uint32_t v, uint32_t s) { return ror32(v, s & 0xFF); }

inline uint32_t lsl_reg_c(Cpu& c, uint32_t v, uint32_t s) {
    s &= 0xFF;
    if (s == 0) return v;
    c.c = s <= 32 ? (uint32_t(uint64_t(v) << s >> 32) & 1) : 0;
    return s < 32 ? v << s : 0;
}
inline uint32_t lsr_reg_c(Cpu& c, uint32_t v, uint32_t s) {
    s &= 0xFF;
    if (s == 0) return v;
    c.c = s <= 32 ? (v >> (s - 1)) & 1 : 0;
    return s < 32 ? v >> s : 0;
}
inline uint32_t asr_reg_c(Cpu& c, uint32_t v, uint32_t s) {
    s &= 0xFF;
    if (s == 0) return v;
    uint32_t n = s < 32 ? s : 32;
    c.c = uint32_t(int64_t(int32_t(v)) >> (n - 1)) & 1;
    return uint32_t(int32_t(v) >> (n < 32 ? n : 31));
}
inline uint32_t ror_reg_c(Cpu& c, uint32_t v, uint32_t s) {
    s &= 0xFF;
    if (s == 0) return v;
    uint32_t res = ror32(v, s);
    c.c = res >> 31;  // the last bit rotated out is the new top bit
    return res;
}

// Saturating add and subtract (QADD, QSUB, and with doubling QDADD, QDSUB); set Q.
inline uint32_t saturate(Cpu& c, int64_t x) {
    constexpr int64_t kMax = 0x7FFFFFFF, kMin = -kMax - 1;
    if (x > kMax || x < kMin) {
        c.q = 1;
        return uint32_t(x > kMax ? kMax : kMin);
    }
    return uint32_t(x);
}
inline uint32_t qadd(Cpu& c, uint32_t a, uint32_t b) { return saturate(c, int64_t(int32_t(a)) + int32_t(b)); }
inline uint32_t qsub(Cpu& c, uint32_t a, uint32_t b) { return saturate(c, int64_t(int32_t(a)) - int32_t(b)); }

inline uint32_t clz32(uint32_t v) { return uint32_t(std::countl_zero(v)); }

// --- system (implemented by the runtime) ----------------------------------------

uint32_t cpsr_read(const Cpu& c);
void cpsr_write(Cpu& c, uint32_t value, uint32_t field_mask);
uint32_t spsr_read(const Cpu& c);
void spsr_write(Cpu& c, uint32_t value, uint32_t field_mask);

void swi(Cpu& c, uint32_t number);
void mcr(Cpu& c, uint32_t cp, uint32_t op1, uint32_t value, uint32_t crn, uint32_t crm, uint32_t op2);
uint32_t mrc(Cpu& c, uint32_t cp, uint32_t op1, uint32_t crn, uint32_t crm, uint32_t op2);

// Calls code whose address is only known at run time (function pointers, overlays,
// interworking). Bit 0 of the target selects Thumb.
void call_indirect(Cpu& c, uint32_t target);

// Routine entry tracing, compiled in when the generated code is built with NTR_TRACE.
void trace_enter(uint32_t addr);
#ifdef NTR_TRACE
#define NTR_ENTER(addr) ::ntr::trace_enter(addr)
#else
#define NTR_ENTER(addr) ((void)0)
#endif

// Native mods (runtime/src/mod_hooks.cpp, docs/mods/NATIVE-MODS.md). Every translated routine
// has a slot; its entry tests the slot's byte and, while a mod hooks it, hands the call to the
// mod dispatcher with the routine's own code (`inner`) to run as the original. Without any
// hook this is one load and one well-predicted branch per call. Builds made with
// NTR_NO_MOD_HOOKS compile the test away.
extern uint8_t g_mod_hook_flags[];
void mod_hook_dispatch(Cpu& c, uint32_t slot, GuestFn inner);
#ifdef NTR_NO_MOD_HOOKS
#define NTR_HOOK_GATE(slot, inner) ((void)0)
#else
#define NTR_HOOK_GATE(slot, inner)                         \
    if (::ntr::g_mod_hook_flags[slot]) [[unlikely]] {      \
        ::ntr::mod_hook_dispatch(c, slot, &inner);         \
        return;                                            \
    }
#endif

// Lets emulated time and interrupts advance; called on backward branches so that busy
// loops see the hardware move.
void poll(Cpu& c);

// MOVS/SUBS pc, lr and LDM ^ with pc: back from an exception, CPSR from SPSR.
void exception_return(Cpu& c);

// A code blob translated whole (recompiler/src/translate.cpp). It works on a copy of the state,
// which the compiler can keep in host registers, and writes it back before anything else looks.
// blob_interpret() goes on from `pc` in the interpreter, until the address `stop` (lr on entry).
void blob_interpret(Cpu& c, uint32_t pc, uint32_t stop);
#if defined(__GNUC__) || defined(__clang__)
#define NTR_BLOB_CODE __attribute__((flatten))  // the copy must not escape to a helper left out of line
#else
#define NTR_BLOB_CODE
#endif
#define NTR_BLOB_IN(c, g) \
    ::ntr::Cpu c##_copy = g; \
    ::ntr::Cpu& c = c##_copy
#define NTR_BLOB_OUT(c, g) (g = c)
#define NTR_BLOB_POLL(c, g)               \
    do {                                  \
        if (--c.budget < 0) [[unlikely]] { \
            g = c;                        \
            ::ntr::poll(g);               \
            c = g;                        \
        }                                 \
    } while (0)

// Code that could not be translated was reached: the runtime reports it and stops.
[[noreturn]] void unhandled(Cpu& c, uint32_t pc, const char* what);

}  // namespace ntr
