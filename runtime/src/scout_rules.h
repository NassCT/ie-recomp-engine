// The rules of the page of the players found, of our own (native_scout.cpp): what the buttons and the mouse do. No memory
// of the game here, so that they are tested alone (tools/tests/cpp/scout_rules_test.cpp).
#pragma once

#include <algorithm>
#include <cstdint>
#include <type_traits>

#include <ntr/native_scout.h>

#include "team_rules.h"

namespace ntr::scout {

using enum ntr::team::Key;

constexpr int kHurried = 12;           // before and after a question: a second click is not for what is under it

// A player found, as the game writes one.
struct Found {
    uint32_t where = 0;
    uint16_t uid = 0;
    uint8_t club = 0, unused = 0, price = 0, rest[3] = {};  // `price`: a line of the list of prices, from 1
};
static_assert(sizeof(Found) == 12);

enum class End { No, Leave, Take, Again, Change };

// The page, kept in the game's memory while it is open: plain numbers, no pointer.
struct Page {
    uint32_t mark = 0;
    uint8_t mode = 0, count = 0, line = 0, yes = 0;
    uint8_t quiet = 0;                 // frames during which the mouse waits
    uint8_t members = 0;               // already in the team, a bit for each line
    uint8_t end = 0;                   // what the page does once it is closed (End)
    uint8_t unused = 0;
    int16_t frames = 0, leaving = 0;
    Found found[kScoutPlayers] = {};
    uint32_t entry[kScoutPlayers] = {};  // where the game has each one meanwhile
    uint16_t price[kScoutPlayers] = {};
    uint16_t unused2 = 0;
    int16_t stats[kScoutPlayers][8] = {};  // the level, then the stats
};
static_assert(std::has_unique_object_representations_v<Page>);

struct Result {
    int sound = 0;                     // the game's number
    End end = End::No;                 // the page closes
};
enum : int { kSoundOk = 1, kSoundBack = 4, kSoundTaken = 6, kSoundMove = 8, kSoundNo = 9 };

inline ScoutMode mode_of(const Page& p) { return ScoutMode(p.mode); }
inline ScoutWhy why(const Page& p, int points, int line) {
    if (p.members >> line & 1) return ScoutWhy::Member;
    return points < p.price[line] ? ScoutWhy::Points : ScoutWhy::Fine;
}

inline void keep_in_range(Page& p, int points) {
    p.mode = std::min(p.mode, uint8_t(ScoutMode::Again));
    p.count = std::min(p.count, uint8_t(kScoutPlayers));
    p.line = uint8_t(std::clamp<int>(p.line, 0, std::max(p.count - 1, 0)));
    p.quiet = std::min<uint8_t>(p.quiet, kHurried);
    p.end = std::min(p.end, uint8_t(End::Change));
    if (mode_of(p) == ScoutMode::Sure && !p.leaving && (!p.count || why(p, points, p.line) != ScoutWhy::Fine)) p.mode = uint8_t(ScoutMode::List);
}

inline Result ask(Page& p, ScoutMode mode) {
    p.mode = uint8_t(mode);
    p.yes = 1;
    p.quiet = kHurried;
    return {kSoundOk};
}

inline Result back(Page& p) {
    if (mode_of(p) == ScoutMode::List) return {kSoundBack, End::Leave};
    p.mode = uint8_t(ScoutMode::List);
    p.quiet = kHurried;
    return {kSoundBack};
}

inline Result confirm(Page& p, int points) {
    if (mode_of(p) == ScoutMode::List) {
        if (!p.count || why(p, points, p.line) != ScoutWhy::Fine) return {kSoundNo};
        return ask(p, ScoutMode::Sure);
    }
    if (!p.yes) return back(p);
    return mode_of(p) == ScoutMode::Sure ? Result{kSoundTaken, End::Take} : Result{kSoundOk, End::Again};
}

inline Result press(Page& p, int points, uint16_t pressed, uint16_t repeated) {
    if (pressed & kA) return confirm(p, points);
    if (pressed & kB) return back(p);
    const uint16_t keys = pressed | repeated;
    if (mode_of(p) != ScoutMode::List) {
        const int across = keys & kRight ? 1 : keys & kLeft ? -1 : 0;
        if (!across || bool(p.yes) == (across < 0)) return {};
        p.yes = across < 0;
        return {kSoundMove};
    }
    if (pressed & kX) return {kSoundOk, End::Change};
    if (pressed & kY) return ask(p, ScoutMode::Again);
    const int to = p.line + (keys & kDown ? 1 : keys & kUp ? -1 : 0);
    if (to == p.line || to < 0 || to >= p.count) return {};
    p.line = uint8_t(to);
    return {kSoundMove};
}

// The mouse on one of the page's areas (ScoutArea).
inline Result click(Page& p, int points, int area) {
    if (p.quiet) return {};
    const bool list = mode_of(p) == ScoutMode::List;
    if (area >= kScoutLook && area < kScoutLook + p.count) {
        if (!list || p.line == area - kScoutLook) return {};
        p.line = uint8_t(area - kScoutLook);
        return {kSoundMove};
    }
    if (area >= kScoutTake && area < kScoutTake + p.count) {
        if (!list) return {};
        p.line = uint8_t(area - kScoutTake);
        return confirm(p, points);
    }
    switch (area) {
        case kScoutOk: return list ? confirm(p, points) : Result{};
        case kScoutBack: return back(p);
        case kScoutAgain: return list ? ask(p, ScoutMode::Again) : Result{};
        case kScoutChange: return list ? Result{kSoundOk, End::Change} : Result{};
        case kScoutYes: case kScoutNo:
            if (list) return {};
            p.yes = area == kScoutYes;
            return confirm(p, points);
        default: return {};
    }
}

}  // namespace ntr::scout
