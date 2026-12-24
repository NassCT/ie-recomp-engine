// The rules of a training spot's screens, of our own (native_train.cpp): where its prices and gains are in the
// cartridge's list, and what the buttons and the mouse do. No memory of the game here, so that they are tested alone
// (tools/tests/cpp/train_rules_test.cpp).
#pragma once

#include <algorithm>
#include <cstdint>
#include <iterator>
#include <type_traits>

#include <ntr/native_train.h>

#include "team_rules.h"

namespace ntr::train {

using enum ntr::team::Key;

constexpr int kSpots = 14;             // 1 to 7: a stat each, in the sheet's order; 8 to 14: the same, dearer
constexpr int kTimes = 20;             // the list's columns: how many times the player has trained
constexpr int kHurried = 12;           // before and after a question: a second click is not for what is under it

constexpr bool is_spot(int spot) { return spot >= 1 && spot <= kSpots; }
constexpr int stat_of(int spot) { return (spot - 1) % kTrainStats; }
constexpr bool hard(int spot) { return spot > kTrainStats; }

// TokkunData.dat: lines of twenty numbers. For each half of the spots a line of prices, then three of gains for each stat.
constexpr int price_at(int spot, int times) { return (hard(spot) ? 22 : 0) * kTimes + std::clamp(times, 0, kTimes - 1); }
constexpr int gain_at(int spot, int times, int luck) {
    return ((hard(spot) ? 22 : 0) + 1 + 3 * stat_of(spot) + luck) * kTimes + std::clamp(times, 0, kTimes - 1);
}
// Which of the three, from a number drawn under a hundred.
constexpr int luck_of(uint32_t drawn) { return drawn >= 90 ? 2 : drawn >= 70 ? 1 : 0; }

// What the game has now.
struct Facts {
    int money = 0;
    uint16_t players[kTrainPlayers] = {};  // 0: nobody
    int price[kTrainPlayers] = {};
};

// The page, kept in the game's memory while it is open: plain numbers, no pointer.
struct Page {
    uint32_t mark = 0;
    uint8_t mode = 0, spot = 0, player = 0, yes = 0;
    uint8_t quiet = 0;                 // frames during which the mouse waits
    uint8_t full = 0;
    uint16_t can = 0;                  // the game's answer, a bit for each player
    int16_t frames = 0, leaving = 0;
    uint16_t chosen = 0;               // who trains: told to the story as the page closes
    uint16_t trained = 0, other = 0;   // Done: the player, and their other form
    uint16_t unused = 0;
    uint8_t stat[kTrainPlayers] = {}, room[kTrainPlayers] = {}, level[kTrainPlayers] = {};
    int16_t before[8] = {}, after[8] = {};  // the level, then the stats
    // Done: their entries as they were, for the DS screen, which trains as it opens.
    uint8_t entry[2][0xFC] = {};
};
static_assert(std::has_unique_object_representations_v<Page>);

struct Result {
    int sound = 0;                     // the game's number
    bool leave = false;
    uint16_t train = 0;                // paid for, then the page closes
};
enum : int { kSoundOk = 1, kSoundBack = 4, kSoundMove = 8, kSoundNo = 9 };

inline TrainMode mode_of(const Page& p) { return TrainMode(p.mode); }
inline void set(Page& p, TrainMode mode) { p.mode = uint8_t(mode); }

inline int people(const Facts& f) {
    return int(std::count_if(std::begin(f.players), std::end(f.players), [](uint16_t uid) { return uid != 0; }));
}
inline TrainWhy why(const Page& p, const Facts& f, int player) {
    if (!(p.can >> player & 1)) return TrainWhy::Full;
    return f.money < f.price[player] ? TrainWhy::Money : TrainWhy::Fine;
}

inline void keep_in_range(Page& p, const Facts& f) {
    p.mode = std::min(p.mode, uint8_t(TrainMode::Done));
    p.player = uint8_t(std::clamp<int>(p.player, 0, std::max(people(f) - 1, 0)));
    p.quiet = std::min<uint8_t>(p.quiet, kHurried);
    if (mode_of(p) == TrainMode::Sure && why(p, f, p.player) != TrainWhy::Fine) set(p, TrainMode::List);
}

inline Result back(Page& p) {
    if (mode_of(p) == TrainMode::Done) return {.sound = kSoundOk, .leave = true};
    if (mode_of(p) == TrainMode::List) return {.sound = kSoundBack, .leave = true};
    set(p, TrainMode::List);
    p.quiet = kHurried;
    return {kSoundBack};
}

inline Result confirm(Page& p, const Facts& f) {
    switch (mode_of(p)) {
        case TrainMode::List:
            if (!f.players[p.player] || why(p, f, p.player) != TrainWhy::Fine) return {kSoundNo};
            p.yes = 1;
            p.quiet = kHurried;
            set(p, TrainMode::Sure);
            return {kSoundOk};
        case TrainMode::Sure:
            if (!p.yes) return back(p);
            set(p, TrainMode::List);
            return {.sound = kSoundOk, .leave = true, .train = f.players[p.player]};
        case TrainMode::Done: return back(p);
    }
    return {};
}

inline Result press(Page& p, const Facts& f, uint16_t pressed, uint16_t repeated) {
    if (pressed & kA) return confirm(p, f);
    if (pressed & kB) return back(p);
    const uint16_t keys = pressed | repeated;
    const int across = keys & kRight ? 1 : keys & kLeft ? -1 : 0, down = keys & kDown ? 1 : keys & kUp ? -1 : 0;
    if (mode_of(p) == TrainMode::Sure) {
        if (!across || bool(p.yes) == (across < 0)) return {};
        p.yes = across < 0;
        return {kSoundMove};
    }
    if (mode_of(p) != TrainMode::List || (!across && !down)) return {};
    const int column = p.player % kTrainColumns + (down ? 0 : across), to = p.player + (down ? down * kTrainColumns : across);
    if (column < 0 || column >= kTrainColumns || to < 0 || to >= people(f)) return {};
    p.player = uint8_t(to);
    return {kSoundMove};
}

// The mouse on one of the page's areas (TrainArea).
inline Result click(Page& p, const Facts& f, int area) {
    if (p.quiet) return {};
    if (area >= kTrainPick && area < kTrainPick + people(f)) {
        if (mode_of(p) != TrainMode::List) return {};
        p.player = uint8_t(area - kTrainPick);
        return confirm(p, f);
    }
    switch (area) {
        case kTrainOk: return mode_of(p) == TrainMode::Sure ? Result{} : confirm(p, f);
        case kTrainBack: return back(p);
        case kTrainYes: case kTrainNo:
            if (mode_of(p) != TrainMode::Sure) return {};
            p.yes = area == kTrainYes;
            return confirm(p, f);
        default: return {};
    }
}

}  // namespace ntr::train
