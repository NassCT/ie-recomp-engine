// Where the French cartridge's code and data are on the other European cartridges of the same game (IE1, IE2).
//
// The code of the ARM9's own program is at the same place in all four. What follows it, its data and every overlay, is
// NTR_BP_SHIFT lower: the languages' texts in the program's constants differ in length. Checked with
// tools/port_addresses.py for every address used through here (tools/tests/test_game_address.py); an address among the
// constants themselves, between the two, moves otherwise and is given by hand (field_menu.cpp).
#pragma once

#include <cstdint>
#include <cstdio>
#include <string>

#include "game.h"

namespace ntr {

#if defined(NTR_BP_GAME) && (NTR_BP_GAME == 1 || NTR_BP_GAME == 2) && defined(NTR_CHARSET_HIGH)
#define NTR_EUROPEAN 1

constexpr uint32_t kMovedFrom = 0x020B8000u;
constexpr uint32_t moved(uint32_t french) { return french >= kMovedFrom ? french - uint32_t(NTR_BP_SHIFT) : french; }

// A hook's place for modhooks::resolve: "ov000:0x020ffa78", or "0x02091d74" for the ARM9's own program (overlay < 0).
inline std::string hook_place(int overlay, uint32_t address) {
    char where[32];
    if (overlay < 0)
        std::snprintf(where, sizeof where, "0x%08x", unsigned(address));
    else
        std::snprintf(where, sizeof where, "ov%03d:0x%08x", overlay, unsigned(address));
    return where;
}
#endif

}  // namespace ntr
