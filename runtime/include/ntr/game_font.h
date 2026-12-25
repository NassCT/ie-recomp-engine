// The letters of the game's own fonts, for the pages that keep them ([video] theme = arcade): as dots, drawn at any size.
#pragma once

#include <cstdint>
#include <unordered_map>

namespace ntr {

struct GameLetter {
    int left = 0, width = 0, advance = 0;
    uint16_t rows[16] = {};  // from the top, the leftmost dot in bit 0
};

struct GameFont {
    int top = 0, bottom = 0;  // of a capital letter
    std::unordered_map<char32_t, GameLetter> letters;
};

enum class GameFace { Plain, Bold, Small };  // 12 dots high twice, then 8
// Read once from the cartridge; nullptr: a game or a language whose letters are not known.
const GameFont* game_font(GameFace face);

}  // namespace ntr
