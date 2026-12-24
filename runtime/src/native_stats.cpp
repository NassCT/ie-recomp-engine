// The statistics of a match (native_stats.h): the DS's screen read, and its only button.
//
// The screen is overlay 62 of IE1, 67 of IE2. Its object: +8 the state (4 and 5 it waits for the other console, 6 it
// shows, 8 it goes on). docs/features/NATIVE-SCREENS.md.
#include <ntr/native_stats.h>

#include <algorithm>
#include <optional>

#include <ntr/common.h>
#include <ntr/ie_mod_api.h>

#include "mod_hooks.h"
#include "native_game.h"

namespace ntr {

#ifdef NTR_NATIVE_SCREENS

using namespace native;

std::string presence_team_name(int team);  // discord.cpp
void match_stats_told();                   // speedrun_game.cpp

namespace {

constexpr uint32_t kClass = per_game(0x021690F8u, 0x0216C0F8u);
constexpr int kOverlay = kIe1 ? 62 : 67;
constexpr uint32_t kKeys = per_game(0x021674CCu, 0x0216A470u);      // (object, pressed): once a frame
constexpr uint32_t kSetState = per_game(0x02166F9Cu, 0x02169F88u);  // (object, state)
constexpr uint32_t kShows = 6, kGoesOn = 8;
constexpr uint32_t kSoundOk = 1;
constexpr uint16_t kA = 1, kB = 2;

constexpr uint32_t kClock = per_game(0x020CAC40u, 0x020CA380u);
constexpr uint32_t kWireless = kClock + 0x1A, kOver = kClock + 0x7D;
constexpr uint32_t kPeriod = kClock + per_game(0x7E, 0x7F);  // 1 the first half, 2 the break, 4 the second, 5, then 7 and 10 in extra time, 12 and more the shoot-out
constexpr uint32_t kScore = kClock + per_game(0x86, 0x88);
constexpr uint32_t kMatch = per_game(0x020E09E0u, 0x020E0300u) + 0x8420u, kPlaces = kMatch - 0x230u, kPlaceCount = 0x84;
// Each team's figures, 0x10 apart: +0 the frames with the ball, +4 and +6 its techniques, +0xB its shots.
constexpr uint32_t kFigures = kMatch + 0x15Cu, kKicks = kMatch + per_game(0x56C, 0x5B4);
// The goals: a ring of 32 for each team, 0x10 a goal (+0 the clock, +4 the player's place, +8 the period), by the
// pointer; then the first of each team, the last one written, the last one counted.
constexpr uint32_t kGoals = kMatch + per_game(0xBCC, 0xC30), kFirst = kMatch + per_game(0xC08, 0xC6C), kLast = kFirst + 0x10u;
constexpr uint32_t kRing = 32;

const int kOwner = 0;  // the hook's owner in the registry (the runtime)
bool g_ready = false, g_shown = false;

uint32_t object() {
    if (!g_ready || !pages_on()) return 0;
    const uint32_t manager = state().scenes(), p = manager ? rd32(manager + 0x80u) : 0;
    return valid(p) && rd32(p) == kClass && overlay_at(kClass) == kOverlay && !rd8(kWireless) ? p : 0;
}

int keys_before(IeHookCall* call, void*) {
    const uint32_t o = call->args[0];
    if (!o || o != object()) return IE_HOOK_CONTINUE;
    const Game game{*reinterpret_cast<Cpu*>(call->cpu)};
    const int area = take_page_area();
    if (rd32(o + 8) == kShows && ((call->args[1] & (kA | kB)) || area == kStatsGoOn)) {
        sound(game, kSoundOk);
        game(kSetState, {o, kGoesOn});
    }
    return IE_HOOK_SKIP;
}

// Who is at a place of the match, 0 for nobody.
uint32_t player_at(int place) {
    const uint32_t e = place >= 0 && place < int(kPlaceCount) ? rd32(kPlaces + 4 * uint32_t(place)) : 0;
    return valid(e) ? e : 0;
}

// The name, the element and the face; nothing for nobody.
bool read_player(uint32_t entry, TeamPlayer& p, int& unpacked, bool& ours) {
    const std::optional<game::Person> who = entry ? state().person(entry) : std::nullopt;
    if (!who) return false;
    ours = who->ours;
    p.uid = who->uid, p.element = who->element;
    p.name = letters_at(who->nickname_at, 16);
    unpacked += native_portrait(entry, ours ? PageTeam::Ours : PageTeam::Rivals, p, unpacked < 3);
    return true;
}

int half_of(int period) { return period <= 2 ? 1 : period <= 5 ? 2 : period <= 8 ? 3 : 4; }

void read_goals(StatsView& v, int& unpacked) {
    const uint32_t goals = rd32(kGoals);
    if (!valid(goals)) return;
    for (uint32_t side = 0; side < 2; side++) {
        const int first = int32_t(rd32(kFirst + 4 * side)), last = int32_t(rd32(kLast + 4 * side));
        if (first < 0 || last < 0) continue;
        for (uint32_t n = 0, i = uint32_t(first) % kRing;; n++, i = (i + 1) % kRing) {
            const uint32_t at = goals + (side * kRing + i) * 0x10u;
            const int period = rd8(at + 8);
            StatsGoal goal;
            bool ours = false;
            if (period < 12 && read_player(player_at(int16_t(rd16(at + 4))), goal.who, unpacked, ours)) {
                goal.side = int(side), goal.own = ours != (side == 0);
                goal.half = half_of(period), goal.seconds = int(std::min<uint32_t>(rd32(at) / 30, 5999));
                v.goals.push_back(std::move(goal));
            }
            if (i == uint32_t(last) % kRing || n + 1 >= kRing) break;
        }
    }
    std::stable_sort(v.goals.begin(), v.goals.end(), [](const StatsGoal& a, const StatsGoal& b) {
        return a.half != b.half ? a.half < b.half : a.seconds < b.seconds;
    });
}

void read_tired(StatsView& v, int& unpacked) {
    std::vector<std::pair<float, uint32_t>> all;
    for (int i = 0; i < 16; i++) {
        const uint32_t e = player_at(i), at = e ? rd32(e + 0xE8u) : 0;
        if (!valid(at) || (!rd32(at) && !rd32(at + 4))) continue;  // on the bench
        const int fp = int16_t(rd16(e + 0x94u)), most = rd16(e + 0xD0u);
        if (most > 0 && fp < most) all.push_back({float(fp) / float(most), e});
    }
    std::stable_sort(all.begin(), all.end(), [](const auto& a, const auto& b) { return a.first < b.first; });
    for (const auto& [share, e] : all) {
        StatsTired t;
        bool ours = false;
        if (v.tired.size() >= 4) break;
        if (!read_player(e, t.who, unpacked, ours) || !ours) continue;
        t.fp = int16_t(rd16(e + 0x94u)), t.most = rd16(e + 0xD0u);
        v.tired.push_back(std::move(t));
    }
}

}  // namespace

void read_match_score(MatchScore& v) {
    for (uint32_t side = 0; side < 2; side++) {
        v.team[side] = presence_team_name(int(side));
        crest(team_crest(side), v.crest[side]);
        v.score[side] = rd8(kScore + side);
        v.kicks[side] = rd8(kPeriod) >= 12 ? int(rd32(kKicks + 4 * side)) : -1;
    }
}

bool read_last_goal(StatsGoal& goal) {
    StatsView v;
    int unpacked = 0;
    read_goals(v, unpacked);
    if (v.goals.empty() || int(v.goals.size()) != rd8(kScore) + rd8(kScore + 1)) return false;
    goal = std::move(v.goals.back());
    return true;
}

void native_stats_install_hooks() {
    if (g_ready || modhooks::locked()) return;
    const std::string where = hook_place(kOverlay, kKeys);
    modhooks::Target target;
    std::string error;
    g_ready = modhooks::resolve(where, target, error) && modhooks::add(&kOwner, target, IE_HOOK_PRE, keys_before, nullptr) >= 0;
    if (!g_ready) NTR_LOG("[stats] no hook on %s %s\n", where.c_str(), error.c_str());
}


bool native_stats_view(StatsView& v) {
    const uint32_t o = object();
    if (!o) {
        if (g_shown) drop_page_areas();  // a click made as it closed is not for the next page
        g_shown = false;
        return false;
    }
    g_shown = true;
    v.dark = rd32(o + 8) < 4 ? 1 : 1 - gpu2d_light();
    if (v.dark >= 1) return true;
    const int period = rd8(kPeriod);
    v.over = rd8(kOver) != 0, v.extra = period >= 5 && (!v.over || period > 5);
    if (v.over) match_stats_told();
    read_match_score(v);
    int unpacked = 0;
    uint32_t held[2];
    for (uint32_t side = 0; side < 2; side++) {
        const uint32_t at = kFigures + side * 0x10u;
        held[side] = rd32(at);
        v.techniques[side] = rd16(at + 4) + rd16(at + 6), v.shots[side] = rd8(at + 0xBu);
    }
    if (const uint64_t all = uint64_t(held[0]) + held[1]) {
        v.possession[0] = int((uint64_t(held[0]) * 100 + all / 2) / all);
        v.possession[1] = 100 - v.possession[0];
    }
    read_goals(v, unpacked);
    if (!v.over) read_tired(v, unpacked);
    return true;
}

#else

void native_stats_install_hooks() {}
bool native_stats_view(StatsView&) { return false; }

#endif

}  // namespace ntr
