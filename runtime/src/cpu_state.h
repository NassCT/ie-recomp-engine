// Runtime-side CPU state shared by cpu.cpp (modes, CP15) and dispatch.cpp (overlays).
#pragma once

#include <cstdint>

#include <ntr/guest.h>

namespace ntr {

struct CpuShadow {
    struct Bank {
        uint32_t r13 = 0, r14 = 0, spsr = 0;
    };
    // Overlays are 32-byte aligned and two can share a 4 KiB page, so the active overlay
    // is tracked per 32-byte block of the 4 MiB main RAM: overlay id + 1, 0 for none.
    static constexpr uint32_t kBlockShift = 5;
    static constexpr uint32_t kBlocks = 0x400000u >> kBlockShift;

    Cpu cpu{};
    Bank banks[32];          // indexed by mode number
    uint32_t cp15[16][16][8] = {};
    uint16_t overlay_of_block[kBlocks] = {};
};

extern CpuShadow g_cpu_shadow;

inline uint32_t ram_block(uint32_t addr) { return (addr & 0x3FFFFFu) >> CpuShadow::kBlockShift; }

}  // namespace ntr
