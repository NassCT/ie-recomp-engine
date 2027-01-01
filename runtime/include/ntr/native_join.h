// The new member ("Ajout de membre", IE1 and IE2), which the story opens when a player joins, as one page of the window
// (native_page.h). The cartridge's own screen goes on running under it: the page puts its cursor on a place and gives it
// the buttons, so who comes, who leaves and what the story learns are its own. The game's side is native_join.cpp, the
// drawing runtime/ui/join_page.h.
#pragma once

#include <string>
#include <vector>

#include <ntr/native_team.h>

namespace ntr {

inline constexpr int kJoinColumns = 6, kJoinRows = 4;  // of the club, as shown

enum JoinArea : int { kJoinBack = 1, kJoinOk, kJoinYes, kJoinNo, kJoinPlace = 0x100 };

struct JoinView {
    bool ready = false;
    float dark = 0;
    PageTheme theme = PageTheme::None;  // the look, as TeamView's
    TeamView sheet;  // the one who joins, compared with the member under the cursor
    bool known = false;
    std::vector<TeamPlayer> places;  // the free one first when there is one (no player), then the members; faces for those shown
    int place = 0, first_row = 0;
    int members = 0, most = 0;
    bool room = false, can_refuse = false;
    bool playing = false;  // the member under the cursor is one of the sixteen
    std::string question;  // the cartridge's, empty: none
    bool yes = false;
};

bool native_join_view(JoinView& out);
bool native_join_open();  // the page is over the cartridge's screen

}  // namespace ntr
