// The offline tournament (docs/features/TOURNAMENT.md), without the engine: which matches of the cartridge are played.
#pragma once

#include <cstdint>
#include <vector>

namespace ntr::tournament {

struct Round {
    uint16_t match = 0;     // the record of games.dat
    uint16_t opponent = 0;  // its team
    int8_t delta = 0;       // the opponent's level, from the average of the player's team
};

constexpr int kRounds = 3;

// Three friendly matches of the cartridge (11 against 11, from the kick-off) against three teams, each stronger than the
// one before: around the player's level where the cartridge has some, else the nearest. Empty: the file is not one of these.
std::vector<Round> draw(const std::vector<uint8_t>& games, int team_level);

}  // namespace ntr::tournament
