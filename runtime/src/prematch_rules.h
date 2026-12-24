// Who meets whom in a match, for the page before it (native_prematch.cpp): each of ours with the nearest rival, once the
// two formations are on the same pitch. Our own reckoning, for the elements: the game has no such list. Pure logic, tested alone by tools/tests/cpp/prematch_rules_test.cpp.
#pragma once

#include <algorithm>
#include <cstdlib>
#include <vector>

#include <ntr/native_prematch.h>

#include "match_choice.h"

namespace ntr::prematch {

constexpr int kFar = 64;  // more than this apart, they do not meet; the pitch is 112 wide in the cartridge's drawings

inline std::vector<PrematchDuel> duels(const team::Formation (&shape)[2], const int (&element)[2][team::kEleven]) {
    struct Pair {
        int far, ours, theirs;
    };
    std::vector<Pair> pairs;
    for (int a = 0; a < team::kEleven; a++) {
        for (int b = 0; b < team::kEleven; b++) {
            const auto &mine = shape[0], &his = shape[1];
            if (mine.role[size_t(a)] < 2 || his.role[size_t(b)] < 2 || !element[0][a] || !element[1][b]) continue;  // nor a goalkeeper
            // They face each other: the left of one is the right of the other, and the front of one the back of the other.
            const int across = std::abs(int(mine.x[size_t(a)]) + int(his.x[size_t(b)]) - 160);
            const int along = std::abs(int(mine.y[size_t(a)]) + int(his.y[size_t(b)]) - 224);
            const int far = across + along * 3 / 4;
            if (far <= kFar) pairs.push_back({far, a, b});
        }
    }
    std::stable_sort(pairs.begin(), pairs.end(), [](const Pair& p, const Pair& q) { return p.far < q.far; });
    std::vector<PrematchDuel> out;
    bool taken[2][team::kEleven] = {};
    for (const Pair& p : pairs) {
        if (taken[0][p.ours] || taken[1][p.theirs]) continue;
        taken[0][p.ours] = taken[1][p.theirs] = true;
        const int mine = element[0][p.ours], his = element[1][p.theirs];
        out.push_back({p.ours, p.theirs, match_choice::beats(mine, his) ? 1 : match_choice::beats(his, mine) ? -1 : 0});
    }
    std::sort(out.begin(), out.end(), [](const PrematchDuel& p, const PrematchDuel& q) { return p.ours < q.ours; });
    return out;
}

// The duel shown first: one we lose, else one we win.
inline int first_shown(const std::vector<PrematchDuel>& all) {
    for (const int wanted : {-1, 1})
        for (size_t i = 0; i < all.size(); i++)
            if (all[i].wins == wanted) return int(i);
    return all.empty() ? -1 : 0;
}

}  // namespace ntr::prematch
