// IE1's tournament ("Infos" of the field's menu) as one page of the window (native_page.h): who has beaten whom, and the
// next match. The game's side is native_bracket.cpp, the drawing runtime/ui/bracket_page.h.
#pragma once

#include <ntr/native_page.h>

namespace ntr {

constexpr int kBracketPlaces = 16, kBracketRounds = 4;

enum BracketArea : int { kBracketBack = 1 };

struct BracketTeam {
    const char* name = nullptr;  // none: the other one of the pair starts at the second round
    int wins = 0;                // rounds behind them
};

struct BracketView {
    bool ready = false;
    float dark = 0;
    PageTheme theme = PageTheme::None;  // the look, as TeamView's
    bool national = false;  // else the qualifiers
    int round = 0;          // the one to play, from 0; kBracketRounds: it is over
    int us = 0, against = -1;  // places
    BracketTeam team[kBracketPlaces];  // in pairs
};

bool native_bracket_view(BracketView& out);

}  // namespace ntr
