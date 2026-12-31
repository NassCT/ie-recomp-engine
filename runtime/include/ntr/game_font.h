// The letters of the game's own fonts, for the pages that keep them ([video] theme = arcade): as dots, drawn at any size.
#pragma once

#include <cstdint>
#include <string>
#include <unordered_map>
#include <unordered_set>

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
// The letters of a font of the game ("FONT12") whose dots a mod changed while it kept the others: a translation drew its
// own there (Polish "ą" in the place of "à"), so their character no longer says what they show. None where its
// letters.txt does say it (game_text.h), nor in a font drawn again from A to Z.
const std::unordered_set<char32_t>& game_letters_redrawn(const std::string& font);

}  // namespace ntr
