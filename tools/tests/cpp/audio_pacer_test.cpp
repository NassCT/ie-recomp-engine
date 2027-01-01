// runtime/src/audio_pacer.h on its own: compiled and run by tools/tests/test_audio_pacer.py.
// A simulated audio device, whose clock runs a little faster or slower than the frame pacing
// and which takes its samples in blocks, is fed one frame of sound per emulated frame, as
// host_audio_push does. Prints one line per failed check and exits with 1 if any failed.
#include <cmath>
#include <cstdio>
#include <cstring>
#include <vector>

#include "audio_pacer.h"
#include "audio_telemetry.h"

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

constexpr int kTarget = int(kRate / 15);  // the queue host.cpp starts with: 67 ms

struct Result {
    int drops = 0, pads = 0;
    int underruns = 0;        // the pacer's count of real hiccups
    int final_target = 0;
    double starved = 0;       // samples the device wanted and did not get, after the first second
    double queue_min = 1e9, queue_max = 0, queue_avg = 0;  // over the last `measure` seconds
    double max_adjust = 0;    // largest |ratio - 1|
    int late_starves = 0;     // times the device ran out during the last `measure` seconds
    double silence = 0;       // samples of silence queued after a hiccup, after the first second
    double longer = 0;        // samples the sound was made longer by, after the first second
};

// `seconds` of play; the device clock is (1 + drift) times the true rate and takes blocks of
// `block` samples. `late(frame)` gives how late each frame is (seconds); `ff(frame)` is true
// while fast forward is held (frames then come ff_speed times faster). `speed`: the frames
// come that much faster than a DS's (the game locked to a 60 Hz display: 1.0029).
// `min_target`: what host.cpp's fit_audio_device asks for this device (0: nothing more).
template <class Late, class Ff>
Result simulate(double seconds, double drift, int block, Late late, Ff ff, double measure = 10, double speed = 1,
                int min_target = 0) {
    AudioPacer pacer(kTarget, 1.0);
    pacer.set_speed(speed);
    if (min_target) pacer.set_min_target(min_target);
    pacer.restart();  // the device starts before the first frame: no hiccup (start_audio)
    Result r;
    double queue = 0, device_time = 0, ratio = 1, t = 0, sum = 0;
    int measured = 0;
    double carry = 0;
    double missing = 0;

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
                missing += want - queue;
                if (device_time > 1) r.starved += want - queue;
                if (device_time > seconds - measure) r.late_starves++;
            }
            queue = std::max(0.0, queue - want);
        }
        carry += kRate * kFrame;
        const int count = int(carry);
        carry -= count;
        // A frame up to 4 frames late is caught up at once by the frames after it (frame_pacer.h);
        // host.cpp tells the pacer how many come (later than that, the pacing starts over).
        const double lateness = late(frame);
        const int coming = lateness <= 4 * kFrame ? int(lateness / kFrame) * count : 0;
        const AudioPacer::Decision d = pacer.next(int(queue), count, fast, int(missing), coming);
        missing = 0;
        ratio = d.ratio;
        r.max_adjust = std::max(r.max_adjust, std::fabs(d.ratio / speed - 1));
        if (!d.push) {
            r.drops++;
            continue;
        }
        if (d.silence > 0) r.pads++;
        if (device_time > 1) r.silence += d.silence;
        if (device_time > 1) r.longer += d.stretch;
        queue += d.silence + d.stretch + count;
        if (t > seconds - measure) {
            r.queue_min = std::min(r.queue_min, queue);
            r.queue_max = std::max(r.queue_max, queue);
            sum += queue;
            measured++;
        }
    }
    r.queue_avg = measured ? sum / measured : 0;
    r.underruns = int(pacer.stats().underruns);
    r.final_target = pacer.target();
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
    const int target = kTarget;
    for (double drift : {-0.003, -0.001, 0.0, 0.001, 0.003}) {
        for (int block : {256, 512, 1024}) {
            Result r = simulate(600, drift, block, jitter, never);
            char what[160];
            std::snprintf(what, sizeof what, "drift %+.1f %%, blocks of %d: no drop, no silence, no starving, untouched",
                          drift * 100, block);
            expect(r.drops == 0 && r.pads <= 1 && r.starved == 0 && r.longer == 0, what);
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
    const int target = kTarget;
    auto ff = [](int frame) { return frame >= 600 && frame < 3000; };
    Result during = simulate(600 * kFrame + 2400 * kFrame / 4 - 0.1, 0.0, 1024, on_time, ff, 9);
    expect(during.queue_max < target + 1200, "fast forward: the queue stays at the target");
    expect(during.drops > 1500, "fast forward: most frames are dropped");
    Result after = simulate(30, 0.0, 1024, on_time, ff, 5);
    expect(after.starved == 0 && after.pads <= 1, "after fast forward: no starving");
    expect(std::fabs(after.queue_avg - target - 512) < target * 0.6, "after fast forward: queue back at the target");
}

// A hitch: one frame 200 ms late, the pacing starts over (no catch-up). The device starves
// once; the sound is made longer until the queue is back at the target, without silence.
void test_stall() {
    auto late = [](int frame) { return frame >= 1000 ? 0.2 : 0.0; };
    Result r = simulate(60, 0.0, 1024, late, never);
    expect(r.pads == 1 && r.drops == 0 && r.underruns == 1, "200 ms stall: no silence (but the first refill), no drop");
    expect(r.longer > 0 && r.longer < kTarget * 4, "200 ms stall: the sound made longer, for a moment");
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
    const int target = kTarget;
    auto late = [](int frame) {
        unsigned x = unsigned(frame) * 2246822519u;
        x ^= x >> 15;
        return x % 20 == 0 ? 0.04 : jitter(frame);
    };
    Result r = simulate(300, 0.0, 512, late, never, 120);
    expect(r.underruns > 0, "busy machine: runs out at first");
    expect(r.underruns <= 1, "busy machine: no longer runs out once the target grew");
    expect(r.queue_max < target * 4 + 1200, "busy machine: latency bounded");
    expect(r.drops == 0, "busy machine: nothing dropped");
}

// Locked to a 60 Hz display (frame_pacer.h), the frames come 0.29 % faster than a DS's:
// with set_speed the device follows, so the queue keeps its target and the correction keeps
// its whole range for the device's own drift.
void test_locked_speed() {
    const int target = kTarget;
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
    const int target = kTarget;
    AudioPacer pacer(target, 1.0);
    for (int i = 0; i < 100; i++) pacer.next(target, 547, false, 0);
    pacer.restart();
    AudioPacer::Decision d = pacer.next(0, 547, false, 1000);
    expect(d.push && d.fade_in && d.silence == target - 547, "restart: refilled with silence up to the target, faded in");
    expect(pacer.target() == target, "restart: the target does not grow");
    expect(pacer.stats().underruns == 0 && pacer.stats().refills == 1, "restart: counted as a refill, not an underrun");
    d = pacer.next(0, 547, false, 300);
    expect(pacer.target() == target + 2 * 547,
           "a real hiccup after it still raises the target (by two frames at least)");
    expect(pacer.stats().underruns == 1, "the hiccup is counted");
    d = pacer.next(0, 547, false, 2000);
    expect(pacer.target() == target + 2 * 547 + 2000 + 547, "a longer one raises it by what was missing and a frame");
    pacer.restart();
    d = pacer.next(0, 547, true, 0);
    d = pacer.next(target, 547, false, 0);
    expect(d.silence == 0, "fast forward refills by itself: no silence after it");
}

// A rare hiccup on a machine that is otherwise fine: one frame 40 or 60 ms late every 20 s (a
// save written, a busy disk, a present that waited three refreshes). 40 ms no longer runs the
// device dry (the old 50 ms queue did once); 60 ms does at most twice, as the target then
// grows by what was missing and a frame (a frame at a time: 3 cuts in these 10 minutes).
void test_rare_hiccup() {
    auto late40 = [](int frame) { return frame > 600 && frame % 1200 == 0 ? 0.04 : jitter(frame); };
    auto late60 = [](int frame) { return frame > 600 && frame % 1200 == 0 ? 0.06 : jitter(frame); };
    Result r40 = simulate(600, 0.001, 480, late40, never, 590);
    Result r60 = simulate(600, 0.001, 480, late60, never, 590);
    char what[160];
    std::snprintf(what, sizeof what, "40 ms hiccups: the device never runs out (%d underruns)", r40.underruns);
    expect(r40.underruns == 0, what);
    std::snprintf(what, sizeof what, "60 ms hiccups: the device runs out twice at most (%d underruns)", r60.underruns);
    expect(r60.underruns <= 2, what);
    Result tail = simulate(600, 0.001, 480, late60, never, 480);
    expect(tail.late_starves == 0, "60 ms hiccups: none in the last 8 minutes");
    expect(r60.final_target <= kTarget * 3, "60 ms hiccups: latency bounded (200 ms)");
}

// A device that takes its sound in large blocks (40 ms, as some Bluetooth headsets on Windows):
// host.cpp asks for two blocks and a frame. Over 40 minutes the device never runs out, and the
// target never comes down to where it would (the decay every 5 minutes stops at the margin
// that is used).
void test_large_blocks() {
    const int block = int(kRate * 0.04);
    Result fitted = simulate(2400, 0.002, block, jitter, never, 2390, 1, 2 * block + 547);
    char what[160];
    std::snprintf(what, sizeof what, "40 ms blocks, fitted target: never runs out (%d underruns)", fitted.underruns);
    expect(fitted.underruns == 0 && fitted.starved == 0, what);
    // Without the fit, the device runs out at first; the target grows and stays there: no cut
    // comes back every 5 minutes when it would come down.
    Result unfitted = simulate(2400, 0.002, block, jitter, never, 2000);
    std::snprintf(what, sizeof what, "40 ms blocks, no fit: few underruns at first (%d), none in the last 33 min (%d)",
                  unfitted.underruns, unfitted.late_starves);
    expect(unfitted.underruns <= 3 && unfitted.late_starves == 0, what);
}

// Where the device runs out, the sound goes on from the last samples and fades to 0 (no step).
// A frame 40 or 60 ms late, caught up at once by the frames after it: the device may run out
// for a moment, but the queue is not also refilled with silence that the frames being caught up
// bring anyway (before, a 5 ms underrun was followed by about 50 ms of silence: a skip).
void test_hiccup_gap() {
    for (double ms : {50.0, 60.0}) {
        auto late = [ms](int frame) { return frame % 1200 == 600 ? ms / 1000 : 0.0; };
        Result r = simulate(600, 0.0, 512, late, never, 590);
        char what[160];
        std::snprintf(what, sizeof what, "%.0f ms hiccups: %.1f ms of silence queued after them in all (%d underruns)",
                      ms, r.silence * 1e3 / kRate, r.underruns);
        expect(r.silence < kRate * 0.005, what);
        expect(r.queue_max < kTarget * 3, "hiccups: the queue never grows to twice the target");
    }
}

void test_tail() {
    ntr::AudioHistory h;
    std::vector<int16_t> frame(547 * 2);
    for (int i = 0; i < 547; i++) {
        frame[i * 2] = int16_t(10000 * std::sin(i * 0.05));
        frame[i * 2 + 1] = int16_t(-frame[i * 2]);
    }
    h.push(frame.data(), 547);
    int16_t last[128 * 2], tail[128 * 2];
    h.copy(128, 128, last);
    expect(last[127 * 2] == frame[546 * 2] && last[0] == frame[419 * 2], "history: the newest samples, oldest first");
    ntr::audio_tail(last, 128, tail, 128);
    expect(tail[0] == last[127 * 2] && tail[1] == last[127 * 2 + 1], "tail: starts where the sound stopped");
    expect(tail[127 * 2] == 0 && tail[127 * 2 + 1] == 0, "tail: ends at exact 0");
    expect(std::abs(tail[126 * 2] - tail[127 * 2]) < 400, "tail: fades to 0 smoothly");
    int16_t single[2] = {1234, -5678};
    ntr::audio_tail(last, 128, single, 1);
    expect(single[0] == 0 && single[1] == 0, "tail: len == 1 yields exact 0 without dividing by zero");
    ntr::audio_tail(nullptr, 0, single, 1);
    ntr::audio_tail(last, 128, nullptr, 128);
    ntr::audio_tail(last, 128, single, 0);
    int16_t old[4 * 2];
    h.copy(600, 4, old);
    expect(old[0] == 0 && old[2 * 3] == 0, "history: samples never pushed read as silence");
    for (int i = 0; i < 40; i++) h.push(frame.data(), 547);  // more than the ring holds
    h.copy(547, 1, old);
    expect(old[0] == frame[0], "history: wraps around");
}

void test_fade() {
    std::vector<int16_t> f(200 * 2, 1000);
    ntr::audio_fade(f.data(), 200, true, true, 64);
    expect(f[0] == 0 && f[1] == 0 && f[2 * 32] == 500 && f[2 * 100] == 1000 && f[2 * 199] == 0,
           "fade in and out");

    // DS-4: a single-sided fade uses up to `count` samples (not halved to count / 2).
    std::vector<int16_t> fin(64 * 2, 1000);
    ntr::audio_fade(fin.data(), 64, true, false, 64);
    expect(fin[0] == 0 && fin[2 * 32] == 500 && fin[2 * 63] == 984,
           "single-sided fade_in uses full len up to count");

    std::vector<int16_t> fout(64 * 2, 1000);
    ntr::audio_fade(fout.data(), 64, false, true, 64);
    expect(fout[0] == 984 && fout[2 * 31] == 500 && fout[2 * 63] == 0,
           "single-sided fade_out uses full len up to count");

    // Degenerate bounds: must not crash or divide by zero.
    std::vector<int16_t> tiny(2, 1000);
    ntr::audio_fade(tiny.data(), 1, true, true, 64);
    ntr::audio_fade(tiny.data(), 0, true, true, 64);
    ntr::audio_fade(tiny.data(), 1, true, false, 0);
    ntr::audio_fade(nullptr, 64, true, true, 64);
    expect(tiny[0] == 1000, "degenerate audio_fade bounds are safe");
}

// DS-5: exiting fast-forward after a pushed (faded-out) frame must fade in the next normal frame.
void test_fast_forward_exit() {
    AudioPacer pacer(kTarget, 1.0);
    const AudioPacer::Decision ff = pacer.next(0, 547, true, 0);
    expect(ff.push && ff.fade_out, "fast-forward frame pushed and faded out");
    const AudioPacer::Decision normal = pacer.next(547, 547, false, 0);
    expect(normal.push && normal.fade_in, "first normal frame after pushed FF frame fades in");
}

// 1.7.c-31: full-scale 440 Hz stereo sine wave across single- and multi-frame queue-overflow
// drops (queued > target * 3) must emit an exact-zero mirrored fade tail on the first dropped
// frame, resume cleanly from 0, keep AudioHistory sample-aligned for pause fade-out, and never
// produce a hard step-to-zero click.
void test_overflow_drop_zero_click() {
    constexpr int kDsFrame = 547;
    constexpr double kOmega = 2.0 * 3.14159265358979323846 * 440.0 / kRate;
    constexpr double kAmp = 30000.0;
    // Maximum natural per-sample delta of 440 Hz @ 30000 (~2535) plus 64-sample fade slope (~469).
    const int kMaxAllowedJump = int(std::ceil(kAmp * kOmega)) + int(std::ceil(kAmp / 64.0)) + 100;

    // Dropping before any frame was ever pushed (or immediately after restart()) must not request
    // a bogus fade_tail.
    {
        AudioPacer cold(kTarget, 1.0);
        const AudioPacer::Decision d0 = cold.next(kTarget * 3 + 10, kDsFrame, false, 0);
        expect(!d0.push && !d0.fade_tail, "overflow before first push does not request fade_tail");
        cold.restart();
        const AudioPacer::Decision d1 = cold.next(kTarget * 3 + 10, kDsFrame, false, 0);
        expect(!d1.push && !d1.fade_tail, "overflow right after restart() does not request fade_tail");
    }

    for (int target : {kTarget, kTarget * 2}) {
        AudioPacer pacer(target, 1.0);
        ntr::AudioHistory history;
        std::vector<int16_t> stream;
        bool tail_played = true;

        int64_t sample_idx = 0;
        auto gen_frame = [&]() {
            std::vector<int16_t> buf(kDsFrame * 2);
            for (int i = 0; i < kDsFrame; i++, sample_idx++) {
                buf[i * 2] = int16_t(std::lround(kAmp * std::sin(kOmega * double(sample_idx))));
                buf[i * 2 + 1] = int16_t(std::lround(kAmp * std::cos(kOmega * double(sample_idx))));
            }
            return buf;
        };

        auto emit_step = [&](int queued, std::vector<int16_t> frame) -> AudioPacer::Decision {
            const AudioPacer::Decision d = pacer.next(queued, kDsFrame, false, 0);
            if (d.push) {
                if (d.fade_in || d.fade_out) ntr::audio_fade(frame.data(), kDsFrame, d.fade_in, d.fade_out);
                stream.insert(stream.end(), frame.begin(), frame.end());
                history.push(frame.data(), kDsFrame);
                tail_played = false;
            } else if (d.fade_tail && !tail_played) {
                tail_played = true;
                const int n = std::min(history.filled(), ntr::kTailSamples);
                expect(n == ntr::kTailSamples, "overflow tail: full tail history available");
                int16_t last[ntr::kTailSamples * 2];
                int16_t tail[ntr::kTailSamples * 2];
                history.copy(n, n, last);
                ntr::audio_tail(last, n, tail, ntr::kTailSamples);
                expect(tail[(ntr::kTailSamples - 1) * 2] == 0 && tail[(ntr::kTailSamples - 1) * 2 + 1] == 0,
                       "overflow tail: reaches exact 0 at last sample");
                stream.insert(stream.end(), tail, tail + size_t(ntr::kTailSamples) * 2);
                history.push(tail, ntr::kTailSamples);
            }
            return d;
        };

        // 1) Normal playback approaching the overflow threshold.
        for (int f = 0; f < 8; f++) {
            const AudioPacer::Decision d = emit_step(target * 3 - kDsFrame, gen_frame());
            expect(d.push && !d.fade_in && !d.fade_tail, "overflow test: normal push before threshold");
        }

        // 2) Multi-frame overflow burst (4 dropped frames): ONLY the first requests fade_tail.
        const AudioPacer::Decision drop1 = emit_step(target * 3 + 16, gen_frame());
        expect(!drop1.push && drop1.fade_tail, "overflow burst: first drop requests fade_tail");
        for (int f = 0; f < 3; f++) {
            const AudioPacer::Decision drop_more = emit_step(target * 3 + 16, gen_frame());
            expect(!drop_more.push && !drop_more.fade_tail, "overflow burst: subsequent drops do not repeat tail");
        }
        expect(pacer.stats().dropped == 4, "overflow burst: 4 dropped frames counted");

        // 3) Resume below threshold: fades smoothly in from exact 0, joining the exact-0 tail end.
        const AudioPacer::Decision resume1 = emit_step(target * 2, gen_frame());
        expect(resume1.push && resume1.fade_in && !resume1.fade_tail, "overflow burst: resume fades in");

        // 4) Single-frame overflow drop followed immediately by resume (worst-case chatter).
        const AudioPacer::Decision keep_mid = emit_step(target * 3, gen_frame());
        expect(keep_mid.push && !keep_mid.fade_in && !keep_mid.fade_tail, "overflow chatter: at threshold pushes");
        const AudioPacer::Decision drop5 = emit_step(target * 3 + 1, gen_frame());
        expect(!drop5.push && drop5.fade_tail, "overflow chatter: single drop requests fade_tail");
        const AudioPacer::Decision resume2 = emit_step(target * 2, gen_frame());
        expect(resume2.push && resume2.fade_in && !resume2.fade_tail, "overflow chatter: immediate resume fades in");
        for (int f = 0; f < 4; f++) {
            const AudioPacer::Decision tail_keep = emit_step(target, gen_frame());
            expect(tail_keep.push && !tail_keep.fade_in && !tail_keep.fade_tail, "overflow chatter: post-resume normal");
        }
        expect(pacer.stats().dropped == 5, "overflow chatter: 5 dropped frames total");

        // Verify ZERO hard step discontinuities anywhere in the emitted stereo waveform.
        const int total_frames = int(stream.size() / 2);
        expect(total_frames > kDsFrame * 14, "overflow waveform: expected frame count emitted");
        int max_jump = 0;
        for (int i = 1; i < total_frames; i++) {
            const int dl = std::abs(int(stream[i * 2]) - int(stream[(i - 1) * 2]));
            const int dr = std::abs(int(stream[i * 2 + 1]) - int(stream[(i - 1) * 2 + 1]));
            max_jump = std::max(max_jump, std::max(dl, dr));
        }
        expect(max_jump <= kMaxAllowedJump, "overflow drop/resume: bounded sample-to-sample delta (zero clicks)");

        // Verify AudioHistory stayed sample-aligned across overflow tail emission so a pause right
        // after an overflow drop still fades smoothly from the exact unplayed queue head.
        const AudioPacer::Decision drop_before_pause = emit_step(target * 3 + 1, gen_frame());
        expect(!drop_before_pause.push && drop_before_pause.fade_tail, "pause-after-overflow: tail emitted");
        const int queued_now = 600;
        const int stream_head_idx = int(stream.size() / 2) - queued_now;
        int16_t pause_fade[ntr::kPauseFadeSamples * 2];
        const int n_pause =
            ntr::prepare_pause_fade(history, queued_now, /*tail_played=*/true, pause_fade, ntr::kPauseFadeSamples);
        expect(n_pause == ntr::kPauseFadeSamples, "pause-after-overflow: full 5 ms pause fade prepared");
        expect(std::abs(int(pause_fade[0]) - int(stream[(stream_head_idx - 1) * 2])) <= kMaxAllowedJump &&
                   std::abs(int(pause_fade[1]) - int(stream[(stream_head_idx - 1) * 2 + 1])) <= kMaxAllowedJump,
               "pause-after-overflow: pause fade aligns smoothly with unplayed queue head");
        expect(pause_fade[(n_pause - 1) * 2] == 0 && pause_fade[(n_pause - 1) * 2 + 1] == 0,
               "pause-after-overflow: pause fade ends at exact 0");

        // Drained queue at pause: no duplicate tail if tail_played is already true; mirrored tail
        // if tail_played is false.
        expect(ntr::prepare_pause_fade(history, 0, /*tail_played=*/true, pause_fade, ntr::kPauseFadeSamples) == 0,
               "pause on already-drained stream after tail does not replay a second tail");
        const int n_drained =
            ntr::prepare_pause_fade(history, 0, /*tail_played=*/false, pause_fade, ntr::kPauseFadeSamples);
        expect(n_drained == ntr::kTailSamples && pause_fade[(n_drained - 1) * 2] == 0 &&
                   pause_fade[(n_drained - 1) * 2 + 1] == 0,
               "pause on freshly drained stream without tail emits mirrored exact-zero tail");
    }
}

// 1.7.c-32: pure digital silence at cold boot or during sustained silent loading pauses must
// never ratchet AudioPacer::target_ up to 3x or count spurious underruns, while genuine
// mid-gameplay underruns must still grow target_ and count underruns.
void test_boot_silence_underrun_immunity() {
    constexpr int kDsFrame = 547;

    // 1) is_silent_frames() helper checks.
    std::vector<int16_t> zeros(kDsFrame * 2, 0);
    expect(ntr::is_silent_frames(nullptr, kDsFrame), "is_silent_frames: nullptr is silent");
    expect(ntr::is_silent_frames(zeros.data(), 0), "is_silent_frames: 0 frames is silent");
    expect(ntr::is_silent_frames(zeros.data(), kDsFrame), "is_silent_frames: all-zero stereo buffer is silent");
    zeros[(kDsFrame - 1) * 2 + 1] = 1;
    expect(!ntr::is_silent_frames(zeros.data(), kDsFrame), "is_silent_frames: single non-zero R sample detected");
    zeros[(kDsFrame - 1) * 2 + 1] = 0;
    zeros[0] = -1;
    expect(!ntr::is_silent_frames(zeros.data(), kDsFrame), "is_silent_frames: single non-zero L sample detected");

    // 2) Cold-boot silence after restart(): repeated device underruns during digital silence
    // must NEVER ratchet target_ from 67 ms to 200 ms or count false underruns.
    AudioPacer pacer(kTarget, 1.0);
    pacer.restart();

    const AudioPacer::Decision first = pacer.next(0, kDsFrame, false, 0, 0, true);
    expect(first.push && first.fade_in && first.silence == kTarget - kDsFrame,
           "boot silence: first frame refills cleanly to target");
    expect(pacer.target() == kTarget && pacer.stats().refills == 1 && pacer.stats().underruns == 0,
           "boot silence: first refill counted as refill, not underrun");

    for (int i = 0; i < 50; i++) {
        const AudioPacer::Decision d = pacer.next(0, kDsFrame, false, 1024, 0, true);
        expect(d.push && d.fade_in && d.silence == kTarget - kDsFrame,
               "boot silence stall: refills cleanly to base target");
        expect(pacer.target() == kTarget && pacer.stats().underruns == 0 && pacer.stats().missing == 0,
               "boot silence stall: does not bloat target or count false underruns");
    }

    // Trailing underrun accumulated during preceding silence as the first audible frame arrives
    // is absorbed cleanly without bloating target_.
    const AudioPacer::Decision first_audible = pacer.next(0, kDsFrame, false, 768, 0, false);
    expect(first_audible.push && first_audible.fade_in && first_audible.silence == kTarget - kDsFrame,
           "boot silence: trailing underrun on first audible frame absorbed cleanly");
    expect(pacer.target() == kTarget && pacer.stats().underruns == 0 && pacer.stats().missing == 0,
           "boot silence: first audible frame leaves target and underruns clean");

    // 3) Once real audio has started, genuine mid-gameplay underruns MUST grow target_, count
    // underruns + missing samples, and go on from the sound concealed (sound_stretch.h).
    const AudioPacer::Decision real_u1 = pacer.next(0, kDsFrame, false, 512, 0, false);
    expect(real_u1.push && !real_u1.fade_in && real_u1.silence == 0 && real_u1.stretch > 0 && pacer.target() > kTarget && pacer.stats().underruns == 1 &&
               pacer.stats().missing == 512,
           "mid-gameplay underrun: grows target and counts underrun");

    // A brief quiet frame mid-gameplay does not disable genuine underrun detection.
    const int target_after_u1 = pacer.target();
    const AudioPacer::Decision real_u2 = pacer.next(0, kDsFrame, false, 512, 0, true);
    expect(real_u2.push && !real_u2.fade_in && pacer.target() > target_after_u1 && pacer.stats().underruns == 2 &&
               pacer.stats().missing == 1024,
           "brief quiet frame mid-gameplay: still detects genuine underrun");

    // 4) Brief boot chime followed by sustained digital silence (loading screen >= target samples):
    // loading stalls do not bloat target_ or count false underruns, while real mid-music underruns
    // after music resumes still do.
    {
        AudioPacer loading(kTarget, 1.0);
        loading.restart();
        loading.next(0, kDsFrame, false, 0, 0, false);  // brief logo chime (audible)
        const int silent_frames_needed = (kTarget + kDsFrame - 1) / kDsFrame;
        for (int i = 0; i < silent_frames_needed; i++)
            loading.next(kTarget, kDsFrame, false, 0, 0, true);
        for (int i = 0; i < 20; i++) {
            const AudioPacer::Decision d = loading.next(0, kDsFrame, false, 1024, 0, true);
            expect(d.push && d.fade_in && loading.target() == kTarget && loading.stats().underruns == 0,
                   "sustained loading silence: stalls keep base target and 0 underruns");
        }
        // Title BGM starts, then a genuine underrun occurs -> must grow target & count underrun.
        loading.next(kTarget, kDsFrame, false, 0, 0, false);
        loading.next(0, kDsFrame, false, 512, 0, false);
        expect(loading.target() > kTarget && loading.stats().underruns == 1,
               "after loading silence: genuine music underrun still grows target");
    }

    // 5) Cold start without explicit restart(): starting with silent_frame = true still protects
    // target_ until first audible audio arrives, and works even when set_min_target > 3 * kTarget.
    {
        AudioPacer cold(kTarget, 1.0);
        cold.next(0, kDsFrame, false, 0, 0, true);
        for (int i = 0; i < 10; i++) cold.next(0, kDsFrame, false, 512, 0, true);
        expect(cold.target() == kTarget && cold.stats().underruns == 0,
               "cold silent start without restart(): immune to boot underruns");
        cold.next(kTarget, kDsFrame, false, 0, 0, false);
        cold.next(0, kDsFrame, false, 512, 0, false);
        expect(cold.target() > kTarget && cold.stats().underruns == 1,
               "cold silent start: genuine underrun detected after audible frame");

        AudioPacer large(kTarget, 1.0);
        const int huge_min = kTarget * 4;
        large.set_min_target(huge_min);
        large.next(huge_min, kDsFrame, false, 0, 0, false);
        const int frames_for_huge = (huge_min + kDsFrame - 1) / kDsFrame;
        for (int i = 0; i < frames_for_huge; i++) large.next(huge_min, kDsFrame, false, 0, 0, true);
        large.next(0, kDsFrame, false, 1024, 0, true);
        expect(large.target() == huge_min && large.stats().underruns == 0,
               "large set_min_target: sustained loading silence still reaches target_ cap");
    }
}

// A change from a device with large blocks to a low-latency one must release
// only its old hardware margin. Model the queue actually draining at the
// returned frequency ratio rather than forcing it to follow the target.
void test_device_switch() {
    constexpr int base = 2181, large = 6000, count = 547;
    AudioPacer pacer(base,1.0);
    pacer.set_min_target(large);
    pacer.next(large-count,count,false,0);
    pacer.set_min_target(base/2);
    expect(pacer.target()==large, "device switch: no abrupt drop of buffered sound");
    double queue=large;
    int previous=pacer.target();
    int seconds_to_floor=0;
    for(int i=0;i<60*120;++i) {
        pacer.set_min_target(base/2);  // repeated equivalent format reports
        auto d=pacer.next(int(queue),count,false,0);
        expect(d.push && d.silence==0 && !d.fade_tail, "device switch drains without dropping/refilling");
        expect(pacer.target()<=previous && previous-pacer.target()<=2, "device switch gradual bound");
        if (pacer.target()==base && !seconds_to_floor) seconds_to_floor=i/60+1;
        previous=pacer.target();
        queue=std::max(0.0,queue+count-double(count)*d.ratio);
    }
    std::printf("device switch DS: %d -> %d target in %ds, final queue %.0f, underruns %u, drops %u\n",
                large,pacer.target(),seconds_to_floor,queue,pacer.stats().underruns,pacer.stats().dropped);
    expect(pacer.target()==base && seconds_to_floor>30 && seconds_to_floor<90, "device switch eventually reaches configured minimum");
    expect(queue < base + count*2 && pacer.stats().dropped==0 && pacer.stats().underruns==0, "device switch queue settles cleanly");

    AudioPacer learned(base,1.0);
    learned.set_min_target(large);
    learned.next(large,count,false,0);
    learned.next(0,count,false,700);
    const int old=learned.target();
    expect(old>large,"adaptive margin learned on the large device");
    learned.set_min_target(base);
    for(int i=0;i<60*120;++i) learned.next(learned.target(),count,false,0);
    expect(learned.target()==base+old-large,"release preserves learned margin");

    AudioPacer shaky(base,1.0);
    shaky.set_min_target(large);
    shaky.next(large,count,false,0);
    shaky.set_min_target(base);
    for(int i=0;i<60;++i) shaky.next(shaky.target(),count,false,0);
    const int before=shaky.target();
    shaky.next(0,count,false,512);
    const int after=shaky.target();
    expect(after>=before && shaky.stats().underruns==1,"genuine underrun cancels the device drain");
    for(int i=0;i<60*100;++i) shaky.next(shaky.target(),count,false,0);
    expect(shaky.target()==after,"do not continue draining during real instability");
}

void test_audio_telemetry() {
    using namespace ntr::audio_telemetry;
    Window w(1000.0); // synthetic source rate, no stream or audio samples
    constexpr uint64_t ms=1000000;
    w.begin(1000*ms,{5,40,2,1});
    w.observe(1010*ms,20,10);
    w.observe(1020*ms,10,20);
    w.observe(1045*ms,0,10);
    auto s=w.take(1050*ms,{7,74,3,4});
    expect(s.wall_ms==50 && s.observations==3 && s.queue_min==0 && s.queue_max==20 && s.queue_sum==30, "real zero depth distinct, source queue min/mean/max");
    expect(s.intervals==2 && s.gap_sum_ms==35 && s.gap_max_ms==25, "two irregular submission gaps");
    expect(s.deviation_sum_ms==5 && s.deviation_max_ms==5, "variable chunk duration, deviation not hardware latency");
    expect(s.delta.underruns==2 && s.delta.shortfall_samples==34 && s.delta.refills==1 && s.delta.dropped==3 && !s.counter_reset, "window counters not totals");
    auto text=format(s,25);
    expect(std::strstr(text.data(),"source_queue_ms=0.00/10.00/20.00") && std::strstr(text.data(),"shortfall_ms=34.00"), "sample values converted to source milliseconds");
    expect(std::strstr(text.data(),"submit_gap_ms=17.50/25.00") && std::strstr(text.data(),"nominal_deviation_ms=2.50/5.00"), "format means and maxima");
    s=w.take(1060*ms,{7,74,3,4});
    text=format(s,25);
    expect(!s.observations && !s.intervals && !s.delta.underruns && !s.delta.dropped, "report drains observations and deltas");
    expect(std::strstr(text.data(),"source_queue_ms=n/a") && std::strstr(text.data(),"submit_gap_ms=n/a"), "unobserved is not zero");
    w.observe(1070*ms,12,10);
    s=w.take(1080*ms,{7,74,3,4});
    expect(s.observations==1 && s.intervals==1 && s.gap_max_ms==25 && s.deviation_max_ms==15, "continuous gap assigned to window containing next observation");
    w.break_interval(); // pause/restart/device change: never measure that wall gap
    w.observe(5000*ms,12,10);
    w.observe(5010*ms,13,10);
    w.observe(5020*ms,-1,10); // SDL query failed: no observation, no continuity
    w.observe(6000*ms,14,10);
    w.observe(6010*ms,8,10,false); // intentional fast forward
    w.observe(9000*ms,16,10);
    s=w.take(9010*ms,{7,74,4,4});
    expect(s.observations==4 && s.intervals==1 && s.gap_max_ms==10 && !s.deviation_max_ms, "paused/invalid/fast-forward gaps excluded");
    expect(s.delta.refills==1 && !s.delta.underruns && !s.delta.shortfall_samples, "intentional refill not reported as shortfall");
    s=w.take(9020*ms,{1,2,0,0});
    expect(s.counter_reset && s.delta.underruns==1 && s.delta.shortfall_samples==2 && !s.delta.dropped, "counter reset explicit, no unsigned underflow");
}

}  // namespace

int main() {
    test_audio_telemetry();
    test_device_switch();
    test_drift();
    test_fast_forward();
    test_stall();
    test_catch_up();
    test_busy_machine();
    test_locked_speed();
    test_restart();
    test_rare_hiccup();
    test_large_blocks();
    test_hiccup_gap();
    test_tail();
    test_fade();
    test_fast_forward_exit();
    test_overflow_drop_zero_click();
    test_boot_silence_underrun_immunity();
    if (g_failures == 0) std::printf("ok\n");
    return g_failures == 0 ? 0 : 1;
}
