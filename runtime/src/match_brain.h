// The "legend" level of the match difficulty (match_brain.cpp), and what it shares with match_ai.cpp.
#pragma once

#include <cstdint>

namespace ntr {

class StateIo;

// The field of the match on now: where a player may be sent, the goals' middle, the goal lines (pixels).
struct MatchPitch {
    float left, right, goal_x, near_y, far_y;
    bool near_half(float y) const { return y < 0.5f * (near_y + far_y); }
};
MatchPitch match_pitch();
bool match_in_ram(uint32_t address);
bool match_order_is_free(uint32_t order);  // an ordinary run: never a duel, a kick or a set piece

// What the player who has the ball does now.
struct BrainMove {
    enum Kind { kKeep, kPass, kShoot } kind = kKeep;
    bool known = false;  // false: leave it to the game
    int receiver = -1;   // his slot
    float x = 0, y = 0;  // where the pass goes (pixels)
};
// A shot of a player now, by the game's own formulas (by slot).
struct BrainShot {
    static constexpr int kSteps = 6;
    float range = 0;            // pixels from the goal; 0: not asked, he is far from it
    float drain = 0;            // the part of his TP the keeper is likely to spend on it
    float chance[kSteps] = {};  // of beating the keeper from a sixth of the range, two sixths, ... all of it
    float at(float distance) const;
};
BrainMove match_brain_decide(uint32_t entry, const BrainShot* shots);  // `shots`: his team's, by slot

bool match_brain_dribble(uint32_t entry, float& x, float& y);   // where he runs if he keeps it
bool match_brain_in_range(uint32_t entry, float range);         // of the goal he attacks
float match_brain_distance(uint32_t entry);                     // from the middle of that goal (pixels)

// What it learns during the match.
void match_brain_watch(bool open_play);                               // every frame
void match_brain_answers(bool theirs, int role, float weights[3]);    // what a player answers in a duel, by his habits
float match_brain_price(uint32_t entry, float cost, bool counts);     // of TP now; `cost`: the part of his it takes
void match_brain_shot(int slot);
void match_brain_state(StateIo& io);

void match_brain_frame(bool rivals);  // every frame of open play: where the team's free players run

}  // namespace ntr
