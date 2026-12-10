// runtime/src/audio_pacer.h on its own: compiled and run by tools/tests/test_audio_pacer.py.
// A simulated audio device, whose clock runs a little faster or slower than the frame pacing
// and which takes its samples in blocks, is fed one frame of sound per emulated frame, as
// host_audio_push does. Prints one line per failed check and exits with 1 if any failed.
#include <cmath>
#include <cstdio>
#include <vector>

#include "audio_pacer.h"

namespace {

using ntr::AudioPacer;

constexpr double kRate = 33513982.0 / 1024;    // samples per second (the DS mixer)
constexpr double kFrame = 263.0 * 2130 / 33513982;  // seconds per emulated frame
int g_failures = 0;

void expect(bool ok, const char* what) {
    if (!ok) {
        std::printf("FAIL: %s\n", what);
        g_failures++;
    }
}

struct Result {
    int drops = 0, pads = 0;
    double starved = 0;       // samples the device wanted and did not get, after the first second
    double queue_min = 1e9, queue_max = 0, queue_avg = 0;  // over the last `measure` seconds
    double max_adjust = 0;    // largest |ratio - 1|
    int late_starves = 0;     // times the device ran out during the last `measure` seconds
};

// `seconds` of play; the device clock is (1 + drift) times the true rate and takes blocks of
// `block` samples. `late(frame)` gives how late each frame is (seconds); `ff(frame)` is true
// while fast forward is held (frames then come ff_speed times faster). `speed`: the frames
// come that much faster than a DS's (the game locked to a 60 Hz display: 1.0029).
template <class Late, class Ff>
Result simulate(double seconds, double drift, int block, Late late, Ff ff, double measure = 10, double speed = 1) {
    AudioPacer pacer(int(kRate * 0.05), 1.0);
    pacer.set_speed(speed);
    Result r;
    double queue = 0, device_time = 0, ratio = 1, t = 0, sum = 0;
    int measured = 0;
    double carry = 0;
    bool starved = false;

    for (int frame = 0; t < seconds; frame++) {
        const bool fast = ff(frame);
        t += (fast ? kFrame / 4 : kFrame) / speed;
        const double now = t + late(frame);
        // the device plays up to `now`, a block at a time
        const double block_time = block / (kRate * (1 + drift));
        while (device_time + block_time <= now) {
            device_time += block_time;
            const double want = block * ratio;
            if (queue < want - 64) {
                starved = true;
                if (device_time > 1) r.starved += want - queue;
                if (device_time > seconds - measure) r.late_starves++;
            }
            queue = std::max(0.0, queue - want);
        }
        carry += kRate * kFrame;
        const int count = int(carry);
        carry -= count;
        const AudioPacer::Decision d = pacer.next(int(queue), count, fast, starved);
        starved = false;
        ratio = d.ratio;
        r.max_adjust = std::max(r.max_adjust, std::fabs(d.ratio / speed - 1));
        if (!d.push) {
            r.drops++;
            continue;
        }
        if (d.silence > 0) r.pads++;
        queue += d.silence + count;
        if (t > seconds - measure) {
            r.queue_min = std::min(r.queue_min, queue);
            r.queue_max = std::max(r.queue_max, queue);
            sum += queue;
            measured++;
        }
    }
    r.queue_avg = measured ? sum / measured : 0;
    return r;
}

auto on_time = [](int) { return 0.0; };
auto never = [](int) { return false; };

// Frames a few milliseconds late at random, as on a busy machine.
double jitter(int frame) {
    unsigned x = unsigned(frame) * 2654435761u;
    x ^= x >> 13;
    return (x % 4000) / 1e6;  // 0 to 4 ms
}

void test_drift() {
    const int target = int(kRate * 0.05);
    for (double drift : {-0.003, -0.001, 0.0, 0.001, 0.003}) {
        for (int block : {256, 512, 1024}) {
            Result r = simulate(600, drift, block, jitter, never);
            char what[160];
            std::snprintf(what, sizeof what, "drift %+.1f %%, blocks of %d: no drop, no silence, no starving",
                          drift * 100, block);
            expect(r.drops == 0 && r.pads <= 1 && r.starved == 0, what);
            std::snprintf(what, sizeof what, "drift %+.1f %%, blocks of %d: queue stays near the target (avg %.0f)",
                          drift * 100, block, r.queue_avg);
            expect(std::fabs(r.queue_avg - target - block / 2.0) < target * 0.6, what);
            std::snprintf(what, sizeof what, "drift %+.1f %%: rate change within 0.5 %%", drift * 100);
            expect(r.max_adjust <= 0.005 + 1e-9, what);
        }
    }
}

// Fast forward for 10 s (frames 4 times faster): the queue stays bounded, and after it the
// queue is back at the target.
void test_fast_forward() {
    const int target = int(kRate * 0.05);
    auto ff = [](int frame) { return frame >= 600 && frame < 3000; };
    Result during = simulate(600 * kFrame + 2400 * kFrame / 4 - 0.1, 0.0, 1024, on_time, ff, 9);
    expect(during.queue_max < target + 1200, "fast forward: the queue stays at the target");
    expect(during.drops > 1500, "fast forward: most frames are dropped");
    Result after = simulate(30, 0.0, 1024, on_time, ff, 5);
    expect(after.starved == 0 && after.pads <= 1, "after fast forward: no starving");
    expect(std::fabs(after.queue_avg - target - 512) < target * 0.6, "after fast forward: queue back at the target");
}

// A hitch: one frame 200 ms late, the pacing starts over (no catch-up). The device starves
// once; the queue is refilled with silence once, then nothing else happens.
void test_stall() {
    auto late = [](int frame) { return frame >= 1000 ? 0.2 : 0.0; };
    Result r = simulate(60, 0.0, 1024, late, never);
    expect(r.pads == 2 && r.drops == 0, "200 ms stall: one refill (plus the first), no drop");
}

// Late frames caught up in a burst (the pacing's deadline catch-up): a frame 25 ms late every
// 10 s, then on time. No drop and no silence.
void test_catch_up() {
    auto late = [](int frame) { return frame % 600 == 0 ? 0.025 : 0.0; };
    Result r = simulate(120, 0.0, 512, late, never);  // a device taking 15 ms at a time
    expect(r.drops == 0 && r.pads <= 1, "late frames caught up: no drop, no silence");
}

// A busy machine: one frame in 20 comes 40 ms late. The device runs out at first, then the
// target has grown enough and it no longer does, with the latency still bounded.
void test_busy_machine() {
    const int target = int(kRate * 0.05);
    auto late = [](int frame) {
        unsigned x = unsigned(frame) * 2246822519u;
        x ^= x >> 15;
        return x % 20 == 0 ? 0.04 : jitter(frame);
    };
    Result r = simulate(300, 0.0, 512, late, never, 120);
    expect(r.pads > 1, "busy machine: runs out at first");
    expect(r.late_starves == 0, "busy machine: no longer runs out once the target grew");
    expect(r.queue_max < target * 4 + 1200, "busy machine: latency bounded");
    expect(r.drops == 0, "busy machine: nothing dropped");
}

// Locked to a 60 Hz display (frame_pacer.h), the frames come 0.29 % faster than a DS's:
// with set_speed the device follows, so the queue keeps its target and the correction keeps
// its whole range for the device's own drift.
void test_locked_speed() {
    const int target = int(kRate * 0.05);
    const double speed = 60.0 / (33513982.0 / (263.0 * 2130));
    for (double drift : {-0.003, 0.0, 0.003}) {
        Result r = simulate(600, drift, 512, jitter, never, 10, speed);
        char what[160];
        std::snprintf(what, sizeof what, "60 Hz pace, drift %+.1f %%: no drop, no silence, no starving", drift * 100);
        expect(r.drops == 0 && r.pads <= 1 && r.starved == 0, what);
        std::snprintf(what, sizeof what, "60 Hz pace, drift %+.1f %%: queue near the target (avg %.0f)", drift * 100,
                      r.queue_avg);
        expect(std::fabs(r.queue_avg - target - 256) < target * 0.6, what);
        expect(r.max_adjust <= 0.005 + 1e-9, "60 Hz pace: correction within 0.5 % of the pace");
    }
}

// A gap made on purpose (a savestate loaded, a rewind let go: restart()) refills the queue
// like a starved device, but only a real hiccup raises the target.
void test_restart() {
    const int target = int(kRate * 0.05);
    AudioPacer pacer(target, 1.0);
    for (int i = 0; i < 100; i++) pacer.next(target, 547, false, false);
    pacer.restart();
    AudioPacer::Decision d = pacer.next(0, 547, false, true);
    expect(d.push && d.fade_in && d.silence == target - 547, "restart: refilled with silence up to the target, faded in");
    expect(pacer.target() == target, "restart: the target does not grow");
    d = pacer.next(0, 547, false, true);
    expect(pacer.target() == target + 547, "a real hiccup after it still raises the target");
    pacer.restart();
    d = pacer.next(0, 547, true, false);
    d = pacer.next(target, 547, false, false);
    expect(d.silence == 0, "fast forward refills by itself: no silence after it");
}

void test_fade() {
    std::vector<int16_t> f(200 * 2, 1000);
    ntr::audio_fade(f.data(), 200, true, true, 64);
    expect(f[0] == 0 && f[1] == 0 && f[2 * 32] == 500 && f[2 * 100] == 1000 && f[2 * 199] == 0,
           "fade in and out");
}

}  // namespace

int main() {
    test_drift();
    test_fast_forward();
    test_stall();
    test_catch_up();
    test_busy_machine();
    test_locked_speed();
    test_restart();
    test_fade();
    if (g_failures == 0) std::printf("ok\n");
    return g_failures == 0 ? 0 : 1;
}
