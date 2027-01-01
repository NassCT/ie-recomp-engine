// IE2's friendly matches won ("Performances") as one page of the window (native_page.h): the five who arrange them, as on
// the cartridge's screen, and the teams of the chosen one. The game's side is native_tally.cpp, the drawing
// runtime/ui/tally_page.h.
#pragma once

#include <string>
#include <vector>

#include <ntr/native_page.h>
#include <ntr/native_team.h>

namespace ntr {

constexpr int kTallyHosts = 5;

enum TallyArea : int { kTallyBack = 1, kTallyHost = 0x10 };

struct TallyHost {
    bool known = false;
    TeamPlayer who;
    int won = 0, matches = 0;
};

struct TallyTeam {
    bool known = false;  // the cartridge's tree shows it
    std::string name;
    TeamPlayer crest;  // its picture alone
    int wins = 0, rank = 0;  // 1 to 3: B, A, S
};

struct TallyView {
    PageTheme theme = PageTheme::None;
    bool ready = false;
    float dark = 0;
    int chosen = 0;
    TallyHost hosts[kTallyHosts];
    std::vector<TallyTeam> teams;  // of the chosen one
};

bool native_tally_view(TallyView& out);

}  // namespace ntr
