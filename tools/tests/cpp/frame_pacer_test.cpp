// runtime/src/frame_pacer.h on its own: compiled and run by tools/tests/test_frame_pacer.py.
// A simulated display refreshes at its true rate, which may differ a little from the one it
// reports; the game's loop works for a few milliseconds per frame, presents (or not) and asks
// the pacer how long to wait, as wait_frame in host.cpp does. Presents are modelled as:
//   - fifo: vsync, one frame queued (Direct3D 11's frame latency of 1, SDL_GPU's one frame in
//     flight): the present returns once the previous frame is on screen, and each frame shows
//     from the first refresh after both it and `interval` refreshes of the previous one;
//   - mailbox: no vsync (the compositor, or SDL_GPU's mailbox): the present returns at once,
//     each refresh shows the newest frame;
//   - hidden: the present returns at once and nothing is shown;
//   - slow: a present that takes 2 ms without waiting for the display (a software renderer).
// Each refresh that shows the same frame as the one before is a repeat, each presented frame
// never shown a drop: on a scrolling picture, both are the judder. Prints one line per failed
// check and exits with 1 if any failed.
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <initializer_list>

#include "frame_pacer.h"

namespace {

using ntr::FramePacer;
using ntr::lock_interval;

constexpr uint64_t kDsFrameNs = 1000000000ull * 263 * 2130 / 33513982;
int g_failures = 0;

void expect(bool ok, const char* what) {
    if (!ok) {
        std::printf("FAIL: %s\n", what);
        g_failures++;
    }
}

enum class Present { Fifo, Mailbox, Hidden, Slow };

struct Run {
    double true_hz = 60;      // the display's true refresh rate
    double reported_hz = 60;  // what it reports (0: not locked, the DS clock)
    int interval = 1;         // refreshes per frame when locked
    Present present = Present::Fifo;
    double seconds = 120;
    int hitch_every = 0;      // a frame of hitch_ms every that many frames (0: never)
    double hitch_ms = 30;
    bool fast_forward = false;
    double work_min_ms = 3, work_max_ms = 12;  // each frame's work, at random in between
    double light_ms = 0;  // a frame that is not shown takes this long (0: as any other)
    // interpolate_3d: a shown frame also draws an in-between frame of this many ms, unless the
    // load pauses them (extra_frames_paused, as gpu3d.cpp's tween_paused) when `pause_extra`.
    double extra_ms = 0;
    bool pause_extra = true;
};

struct Result {
    uint64_t frames = 0;  // emulated
    uint64_t shown = 0, skipped = 0;
    uint64_t repeats = 0, drops = 0;
    double fps = 0;
    int most_skipped_in_row = 0;
    uint64_t extra = 0;  // in-between frames drawn
};

uint32_t g_seed = 12345;
double random01() {
    g_seed = g_seed * 1664525u + 1013904223u;
    return (g_seed >> 8) / double(1 << 24);
}

Result simulate(const Run& run) {
    const double refresh = 1e9 / run.true_hz;
    const bool locked = run.reported_hz > 0;
    FramePacer pacer;
    pacer.configure(locked ? uint64_t(run.interval * 1e9 / run.reported_hz) : kDsFrameNs, locked);
    const double phase = 0.37 * refresh;  // the refreshes' times: phase + k * refresh
    auto first_refresh_from = [&](double t) { return std::ceil((t - phase) / refresh); };

    Result r;
    double t = 0;
    pacer.restart(0);
    bool skip = false;
    int in_row = 0;  // frames not shown in a row
    bool extra_paused = false;
    // fifo: refresh (index) at which the previous frame shows; mailbox: newest frame per refresh
    double previous_shown_at = -1;
    int64_t last_refresh = -1;  // mailbox: refresh index of the last presented frame
    const double end = run.seconds * 1e9;
    const double warm_up = 1e9;  // repeats and drops are counted after the first second
    for (uint64_t frame = 1; t < end; frame++) {
        r.frames++;
        double work = (run.work_min_ms + (run.work_max_ms - run.work_min_ms) * random01()) * 1e6;
        if (run.hitch_every && frame % run.hitch_every == 0) work = run.hitch_ms * 1e6;
        if (skip && run.light_ms > 0) work = run.light_ms * 1e6;  // host_light_frame
        if (run.extra_ms > 0 && !skip) {
            extra_paused = run.pause_extra && ntr::extra_frames_paused(extra_paused, pacer.shown_work_ns() / double(pacer.period()));
            if (!extra_paused) work += run.extra_ms * 1e6, r.extra++;
        }
        t += work;
        const bool ff_hidden = run.fast_forward && frame % 4 != 0;
        double waited = 0;
        if (skip || ff_hidden) {
            if (skip) r.skipped++;
            if (skip && ++in_row > r.most_skipped_in_row) r.most_skipped_in_row = in_row;
        } else {
            r.shown++;
            in_row = 0;
            if (run.present == Present::Fifo) {
                const int n = locked ? run.interval : 1;
                double at = first_refresh_from(t);
                if (previous_shown_at >= 0) {
                    at = std::max(at, previous_shown_at + n);
                    const double shown = phase + previous_shown_at * refresh;  // wait for the previous one
                    waited = std::max(0.0, shown - t);
                    t += waited;
                }
                // every refresh since the previous frame showed it again
                if (previous_shown_at >= 0 && t > warm_up) r.repeats += uint64_t(at - previous_shown_at) - uint64_t(n);
                previous_shown_at = at;
            } else if (run.present == Present::Slow) {
                waited = 2e6;
                t += waited;
            } else if (run.present == Present::Mailbox) {
                const int64_t at = int64_t(first_refresh_from(t));
                if (t > warm_up) {
                    if (at == last_refresh) r.drops++;  // replaced before it showed
                    if (last_refresh >= 0 && at > last_refresh + 1) r.repeats += uint64_t(at - last_refresh - 1);
                }
                last_refresh = at;
            }
        }
        t += 1e5 * random01();  // events, input
        const FramePacer::Step step = pacer.next(uint64_t(t), run.fast_forward, 4, uint64_t(waited));
        skip = step.skip_present;
        t += double(step.sleep_ns);
    }
    r.fps = r.frames / run.seconds;
    return r;
}

bool near(double a, double b, double tolerance) { return std::fabs(a / b - 1) <= tolerance; }

void report(const char* name, const Result& r) {
    std::printf("%-44s %7.3f fps, %6llu shown, %4llu caught up, %4llu repeats, %4llu drops\n", name, r.fps,
                (unsigned long long)r.shown, (unsigned long long)r.skipped, (unsigned long long)r.repeats,
                (unsigned long long)r.drops);
}

}  // namespace

int main() {
    // Which displays lock, and to how many refreshes per frame.
    expect(lock_interval(60.0, 4) == 1, "60 Hz locks, 1 refresh per frame");
    expect(lock_interval(59.94, 4) == 1, "59.94 Hz locks");
    expect(lock_interval(59.8261, 4) == 1, "the DS rate itself locks");
    expect(lock_interval(119.88, 4) == 2, "119.88 Hz locks, 2 refreshes per frame");
    expect(lock_interval(120.0, 1) == 0, "120 Hz does not lock where only 1 refresh per frame is possible");
    expect(lock_interval(240.0, 4) == 4, "240 Hz locks, 4 refreshes per frame");
    expect(lock_interval(144.0, 4) == 0, "144 Hz does not lock");
    expect(lock_interval(75.0, 4) == 0, "75 Hz does not lock");
    expect(lock_interval(50.0, 4) == 0, "50 Hz does not lock");
    expect(lock_interval(59.0, 4) == 0, "59 Hz (1.4 % off) does not lock");
    expect(lock_interval(0.0, 4) == 0, "an unknown rate does not lock");

    // How many frames the game is behind, for the sound (host_audio_push): the frames that the
    // next ones catch up at once.
    {
        FramePacer p;
        p.configure(kDsFrameNs, false);
        p.restart(0);
        expect(p.frames_behind(kDsFrameNs) == 0, "behind: on time");
        expect(p.frames_behind(kDsFrameNs * 7 / 2) == 2, "behind: 2.5 frames late is 2 frames to catch up");
        expect(p.frames_behind(kDsFrameNs * 8) == 0, "behind: far behind starts over, nothing caught up");
    }

    // Before: the DS clock, no vsync, on a 60 Hz display: a frame repeated about every 4.6 s,
    // and more where the jitter of the frames' work meets the refreshes (the judder).
    {
        Run run;
        run.reported_hz = 0;
        run.present = Present::Mailbox;
        const Result r = simulate(run);
        report("DS clock, no vsync, 60 Hz display", r);
        expect(near(r.fps, ntr::kDsFrameHz, 0.001), "the DS clock keeps 59.83 frames/s");
        expect(r.repeats + r.drops >= 120 / 5, "without vsync a 60 Hz display shows repeated or dropped frames");
    }
    // Locked to a 60 Hz display: every refresh shows a new frame, at the display's true rate,
    // whether it reports it exactly or 0.1 % off either way.
    for (double true_hz : {60.0, 59.94, 60.06}) {
        Run run;
        run.true_hz = true_hz;
        const Result r = simulate(run);
        char name[64];
        std::snprintf(name, sizeof name, "locked, display at %.2f Hz reporting 60", true_hz);
        report(name, r);
        expect(r.repeats == 0 && r.drops == 0, "locked: no refresh repeats a frame");
        expect(r.skipped == 0, "locked: no frame caught up without a hitch");
        expect(near(r.fps, true_hz, 0.0005), "locked: the game runs at the display's true rate");
    }
    // 120 Hz, 2 refreshes per frame.
    {
        Run run;
        run.true_hz = run.reported_hz = 119.88;
        run.interval = 2;
        const Result r = simulate(run);
        report("locked, 119.88 Hz, 2 refreshes per frame", r);
        expect(r.repeats == 0, "locked at 120 Hz: every frame shows for exactly 2 refreshes");
        expect(near(r.fps, 59.94, 0.0005), "locked at 120 Hz: 59.94 frames/s");
    }
    // A 30 ms frame now and then: the frame queued before it covers the refresh it misses,
    // and the next frames, whose presents wait less, make the time up: nothing to see.
    {
        Run run;
        run.hitch_every = 300;
        const Result r = simulate(run);
        report("locked, 60 Hz, a 30 ms frame every 300", r);
        expect(r.repeats == 0 && r.drops == 0 && r.skipped == 0, "a 30 ms frame is absorbed");
        expect(near(r.fps, 60.0, 0.0005), "30 ms frames do not slow the game down");
    }
    // A 45 ms frame: one refresh shows the frame before it again, and the next frame catches
    // up unseen, so the game (and its sound) keeps its speed.
    {
        Run run;
        run.hitch_every = 300;
        run.hitch_ms = 45;
        const Result r = simulate(run);
        report("locked, 60 Hz, a 45 ms frame every 300", r);
        const uint64_t hitches = r.frames / 300;
        expect(r.repeats <= hitches + 1 && r.repeats + 1 >= hitches, "a 45 ms frame repeats one refresh");
        expect(r.skipped <= hitches + 1 && r.skipped + 1 >= hitches, "a 45 ms frame makes one frame catch up unseen");
        expect(near(r.fps, 60.0, 0.0005), "45 ms frames do not slow the game down");
    }
    // A hidden window (the present returns at once): the pacer holds the display's rate, a
    // hair faster (FramePacer::kMarginPermille).
    {
        Run run;
        run.present = Present::Hidden;
        const Result r = simulate(run);
        report("locked, hidden window", r);
        expect(near(r.fps, 60.0, 0.004), "hidden: about the reported rate is kept (0.3 % faster)");
        expect(r.skipped == 0, "hidden: no frame caught up");
    }
    // Hidden with a 30 ms frame every 7: the time lost is made up.
    {
        Run run;
        run.present = Present::Hidden;
        run.hitch_every = 7;
        const Result r = simulate(run);
        report("locked, hidden window, a 30 ms frame every 7", r);
        expect(near(r.fps, 60.0, 0.004), "hidden: late frames are caught up");
    }
    // Overloaded: every shown frame takes 30 ms (3D at a resolution too high for the
    // processor) and one that is not shown 5 ms (host_light_frame). Up to 3 frames in a row
    // catch up unseen, so the game and its sound keep their speed; the picture loses frames.
    for (bool locked : {false, true}) {
        for (double heavy : {20.0, 30.0, 45.0}) {
            Run run;
            if (!locked) run.reported_hz = 0, run.present = Present::Mailbox;
            run.work_min_ms = heavy, run.work_max_ms = heavy + 2;
            run.light_ms = 5;
            run.seconds = 30;
            const Result r = simulate(run);
            char name[64];
            std::snprintf(name, sizeof name, "%s, shown frames of %.0f ms, others 5", locked ? "locked" : "DS clock",
                          heavy);
            report(name, r);
            expect(near(r.fps, locked ? 60.0 : ntr::kDsFrameHz, 0.003), "overloaded: the game keeps its speed");
            expect(r.most_skipped_in_row <= FramePacer::kMaxSkips, "overloaded: at most 3 frames in a row unseen");
            expect(r.shown >= uint64_t(r.frames / (FramePacer::kMaxSkips + 1)), "overloaded: a frame in 4 is shown");
        }
    }
    // The in-between frames of interpolate_3d doubling the 3D work: shown frames of 12 ms plus
    // 12 ms for the in-between frame. Without pausing them the pacer is overloaded and shows a
    // frame in 3 or 4; paused while overloaded, the game shows most frames again.
    {
        Run run;
        run.work_min_ms = 11, run.work_max_ms = 13;
        run.light_ms = 4;
        run.extra_ms = 12;
        run.seconds = 30;
        run.pause_extra = false;
        const Result always = simulate(run);
        report("locked, shown 12 ms + in-between 12 ms", always);
        run.pause_extra = true;
        const Result paused = simulate(run);
        report("locked, the same, in-between paused", paused);
        expect(near(paused.fps, 60.0, 0.003), "in-between paused: the game keeps its speed");
        expect(paused.shown > always.shown * 3 / 2, "in-between paused when overloaded: more frames shown");
        // A light load keeps them: shown frames of 5 ms plus 5 ms are well under a frame.
        run.work_min_ms = 4, run.work_max_ms = 6, run.extra_ms = 5;
        const Result light = simulate(run);
        expect(light.skipped == 0 && light.extra >= light.shown * 9 / 10, "in-between frames kept when there is time");
    }
    expect(!ntr::extra_frames_paused(false, 0.85) && ntr::extra_frames_paused(false, 0.95), "in-between: paused above 90 %");
    expect(ntr::extra_frames_paused(true, 0.7) && !ntr::extra_frames_paused(true, 0.5), "in-between: resumed under 60 %");
    // Too heavy even so (80 ms per shown frame): the game slows down, but no faster than
    // before, and still shows a frame in 4.
    {
        Run run;
        run.reported_hz = 0, run.present = Present::Mailbox;
        run.work_min_ms = 80, run.work_max_ms = 82;
        run.light_ms = 5;
        run.seconds = 30;
        const Result r = simulate(run);
        report("DS clock, shown frames of 80 ms, others 5", r);
        expect(r.fps > 1000.0 / 82, "far too heavy: faster than showing every frame");
        expect(r.most_skipped_in_row <= FramePacer::kMaxSkips, "far too heavy: at most 3 frames in a row unseen");
    }
    // Light work with a 30 ms frame now and then is not overload: nothing more is skipped.
    {
        Run run;
        run.reported_hz = 0, run.present = Present::Mailbox;
        run.hitch_every = 10;
        run.light_ms = 5;
        const Result r = simulate(run);
        report("DS clock, a 30 ms frame every 10", r);
        expect(r.skipped == 0, "DS clock: hitches alone are not overload");
    }

    // A present that takes long without waiting for the display: no runaway.
    {
        Run run;
        run.present = Present::Slow;
        const Result r = simulate(run);
        report("locked, presents of 2 ms without vsync", r);
        expect(near(r.fps, 60.0, 0.004), "slow presents: about the reported rate is kept");
    }
    // Fast forward (4x) locked: every 4th frame shown, each on its own refresh.
    {
        Run run;
        run.fast_forward = true;
        run.seconds = 30;
        run.work_min_ms = 1;
        run.work_max_ms = 3;
        const Result r = simulate(run);
        report("locked, fast forward 4x", r);
        expect(near(r.fps, 240.0, 0.002), "fast forward 4x runs 4 frames per refresh");
        expect(r.repeats == 0, "fast forward: no refresh repeats a frame");
    }
    // vsync on with a 144 Hz display (not locked): the DS clock still sets the speed.
    {
        Run run;
        run.true_hz = 144;
        run.reported_hz = 0;
        const Result r = simulate(run);
        report("DS clock, vsync, 144 Hz display", r);
        expect(near(r.fps, ntr::kDsFrameHz, 0.001), "vsync on an unlocked display keeps 59.83 frames/s");
    }
    if (g_failures == 0) std::printf("ok\n");
    return g_failures ? 1 : 0;
}
