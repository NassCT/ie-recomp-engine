// Chained shots (an experiment, hidden and off; docs/modding/MATCH-AI.md "Chained shots").
#pragma once

#include <cstdint>

namespace ntr {

// Inazuma Eleven 3 marks the shots that may send a teammate's shot on (bit 8 of byte 0x13 of its command.dat, the letter C).
// The three games give a technique the same number, so its list is read as it is: 23 of its 37 exist in IE1 and IE2.
bool match_chain_allowed(uint32_t technique);

// Where a shot passes a player. Pixels x 4096, as the game counts.
struct ChainPass {
    int64_t along = 0;  // from the shooter to the point of the line nearest to the player; negative: behind him
    int64_t aside = 0;  // from the player to that point
    int32_t x = 0, y = 0;
};
ChainPass match_chain_pass(int32_t from_x, int32_t from_y, int32_t to_x, int32_t to_y, int32_t x, int32_t y);

void match_chain_install_hooks();  // once, before the native mods; nothing at all without the setting

}  // namespace ntr
