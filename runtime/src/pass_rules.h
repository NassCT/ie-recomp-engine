// The rules of the page where a technique is passed on, of our own (native_pass.cpp): what it costs, why it is refused,
// and what the buttons and the mouse do. No memory of the game here, so that they are tested alone
// (tools/tests/cpp/pass_rules_test.cpp).
#pragma once

#include <algorithm>
#include <cstdint>
#include <iterator>
#include <type_traits>

#include <ntr/native_pass.h>

#include "team_rules.h"

namespace ntr::pass {

using enum ntr::team::Key;

constexpr int kKnown = 6, kLearned = 4;  // a player's techniques; from this one on, those learned
constexpr int kBasics = 4;               // the first techniques of the list are nobody's
constexpr int kHurried = 12;             // before and after a question: a second click is not for what is under it

// From the price of its manual: rounded to the hundred, the next one from 40 on; a manual never sold has its own.
constexpr int price_of(int manual) {
    if (manual <= 0) return 2000;
    const int hundreds = manual / 100;
    return (manual / 10 % 10 < 4 ? hundreds : hundreds + 1) * 100;
}

// What the game has now.
struct Facts {
    int money = 0, count = 0;
    uint16_t players[kPassPlayers] = {};
    uint16_t learned[kPassPlayers][kPassSlots] = {};
    bool form[kPassPlayers] = {};         // has another one to take
    int price[kPassSlots] = {};           // of the giver's
    bool never[kPassSlots] = {};          // of a kind that is not passed on
    uint16_t known[kKnown] = {};          // by the receiver
};

// The page, kept in the game's memory while it is open: plain numbers, no pointer.
struct Page {
    uint32_t mark = 0;
    uint8_t mode = 0, player = 0, giver = 0, receiver = 0;  // places in the team
    uint8_t technique = 0, to = 0, yes = 0;
    uint8_t weak = 0;                     // the game's answer, a bit for each technique of the giver
    uint8_t quiet = 0;                    // frames during which the mouse waits
    uint8_t told = 0;                     // the story knows how it ended
    int16_t frames = 0, leaving = 0;
    uint16_t done = 0;                    // who received: kept as they were, for the DS screens, which start over
    int32_t paid = 0;
    uint8_t entry[0xFC] = {};
};
static_assert(std::has_unique_object_representations_v<Page>);

struct Result {
    int sound = 0;                        // the game's number
    bool leave = false, pass = false;     // pass: paid for and learned, then the page closes
    bool form = false;                    // the player looked at takes their other form
    bool pair = false;                    // both are chosen: the game is asked about them
};
enum : int { kSoundOk = 1, kSoundBack = 4, kSoundMove = 8, kSoundNo = 9, kSoundLearn = 0x17 };

inline PassMode mode_of(const Page& p) { return PassMode(p.mode); }
inline void set(Page& p, PassMode mode) { p.mode = uint8_t(mode); }

inline bool gives(const Facts& f, int player) {
    return std::any_of(std::begin(f.learned[player]), std::end(f.learned[player]), [](uint16_t id) { return id > kBasics; });
}
// In the order the game looks at it.
inline PassWhy why(const Page& p, const Facts& f, int slot) {
    const uint16_t id = f.learned[p.giver][slot];
    if (!id) return PassWhy::None;
    if (std::find(std::begin(f.known), std::end(f.known), id) != std::end(f.known)) return PassWhy::Known;
    if (f.money < f.price[slot]) return PassWhy::Money;
    return f.never[slot] ? PassWhy::Never : PassWhy::Fine;
}
inline bool can_form(const Page& p, const Facts& f) {
    return f.form[p.player] && (mode_of(p) == PassMode::Giver || (mode_of(p) == PassMode::Receiver && p.player != p.giver));
}

inline void keep_in_range(Page& p, const Facts& f) {
    p.mode = std::min(p.mode, uint8_t(PassMode::Sure));
    const uint8_t last = uint8_t(std::max(f.count - 1, 0));
    p.player = std::min(p.player, last), p.giver = std::min(p.giver, last), p.receiver = std::min(p.receiver, last);
    p.technique = std::min<uint8_t>(p.technique, kPassSlots - 1), p.to = std::min<uint8_t>(p.to, kPassSlots - 1);
    p.quiet = std::min<uint8_t>(p.quiet, kHurried);
    if (p.told) return;  // it shows what was done as it closes
    if (mode_of(p) != PassMode::Giver && !gives(f, p.giver)) set(p, PassMode::Giver);
    if (mode_of(p) > PassMode::Receiver && p.giver == p.receiver) set(p, PassMode::Receiver);
    if (mode_of(p) > PassMode::Technique && why(p, f, p.technique) != PassWhy::Fine) set(p, PassMode::Technique);
}

inline Result back(Page& p) {
    switch (mode_of(p)) {
        case PassMode::Giver: return {.sound = kSoundBack, .leave = true};
        case PassMode::Receiver: p.player = p.giver; break;
        case PassMode::Technique: p.player = p.receiver; break;
        case PassMode::Sure: p.quiet = kHurried; break;
        case PassMode::Place: break;
    }
    set(p, PassMode(p.mode - 1));
    return {kSoundBack};
}

inline Result confirm(Page& p, const Facts& f) {
    switch (mode_of(p)) {
        case PassMode::Giver:
            if (!gives(f, p.player)) return {kSoundNo};
            p.giver = p.player;
            set(p, PassMode::Receiver);
            return {kSoundOk};
        case PassMode::Receiver:
            if (p.player == p.giver) return {kSoundNo};
            p.receiver = p.player;
            p.technique = f.learned[p.giver][0] ? 0 : 1, p.to = 0;
            set(p, PassMode::Technique);
            return {.sound = kSoundOk, .pair = true};
        case PassMode::Technique:
            if (why(p, f, p.technique) != PassWhy::Fine) return {kSoundNo};
            p.to = f.known[kLearned] && !f.known[kLearned + 1] ? 1 : 0;  // a free one first
            set(p, PassMode::Place);
            return {kSoundOk};
        case PassMode::Place:
            p.yes = 1;
            p.quiet = kHurried;
            set(p, PassMode::Sure);
            return {kSoundOk};
        case PassMode::Sure:
            if (!p.yes) return back(p);
            set(p, PassMode::Place);
            return {.sound = kSoundLearn, .leave = true, .pass = true};
    }
    return {};
}

inline Result press(Page& p, const Facts& f, uint16_t pressed, uint16_t repeated) {
    if (pressed & kA) return confirm(p, f);
    if (pressed & kB) return back(p);
    if (pressed & kX && mode_of(p) <= PassMode::Receiver) return can_form(p, f) ? Result{.sound = kSoundOk, .form = true} : Result{kSoundNo};
    const uint16_t keys = pressed | repeated;
    const int across = keys & (kRight | kR) ? 1 : keys & (kLeft | kL) ? -1 : 0, down = keys & kDown ? 1 : keys & kUp ? -1 : 0;
    switch (mode_of(p)) {
        case PassMode::Giver: case PassMode::Receiver:
            if (!across || f.count < 2) return {};
            p.player = uint8_t((p.player + across + f.count) % f.count);
            return {kSoundMove};
        case PassMode::Technique: case PassMode::Place: {
            uint8_t& line = mode_of(p) == PassMode::Technique ? p.technique : p.to;
            if (!down || line + down < 0 || line + down >= kPassSlots) return {};
            if (mode_of(p) == PassMode::Technique && !f.learned[p.giver][line + down]) return {};
            line = uint8_t(line + down);
            return {kSoundMove};
        }
        case PassMode::Sure:
            if (!across || bool(p.yes) == (across < 0)) return {};
            p.yes = across < 0;
            return {kSoundMove};
    }
    return {};
}

// The mouse on one of the page's areas (PassArea).
inline Result click(Page& p, const Facts& f, int area) {
    if (p.quiet) return {};
    const PassMode mode = mode_of(p);
    if (area >= kPassPlayer && area < kPassPlayer + f.count) {  // another receiver, until the question
        if (mode == PassMode::Sure) return {};
        if (mode > PassMode::Receiver && area - kPassPlayer == p.giver) return {kSoundNo};
        if (mode > PassMode::Receiver) set(p, PassMode::Receiver);
        p.player = uint8_t(area - kPassPlayer);
        return confirm(p, f);
    }
    if (area >= kPassGive && area < kPassGive + kPassSlots) {
        if ((mode != PassMode::Technique && mode != PassMode::Place) || !f.learned[p.giver][area - kPassGive]) return {};
        set(p, PassMode::Technique);
        p.technique = uint8_t(area - kPassGive);
        return confirm(p, f);
    }
    if (area >= kPassPlace && area < kPassPlace + kPassSlots) {
        if (mode != PassMode::Place) return {};
        p.to = uint8_t(area - kPassPlace);
        return confirm(p, f);
    }
    switch (area) {
        case kPassOk: return mode == PassMode::Sure ? Result{} : confirm(p, f);
        case kPassBack: return back(p);
        case kPassForm: return press(p, f, kX, 0);
        case kPassPrevious: case kPassNext:
            return mode <= PassMode::Receiver ? press(p, f, area == kPassNext ? kRight : kLeft, 0) : Result{};
        case kPassYes: case kPassNo:
            if (mode != PassMode::Sure) return {};
            p.yes = area == kPassYes;
            return confirm(p, f);
        default: return {};
    }
}

}  // namespace ntr::pass
