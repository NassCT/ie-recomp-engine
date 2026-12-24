// The match's display (runtime/src/match_choice.h, runtime/ui/match_plan.h): the states it knows, the elements, and where
// it goes in the picture. Built and run by tools/tests/test_native_match.py.
#include <cstdio>

#include "../../../runtime/src/match_choice.h"
#include "../../../runtime/ui/match_plan.h"

namespace {
int failures = 0;
void check(bool ok, const char* what) {
    if (!ok) std::printf("FAIL %s\n", what), failures++;
}
}  // namespace

int main() {
    using namespace ntr;
    // A duel, our shot, a block, a save; nothing else is a choice of the display.
    for (uint32_t s = 0; s < 0x60; s++) {
        const match_choice::Kind* k = match_choice::of_state(s);
        check((k != nullptr) == (s == 0xB || s == 0xD || s == 0x11 || s == 0x13), "states with a choice");
        check(match_choice::shown(s) == (k || s == 4), "states with the display");
        if (k) check(k->state == s, "its own state");
        check(!(match_choice::passing(s) && match_choice::shown(s)), "between two screens, not one of them");
        check(match_choice::replay(s) == (s == 0x3C || s == 0x3D), "after a goal");
        check(!(match_choice::replay(s) && (match_choice::passing(s) || match_choice::shown(s))), "a replay has no display");
    }
    // What the whistle says: the parts a match has are bits, 2 the second half, 4 and 8 extra time, 16 the shoot-out.
    const int halves = 0x2, all = 0x1E;
    check(match_choice::next_part(2, halves) == 3 && match_choice::next_part(5, halves) == match_choice::kNothing, "a match of two halves");
    check(match_choice::next_part(2, all) == 3 && match_choice::next_part(5, all) == 6 && match_choice::next_part(8, all) == 9 &&
              match_choice::next_part(11, all) == match_choice::kShootOut && match_choice::next_part(14, all) == match_choice::kNothing, "a match with everything");
    check(match_choice::next_part(5, 0x12) == match_choice::kShootOut && match_choice::next_part(8, 0x16) == match_choice::kShootOut, "a shoot-out without extra time, or with half of it");
    check(match_choice::half(1) == 1 && match_choice::half(2) == 1 && match_choice::half(3) == 2 && match_choice::half(5) == 2 && match_choice::half(7) == 3 &&
              match_choice::half(10) == 3 && match_choice::half(12) == 0, "the half on the clock");
    check(match_choice::of_state(0xB)->type == 0 && match_choice::of_state(0x11)->type == 2, "kinds of lists");
    // One element beats one other, in a circle of four.
    for (int a = 1; a <= 4; a++) {
        int beaten = 0;
        for (int b = 0; b <= 5; b++) beaten += match_choice::beats(a, b);
        check(beaten == 1 && !match_choice::beats(a, a), "one element beaten");
    }
    check(match_choice::beats(1, 4) && match_choice::beats(4, 3) && match_choice::beats(3, 2) && match_choice::beats(2, 1), "the circle");
    check(!match_choice::beats(0, 4) && !match_choice::beats(5, 4), "no element");

    // Inside the picture, the two players and the commands side by side, at every shape.
    const float shapes[][4] = {{0, 0, 1920, 1080}, {0, 0, 1280, 800}, {0, 0, 2560, 1080}, {0, 60, 1280, 720}, {0, 0, 640, 360}};
    for (const auto& s : shapes) {
        const ui::HudPlan p = ui::hud_plan(s[0], s[1], s[2], s[3]);
        check(p.unit > 0, "a size");
        check(p.x0 >= s[0] && p.x1 <= s[0] + s[2] && p.y0 >= s[1] && p.y1 <= s[1] + s[3], "inside the picture");
        check(p.middle_x0 - p.side_w >= s[0] && p.middle_x1 + p.side_w <= s[0] + s[2], "the players in the picture, clear of the commands");
        check(p.middle_x1 - p.middle_x0 >= 420 * p.unit, "room for two columns of commands");
        check(p.side_w >= 240 * p.unit, "room for a player");
        // Above the DS's boxes the band and two more plates still fit under the score.
        check(p.above < p.y1 && p.above - (179 + 134) * p.unit * 1.15f > s[1] + 62 * p.unit * 1.15f, "room above the DS's boxes");
        check(p.x0 - s[0] - (s[0] + s[2] - p.x1) < 0.5f && s[0] + s[2] - p.x1 - (p.x0 - s[0]) < 0.5f, "in the middle");
    }
    // A very wide picture keeps it near its middle.
    const ui::HudPlan wide = ui::hud_plan(0, 0, 2560, 1080);
    check(wide.x0 > 200, "not at the far ends of 21:9");
    std::printf("%s\n", failures ? "failed" : "ok");
    return failures != 0;
}
