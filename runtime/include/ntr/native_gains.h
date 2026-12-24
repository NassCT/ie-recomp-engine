// What a match won gives (« Victory! ») as one page of the window (roadmap 4.9, docs/features/NATIVE-SCREENS.md). The
// DS's screen runs under it, works everything out and gives it; the page reads it (runtime/src/native_gains.cpp).
#pragma once

#include <string>
#include <vector>

#include <ntr/native_page.h>
#include <ntr/native_stats.h>
#include <ntr/native_team.h>

namespace ntr {

enum GainsArea { kGainsGoOn = 0x35 };

struct GainsItem {
    std::string name;
    int kind = 0;  // as ItemsView's
};

struct GainsPlayer {
    TeamPlayer who;
    int from = 0, level = 0;      // before the match, and as the bar moves
    float before = 0, now = 0;    // of the way from this level to the next, 0 to 1
    int fp = 0, fp_max = 0, tp = 0, tp_max = 0;  // what is left after the match: shown when there is room
    std::vector<TeamTechnique> learned;
};

struct GainsView : MatchScore {
    float dark = 0;               // opening or closing, 1: black
    bool counted = false;         // the figures no longer move
    int points = 0, fair_times = 0, fair_count = 0, fair = 0;  // of experience: the match's, then the fair play's, « times » by its count
    int prestige = 0, friendship = 0;
    std::vector<GainsItem> items;      // three at most
    std::vector<GainsPlayer> players;  // those of the match, 16 at most, 4 in a small one
};

void native_gains_install_hooks();        // before the native mods' (mods_apply)
bool native_gains_view(GainsView& view);  // false: it is not there
void native_gains_forget();               // another state of the game was loaded

}  // namespace ntr
