// The two screens of a training spot as one page of the window (roadmap 4.9, docs/features/NATIVE-SCREENS.md): who trains
// the spot's stat, with what it costs and how far each can still go, then what the training gave.
//
// The game's own screens (overlays 50 and 49 of IE1, 55 and 54 of IE2) do not run. The prices, the gains and the limits
// are the game's (runtime/src/native_train.cpp).
#pragma once

#include <string>

#include <ntr/native_page.h>
#include <ntr/native_team.h>

namespace ntr {

constexpr int kTrainPlayers = 16, kTrainColumns = 2;  // the team, on two columns
constexpr int kTrainStats = 7;                        // in the sheet's order

// The page's areas.
enum TrainArea {
    kTrainYes = 0x1A, kTrainNo = 0x1B,
    kTrainBack = 0x34, kTrainOk = 0x36,
    kTrainPick = 0x100,  // + place in the team: "this one?"
};

enum class TrainMode { List, Sure, Done };  // Done: what it gave
enum class TrainWhy { Fine, Money, Full };  // why not this one

struct TrainPlayer {
    TeamPlayer who;
    int stat = 0;   // the spot's, now
    int room = 0;   // what training can still add to it
    int price = 0;
    TrainWhy why = TrainWhy::Fine;
};

struct TrainView {
    bool ready = false;
    float dark = 0;
    PageTheme theme = PageTheme::None;  // the look, as TeamView's
    TrainMode mode = TrainMode::List;
    int stat = 0;                      // what is trained here
    bool hard = false;                 // one of the dearer spots, which give more
    TrainPlayer players[kTrainPlayers];
    int player = 0;
    bool yes = false;
    int money = 0;
    std::string money_word;            // what the cartridge calls them
    // Done.
    TeamPlayer who;
    int before[kTrainStats] = {}, after[kTrainStats] = {};
    bool full = false;                 // it gave less than it could have: as far as this player goes
};

// The page to draw now; false: it is not open.
bool native_train_view(TrainView& out);

}  // namespace ntr
