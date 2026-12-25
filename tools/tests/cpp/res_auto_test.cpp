// runtime/src/res_auto.h on its own: compiled and run by tools/tests/test_res_auto.py.
// A simulated processor: each shown frame takes rest + cost * scale² of work (ms), with some
// noise, the second part being what the host reports as drawn at the 3D resolution; a hidden
// cost (not reported) can be added to make the prediction wrong. The clock is the frames' own:
// one DS frame per frame, or the work when it is longer (the game falls behind). Prints one
// line per failed check and exits with 1 if any failed.
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <functional>

#include "res_auto.h"

namespace {

using ntr::AutoResolution;

constexpr uint64_t kFrameNs = 1000000000ull * 263 * 2130 / 33513982;
int g_failures = 0;

void expect(bool ok, const char* what) {
    if (!ok) {
        std::printf("FAIL: %s\n", what);
        g_failures++;
    }
}

uint32_t g_seed = 4321;
double random01() {
    g_seed = g_seed * 1664525u + 1013904223u;
    return (g_seed >> 8) / double(1 << 24);
}

struct Machine {
    double rest_ms = 3, cost_ms = 0.4;  // per frame: rest + cost * scale²
    double hidden_ms = 0;               // per frame, * scale², not reported as scaled
    bool drew_3d = true;
};

struct Result {
    int changes = 0, ups = 0, downs = 0;
    int final_scale = 0, highest = 0, lowest = 99;
    double first_at_s = -1;    // when the scale first became `goal` (s)
    double over_share = 0;     // share of the time with frames longer than a frame
};

// Runs `seconds`; `machine_at(t)` may change the machine over time; `goal` for first_at_s.
Result simulate(double seconds, const std::function<Machine(double)>& machine_at, int goal, int start = 2,
                int max_scale = 8, uint64_t budget_ns = 0) {
    AutoResolution res;
    uint64_t now = 0;
    res.configure(now, start, max_scale);
    Result r;
    uint64_t over_ns = 0;
    int frame = 0;
    while (now < uint64_t(seconds * 1e9)) {
        const Machine m = machine_at(now / 1e9);
        const int s = res.scale();
        const double noise = 0.9 + 0.2 * random01();
        const double scaled = m.cost_ms * s * s * noise, hidden = m.hidden_ms * s * s * noise;
        const double work = m.rest_ms * noise + scaled + hidden;
        const uint64_t work_ns = uint64_t(work * 1e6);
        const uint64_t took = std::max(work_ns, kFrameNs);
        if (work_ns > kFrameNs) over_ns += took;
        now += took;
        const bool drew = m.drew_3d && frame % 2 == 0;  // the game draws its 3D at 30 frames/s
        frame++;
        if (res.frame(now, work_ns, uint64_t(scaled * 1e6), drew, s, kFrameNs, budget_ns)) {
            r.changes++;
            (res.scale() > s ? r.ups : r.downs)++;
            if (res.scale() == goal && r.first_at_s < 0) r.first_at_s = now / 1e9;
        }
        r.highest = std::max(r.highest, res.scale());
        r.lowest = std::min(r.lowest, res.scale());
    }
    r.final_scale = res.scale();
    r.over_share = over_ns / (seconds * 1e9);
    return r;
}

Machine fixed(double rest, double cost, double hidden = 0) {
    Machine m;
    m.rest_ms = rest;
    m.cost_ms = cost;
    m.hidden_ms = hidden;
    return m;
}

}  // namespace

int main() {
    // A good PC: ×4 costs 3 + 6.4 ms (56 % of a frame), ×6 would cost 17.4 ms: Auto climbs to ×4
    // in two steps and stays there for ten minutes.
    {
        const Result r = simulate(600, [](double) { return fixed(3, 0.4); }, 4);
        std::printf("good PC: x%d, %d changes, x4 after %.1f s\n", r.final_scale, r.changes, r.first_at_s);
        expect(r.final_scale == 4, "good PC: settles at x4");
        expect(r.changes == 2 && r.downs == 0, "good PC: two steps up, never down");
        expect(r.first_at_s > 0 && r.first_at_s < 40, "good PC: x4 within 40 s");
        expect(r.highest == 4, "good PC: never tries x6");
    }
    // A slow PC: ×2 costs 16 ms (96 %): down to ×1 once ×2 has been over budget for 4 s after
    // the first 5 s (left out), never back.
    {
        const Result r = simulate(600, [](double) { return fixed(6, 2.5); }, 1);
        std::printf("slow PC: x%d, %d changes, x1 after %.1f s\n", r.final_scale, r.changes, r.first_at_s);
        expect(r.final_scale == 1 && r.changes == 1, "slow PC: one step down to x1");
        expect(r.first_at_s > 8.5 && r.first_at_s < 10, "slow PC: after 5 s + 4 s over budget");
    }
    // The start: the game loads and its first scene is heavy (35 ms a frame for 4 s): ignored.
    // Then scene loads (the work outside the 3D at 11 ms, then 22 ms, for 1 s each) at x4: no
    // change; a longer one (2.5 s, the owner's x4 -> x1): one step down only, never below x2.
    {
        auto machine = [](double t) {
            if (t < 4) return fixed(35, 0.4);
            if ((t >= 60 && t < 61) || (t >= 90 && t < 91)) return fixed(t < 70 ? 11 : 22, 0.4);
            if (t >= 120 && t < 122.5) return fixed(11, 0.4);
            return fixed(3, 0.4);
        };
        const Result r = simulate(130, machine, 4);
        std::printf("start and loads: x%d, %d changes (%d down), lowest x%d\n", r.final_scale, r.changes, r.downs,
                    r.lowest);
        expect(r.lowest >= 2, "start and loads: never below x2");
        expect(r.downs == 1, "start and loads: short loads ignored, the long one one step down");
        expect(r.final_scale == 3, "start and loads: x3 after the long load (x4 blocked for 30 s)");
    }
    // Very slow: even ×1 is over budget; Auto never goes below ×1.
    {
        const Result r = simulate(120, [](double) { return fixed(20, 3); }, 1);
        expect(r.final_scale == 1 && r.lowest == 1, "very slow PC: stays at x1, never below");
    }
    // A very fast PC: up to ×8 and never above (×10 is not chosen alone); max_scale holds.
    {
        const Result r = simulate(300, [](double) { return fixed(1, 0.01); }, 8);
        std::printf("fast PC: x%d after %.1f s\n", r.final_scale, r.first_at_s);
        expect(r.final_scale == 8 && r.highest == 8, "fast PC: x8 at most");
        const Result capped = simulate(300, [](double) { return fixed(1, 0.01); }, 4, 2, 4);
        expect(capped.highest == 4, "fast PC with max 4: x4 at most");
    }
    // A sudden heavy scene (the 3D costs 3 times more for 20 s at 100 s): down at once, back up
    // slowly once it is over, without going over budget for long.
    {
        auto machine = [](double t) { return fixed(3, t >= 100 && t < 120 ? 1.2 : 0.4); };
        const Result r = simulate(300, machine, 4);
        std::printf("heavy scene: x%d, %d changes (%d down), over budget %.1f %% of the time\n", r.final_scale,
                    r.changes, r.downs, r.over_share * 100);
        expect(r.downs >= 1 && r.downs <= 2, "heavy scene: steps down");
        expect(r.final_scale == 4, "heavy scene: back at x4 after it");
        expect(r.over_share < 0.02, "heavy scene: over budget less than 2 % of the time");
    }
    // A wrong prediction (a cost growing with the scale that is not reported): ×4 looks fine
    // from ×3 but is over budget. Auto tries it, falls back, and tries again ever more rarely
    // (30 s, 60 s, 120 s...): few changes in ten minutes, little time over budget.
    {
        const Result r = simulate(600, [](double) { return fixed(3, 0.18, 0.62); }, 4);
        std::printf("wrong prediction: x%d, %d changes, over budget %.1f %% of the time\n", r.final_scale, r.changes,
                    r.over_share * 100);
        expect(r.final_scale == 3, "wrong prediction: ends at x3");
        expect(r.changes <= 12, "wrong prediction: no oscillation (at most 12 changes in 10 min)");
        expect(r.over_share < 0.03, "wrong prediction: over budget less than 3 % of the time");
    }
    // Menus and 2D screens (no 3D drawn): their low cost is no reason to go up.
    {
        auto machine = [](double) {
            Machine m = fixed(2, 0.05);
            m.drew_3d = false;
            return m;
        };
        const Result r = simulate(120, machine, 8);
        expect(r.changes == 0, "no 3D: no change");
    }
    // Frames shown at another scale than the chosen one, and the settle time after restart(),
    // are not counted; a long pause (restart) does not reset the cooldown's clock.
    {
        AutoResolution res;
        res.configure(0, 2);
        uint64_t now = 0;
        bool changed = false;
        for (int i = 0; i < 600; i++) {  // 10 s of very slow frames, but shown at x1
            now += kFrameNs;
            changed |= res.frame(now, 40000000, 30000000, true, 1, kFrameNs);
        }
        expect(!changed && res.scale() == 2, "frames at another scale are ignored");
        res.restart(now);
        for (int i = 0; i < 25; i++) {  // within the settle time (0.5 s)
            now += kFrameNs;
            changed |= res.frame(now, 40000000, 30000000, true, 2, kFrameNs);
        }
        expect(!changed, "frames right after restart() are ignored");
        int frames = 0;
        for (; frames < 600 && !changed; frames++) {
            now += kFrameNs;
            changed |= res.frame(now, 40000000, 30000000, true, 2, kFrameNs);
        }
        expect(changed && res.scale() == 1, "then x2 too slow for 4 s steps down to x1");
        expect(frames > 230 && frames < 260, "x2 to x1 after 8 windows over budget (4 s)");
    }
    // Started from another scale (the player was at ×6): kept on the steps, down to what fits.
    {
        AutoResolution res;
        res.configure(0, 5);
        expect(res.scale() == 4, "configure(5): the step below, x4");
        res.configure(0, 10);
        expect(res.scale() == 8, "configure(10): x8");
        const Result r = simulate(60, [](double) { return fixed(3, 0.4); }, 4, 8);
        expect(r.final_scale == 4 && r.downs == 1, "from x8 on a good PC: straight down to x4");
    }
    // Room left for pictures in between (no limit on the pictures a second): x3 and above are judged by the
    // part given, x1 and x2 by the whole frame.
    {
        const uint64_t part = kFrameNs * 6 / 10;
        const auto modest = [](double) { return fixed(5, 1.5); };  // 11 ms at x2, 6.5 at x1
        expect(simulate(120, modest, 2, 2, 8, part).changes == 0, "no limit, a modest PC: x2 kept");
        expect(simulate(120, modest, 2, 1, 8, part).final_scale == 2, "no limit, a modest PC: back from x1 to x2");
        const auto good = [](double) { return fixed(2, 0.35); };  // 7.6 ms at x4, 5.2 at x3
        expect(simulate(120, good, 3, 2, 8, part).final_scale == 3, "no limit, a good PC: x3");
        expect(simulate(120, good, 4, 2).final_scale == 4, "with one: x4");
        expect(simulate(120, good, 3, 6, 8, part).lowest >= 3, "no limit: from x6 down to what leaves room");
        const auto slow = [](double) { return fixed(5, 3); };  // 17 ms at x2
        expect(simulate(60, slow, 1, 2, 8, part).final_scale == 1, "no limit, a slow PC: x1");
    }
    if (g_failures) return 1;
    std::printf("ok\n");
    return 0;
}
