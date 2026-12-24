// What the closed online services gave, as one page of the window (native_page.h) in the place of the title's Multiplayer
// menu: the things and the players of the Nintendo Wi-Fi Connection, and IE2's link with its other version. The other lines
// of that menu need a second console. The game's side is native_extras.cpp, the drawing runtime/ui/extras_page.h.
#pragma once

#include <string>

#include <ntr/native_page.h>
#include <ntr/native_team.h>

namespace ntr {

constexpr int kExtraItems = 12, kExtraPlayers = 8, kExtraOthers = 52;

enum ExtrasArea : int { kExtrasBack = 0x10, kExtrasAdd, kExtrasLine = 0x20 };  // + the line: 0 the gifts, 1 the link

struct ExtrasView {
    bool ready = false;
    float dark = 0;
    struct Item {
        int kind = 0;  // as page_item_icon has them, 0: none
        std::string name;
    };
    Item items[kExtraItems];
    TeamPlayer players[kExtraPlayers];
    int item_count = 0, player_count = 0;
    bool has_link = false;  // the game lists it, from a moment of the story on
    bool have[2] = {};      // the save has them already
    int line = 0;
    bool saving = false;    // the cartridge is at it
};

bool native_extras_view(ExtrasView& out);
bool native_extras_open();

}  // namespace ntr
