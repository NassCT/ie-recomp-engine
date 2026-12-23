// runtime/src/perf_warning.h on its own: compiled and run by tools/tests/test_perf_warning.py.
// A simulated session, one call per second: the frames over a frame's time, the times the sound
// ran out, and the shown frames' work (rest + cost * scale², the second part drawn at the 3D
// resolution). Prints one line per failed check and exits with 1 if any failed.
#include <cstdint>
#include <cstdio>
#include <functional>

#include "perf_warning.h"

namespace {

using ntr::SlowWarning;

constexpr uint64_t kFrameNs = 1000000000ull * 263 * 2130 / 33513982;
constexpr uint64_t kSecond = SlowWarning::kSecond;
int g_failures = 0;

void expect(bool ok, const char* what) {
    if (!ok) {
        std::printf("FAIL: %s\n", what);
        g_failures++;
    }
}

struct Second {
    int late = 0, starves = 0;
    double rest_ms = 4, cost_ms = 0.4;  // per shown frame: rest + cost * scale²
    int shown = 20;                     // shown frames in the second
    int speed = 1000;                   // the game's, per thousand
    bool restart = false;               // the pause menu was opened during it
};

struct Result {
    int offers = 0;
    double at_s = -1;
    int from = 0, to = 0;
};

// Runs `seconds` at 3D resolution `scale`; `at(t)` describes second t.
Result simulate(int seconds, int scale, const std::function<Second(int)>& at) {
    SlowWarning w;
    w.configure(0);
    Result r;
    for (int t = 1; t <= seconds; t++) {
        const Second s = at(t);
        const uint64_t now = uint64_t(t) * kSecond;
        if (s.restart) w.restart(now - kSecond / 2);
        const double scaled = s.cost_ms * scale * scale;
        for (int i = 0; i < s.shown; i++) w.frame(uint64_t((s.rest_ms + scaled) * 1e6), uint64_t(scaled * 1e6));
        if (w.second(now, scale, s.late, s.starves, kFrameNs, s.speed)) {
            r.offers++;
            if (r.at_s < 0) r.at_s = t;
            r.from = w.from();
            r.to = w.to();
        }
    }
    return r;
}

Second slow(double rest_ms = 4, double cost_ms = 0.4) {
    Second s;
    s.late = 16;
    s.starves = 12;
    s.rest_ms = rest_ms;
    s.cost_ms = cost_ms;
    return s;
}

Second fine() {
    Second s;
    s.shown = 60;
    s.cost_ms = 0.05;
    return s;
}

}  // namespace

int main() {
    // The player's report: ×10 on a PC that shows about 20 frames a second, 16 of them late, and
    // the sound running out a dozen times a second, for 16 minutes. Told once, after the first
    // 20 s and ten slow seconds; offered ×4: 4 + 0.4 * 16 = 10.4 ms fits 70 % of a frame, ×6 does not.
    {
        const Result r = simulate(16 * 60, 10, [](int) { return slow(); });
        expect(r.offers == 1, "x10 too slow: told once");
        expect(r.at_s >= 20 && r.at_s <= 35, "x10 too slow: told after the start and ten slow seconds");
        expect(r.from == 10 && r.to == 4, "x10 too slow: x4 offered");
    }
    // Only the sound running out (the frames on time) is enough.
    {
        const Result r = simulate(120, 6, [](int) {
            Second s = slow();
            s.late = 0;
            return s;
        });
        expect(r.offers == 1 && r.from == 6 && r.to < 6, "sound gaps alone: told");
    }
    // A very slow PC: nothing fits, ×2 (the default) is offered, never ×1.
    {
        const Result r = simulate(120, 8, [](int) { return slow(10, 2); });
        expect(r.offers == 1 && r.to == 2, "very slow: x2 offered, not lower");
    }
    // At ×3, the offer is at least one step down: ×2.
    {
        const Result r = simulate(120, 3, [](int) { return slow(4, 3); });
        expect(r.offers == 1 && r.to == 2, "x3: x2 offered");
    }
    // At ×2 (the default) or ×1, never told: nothing lower is offered.
    expect(simulate(300, 2, [](int) { return slow(10, 3); }).offers == 0, "x2: never told");
    expect(simulate(300, 1, [](int) { return slow(10, 3); }).offers == 0, "x1: never told");
    // A PC that keeps up: never told.
    expect(simulate(600, 8, [](int) { return fine(); }).offers == 0, "keeps up: never told");
    // Slow only during the first 20 s (the game loading): not told.
    expect(simulate(300, 10, [](int t) { return t <= 20 ? slow() : fine(); }).offers == 0, "slow start: not told");
    // Scene loads of 5 s every 30 s: not told.
    expect(simulate(600, 6, [](int t) { return t % 30 < 5 ? slow() : fine(); }).offers == 0, "short loads: not told");
    // 8 slow seconds out of every 10 (a good second now and then): told.
    expect(simulate(120, 6, [](int t) { return t % 5 == 0 ? fine() : slow(); }).offers == 1, "mostly slow: told");
    // 7 out of 10: not told.
    expect(simulate(300, 6, [](int t) { return t % 10 < 3 ? fine() : slow(); }).offers == 0, "7 of 10: not told");
    // Slow, but not because of the 3D resolution (the work drawn at it is a small share): not told.
    expect(simulate(300, 4, [](int) { return slow(30, 0.1); }).offers == 0, "not the 3D: not told");
    // The pause menu opened every 8 s: each time the window starts over, never ten slow seconds.
    expect(simulate(300, 10, [](int t) {
               Second s = slow();
               s.restart = t % 8 == 0;
               return s;
           }).offers == 0,
           "menu every 8 s: not told");
    // No frame shown (a hang): not told.
    expect(simulate(300, 10, [](int) {
               Second s = slow();
               s.shown = 0;
               return s;
           }).offers == 0,
           "no frames: not told");
    // ×10 far beyond the processor: two frames of 330 ms shown a second, both late, the game at half its
    // speed, a sound gap at most. Told as soon as the others.
    {
        auto crawl = [](int) {
            Second s = slow(6, 3.24);
            s.late = s.shown = 2;
            s.starves = 1;
            s.speed = 500;
            return s;
        };
        const Result r = simulate(120, 10, crawl);
        expect(r.offers == 1 && r.from == 10 && r.to == 2, "x10 crawling: told");
        expect(r.at_s <= 35, "x10 crawling: told after ten seconds");
    }
    // Slow for another reason than the frames (a window the system holds back): not told.
    expect(simulate(300, 10, [](int) {
               Second s = fine();
               s.speed = 500;
               return s;
           }).offers == 0,
           "held back, frames on time: not told");
    // A change of scale starts the window over; after the offer, never again, whatever the scale.
    {
        SlowWarning w;
        w.configure(0);
        int offers = 0, first = 0;
        for (int t = 1; t <= 600; t++) {
            const int scale = t < 200 ? 10 : (t < 400 ? 8 : 6);
            const double scaled = 0.4 * scale * scale;
            for (int i = 0; i < 20; i++) w.frame(uint64_t((4 + scaled) * 1e6), uint64_t(scaled * 1e6));
            if (w.second(uint64_t(t) * kSecond, scale, 16, 12, kFrameNs)) {
                offers++;
                if (!first) first = t;
            }
        }
        expect(offers == 1, "one offer per session, whatever the scale");
        expect(w.done(), "done after the offer");
    }
    // stop(): declined beforehand (or the offer was ignored), never told.
    {
        SlowWarning w;
        w.configure(0);
        w.stop();
        bool told = false;
        for (int t = 1; t <= 120; t++) {
            for (int i = 0; i < 20; i++) w.frame(44000000, 40000000);
            told |= w.second(uint64_t(t) * kSecond, 10, 16, 12, kFrameNs);
        }
        expect(!told, "stopped: never told");
    }
    // Seconds not judged (Auto, fast forward: scale 0) in the middle start the window over.
    expect(simulate(300, 10, [](int t) {
               Second s = slow();
               s.restart = t % 9 == 0;
               return s;
           }).offers == 0,
           "a second not judged every 9 s: not told");
    if (g_failures) return 1;
    std::printf("ok\n");
    return 0;
}
