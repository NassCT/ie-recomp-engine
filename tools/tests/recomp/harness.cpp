// Runs every translated routine of a random program (random_code.py) from several start
// states and prints a hash of what it did: registers, flags, memory, and the calls it
// made into the runtime. The runtime here is a stand-in with 64 KiB of memory.
#include "funcs.h"

#include <ntr/registry.h>

#include <cstdio>
#include <cstring>

namespace ntr {

uint8_t* g_read_pages[1u << 20];  // all null: every access takes the slow path below
uint8_t* g_write_pages[1u << 20];

namespace {
uint8_t g_mem[0x10000];
uint64_t g_hash;
int g_polls, g_entries;
struct Stop {};  // ends a run: unhandled code, exception return, endless loop or recursion

void mix(uint64_t v) {
    g_hash ^= v;
    g_hash *= 0x100000001B3ull;
}
void mix_state(const Cpu& c) {
    for (int i = 0; i < 15; i++) mix(c.r[i]);
    mix(c.n | c.z << 1 | c.c << 2 | c.v << 3 | c.q << 4);
}
}  // namespace

uint32_t slow_read32(uint32_t a) { uint32_t v; std::memcpy(&v, g_mem + (a & 0xFFFC), 4); return v; }
uint16_t slow_read16(uint32_t a) { uint16_t v; std::memcpy(&v, g_mem + (a & 0xFFFE), 2); return v; }
uint8_t slow_read8(uint32_t a) { return g_mem[a & 0xFFFF]; }
void slow_write32(uint32_t a, uint32_t v) { mix(a); std::memcpy(g_mem + (a & 0xFFFC), &v, 4); }
void slow_write16(uint32_t a, uint16_t v) { mix(a); std::memcpy(g_mem + (a & 0xFFFE), &v, 2); }
void slow_write8(uint32_t a, uint8_t v) { mix(a); g_mem[a & 0xFFFF] = v; }

uint32_t cpsr_read(const Cpu& c) { mix(11); return c.n << 31 | c.z << 30 | c.c << 29 | c.v << 28 | 0x1F; }
void cpsr_write(Cpu& c, uint32_t v, uint32_t m) { mix(12); mix(v); mix(m); mix_state(c); }
uint32_t spsr_read(const Cpu&) { mix(13); return 0x1234; }
void spsr_write(Cpu&, uint32_t v, uint32_t m) { mix(14); mix(v); mix(m); }
void swi(Cpu& c, uint32_t n) { mix(15); mix(n); mix_state(c); }
void mcr(Cpu& c, uint32_t cp, uint32_t op1, uint32_t v, uint32_t crn, uint32_t crm, uint32_t op2) {
    mix(16); mix(cp); mix(op1); mix(v); mix(crn); mix(crm); mix(op2); mix_state(c);
}
uint32_t mrc(Cpu&, uint32_t cp, uint32_t op1, uint32_t crn, uint32_t crm, uint32_t op2) {
    mix(17); mix(cp); mix(op1); mix(crn); mix(crm); mix(op2);
    return 77;
}
void call_indirect(Cpu& c, uint32_t t) { mix(18); mix(t); mix_state(c); c.r[0] ^= 0x5A5A; }
// Native mod hooks (NTR_HOOK_GATE): no mod here; g_mod_hook_flags comes with registry.cpp.
void mod_hook_dispatch(Cpu& c, uint32_t, GuestFn inner) { inner(c); }
void trace_enter(uint32_t a) { mix(a); if (++g_entries > 200) throw Stop{}; }
void poll(Cpu& c) { mix(19); mix_state(c); c.budget = 3; if (++g_polls > 20) throw Stop{}; }
void exception_return(Cpu& c) { mix(20); mix_state(c); throw Stop{}; }
[[noreturn]] void unhandled(Cpu& c, uint32_t pc, const char* what) {
    mix(21); mix(pc); mix(std::strlen(what)); mix_state(c);
    throw Stop{};
}

}  // namespace ntr

int main() {
    using namespace ntr;
    const ModuleEntry& m = kRecompModules[0];
    for (uint32_t i = 0; i < m.count; i++) {
        for (uint32_t s = 0; s < 6; s++) {
            uint64_t x = 0x9E3779B97F4A7C15ull * (i * 7 + s + 1);
            auto next = [&] { x ^= x << 13; x ^= x >> 7; x ^= x << 17; return uint32_t(x); };
            for (auto& b : g_mem) b = uint8_t(next());
            Cpu c{};
            // Half the runs use small register values, so loads and shifts hit the edge cases.
            for (int k = 0; k < 16; k++) c.r[k] = s < 3 ? next() : (next() & 0xFF) * (k % 3 == 0 ? 4 : 1);
            c.r[13] = 0x0200F000;
            c.n = next() & 1; c.z = next() & 1; c.c = next() & 1; c.v = next() & 1;
            c.budget = 3;
            g_hash = 0xCBF29CE484222325ull;
            g_polls = g_entries = 0;
            try {
                m.funcs[i].fn(c);
            } catch (const Stop&) {
                mix(99);
            }
            mix_state(c);
            for (uint32_t k = 0; k < sizeof g_mem; k += 8) {
                uint64_t v;
                std::memcpy(&v, g_mem + k, 8);
                mix(v);
            }
            std::printf("%08x %u %016llx\n", m.funcs[i].addr, s, (unsigned long long)g_hash);
        }
    }
}
