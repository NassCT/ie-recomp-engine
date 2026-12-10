// Tables of recompiled functions that ntr-recomp generates (registry.cpp), looked up when the
// guest makes an indirect call.
#pragma once

#include <cstdint>

#include "guest.h"

namespace ntr {

struct FuncEntry {
    uint32_t addr;
    uint32_t thumb;
    void (*fn)(Cpu&);
};

struct ModuleEntry {
    const char* name;
    uint32_t base;
    uint32_t size;
    const FuncEntry* funcs;  // ascending by address
    uint32_t count;
    // Sorted [start, end) pairs covering the bytes the generated code was translated from
    // (function bodies, literal pools, jump tables). Mods are free to change anything else.
    const uint32_t* code;
    uint32_t code_count;
};

extern const ModuleEntry kRecompModules[];
extern const uint32_t kRecompModuleCount;

}  // namespace ntr
