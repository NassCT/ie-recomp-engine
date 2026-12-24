// Where the match's display goes in the picture of the game (match_hud.h). Pure, tested alone by
// tools/tests/cpp/match_hud_test.cpp.
#pragma once

#include <algorithm>

namespace ntr::ui {

struct HudPlan {
    float unit = 1;                        // pixels for one of the 720 lines the display is thought in
    float x0 = 0, x1 = 0, y0 = 0, y1 = 0;  // inside the margins
    float middle_x0 = 0, middle_x1 = 0;    // the commands, between the two players
    float card_w = 0;                      // a player's plate
    float above = 0;                       // the bottom of the plates while the DS's own boxes are under them
};
constexpr float kBoxesTop = 130.0f / 192;  // where the DS's boxes and their line of text begin

inline HudPlan hud_plan(float at_x, float at_y, float at_w, float at_h) {
    HudPlan p;
    p.unit = std::min(at_h / 720, at_w / 1100);
    const float w = std::min(at_w, at_h * 1.95f), x = at_x + (at_w - w) / 2;  // on a very wide picture it stays near the eyes
    p.x0 = x + 22 * p.unit, p.x1 = x + w - 22 * p.unit;
    p.y0 = at_y + 14 * p.unit, p.y1 = at_y + at_h - 16 * p.unit;
    p.above = at_y + at_h * kBoxesTop;
    p.card_w = std::min((p.x1 - p.x0) * 0.255f, 330 * p.unit);
    p.middle_x0 = p.x0 + p.card_w + 18 * p.unit, p.middle_x1 = p.x1 - p.card_w - 18 * p.unit;
    return p;
}

}  // namespace ntr::ui
