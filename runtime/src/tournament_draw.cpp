#include <ntr/tournament.h>

#include <algorithm>
#include <cstdlib>
#include <iterator>
#include <optional>

namespace ntr::tournament {

namespace {

constexpr size_t kRecord = 48;
// Fields of a record: docs/modding/IE2-DATA.md.
constexpr size_t kOpponent = 0x00, kLevel = 0x03, kRule = 0x0A, kHalf = 0x0C, kFriendly = 0x0D, kFlags = 0x10;
constexpr uint8_t kElevenASide = 1;
constexpr uint8_t kNoPresentation = 1;
constexpr int8_t kDelta[kRounds] = {-2, 1, 4};

struct Match {
    uint16_t record, opponent;
    int level;
};

}  // namespace

std::vector<Round> draw(const std::vector<uint8_t>& games, int team_level) {
    std::vector<Match> all;
    for (size_t at = 0; at + kRecord <= games.size(); at += kRecord) {
        const uint8_t* m = &games[at];
        const uint16_t opponent = uint16_t(m[kOpponent] | m[kOpponent + 1] << 8);
        if (!opponent || !m[kLevel] || m[kLevel] > 99 || m[kRule] != kElevenASide || m[kHalf] != 1 || m[kFriendly] != 1 || m[kFlags] & kNoPresentation) continue;
        if (std::any_of(all.begin(), all.end(), [&](const Match& o) { return o.opponent == opponent; })) continue;
        all.push_back({uint16_t(at / kRecord), opponent, m[kLevel]});
    }
    std::stable_sort(all.begin(), all.end(), [](const Match& a, const Match& b) { return a.level < b.level; });
    std::vector<Round> out;
    size_t from = 0;
    for (int k = 0; k < kRounds; k++) {
        // The nearest level to the one wanted, above the round before and with enough stronger teams after it.
        std::optional<size_t> best;
        for (size_t i = from; i < all.size(); i++) {
            int stronger = 0;
            for (size_t j = i + 1; j < all.size(); j++) stronger += all[j].level > all[j - 1].level;
            if (stronger < kRounds - 1 - k) break;
            const int wanted = team_level + kDelta[k];
            if (!best || std::abs(all[i].level - wanted) < std::abs(all[*best].level - wanted)) best = i;
        }
        if (!best) return {};
        out.push_back({all[*best].record, all[*best].opponent, kDelta[k]});
        from = *best + 1;
        while (from < all.size() && all[from].level == all[*best].level) from++;
    }
    return out;
}

}  // namespace ntr::tournament
