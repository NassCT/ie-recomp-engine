// The menu's "Equipment" screen as one page of the window (roadmap 4.9, docs/features/NATIVE-SCREENS.md): the team on a
// line, what the chosen player wears with their stats, and what the bag has for the chosen place, with what each thing
// would change.
//
// The game's own screen (overlay 41 of IE1) does not run. Who can wear what is the game's (runtime/src/native_equipment.cpp).
#pragma once

#include <cstdint>
#include <string>

#include <ntr/native_page.h>
#include <ntr/native_team.h>

namespace ntr {

constexpr int kEquipLines = 7;    // of the bag, shown at once, under what is worn
constexpr int kEquipPlayers = 16;
constexpr int kEquipSlots = 4;    // boots, two accessories, and the gloves of the goalkeepers
constexpr int kEquipStats = 9;    // the seven stats in the sheet's order, then FP and TP
constexpr int kEquipOptions = 4;  // take off, items, techniques, formation

// The page's areas.
enum EquipArea {
    kEquipPrevious = kPagePrevious, kEquipNext = kPageNext,
    kEquipBack = 0x34, kEquipOk = 0x36, kEquipOptionsOpen = 0x37, kEquipPlayerBefore = 0x38, kEquipPlayerAfter = 0x39, kEquipBest = 0x3B,
    kEquipYes = 0x1A, kEquipNo = 0x1B,
    kEquipOption = 0x40,  // + line of the menu
    kEquipSlot = 0x50,    // + place
    kEquipPlayer = 0x60,  // + player
    kEquipWear = 0x2000,  // + line of the bag
    kEquipOver = 0x2200,  // + line: the mouse is over it, what it would change shows
};

enum class EquipMode { Slots, List, Options, Best };

struct EquipItem {
    int item = 0;    // 0: nothing
    std::string name;
    int kind = 0;    // 22 boots, 23 gloves, 24 bracelet, 25 pendant
    int count = 0;
    int change[kEquipStats] = {};  // against what is worn
};

struct EquipView {
    bool ready = false;
    float dark = 0;
    PageTheme theme = PageTheme::None;  // the look, as TeamView's
    EquipMode mode = EquipMode::Slots;
    TeamPlayer players[kEquipPlayers];
    int count = 0, player = 0;
    bool alone = false;             // one of the reserve: no other player nor screen from here
    bool bag_open = true;           // Items can be opened from here
    bool keeper = false;            // the gloves' place shows
    EquipItem worn[kEquipSlots];
    int slot = 0;
    EquipItem shown[kEquipLines];
    int lines = 0, scroll = 0, line = 0;
    std::string about;              // the cartridge's words on the chosen thing
    int stats[kEquipStats] = {};
    int change[kEquipStats] = {};   // what the chosen line would do, or all of `best`
    EquipItem best[kEquipSlots];    // better than what is worn, 0: nothing is
    bool can_best = false, yes = false;
    bool can_take_off = false;
    int option = 0;
    float fresh = 0;                // something has just been put on or taken off, 1 to 0
};

// The page to draw now; false: it is not open.
bool native_equipment_view(EquipView& out);

}  // namespace ntr
