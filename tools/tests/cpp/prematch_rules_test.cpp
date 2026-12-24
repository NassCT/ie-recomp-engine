// Who meets whom before a match (runtime/src/prematch_rules.h), and where the plates go (ntr/team_pitch.h).
#include <cmath>
#include <cstdio>

#include "../../../runtime/src/prematch_rules.h"

namespace {
int failures = 0;
void check(bool ok, const char* what) {
    if (!ok) std::printf("FAIL %s\n", what), failures++;
}
}  // namespace

int main() {
    using namespace ntr;
    // The "4-4-2" of Raimon against itself: everyone but the goalkeepers can meet someone, once.
    team::Formation f;
    const int spots[team::kEleven][3] = {{1, 80, 160}, {2, 32, 120}, {2, 64, 136}, {2, 96, 136}, {2, 128, 120}, {3, 32, 80},
                                         {3, 64, 96},  {3, 128, 80}, {3, 96, 96},  {4, 96, 64},  {4, 64, 64}};
    for (size_t i = 0; i < size_t(team::kEleven); i++) f.role[i] = uint8_t(spots[i][0]), f.x[i] = uint8_t(spots[i][1]), f.y[i] = uint8_t(spots[i][2]);
    const team::Formation both[2] = {f, f};
    int element[2][team::kEleven];
    for (int i = 0; i < team::kEleven; i++) element[0][i] = 3, element[1][i] = 1 + i % 4;
    const auto all = prematch::duels(both, element);
    bool seen[2][team::kEleven] = {};
    for (const PrematchDuel& d : all) {
        check(d.ours > 0 && d.theirs > 0, "no goalkeeper");
        check(!seen[0][d.ours] && !seen[1][d.theirs], "each once");
        seen[0][d.ours] = seen[1][d.theirs] = true;
        const int his = element[1][d.theirs];
        check(d.wins == (his == 2 ? 1 : his == 4 ? -1 : 0), "fire beats wood, earth beats fire");
    }
    if (all.size() < 8) std::printf("FAIL only %zu duels\n", all.size()), failures++;
    const int first = prematch::first_shown(all);
    check(first >= 0 && all[size_t(first)].wins == -1, "a duel that is lost shows first");
    check(prematch::first_shown({}) == -1, "no duel");
    element[0][5] = 0;  // nobody there
    for (const PrematchDuel& d : prematch::duels(both, element)) check(d.ours != 5, "an empty place meets nobody");

    const team::PitchBox box = {60, 560, 150, 520, 128, 86};
    const auto at = team::lay_drawing(f, box);
    for (size_t i = 0; i < at.size(); i++) {
        check(at[i].x >= box.left && at[i].x <= box.right && at[i].y >= box.top && at[i].y <= box.bottom, "on the pitch");
        for (size_t k = 0; k < i; k++)
            check(std::fabs(at[i].x - at[k].x) > box.wide - 7 || std::fabs(at[i].y - at[k].y) > box.high - 5, "no plate hides another");
    }
    check(at[0].x < at[2].x && at[2].x < at[6].x && at[6].x < at[9].x, "from our goal to theirs");
    if (!failures) std::printf("ok\n");
    return failures != 0;
}
