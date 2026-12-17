// Turns one guest routine into one C++ function.
#pragma once

#include <cstdint>
#include <map>
#include <set>
#include <string>
#include <utility>
#include <vector>

#include "image.h"

namespace xlat {

struct CfgIssue {
    std::string module;
    uint32_t from = 0;
    std::string target_module;
    uint32_t target = 0;
    std::string kind;
    std::string detail;
};

struct Tally {
    uint64_t functions = 0;
    uint64_t instructions = 0;
    uint64_t unhandled = 0;
    uint64_t switches_arm = 0;
    uint64_t switches_thumb = 0;
    std::map<std::string, uint64_t> unhandled_kinds;
    std::set<std::string> hooks;
    // Direct branch targets in the routine's own or resident module that have no entry yet:
    // (owner module, address | 1 for Thumb). The driver turns those inside a routine into entries.
    std::set<std::pair<std::string, uint32_t>> missing_entries;
    // Code addresses built with "add/sub rD, pc, #imm" in ARM, same encoding.
    std::set<std::pair<std::string, uint32_t>> pc_references;
    // Populated during verification (--verify) and Thumb-mode consistency checks.
    std::vector<CfgIssue> cfg_issues;
};

// Lightweight CFG exploration and entry/reference discovery without C++ string emission.
// When `verify` is true, also checks CFG invariants and populates `tally.cfg_issues`.
void analyze(const Image& image, const Module& module, const Routine& routine, Tally& tally, bool verify = false);
std::string translate(const Image& image, const Module& module, const Routine& routine, Tally& tally);

}  // namespace xlat
