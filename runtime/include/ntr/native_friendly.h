// The friendly matches ("Matchs amicaux") as one page of the window (native_page.h): the whole tree of the teams, and
// how to play the chosen match. The cartridge's two screens go on running under it, one after the other, and do what the
// buttons ask. The game's side is native_friendly.cpp, the drawing runtime/ui/friendly_page.h.
#pragma once

#include <string>
#include <vector>

#include <ntr/native_page.h>
#include <ntr/native_team.h>

namespace ntr {

enum FriendlyArea : int { kFriendlyBack = 1, kFriendlyOk, kFriendlyYes, kFriendlyNo, kFriendlyWay = 0x10, kFriendlySpot = 0x100 };
enum class FriendlyKind { None, Start, Match, Chest };
// What the cartridge says over the page: a prize, a match that cannot start, or a question.
enum class FriendlyWord { None, Prize, Condition, MultiEmpty, MultiCrest, TooFew, Save };

struct FriendlySpot {
    FriendlyKind kind = FriendlyKind::None;
    int x = 0, y = 0;    // on the two DS screens side by side
    std::string name;    // of the team
    TeamPlayer crest;    // its picture alone
    bool known = false;  // the cartridge shows its crest
    bool open = false;   // it can be chosen
    int wins = 0, rank = 0;               // 1 to 3: B, A, S
    std::string prizes[2];                // of a chest, once taken: the second one for an S everywhere
    int links[4] = {-1, -1, -1, -1};
};

struct FriendlyView {
    bool ready = false;
    float dark = 0;
    PageTheme theme = PageTheme::None;  // the look, as TeamView's
    bool summit = false;  // the second tree, "Matchs au sommet"
    std::vector<FriendlySpot> spots;
    int spot = 0;           // under the cursor
    std::string condition;  // what the match asks for
    int teams = 1;          // of the multiplayer, three in IE2
    int way = -1;           // who plays: 0 our team, then these, then two consoles; -1: still choosing the match
    bool with = false;      // two consoles, `way` is the team they take
    FriendlyWord word = FriendlyWord::None;
    bool yes = true;    // the answer lit
    std::string prize;  // the one just won
    bool wait = false;  // its tune still plays: the cartridge does not go on before
};

bool native_friendly_view(FriendlyView& out);
bool native_friendly_open();  // the page is over the cartridge's screens

}  // namespace ntr
