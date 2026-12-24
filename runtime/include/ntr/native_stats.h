// The statistics at half time and at the end of a match as one page of the window (roadmap 4.9, docs/features/
// NATIVE-SCREENS.md). The DS's screen runs under it and goes on when the page is told to (runtime/src/native_stats.cpp).
#pragma once

#include <string>
#include <vector>

#include <ntr/native_page.h>
#include <ntr/native_team.h>

namespace ntr {

enum StatsArea { kStatsGoOn = 0x35 };

struct StatsGoal {
    int side = 0;       // whose list it is in: 0 ours
    TeamPlayer who;
    bool own = false;   // by a player of the other team
    int half = 0;       // 1 or 2, 3 and 4 in extra time
    int seconds = 0;    // of the match's clock, in that half
};

struct StatsTired {
    TeamPlayer who;
    int fp = 0, most = 1;
};

// The teams and the score of the match just played: native_gains.h has them too.
struct MatchScore {
    std::string team[2];
    TeamPlayer crest[2];  // their picture only
    int score[2] = {}, kicks[2] = {-1, -1};  // the penalty shoot-out, -1: none
};

struct StatsView : MatchScore {
    float dark = 0;     // opening or closing, 1: black
    bool over = false;  // the match is
    bool extra = false;  // extra time was played, or is about to be
    int shots[2] = {}, techniques[2] = {}, possession[2] = {};  // possession in %, both 0 when nobody had the ball
    std::vector<StatsGoal> goals;    // in their order
    std::vector<StatsTired> tired;   // ours, the weakest first, before another half only
};

void read_match_score(MatchScore& score);
bool read_last_goal(StatsGoal& goal);  // false: the game has not written it down
void native_stats_install_hooks();        // before the native mods' (mods_apply)
bool native_stats_view(StatsView& view);  // false: it is not there

}  // namespace ntr
