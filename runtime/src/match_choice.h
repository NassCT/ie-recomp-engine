// What the match's display (native_match.cpp) knows of the game's states without its memory. Pure logic, tested alone by
// tools/tests/cpp/match_hud_test.cpp.
#pragma once

#include <cstdint>

namespace ntr::match_choice {

constexpr uint32_t kDuel = 0xB;
constexpr int kFirstArea = 0x27;  // the first command's touch area; the list has 8, the first two the plain commands

// The states of the play screen in which our player chooses, and the kind of the game's list.
struct Kind {
    uint32_t state, type;  // 0 a duel, 1 a shot or a save, 2 a block
};
inline const Kind* of_state(uint32_t state) {
    static constexpr Kind kinds[] = {{kDuel, 0}, {0xD, 1}, {0x11, 2}, {0x13, 1}};
    for (const Kind& k : kinds)
        if (k.state == state) return &k;
    return nullptr;
}

// The whole display is drawn in these states. In the others of the play screen, only the score and the map while the DS has
// its board; nothing in a goal's replay.
inline bool shown(uint32_t state) { return state == 4 || of_state(state); }

// The play screen begins (0 to 2), or gives way to a duel's scene or to the time-out.
inline bool passing(uint32_t state) { return state <= 2 || state == 5 || state == 0x66; }

// After a goal: its replay, then the game's two buttons (go on, see it again).
inline bool replay(uint32_t state) { return state == 0x3C || state == 0x3D; }
constexpr uint32_t kPlay = 4, kPenalty = 0xF;

// At the whistle the game writes what follows across the field, or that the match is over; then someone speaks.
constexpr uint32_t kBreak = 0x29, kOver = 0x2B, kTold = 5;
inline bool whistle(uint32_t state) { return state == kBreak || state == kOver; }

// The periods go by three, before, during and after: the two halves from 0, extra time from 6, the shoot-out from 12.
constexpr int kShootOut = 12, kNothing = 15;
// 1 or 2 a half, 3 extra time, 0 the shoot-out.
inline int half(int period) { return period < 0 || period >= kShootOut ? 0 : period < 6 ? period / 3 + 1 : 3; }
// The period that follows a whistle, the match not being won: the first of the parts it has (`parts`, a bit each from 2).
inline int next_part(int period, int parts) {
    for (int next = (period / 3 + 1) * 3, i = period / 3 + 1; i <= 4; i++, next += 3)
        if (parts >> i & 1) return next;
    return kNothing;
}

// 1 wind, 2 wood, 3 fire, 4 earth: wind over earth over fire over wood over wind.
inline bool beats(int a, int b) { return a >= 1 && a <= 4 && b == (a == 1 ? 4 : a - 1); }

}  // namespace ntr::match_choice
