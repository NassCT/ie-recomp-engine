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
constexpr uint32_t kPenalty = 0xF;

// 1 wind, 2 wood, 3 fire, 4 earth: wind over earth over fire over wood over wind.
inline bool beats(int a, int b) { return a >= 1 && a <= 4 && b == (a == 1 ? 4 : a - 1); }

}  // namespace ntr::match_choice
