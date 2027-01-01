// The search for new players as one page of the window (roadmap 4.9, docs/features/NATIVE-SCREENS.md): the players found,
// with what each one is worth and asks for, then one is chosen. The same page serves the recruiting and the transfers.
//
// The game's own screens (overlays 35 and 75, 19 and 70 of IE1; 40 and 82, 19 and 75 of IE2) do not run. Who is found,
// the levels and the prices are the game's (runtime/src/native_scout.cpp).
#pragma once

#include <string>

#include <ntr/native_page.h>
#include <ntr/native_team.h>

namespace ntr {

constexpr int kScoutPlayers = 5;  // the most a search finds

// The page's areas.
enum ScoutArea {
    kScoutYes = 0x1A, kScoutNo = 0x1B,
    kScoutBack = 0x34, kScoutOk = 0x36,
    kScoutAgain = 0x38,          // others, with the same conditions
    kScoutChange = 0x39,         // back to the conditions
    kScoutLook = 0x100,          // + line: shown
    kScoutTake = 0x110,          // + line: "this one?"
};

enum class ScoutMode { List, Sure, Again };       // the two questions: this player, others in their place
enum class ScoutWhy { Fine, Points, Member };     // why not this one

struct ScoutPlayer {
    TeamPlayer who;
    int price = 0;
    ScoutWhy why = ScoutWhy::Fine;
};

struct ScoutView {
    bool ready = false;
    float dark = 0;
    PageTheme theme = PageTheme::None;  // the look, as TeamView's
    bool ending = false;               // something is chosen: whoever found them has a last word, over the page
    bool transfer = false;             // else the recruiting
    ScoutMode mode = ScoutMode::List;
    ScoutPlayer players[kScoutPlayers];
    int count = 0, line = 0;
    bool yes = false;
    int points = 0;
    std::string points_word;           // what the cartridge calls them
    TeamView sheet;                    // of the player shown
    std::string from;                  // their school or their club
};

// The page to draw now; false: it is not open.
bool native_scout_view(ScoutView& out);

}  // namespace ntr
