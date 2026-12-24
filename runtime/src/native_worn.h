// What the players wear, for the pages where it changes (native_equipment.cpp, native_shop.cpp).
#pragma once

#include <algorithm>
#include <iterator>

#include "equipment_rules.h"
#include "native_game.h"

#ifdef NTR_NATIVE_SCREENS

namespace ntr::native {

constexpr uint32_t kTeamGloves = 0x17C + 0x34;  // from the tables: our team's own

inline equipment::Thing worn_thing(uint32_t item, int count) {
    if (!item) return {};
    const Item it = item_at(item);
    equipment::Thing t{uint16_t(item), it.kind, uint8_t(count), {}};
    const ItemBonus bonus = item_bonus(it);
    std::copy(std::begin(bonus.stats), std::end(bonus.stats), t.gives);
    t.gives[7] = bonus.fp, t.gives[8] = bonus.tp;
    return t;
}

// What a player of the roster has on; whether they are a goalkeeper, with the team's gloves.
inline bool read_worn(uint32_t entry, equipment::Thing (&worn)[kEquipSlots]) {
    const bool keeper = rd16(entry + 0xF0u) & 0x80u;
    for (uint32_t i = 0; i < 3; i++) worn[i] = worn_thing(rd16(entry + 0x70u + 2 * i), 1);
    if (keeper) worn[equipment::kGloves] = worn_thing(rd16(tables() + kTeamGloves), 1);
    return keeper;
}

// As the cartridge's screen does it: what is worn goes back to the bag first. `item` 0: nothing in its place.
inline void put_on(const Game& game, uint32_t uid, uint32_t slot, uint32_t item) {
    if (slot == equipment::kGloves) {
        game(code::kWearGloves, {tables(), rd8(asked() + 0x68u), item ? item : equipment::kPlainGloves});
        return;
    }
    const bool wear = item != 0;  // the stats are worked out once, by the last of the two calls
    if (!item && slot == equipment::kBoots) item = equipment::kPlainBoots;
    game(code::kTakeOff, {tables(), uid, slot, !wear});
    if (item) game(code::kWear, {tables(), uid, item, slot, 1});
}

}  // namespace ntr::native
#endif
