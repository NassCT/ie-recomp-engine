// The cartridge's name entry (a new game, the team's name, a search) as one page of the window (native_page.h): written on
// the player's own keyboard, or with the letters shown for a gamepad and the mouse. As the shirts' page it is over the
// cartridge's scene, which keeps the name, its rules and what comes next. The game's side is native_name.cpp, the drawing
// runtime/ui/name_page.h.
#pragma once

#include <string>
#include <vector>

#include <ntr/native_page.h>

namespace ntr {

enum NameArea : int { kNameBack = 1, kNameOk, kNameErase, kNameCapitals, kNameKey = 0x100 };

enum class NameUse { Player, Text, Team };  // of a new game; of a search; the team's
enum class NameKeyKind { Letter, Capitals, Accents, Space, Erase, Ok };

struct NameKey {
    NameKeyKind kind = NameKeyKind::Letter;
    int row = 0;
    float x = 0, width = 1;  // in keys of a letter
    std::string letter;
    int game_key = 0;        // its number in the cartridge's keyboard
};

constexpr int kNameRows = 5;

struct NameView {
    bool ready = false;
    float dark = 0;
    PageTheme theme = PageTheme::None;  // the look, as TeamView's
    NameUse use = NameUse::Player;
    std::vector<std::string> letters;  // of the name, one each
    int most = 0;
    bool refused = false;   // the game does not want this name
    bool can_leave = true;
    bool one_capital = false, capitals = false, accents = false;  // the next letter only, all of them
    std::vector<NameKey> keys;  // a click on one: kNameKey + its place here
    int cursor = -1;            // the key chosen
    float columns = 12;
};

bool native_name_view(NameView& out);
bool native_name_open();

}  // namespace ntr
