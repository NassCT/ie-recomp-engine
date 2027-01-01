// The slow fades of the games between two steps of the DS's (runtime/src/slow_fade.h).
#include "slow_fade.h"

#include <cmath>
#include <cstdio>

using namespace ntr;

static int failures = 0;
#define CHECK(x) \
    do { \
        if (!(x)) std::printf("%d: %s\n", __LINE__, #x), failures++; \
    } while (0)

// To black and back, a step every `pace` frames: the largest change from a frame to the next, past the first steps.
static float largest_change(int pace) {
    SlowFade f;
    float before = 0, most = 0;
    auto at = [&](int level, bool counted) {
        for (int i = 0; i < pace; i++) {
            const float now = f.frame(level);
            CHECK(now >= 0 && now <= 1);
            if (counted) most = std::max(most, std::fabs(now - before));
            before = now;
        }
    };
    at(0, false);
    for (int k = 1; k <= 16; k++) at(k, k > 2);
    CHECK(before == 1);
    at(16, true);
    at(16, true);
    for (int k = 15; k >= 0; k--) at(k, k < 15);
    CHECK(before == 0);
    return most;
}

int main() {
    for (const int pace : {3, 4, 8, 30}) CHECK(largest_change(pace) <= 1.0f / 16 / float(pace) + 0.0001f);
    CHECK(largest_change(2) == 1.0f / 16);   // quick enough: the game's steps
    CHECK(largest_change(31) == 1.0f / 16);  // too slow to be one
    {  // a fade that stops halfway: back to the game's level, and it stays there
        SlowFade f;
        for (int k = 0; k <= 8; k++)
            for (int i = 0; i < 8; i++) f.frame(k);
        float before = f.frame(8);
        for (int i = 0; i < 12; i++) {
            const float now = f.frame(8);
            CHECK(now <= before && before - now < 0.01f);
            before = now;
        }
        CHECK(before == 0.5f);
        CHECK(f.frame(7) == 7.0f / 16);  // it turns back: one step tells no pace
    }
    {  // a jump, and quick steps of several levels: the game's own
        SlowFade f;
        for (const int k : {0, 2, 5, 7, 10, 13, 15, 16})
            for (int i = 0; i < 2; i++) CHECK(f.frame(k) == float(k) / 16);
        for (int i = 0; i < 9; i++) CHECK(f.frame(4) == 0.25f);
    }
    if (!failures) std::puts("ok");
    return failures != 0;
}
