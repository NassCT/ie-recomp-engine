// The training centre as pages of the window (native_page.h), Inabikari's in IE1 and Osaka's in IE2: the choice of a section,
// then what the team gained there. The game's side is native_osaka.cpp, the drawing
// runtime/ui/osaka_page.h.
#pragma once

#include <vector>

#include <ntr/native_page.h>
#include <ntr/native_team.h>

namespace ntr {

constexpr int kOsakaSections = 6;  // attack, defense, speed, technique, physique, mystery
constexpr int kOsakaFp = 7, kOsakaTp = 8;  // after the seven stats of the sheet

enum OsakaArea : int { kOsakaBack = 0x10, kOsakaGo, kOsakaSection = 0x20 };  // + the place in the list

// What a section raises, by the sheet's order of the stats; -1: only one.
struct OsakaStats {
    int first, second;
};
constexpr OsakaStats kOsakaRaises[kOsakaSections] = {{0, 1}, {3, -1}, {4, -1}, {1, 2}, {6, 5}, {kOsakaFp, kOsakaTp}};

struct OsakaView {
    bool ready = false, ie1 = false;
    float dark = 0;
    PageTheme theme = PageTheme::None;  // the look, as TeamView's
    bool done = false;  // the result
    struct Section {
        int id = 0;
        bool open = false;
    };
    std::vector<Section> sections;
    int chosen = 0;   // its place in the list
    int section = 0;  // of the result
    struct Player {
        TeamPlayer who;
        int before[2] = {}, gain[2] = {};
    };
    std::vector<Player> players;
};

bool native_osaka_view(OsakaView& out);
bool native_osaka_open();

}  // namespace ntr
