// Unit tests for runtime/include/ntr/guest.h, runtime/src/interp.cpp, and
// runtime/src/dispatch.cpp, compiled and run by tools/tests/test_recomp_semantics.py.
//
// Covers:
//   - INT-04: guest.h memcpy-based fast/slow reads and writes (strict-aliasing safe)
//   - INT-01: interp.cpp LDRD/STRD register bounds (even, < 14, no r[16] OOB) and sh==0 guard
//   - INT-02: interp.cpp BKPT and undefined misc/immediate instructions trap instead of MSR CPSR
//   - INT-03: interp.cpp Thumb caller returns (2-byte and 4-byte aligned) and backward-branch poll()
//   - DS-I07: dispatch.cpp overlay unload preserves blocks owned by another active overlay
//   - PERF-01: dispatch.cpp O(1) overlay lookup via g_overlay_by_id, static modules, and >255 fallback
//
// Prints one line per failed check and exits with 1 if any failed.
#include <cstdio>
#include <cstring>
#include <stdexcept>
#include <string>
#include <vector>

#include <ntr/registry.h>

#include "cpu_state.h"
#include "runtime.h"

namespace {

struct UnhandledTrap : std::runtime_error {
    uint32_t pc;
    UnhandledTrap(uint32_t p, const char* what) : std::runtime_error(what), pc(p) {}
};

int g_failures = 0;
int g_poll_calls = 0;
int g_slow_reads = 0;
int g_slow_writes = 0;
int g_discord_overlay_events = 0;
uint32_t g_last_dispatched = 0;
uint32_t g_mrc_return = 0;

void expect(bool ok, const char* what) {
    if (!ok) {
        std::printf("FAIL: %s\n", what);
        g_failures++;
    }
}

void fn_main_entry(ntr::Cpu& c) { g_last_dispatched = 0x1001; c.r[0] = 0x1001; }
void fn_itcm_entry(ntr::Cpu& c) { g_last_dispatched = 0x1002; c.r[0] = 0x1002; }
void fn_ov0_entry(ntr::Cpu& c) { g_last_dispatched = 0x2000; c.r[0] = 0x2000; }
void fn_ov1_low(ntr::Cpu& c) { g_last_dispatched = 0x2001; c.r[0] = 0x2001; }
void fn_ov1_shared(ntr::Cpu& c) { g_last_dispatched = 0x2011; c.r[0] = 0x2011; }
void fn_ov2_shared(ntr::Cpu& c) { g_last_dispatched = 0x2002; c.r[0] = 0x2002; }
void fn_ov2_high(ntr::Cpu& c) { g_last_dispatched = 0x2022; c.r[0] = 0x2022; }
void fn_ov200_entry(ntr::Cpu& c) { g_last_dispatched = 0x2200; c.r[0] = 0x2200; }
void fn_ov300_entry(ntr::Cpu& c) { g_last_dispatched = 0x2300; c.r[0] = 0x2300; }
void fn_ov_alias_itcm(ntr::Cpu& c) { g_last_dispatched = 0x2099; c.r[0] = 0x2099; }

const ntr::FuncEntry kFuncsMain[] = {{0x02000100u, 0, &fn_main_entry}};
const ntr::FuncEntry kFuncsItcm[] = {{0x01FF8000u, 0, &fn_itcm_entry}};
const ntr::FuncEntry kFuncsOv0[] = {{0x02080000u, 0, &fn_ov0_entry}};
const ntr::FuncEntry kFuncsOv1[] = {{0x02100000u, 0, &fn_ov1_low}, {0x02100100u, 0, &fn_ov1_shared}};
const ntr::FuncEntry kFuncsOv2[] = {{0x02100100u, 1, &fn_ov2_shared}, {0x02100200u, 0, &fn_ov2_high}};
const ntr::FuncEntry kFuncsOv200[] = {{0x02120000u, 0, &fn_ov200_entry}};
const ntr::FuncEntry kFuncsOv300[] = {{0x02130000u, 0, &fn_ov300_entry}};
// Sits at 0x023F8000, whose ram_block() aliases ITCM address 0x01FF8000.
const ntr::FuncEntry kFuncsOv99[] = {{0x023F8000u, 0, &fn_ov_alias_itcm}};

// Backing RAM (4 MiB main RAM + 1 slow-path scratch page).
std::vector<uint8_t> g_ram(4u << 20);
uint8_t g_slow_mem[4096];

}  // namespace

namespace ntr {

CpuShadow g_cpu_shadow;
uint8_t* g_read_pages[1u << 20];
uint8_t* g_write_pages[1u << 20];

const ModuleEntry kRecompModules[] = {
    {"main", 0x02000000u, 0x00010000u, kFuncsMain, 1, nullptr, 0},
    {"itcm", 0x01FF8000u, 0x00008000u, kFuncsItcm, 1, nullptr, 0},
    {"ov000", 0x02080000u, 0x00000100u, kFuncsOv0, 1, nullptr, 0},
    {"ov001", 0x02100000u, 0x00000200u, kFuncsOv1, 2, nullptr, 0},
    {"ov002", 0x02100100u, 0x00000200u, kFuncsOv2, 2, nullptr, 0},
    {"ov099", 0x023F8000u, 0x00000100u, kFuncsOv99, 1, nullptr, 0},
    {"ov200", 0x02120000u, 0x00000100u, kFuncsOv200, 1, nullptr, 0},
    {"ov300", 0x02130000u, 0x00000100u, kFuncsOv300, 1, nullptr, 0},
};
const uint32_t kRecompModuleCount = sizeof(kRecompModules) / sizeof(kRecompModules[0]);

uint32_t slow_read32(uint32_t addr) {
    g_slow_reads++;
    uint32_t v;
    std::memcpy(&v, g_slow_mem + (addr & 0xFFCu), 4);
    return v;
}
uint16_t slow_read16(uint32_t addr) {
    g_slow_reads++;
    uint16_t v;
    std::memcpy(&v, g_slow_mem + (addr & 0xFFEu), 2);
    return v;
}
uint8_t slow_read8(uint32_t addr) {
    g_slow_reads++;
    return g_slow_mem[addr & 0xFFFu];
}
void slow_write32(uint32_t addr, uint32_t value) {
    g_slow_writes++;
    std::memcpy(g_slow_mem + (addr & 0xFFCu), &value, 4);
}
void slow_write16(uint32_t addr, uint16_t value) {
    g_slow_writes++;
    std::memcpy(g_slow_mem + (addr & 0xFFEu), &value, 2);
}
void slow_write8(uint32_t addr, uint8_t value) {
    g_slow_writes++;
    g_slow_mem[addr & 0xFFFu] = value;
}

uint32_t cpsr_read(const Cpu& c) {
    return c.mode | (c.thumb << 5) | (c.fiq_off << 6) | (c.irq_off << 7) | (c.q << 27) | (c.v << 28) |
           (c.c << 29) | (c.z << 30) | (c.n << 31);
}
void cpsr_write(Cpu& c, uint32_t value, uint32_t mask) {
    const uint32_t v = (cpsr_read(c) & ~mask) | (value & mask);
    c.n = (v >> 31) & 1u;
    c.z = (v >> 30) & 1u;
    c.c = (v >> 29) & 1u;
    c.v = (v >> 28) & 1u;
    c.q = (v >> 27) & 1u;
    c.irq_off = (v >> 7) & 1u;
    c.fiq_off = (v >> 6) & 1u;
    c.thumb = (v >> 5) & 1u;
    c.mode = v & 0x1Fu;
}
uint32_t spsr_read(const Cpu& c) { return c.spsr; }
void spsr_write(Cpu& c, uint32_t value, uint32_t mask) { c.spsr = (c.spsr & ~mask) | (value & mask); }
void exception_return(Cpu& c) { cpsr_write(c, c.spsr, 0xFFFFFFFFu); }
void swi(Cpu&, uint32_t) {}
void mcr(Cpu&, uint32_t, uint32_t, uint32_t, uint32_t, uint32_t, uint32_t) {}
uint32_t mrc(Cpu&, uint32_t, uint32_t, uint32_t, uint32_t, uint32_t) { return g_mrc_return; }
void poll(Cpu& c) {
    g_poll_calls++;
    c.budget = 8;
}
void log_printf(const char*, ...) {}
void session_event(const char*, ...) {}
void discord_overlay_loaded() { g_discord_overlay_events++; }
[[noreturn]] void unhandled(Cpu&, uint32_t pc, const char* what) { throw UnhandledTrap(pc, what); }

}  // namespace ntr

namespace {

using namespace ntr;

void map_main_ram() {
    std::memset(g_read_pages, 0, sizeof g_read_pages);
    std::memset(g_write_pages, 0, sizeof g_write_pages);
    for (uint32_t page = 0; page < (4u << 20) / 4096; page++) {
        uint8_t* ptr = g_ram.data() + page * 4096;
        g_read_pages[(0x02000000u >> 12) + page] = ptr;
        g_write_pages[(0x02000000u >> 12) + page] = ptr;
    }
}

void write_program(uint32_t addr, std::initializer_list<uint32_t> words) {
    for (uint32_t w : words) {
        wr32(addr, w);
        addr += 4;
    }
}

void test_guest_memory() {
    const uint32_t base = 0x02010000u;
    wr32(base, 0x11223344u);
    expect(rd32(base) == 0x11223344u, "guest.h fast wr32/rd32");
    expect(rd32(base + 3) == 0x11223344u, "guest.h rd32 masks low 2 bits");
    expect(ldr32(base + 1) == 0x44112233u, "guest.h ldr32 rotates unaligned word");
    expect(rd16(base) == 0x3344u && rd16(base + 2) == 0x1122u, "guest.h rd16 aliases wr32 safely");
    expect(rd8(base) == 0x44u && rd8(base + 3) == 0x11u, "guest.h rd8 aliases wr32 safely");

    wr16(base + 1, 0xAABBu);  // low bit ignored -> writes at base
    expect(rd32(base) == 0x1122AABBu, "guest.h wr16 masks low bit and aliases rd32");
    wr8(base + 2, 0xCCu);
    expect(rd32(base) == 0x11CCAABBu, "guest.h wr8 aliases rd32");

    // Slow path (unmapped page 0x04001000).
    g_slow_reads = g_slow_writes = 0;
    const uint32_t slow = 0x04001010u;
    wr32(slow, 0xCAFEBABEu);
    expect(g_slow_writes == 1 && rd32(slow) == 0xCAFEBABEu && g_slow_reads == 1, "guest.h slow 32-bit path");
    wr16(slow + 2, 0x1234u);
    expect(rd16(slow + 2) == 0x1234u && rd32(slow) == 0x1234BABEu, "guest.h slow 16-bit path");
}

void test_interp_ldrd_strd_and_sh0() {
    const uint32_t code = 0x02001000u;
    const uint32_t data = 0x02011000u;
    const uint32_t ret = 0x02002000u;

    // Valid even LDRD/STRD with r2/r3.
    wr32(data, 0x12345678u);
    wr32(data + 4, 0x9ABCDEF0u);
    write_program(code, {
        0xE1C020D0u,  // ldrd r2, [r0, #0]
        0xE1C120F0u,  // strd r2, [r1, #0]
        0xE12FFF1Eu,  // bx lr
    });
    Cpu c{};
    c.r[0] = data;
    c.r[1] = data + 16;
    c.r[14] = ret;
    c.budget = 64;
    interpret_arm(c, code);
    expect(c.r[2] == 0x12345678u && c.r[3] == 0x9ABCDEF0u, "interp valid LDRD r2");
    expect(rd32(data + 16) == 0x12345678u && rd32(data + 20) == 0x9ABCDEF0u, "interp valid STRD r2");

    // Invalid LDRD/STRD registers: odd (r3), r14, and r15 (previously OOB cpu_.r[16]!).
    const uint32_t bad_ops[] = {
        0xE1C030D0u,  // ldrd r3, [r0]
        0xE1C030F0u,  // strd r3, [r0]
        0xE1C0E0D0u,  // ldrd r14, [r0]
        0xE1C0E0F0u,  // strd r14, [r0]
        0xE1C0F0D0u,  // ldrd r15, [r0]
        0xE1C0F0F0u,  // strd r15, [r0]
        0xE1200090u,  // sh==0, L=0 undefined extra load/store
        0xE1300090u,  // sh==0, L=1 undefined extra load/store
    };
    for (uint32_t op : bad_ops) {
        write_program(code, {op, 0xE12FFF1Eu});
        Cpu t{};
        t.r[0] = data;
        t.r[14] = ret;
        t.n = 1;  // immediately follows r[15] in Cpu; must never be corrupted by OOB r[16]
        t.budget = 64;
        bool trapped = false;
        try {
            interpret_arm(t, code);
        } catch (const UnhandledTrap& e) {
            trapped = e.pc == code;
        }
        expect(trapped, "interp invalid LDRD/STRD/sh==0 traps");
        expect(t.n == 1, "interp invalid LDRD/STRD does not corrupt cpu.n");
    }
}

void test_interp_bkpt_and_misc() {
    const uint32_t code = 0x02001200u;
    const uint32_t ret = 0x02002000u;

    // BKPT must trap cleanly and NEVER execute as MSR CPSR.
    for (uint32_t bkpt : {0xE1200070u, 0xE1212374u, 0xE12FFF7Fu}) {
        write_program(code, {bkpt, 0xE12FFF1Eu});
        Cpu c{};
        c.mode = 0x1Fu;
        c.irq_off = 1;
        c.r[0] = 0x00000010u;
        c.r[14] = ret;
        c.budget = 64;
        const uint32_t before_cpsr = cpsr_read(c);
        bool trapped = false;
        std::string reason;
        try {
            interpret_arm(c, code);
        } catch (const UnhandledTrap& e) {
            trapped = e.pc == code;
            reason = e.what();
        }
        expect(trapped && reason == "interpreter: BKPT", "interp BKPT traps as BKPT");
        expect(cpsr_read(c) == before_cpsr, "interp BKPT leaves CPSR untouched");
    }

    // Undefined misc & op=8..11 S=0 immediate encodings must trap and not alter flags/CPSR.
    for (uint32_t undef : {0xE1000010u, 0xE3000000u, 0xE3200000u, 0xE3400000u}) {
        write_program(code, {undef, 0xE12FFF1Eu});
        Cpu c{};
        c.mode = 0x1Fu;
        c.z = 1;
        c.r[14] = ret;
        c.budget = 64;
        const uint32_t before_cpsr = cpsr_read(c);
        bool trapped = false;
        try {
            interpret_arm(c, code);
        } catch (const UnhandledTrap& e) {
            trapped = e.pc == code;
        }
        expect(trapped, "interp undefined misc/imm op traps");
        expect(cpsr_read(c) == before_cpsr, "interp undefined misc/imm op leaves CPSR untouched");
    }

    // Valid MSR immediate + MRS + BX PC still work.
    write_program(code, {
        0xE328F20Fu,  // msr cpsr_f, #0xF0000000 (sets N Z C V)
        0xE10F0000u,  // mrs r0, cpsr
        0xE12FFF1Fu,  // bx pc -> jumps to code + 16 (skips next word)
        0xE3A01001u,  // mov r1, #1 (skipped!)
        0xE3A0102Au,  // mov r1, #42
        0xE12FFF1Eu,  // bx lr
    });
    Cpu c{};
    c.mode = 0x1Fu;
    c.r[14] = ret;
    c.budget = 64;
    interpret_arm(c, code);
    expect(c.n == 1 && c.z == 1 && c.c == 1 && c.v == 1, "interp MSR immediate sets flags");
    expect((c.r[0] >> 28) == 0xFu && (c.r[0] & 0x1Fu) == 0x1Fu, "interp MRS reads CPSR");
    expect(c.r[1] == 42u, "interp BX PC jumps to pc + 8");
}

void test_interp_thumb_return_and_poll() {
    const uint32_t code = 0x02001400u;
    const uint32_t stack = 0x02012000u;

    // 1) Return to 2-byte aligned Thumb caller via BX lr.
    write_program(code, {
        0xE3A00077u,  // mov r0, #0x77
        0xE12FFF1Eu,  // bx lr
    });
    {
        Cpu c{};
        c.r[14] = 0x02003003u;  // Thumb caller at 0x02003002
        c.budget = 64;
        g_poll_calls = 0;
        interpret_arm(c, code);
        expect(c.r[0] == 0x77u, "interp BX lr returns to 2-byte aligned Thumb caller");
        expect(g_poll_calls == 0, "interp forward return does not poll");
    }

    // 2) Return to 4-byte aligned Thumb caller via LDMFD sp!, {r4, pc}.
    write_program(code, {
        0xE8BD8010u,  // ldmfd sp!, {r4, pc}
    });
    {
        wr32(stack, 0xCAFEu);
        wr32(stack + 4, 0x02003005u);  // Thumb caller at 0x02003004
        Cpu c{};
        c.r[13] = stack;
        c.r[14] = 0x02003005u;
        c.budget = 64;
        interpret_arm(c, code);
        expect(c.r[4] == 0xCAFEu && c.r[13] == stack + 8, "interp LDMFD pc returns to Thumb caller");
    }

    // 3) Return to Thumb caller via LDR pc, [sp], #4.
    write_program(code, {
        0xE49DF004u,  // ldr pc, [sp], #4
    });
    {
        wr32(stack, 0x02000803u);  // lower address than code!
        Cpu c{};
        c.r[13] = stack;
        c.r[14] = 0x02000803u;
        c.budget = 0;
        g_poll_calls = 0;
        interpret_arm(c, code);
        expect(c.r[13] == stack + 4, "interp LDR pc,[sp],#4 returns to Thumb caller");
        expect(g_poll_calls == 0, "interp return to lower address does not spuriously poll");
    }

    // 4) Switching to a non-caller Thumb address mid-routine must still trap.
    write_program(code, {
        0xE12FFF10u,  // bx r0
    });
    {
        Cpu c{};
        c.r[0] = 0x02004001u;
        c.r[14] = 0x02003003u;
        c.budget = 64;
        bool trapped = false;
        try {
            interpret_arm(c, code);
        } catch (const UnhandledTrap& e) {
            trapped = std::string(e.what()) == "interpreter: switch to Thumb";
        }
        expect(trapped, "interp mid-routine BX to Thumb still traps");
    }

    // 5) Backward branch loop decrements budget and calls poll().
    write_program(code, {
        0xE2500001u,  // subs r0, r0, #1
        0x1AFFFFFDu,  // bne code
        0xE12FFF1Eu,  // bx lr
    });
    {
        Cpu c{};
        c.r[0] = 25;
        c.r[14] = 0x02003000u;
        c.budget = 3;
        g_poll_calls = 0;
        interpret_arm(c, code);
        expect(c.r[0] == 0, "interp backward loop finishes");
        expect(g_poll_calls >= 3, "interp backward loop invokes poll()");
    }
}

void test_dispatch_overlays() {
    g_cpu_shadow = CpuShadow{};
    Cpu& c = g_cpu_shadow.cpu;

    // Static modules dispatch without any overlay loaded.
    g_last_dispatched = 0;
    call_address(c, 0x02000100u);
    expect(g_last_dispatched == 0x1001u, "dispatch static main module");
    call_address(c, 0x01FF8000u);
    expect(g_last_dispatched == 0x1002u, "dispatch static itcm module");

    // DS-I07: Load ov1 [0x02100000..0x02100200), then overlapping ov2 [0x02100100..0x02100300),
    // then unload ov1 -> ov2's blocks [0x02100100..0x02100200) must stay active!
    overlay_set_active(1, true);
    expect(overlay_at(0x02100000u) == 1 && overlay_at(0x02100100u) == 1, "ov1 active across range");
    call_address(c, 0x02100100u);
    expect(g_last_dispatched == 0x2011u, "dispatch calls ov1 before ov2 loads");

    overlay_set_active(2, true);
    expect(overlay_at(0x02100000u) == 1, "ov1 non-overlapping block preserved after ov2 load");
    expect(overlay_at(0x02100100u) == 2 && overlay_at(0x02100200u) == 2, "ov2 owns shared and high blocks");
    call_address(c, 0x02100101u);  // Thumb bit masked
    expect(g_last_dispatched == 0x2002u, "dispatch calls ov2 at shared address");

    overlay_set_active(1, false);
    expect(overlay_at(0x02100000u) == -1, "ov1 non-overlapping block cleared on unload");
    expect(overlay_at(0x02100100u) == 2 && overlay_active_at(2, 0x02100100u),
           "DS-I07: unloading ov1 preserves ov2 at shared block");
    call_address(c, 0x02100100u);
    expect(g_last_dispatched == 0x2002u, "DS-I07: ov2 still callable after ov1 unloaded");

    bool ov1_trapped = false;
    try {
        call_address(c, 0x02100000u);
    } catch (const UnhandledTrap&) {
        ov1_trapped = true;
    }
    expect(ov1_trapped, "unloaded ov1 address traps");

    // PERF-01: O(1) lookup for ov0, ov200, and >255 fallback ov300.
    overlay_set_active(0, true);
    overlay_set_active(200, true);
    overlay_set_active(300, true);
    call_address(c, 0x02080000u);
    expect(g_last_dispatched == 0x2000u, "O(1) dispatch ov0");
    call_address(c, 0x02120000u);
    expect(g_last_dispatched == 0x2200u, "O(1) dispatch ov200");
    call_address(c, 0x02130000u);
    expect(g_last_dispatched == 0x2300u, "dispatch fallback ov300 (>= 256)");

    // ITCM aliasing check: loading ov99 at 0x023F8000 shares ram_block() with ITCM 0x01FF8000,
    // yet both 0x01FF8000 (itcm) and 0x023F8000 (ov99) must dispatch to their own functions.
    overlay_set_active(99, true);
    call_address(c, 0x01FF8000u);
    expect(g_last_dispatched == 0x1002u, "static itcm unaffected by aliasing overlay block");
    call_address(c, 0x023F8000u);
    expect(g_last_dispatched == 0x2099u, "overlay at 0x023F8000 dispatches cleanly");

    // Non-entry address inside an active overlay traps cleanly.
    bool mid_trapped = false;
    try {
        call_address(c, 0x02120004u);
    } catch (const UnhandledTrap&) {
        mid_trapped = true;
    }
    expect(mid_trapped, "non-entry address inside active overlay traps");

    // Non-existent overlay id does not crash.
    overlay_set_active(250, true);
    overlay_set_active(250, false);
}

void test_clz32_and_exception_return() {
    // PERF-04: std::countl_zero-backed clz32 matches ARM CLZ for every bit position and zero.
    expect(clz32(0u) == 32u, "clz32(0) == 32");
    expect(clz32(0xFFFFFFFFu) == 0u, "clz32(0xFFFFFFFF) == 0");
    for (uint32_t bit = 0; bit < 32; bit++) {
        const uint32_t v = 1u << bit;
        expect(clz32(v) == 31u - bit, "clz32(1 << bit)");
    }

    // ARM-03 / ARM-09: exception_return restores CPSR including T bit; interpreter traps on Thumb return.
    const uint32_t code = 0x02001800u;
    const uint32_t ret = 0x02002000u;
    write_program(code, {
        0xE1B0F00Eu,  // movs pc, lr
    });
    {
        Cpu c{};
        c.mode = 0x12u;  // IRQ
        c.spsr = 0xA000001Fu;  // N=1, Z=0, C=1, V=0, T=0, System mode
        c.r[14] = ret;
        c.budget = 64;
        interpret_arm(c, code);
        expect(c.mode == 0x1Fu && c.thumb == 0u && c.n == 1u && c.z == 0u && c.c == 1u && c.v == 0u,
               "interp MOVS pc, lr restores SPSR to CPSR");
    }
    {
        Cpu c{};
        c.mode = 0x12u;
        c.spsr = 0x5000003Fu;  // T=1 (Thumb)
        c.r[14] = ret;
        c.budget = 64;
        bool trapped = false;
        try {
            interpret_arm(c, code);
        } catch (const UnhandledTrap& e) {
            trapped = std::string(e.what()) == "interpreter: exception return to Thumb";
        }
        expect(trapped && c.thumb == 1u, "interp MOVS pc, lr restores thumb bit and traps on Thumb");
    }
}

}  // namespace

int main() {
    map_main_ram();
    test_guest_memory();
    test_interp_ldrd_strd_and_sh0();
    test_interp_bkpt_and_misc();
    test_interp_thumb_return_and_poll();
    test_dispatch_overlays();
    test_clz32_and_exception_return();
    if (g_failures) {
        std::printf("%d failure(s)\n", g_failures);
        return 1;
    }
    std::printf("ok\n");
    return 0;
}
