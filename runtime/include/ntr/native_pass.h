// "Passing on a technique" as one page of the window (roadmap 4.9, docs/features/NATIVE-SCREENS.md): the story lets a
// player teach another one of the two techniques they learned, for points. Who gives, who receives, which one, and where
// it goes.
//
// The game's own screens (overlays 54 and 53 of IE1, 59 and 58 of IE2) do not run. The prices and what is refused are the
// game's (runtime/src/native_pass.cpp).
#pragma once

#include <string>

#include <ntr/native_page.h>
#include <ntr/native_team.h>

namespace ntr {

constexpr int kPassPlayers = 16;
constexpr int kPassSlots = 2;  // what a player can learn besides their own four: given from, and received in

// The page's areas.
enum PassArea {
    kPassPrevious = kPagePrevious, kPassNext = kPageNext,
    kPassYes = 0x1A, kPassNo = 0x1B,
    kPassBack = 0x34, kPassOk = 0x36, kPassForm = 0x3A,
    kPassGive = 0x40,    // + technique of the one who gives
    kPassPlace = 0x48,   // + place of the one who receives
    kPassPlayer = 0x60,  // + player
};

// What is being chosen; Sure: yes or no.
enum class PassMode { Giver, Receiver, Technique, Place, Sure };
enum class PassWhy { Fine, None, Known, Money, Never };  // why this technique cannot be given

struct PassSlot {
    bool known = false;
    TeamTechnique what;
};

struct PassView {
    bool ready = false;
    float dark = 0;
    PageTheme theme = PageTheme::None;  // the look, as TeamView's
    PassMode mode = PassMode::Giver;
    TeamPlayer players[kPassPlayers];
    bool gives[kPassPlayers] = {};     // knows something to give
    int count = 0, player = 0;         // the one looked at
    int giver = -1, receiver = -1;     // chosen, or looked at to be; -1: not yet
    bool other_form = false;           // the one looked at can change form
    PassSlot give[kPassSlots], place[kPassSlots];
    int price[kPassSlots] = {};
    PassWhy why[kPassSlots] = {};
    int technique = 0, to = 0;
    bool weak = false;                 // the game thinks the receiver too weak for it
    bool yes = false;
    bool done = false;                 // nothing is asked any more: the page closes on what was learned
    std::string about;                 // the cartridge's words on the technique
    int money = 0;
    std::string money_word;            // what the cartridge calls them
};

// The page to draw now; false: it is not open.
bool native_pass_view(PassView& out);

}  // namespace ntr
