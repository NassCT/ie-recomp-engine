// The summary at the start of the game's save (docs/modding/IE2-SAVE.md from its offset 0x40): what the pages of the save
// and of the title show of it.
#pragma once

#include <cstdint>
#include <cstring>
#include <string>

#include <ntr/native_save.h>

#include "game_text.h"

#ifdef NTR_NATIVE_SCREENS  // the cartridges whose text game_text.h reads

namespace ntr::save {

struct Summary {
    static constexpr size_t kSize = 0x80;
    uint8_t bytes[kSize];
    explicit Summary(const void* from) { std::memcpy(bytes, from, kSize); }
    uint32_t frames() const { return uint32_t(bytes[0x10]) | uint32_t(bytes[0x11]) << 8 | uint32_t(bytes[0x12]) << 16 | uint32_t(bytes[0x13]) << 24; }
    int chapter() const { return bytes[0x14]; }
    int level() const { return bytes[0x15]; }
    int members() const { return bytes[0x17]; }
    std::string player() const { return game_text(bytes + 0x1C, 24); }
    std::string team() const { return game_text(bytes + 0x34, 16); }
    int face(int i) const { return bytes[0x58 + 2 * i] | bytes[0x59 + 2 * i] << 8; }  // a player's uid
};

inline void time_played(SaveCard& card, uint32_t frames) { card.hours = int(frames / 216000), card.minutes = int(frames / 3600 % 60); }

}  // namespace ntr::save

namespace ntr::native {

void summary_card(const save::Summary& s, uint32_t shirt, SaveCard& out);  // native_save.cpp

}  // namespace ntr::native

#endif
