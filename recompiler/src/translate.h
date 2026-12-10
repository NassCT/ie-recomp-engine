// Turns one guest routine into one C++ function.
#pragma once

#include <cstdint>
#include <map>
#include <set>
#include <string>
#include <utility>

#include "image.h"

namespace xlat {

struct Tally {
    uint64_t functions = 0;
    uint64_t instructions = 0;
    uint64_t unhandled = 0;
    std::map<std::string, uint64_t> unhandled_kinds;
    std::set<std::string> hooks;
    // Direct branch targets in the routine's own module that have no entry yet:
    // (module, address | 1 for Thumb). The driver turns those inside a routine into entries.
    std::set<std::pair<std::string, uint32_t>> missing_entries;
    // Code addresses built with "add/sub rD, pc, #imm" in ARM, same encoding.
    std::set<std::pair<std::string, uint32_t>> pc_references;
};

std::string translate(const Image& image, const Module& module, const Routine& routine, Tally& tally);

}  // namespace xlat
