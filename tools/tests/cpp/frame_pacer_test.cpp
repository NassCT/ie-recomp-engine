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
using ntr::VsyncMode;
using ntr::VsyncPlan;
using ntr::lock_interval;
using ntr::plan_vsync;

constexpr uint64_t kDsFrameNs = ntr::kDsFrameNs;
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
    int interval = 1;         // refreshes per presented frame when locked or cadence-synced
    int hw_interval = 0;      // hardware swap interval (0: same as interval; 1: SDL_GPU single-refresh vsync)
    bool mobile_recovery = false;
    bool cadence_sync = false;// true: hw_vsync = 1 + pre_present_sleep_ns() software cadence (R-28)
    int present_div = 1;      // emulated frames per presented frame (1 = 60 fps, 2 = 30 fps)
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
    uint64_t shown = 0, skipped = 0, capped = 0;
    uint64_t repeats = 0, drops = 0;
    double fps = 0;
    double shown_fps = 0;
    double present_gap_min_ms = 1e9, present_gap_max_ms = 0;  // between consecutive presents after warm-up
    double shown_work_ms = 0;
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
    const bool locked = run.reported_hz > 0 && !run.cadence_sync;
    const bool synced = run.reported_hz > 0;
    const uint64_t period_ns =
        synced ? uint64_t(run.interval * 1e9 / (run.reported_hz * run.present_div)) : kDsFrameNs;
    const uint64_t refresh_ns = run.reported_hz > 0 ? uint64_t(std::llround(1e9 / run.reported_hz)) : 0;
    FramePacer pacer;
    pacer.configure(period_ns, locked, run.present_div, run.cadence_sync, refresh_ns);
    pacer.set_mobile_recovery(run.mobile_recovery);
    const double phase = 0.37 * refresh;  // the refreshes' times: phase + k * refresh
    auto first_refresh_from = [&](double t) { return std::ceil((t - phase) / refresh); };

    Result r;
    double t = 0;
    pacer.restart(0);
    bool skip = false, cap = false;
    int in_row = 0;  // presentation slots not shown in a row (catching up)
    bool extra_paused = false;
    // fifo: refresh (index) at which the previous frame shows; mailbox: newest frame per refresh
    double previous_shown_at = -1;
    int64_t last_refresh = -1;  // mailbox: refresh index of the last presented frame
    double last_present_t = -1;
    const double end = run.seconds * 1e9;
    const double warm_up = 1e9;  // repeats, drops and gap bounds are counted after the first second
    const uint64_t ff_step = 4u * uint64_t(run.present_div);
    for (uint64_t frame = 1; t < end; frame++) {
        r.frames++;
        double work = (run.work_min_ms + (run.work_max_ms - run.work_min_ms) * random01()) * 1e6;
        if ((skip || cap) && run.light_ms > 0) work = run.light_ms * 1e6;  // host_light_frame
        if (run.hitch_every && frame % run.hitch_every == 0) work = run.hitch_ms * 1e6;
        if (run.extra_ms > 0 && !skip && !cap) {
            extra_paused = run.pause_extra && ntr::extra_frames_paused(extra_paused, pacer.cycle_work_ns() / double(pacer.cycle_period()));
            if (!extra_paused) work += run.extra_ms * 1e6, r.extra++;
        }
        t += work;
        const bool ff_hidden = run.fast_forward && frame % ff_step != 0;
        double waited = 0;
        if (skip || cap || ff_hidden) {
            if (skip) r.skipped++;
            if (cap) r.capped++;
            if (skip && ++in_row > r.most_skipped_in_row) r.most_skipped_in_row = in_row;
        } else {
            r.shown++;
            in_row = 0;
            const uint64_t hold = pacer.pre_present_sleep_ns(uint64_t(t), run.fast_forward);
            t += double(hold);
            waited += double(hold);
            if (run.present == Present::Fifo) {
                const int hw_n = run.hw_interval > 0 ? run.hw_interval : (locked ? run.interval : 1);
                const int expected_n = synced ? run.interval : 1;
                double at = first_refresh_from(t);
                if (previous_shown_at >= 0) {
                    at = std::max(at, previous_shown_at + hw_n);
                    const double shown = phase + previous_shown_at * refresh;  // wait for the previous one
                    const double present_wait = std::max(0.0, shown - t);
                    waited += present_wait;
                    t += present_wait;
                }
                // Count any deviation from expected_n refreshes per shown frame as repeat/drop.
                if (previous_shown_at >= 0 && t > warm_up) {
                    const int64_t delta = int64_t(at - previous_shown_at);
                    if (delta > expected_n) r.repeats += uint64_t(delta - expected_n);
                    else if (delta < expected_n) r.drops += uint64_t(expected_n - delta);
                }
                previous_shown_at = at;
            } else if (run.present == Present::Slow) {
                waited += 2e6;
                t += 2e6;
            } else if (run.present == Present::Mailbox) {
                const int64_t at = int64_t(first_refresh_from(t));
                if (t > warm_up) {
                    if (at == last_refresh) r.drops++;  // replaced before it showed
                    if (last_refresh >= 0 && at > last_refresh + 1) r.repeats += uint64_t(at - last_refresh - 1);
                }
                last_refresh = at;
            }
            if (t > warm_up && last_present_t >= 0) {
                const double gap_ms = (t - last_present_t) / 1e6;
                r.present_gap_min_ms = std::min(r.present_gap_min_ms, gap_ms);
                r.present_gap_max_ms = std::max(r.present_gap_max_ms, gap_ms);
            }
            last_present_t = t;
        }
        t += 1e5 * random01();  // events, input
        const FramePacer::Step step = pacer.next(uint64_t(t), run.fast_forward, 4, uint64_t(waited));
        skip = step.skip_present;
        cap = step.cap_present;
        t += double(step.sleep_ns);
    }
    r.fps = r.frames / run.seconds;
    r.shown_fps = r.shown / run.seconds;
    r.shown_work_ms = std::max(0.0, pacer.shown_work_ns()) / 1e6;
    return r;
}

bool near(double a, double b, double tolerance) { return std::fabs(a / b - 1) <= tolerance; }

void report(const char* name, const Result& r) {
    std::printf("%-44s %7.3f fps (%6.3f shown), %6llu shown, %4llu caught up, %4llu repeats, %4llu drops\n", name, r.fps,
                r.shown_fps, (unsigned long long)r.shown, (unsigned long long)r.skipped, (unsigned long long)r.repeats,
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
    // 30 fps presentation cap (present_div = 2): 30 / 60 / 90 / 120 Hz lock at 1 / 2 / 3 / 4 refreshes.
    expect(lock_interval(30.0, 4, 2) == 1, "30 fps cap: 30 Hz locks, 1 refresh per shown frame");
    expect(lock_interval(60.0, 4, 2) == 2, "30 fps cap: 60 Hz locks, 2 refreshes per shown frame");
    expect(lock_interval(59.94, 4, 2) == 2, "30 fps cap: 59.94 Hz locks, 2 refreshes per shown frame");
    expect(lock_interval(90.0, 4, 2) == 3, "30 fps cap: 90 Hz locks, 3 refreshes per shown frame");
    expect(lock_interval(120.0, 4, 2) == 4, "30 fps cap: 120 Hz locks, 4 refreshes per shown frame");
    expect(lock_interval(60.0, 1, 2) == 0, "30 fps cap: 60 Hz does not lock with max_interval = 1");
    expect(lock_interval(144.0, 4, 2) == 0, "30 fps cap: 144 Hz does not lock");
    expect(lock_interval(75.0, 4, 2) == 0, "30 fps cap: 75 Hz does not lock");
    expect(lock_interval(240.0, 4, 2) == 0, "30 fps cap: 240 Hz does not lock (needs 8 > 4)");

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
    // A mobile device may have sustained, very expensive shown frames. Keep
    // a bounded backlog to prioritize the simulation and its audio; even an
    // overload above four periods must not turn every frame into a full draw.
    for (bool locked : {false, true}) {
        Run run;
        run.reported_hz = locked ? 60 : 0;
        run.present = locked ? Present::Fifo : Present::Mailbox;
        run.work_min_ms = 80; run.work_max_ms = 106; run.light_ms = 5; run.seconds = 60;
        const Result before = simulate(run);
        run.mobile_recovery = true;
        const Result after = simulate(run);
        report(locked ? "mobile severe sustained, locked baseline" : "mobile severe sustained, unlocked baseline", before);
        report(locked ? "mobile severe sustained, locked recovery" : "mobile severe sustained, unlocked recovery", after);
        expect(after.fps > before.fps * 1.15, "mobile: more game/audio frames during a sustained overload");
        expect(after.most_skipped_in_row <= FramePacer::kMaxSkips, "mobile: bounded recovery, no indefinite hidden frames");
        expect(after.fps <= 60.5, "mobile: no runaway");
    }
    {
        Run run;
        run.reported_hz = 0; run.present = Present::Mailbox; run.mobile_recovery = true;
        run.work_min_ms = 3; run.work_max_ms = 5; run.hitch_every = 120; run.hitch_ms = 100;
        run.light_ms = 4; run.seconds = 60;
        const Result r = simulate(run);
        report("mobile light work with occasional 100 ms hitch", r);
        expect(r.skipped == 0, "mobile: occasional long hitch does not trigger sustained recovery");
        expect(r.fps >= 57, "mobile: normal pacing retained");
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

    // ---------------------------------------------------------------------------------------
    // 30 fps presentation cap ([video] fps_cap = 30, present_div = 2):
    // Simulation, input and audio keep full 60 Hz DS speed while presentation runs at 30 fps.
    // ---------------------------------------------------------------------------------------
    // Locked to 60 Hz (true 59.94, 60.00, 60.06): 2 refreshes per shown frame, 0 repeats,
    // exact 33.33 ms cadence, full 60 Hz emulation speed.
    for (double true_hz : {60.0, 59.94, 60.06}) {
        Run run;
        run.true_hz = true_hz;
        run.reported_hz = 60.0;
        run.interval = 2;
        run.present_div = 2;
        run.light_ms = 2;
        const Result r = simulate(run);
        char name[64];
        std::snprintf(name, sizeof name, "30 fps cap, locked, %.2f Hz reporting 60", true_hz);
        report(name, r);
        expect(r.repeats == 0 && r.drops == 0, "30 fps locked: no refresh repeats a frame");
        expect(r.skipped == 0, "30 fps locked: no catch-up skips without a hitch");
        expect(near(r.fps, true_hz, 0.001), "30 fps locked: simulation keeps full 60 Hz speed");
        expect(near(r.shown_fps, true_hz / 2, 0.001), "30 fps locked: presentation runs at exact 30 Hz");
        const double expected_gap = 2000.0 / true_hz;
        expect(std::fabs(r.present_gap_min_ms - expected_gap) < 0.05 &&
                   std::fabs(r.present_gap_max_ms - expected_gap) < 0.05,
               "30 fps locked: rock-solid 33.33 ms present cadence");
    }
    // Locked to 90 Hz (3 refreshes per shown frame) and 120 Hz (4 refreshes per shown frame).
    for (auto [hz, iv] : std::initializer_list<std::pair<double, int>>{{90.0, 3}, {120.0, 4}}) {
        Run run;
        run.true_hz = run.reported_hz = hz;
        run.interval = iv;
        run.present_div = 2;
        run.light_ms = 2;
        const Result r = simulate(run);
        char name[64];
        std::snprintf(name, sizeof name, "30 fps cap, locked, %.0f Hz (%d refreshes)", hz, iv);
        report(name, r);
        expect(r.repeats == 0 && r.skipped == 0, "30 fps locked (90/120 Hz): zero repeats and skips");
        expect(near(r.fps, hz * 2 / iv, 0.001), "30 fps locked (90/120 Hz): full 60 Hz simulation");
        expect(near(r.shown_fps, hz / iv, 0.001), "30 fps locked (90/120 Hz): exact 30 Hz presentation");
    }
    // Unlocked (DS clock: vsync = off, or SDL_GPU on 60/144 Hz): 59.83 Hz simulation, 29.91 Hz
    // presentation with steady 33.43 ms cadence for external frame generation.
    for (Present mode : {Present::Mailbox, Present::Fifo}) {
        Run run;
        run.true_hz = 144;
        run.reported_hz = 0;
        run.present_div = 2;
        run.present = mode;
        run.work_min_ms = 5;
        run.work_max_ms = 5;
        run.light_ms = 2;
        const Result r = simulate(run);
        report(mode == Present::Mailbox ? "30 fps cap, DS clock, vsync off (144 Hz)"
                                        : "30 fps cap, DS clock, vsync on (144 Hz)",
               r);
        expect(near(r.fps, ntr::kDsFrameHz, 0.001), "30 fps DS clock: full 59.83 Hz simulation");
        expect(near(r.shown_fps, ntr::kDsFrameHz / 2, 0.001), "30 fps DS clock: exact 29.91 Hz presentation");
        expect(r.skipped == 0, "30 fps DS clock: no catch-up skips");
        const double expected_gap = 2000.0 / ntr::kDsFrameHz;
        expect(std::fabs(r.present_gap_min_ms - expected_gap) < 0.25 &&
                   std::fabs(r.present_gap_max_ms - expected_gap) < 0.25,
               "30 fps DS clock: steady 33.43 ms present cadence");
    }
    // Heavy 3D that exceeds one 60 Hz frame (20 ms shown + 3 ms light = 23 ms < 33.3 ms):
    // fits comfortably inside the 30 fps budget without overloading or skipping.
    for (bool locked : {false, true}) {
        Run run;
        if (locked) {
            run.interval = 2;
        } else {
            run.reported_hz = 0;
            run.present = Present::Mailbox;
        }
        run.present_div = 2;
        run.work_min_ms = 20;
        run.work_max_ms = 22;
        run.light_ms = 3;
        run.seconds = 30;
        const Result r = simulate(run);
        report(locked ? "30 fps cap, locked, 20 ms shown + 3 ms light"
                      : "30 fps cap, DS clock, 20 ms shown + 3 ms light",
               r);
        expect(near(r.fps, locked ? 60.0 : ntr::kDsFrameHz, 0.003), "30 fps heavy (20 ms): full 60 Hz speed");
        expect(near(r.shown_fps, locked ? 30.0 : ntr::kDsFrameHz / 2, 0.003), "30 fps heavy (20 ms): full 30 fps shown");
        expect(r.skipped == 0, "30 fps heavy (20 ms): fits in 33.3 ms budget, zero catch-up skips");
    }
    // Truly overloaded even at 30 fps (45 ms shown + 5 ms light = 50 ms > 33.3 ms): skips
    // presentation slots so simulation and audio STILL keep full 60 Hz speed.
    for (bool locked : {false, true}) {
        Run run;
        if (locked) {
            run.interval = 2;
        } else {
            run.reported_hz = 0;
            run.present = Present::Mailbox;
        }
        run.present_div = 2;
        run.work_min_ms = 45;
        run.work_max_ms = 47;
        run.light_ms = 5;
        run.seconds = 30;
        const Result r = simulate(run);
        report(locked ? "30 fps cap, locked, overloaded 45 ms + 5 ms"
                      : "30 fps cap, DS clock, overloaded 45 ms + 5 ms",
               r);
        expect(near(r.fps, locked ? 60.0 : ntr::kDsFrameHz, 0.004), "30 fps overloaded: simulation keeps full 60 Hz");
        expect(r.most_skipped_in_row <= FramePacer::kMaxSkips, "30 fps overloaded: bounded consecutive skips");
        expect(r.shown > 0, "30 fps overloaded: still shows frames");
    }
    // 30 fps cap: hidden window and slow present (no runaway).
    for (Present mode : {Present::Hidden, Present::Slow}) {
        Run run;
        run.interval = 2;
        run.present_div = 2;
        run.present = mode;
        run.light_ms = 2;
        const Result r = simulate(run);
        report(mode == Present::Hidden ? "30 fps cap, locked, hidden window"
                                       : "30 fps cap, locked, slow present (2 ms)",
               r);
        expect(near(r.fps, 60.0, 0.004), "30 fps hidden/slow: keeps about 60 Hz simulation");
        expect(near(r.shown_fps, 30.0, 0.004), "30 fps hidden/slow: keeps about 30 Hz presents");
        expect(r.skipped == 0, "30 fps hidden/slow: no catch-up skips");
    }
    // 30 fps cap + fast forward 4x (locked and unlocked): 8 emulated frames per 30 Hz present = 240 emulated fps.
    for (bool locked : {true, false}) {
        Run run;
        if (locked) {
            run.interval = 2;
        } else {
            run.reported_hz = 0;
            run.present = Present::Mailbox;
        }
        run.present_div = 2;
        run.fast_forward = true;
        run.seconds = 30;
        run.work_min_ms = 1;
        run.work_max_ms = 2;
        run.light_ms = 1;
        const Result r = simulate(run);
        report(locked ? "30 fps cap, locked, fast forward 4x" : "30 fps cap, DS clock, fast forward 4x", r);
        expect(near(r.fps, locked ? 240.0 : ntr::kDsFrameHz * 4, 0.003), "30 fps fast forward 4x: keeps true 4x speed");
        expect(near(r.shown_fps, locked ? 30.0 : ntr::kDsFrameHz / 2, 0.003), "30 fps fast forward 4x: stays capped at 30 shown fps");
        if (locked) expect(r.repeats == 0, "30 fps fast forward 4x locked: zero repeats");
    }
    // 30 fps cap + 45 ms hitch absorbed cleanly (both even capped and odd shown frames),
    // and 75 ms hitch caught up without slowing down.
    for (int every : {300, 301}) {
        Run run;
        run.interval = 2;
        run.present_div = 2;
        run.hitch_every = every;
        run.hitch_ms = 45;
        run.light_ms = 2;
        const Result r = simulate(run);
        char name[64];
        std::snprintf(name, sizeof name, "30 fps cap, locked, 45 ms hitch every %d", every);
        report(name, r);
        expect(r.repeats == 0 && r.skipped == 0, "30 fps locked: 45 ms hitch absorbed without repeat");
        expect(near(r.fps, 60.0, 0.001), "30 fps locked: 45 ms hitch does not slow game");
    }
    for (int every : {300, 301}) {
        Run run;
        run.interval = 2;
        run.present_div = 2;
        run.hitch_every = every;
        run.hitch_ms = 75;
        run.light_ms = 2;
        const Result r = simulate(run);
        char name[64];
        std::snprintf(name, sizeof name, "30 fps cap, locked, 75 ms hitch every %d", every);
        report(name, r);
        expect(near(r.fps, 60.0, 0.001), "30 fps locked: 75 ms hitch does not slow game");
        expect(r.skipped > 0, "30 fps locked: 75 ms hitch triggers catch-up skip");
    }
    // ---------------------------------------------------------------------------------------
    // R-28: SDL_GPU (hw_multi_interval = false, hw_vsync1 = true) with vsync = auto on
    // 120 / 180 / 240 Hz displays (and 30 fps cap on 60 / 90 / 120 / 180 / 240 Hz):
    // keeps hardware vsync = 1 and cadence-syncs the pacer instead of disabling vsync.
    // ---------------------------------------------------------------------------------------
    {
        for (auto [hz, iv] : std::initializer_list<std::pair<double, int>>{{120.0, 2}, {119.88, 2}, {180.0, 3}, {240.0, 4}}) {
            const VsyncPlan gpu = plan_vsync(VsyncMode::Auto, hz, 1, true, false, true);
            expect(gpu.hw_vsync == 1, "R-28 SDL_GPU auto 120/180/240 Hz: hw_vsync stays 1 (tear-free)");
            expect(gpu.interval == iv, "R-28 SDL_GPU auto 120/180/240 Hz: detects exact refresh multiple");
            expect(!gpu.locked && gpu.cadence_sync, "R-28 SDL_GPU auto: enables cadence_sync");
            expect(near(double(gpu.period_ns), iv * 1e9 / hz, 0.0005), "R-28 SDL_GPU auto: display-rate period");
            expect(near(gpu.audio_speed, (hz / iv) / ntr::kDsFrameHz, 0.0005), "R-28 SDL_GPU auto: matched audio speed");

            const VsyncPlan gl = plan_vsync(VsyncMode::Auto, hz, 1, true, true, true);
            expect(gl.hw_vsync == iv && gl.locked && !gl.cadence_sync,
                   "R-28 multi-interval renderer: uses hardware interval lock");
        }
        // Non-multiple displays with vsync = auto stay off on DS clock; vsync = on keeps hw_vsync = 1.
        for (double hz : {0.0, 75.0, 144.0}) {
            const VsyncPlan a = plan_vsync(VsyncMode::Auto, hz, 1, true, false, true);
            expect(a.hw_vsync == 0 && !a.locked && !a.cadence_sync && a.period_ns == kDsFrameNs,
                   "R-28 auto on non-multiple Hz: unlocked DS clock");
            const VsyncPlan on = plan_vsync(VsyncMode::On, hz, 1, true, false, true);
            expect(on.hw_vsync == 1 && !on.locked && !on.cadence_sync && on.period_ns == kDsFrameNs,
                   "R-28 on on non-multiple Hz: hw_vsync 1 with DS clock");
        }
        // vsync = off or throttle = false always disables vsync and cadence sync.
        const VsyncPlan off = plan_vsync(VsyncMode::Off, 120.0, 1, true, false, true);
        expect(off.hw_vsync == 0 && !off.cadence_sync && !off.locked, "R-28 vsync = off disables sync");
        const VsyncPlan fast = plan_vsync(VsyncMode::Auto, 120.0, 1, false, false, true);
        expect(fast.hw_vsync == 0 && !fast.cadence_sync && !fast.locked, "R-28 NTR_FAST disables sync");
        // 30 fps cap under SDL_GPU on 60 / 90 / 120 / 180 / 240 Hz.
        for (auto [hz, iv] : std::initializer_list<std::pair<double, int>>{{60.0, 2}, {90.0, 3}, {120.0, 4}, {180.0, 6}, {240.0, 8}}) {
            const VsyncPlan cap30 = plan_vsync(VsyncMode::Auto, hz, 2, true, false, true);
            expect(cap30.hw_vsync == 1 && cap30.cadence_sync && cap30.interval == iv,
                   "R-28 SDL_GPU 30 fps cap: cadence_sync at exact refresh multiple");
        }
    }
    // Simulate SDL_GPU (hw_interval = 1) cadence_sync at 120, 180, and 240 Hz with random 3..12 ms jitter.
    for (auto [hz, iv] : std::initializer_list<std::pair<double, int>>{{120.0, 2}, {180.0, 3}, {240.0, 4}}) {
        Run run;
        run.true_hz = run.reported_hz = hz;
        run.interval = iv;
        run.hw_interval = 1;
        run.cadence_sync = true;
        run.work_min_ms = 3;
        run.work_max_ms = 12;
        const Result r = simulate(run);
        char name[64];
        std::snprintf(name, sizeof name, "R-28 SDL_GPU cadence_sync, %.0f Hz (%d refreshes)", hz, iv);
        report(name, r);
        expect(r.repeats == 0 && r.drops == 0, "R-28 SDL_GPU cadence_sync: zero repeats and zero drops");
        expect(r.skipped == 0, "R-28 SDL_GPU cadence_sync: zero catch-up skips");
        expect(near(r.fps, hz / iv, 0.001), "R-28 SDL_GPU cadence_sync: exact 60 Hz frame rate");
        expect(r.shown_work_ms > 5.0 && r.shown_work_ms < 10.5,
               "R-28 SDL_GPU cadence_sync: CPU work excludes pre-present hold");
    }
    // Simulate SDL_GPU cadence_sync with 30 fps cap on 60, 120, and 240 Hz.
    for (auto [hz, iv] : std::initializer_list<std::pair<double, int>>{{60.0, 2}, {120.0, 4}, {240.0, 8}}) {
        Run run;
        run.true_hz = run.reported_hz = hz;
        run.interval = iv;
        run.hw_interval = 1;
        run.cadence_sync = true;
        run.present_div = 2;
        run.work_min_ms = 3;
        run.work_max_ms = 10;
        run.light_ms = 2;
        const Result r = simulate(run);
        char name[64];
        std::snprintf(name, sizeof name, "R-28 SDL_GPU 30fps cap, %.0f Hz (%d refreshes)", hz, iv);
        report(name, r);
        expect(r.repeats == 0 && r.drops == 0 && r.skipped == 0,
               "R-28 SDL_GPU 30 fps cap: zero repeats, drops, and skips");
        expect(near(r.fps, hz * 2 / iv, 0.001), "R-28 SDL_GPU 30 fps cap: 60 Hz simulation");
        expect(near(r.shown_fps, hz / iv, 0.001), "R-28 SDL_GPU 30 fps cap: 30 Hz shown");
    }
    // Simulate SDL_GPU 120 Hz cadence_sync under overload and fast forward.
    {
        Run heavy;
        heavy.true_hz = heavy.reported_hz = 120.0;
        heavy.interval = 2;
        heavy.hw_interval = 1;
        heavy.cadence_sync = true;
        heavy.work_min_ms = 25;
        heavy.work_max_ms = 27;
        heavy.light_ms = 4;
        heavy.seconds = 30;
        const Result rh = simulate(heavy);
        report("R-28 SDL_GPU 120 Hz overloaded (25 ms)", rh);
        expect(near(rh.fps, 60.0, 0.004), "R-28 overloaded: keeps 60 Hz simulation");
        expect(rh.most_skipped_in_row <= FramePacer::kMaxSkips, "R-28 overloaded: bounded skips");

        Run ff;
        ff.true_hz = ff.reported_hz = 120.0;
        ff.interval = 2;
        ff.hw_interval = 1;
        ff.cadence_sync = true;
        ff.fast_forward = true;
        ff.work_min_ms = 1;
        ff.work_max_ms = 2;
        ff.seconds = 30;
        const Result rf = simulate(ff);
        report("R-28 SDL_GPU 120 Hz fast forward 4x", rf);
        expect(near(rf.fps, 240.0, 0.004), "R-28 fast forward 4x: 240 fps");
    }
    // ExtraFramesGuard: backoff prevents pause/resume oscillation on borderline ~58 % base load.
    {
        ntr::ExtraFramesGuard g;
        constexpr uint64_t kSec = ntr::ExtraFramesGuard::kSecondNs;
        expect(!g.update(0, 0.85), "guard: does not pause at 85 %");
        expect(!g.update(1 * kSec, -1.0), "guard: load < 0 keeps running state");
        expect(g.update(2 * kSec, 0.95), "guard: pauses above 90 %");
        expect(g.rest_ns() == 10 * kSec, "guard: first rest is 10 s");
        expect(g.update(5 * kSec, 0.50), "guard: stays paused during 10 s rest even at 50 %");
        expect(g.update(8 * kSec, -1.0), "guard: load < 0 keeps paused state");
        expect(g.update(12 * kSec, 0.65), "guard: stays paused after rest while load >= 60 %");
        expect(!g.update(12 * kSec, 0.58), "guard: resumes after rest once load < 60 %");
        // Second pause before 60 s stable doubles rest to 20 s.
        expect(g.update(13 * kSec, 0.92), "guard: pauses again on overload");
        expect(g.rest_ns() == 20 * kSec, "guard: second rest doubles to 20 s");
        expect(g.update(32 * kSec, 0.50), "guard: stays paused until 20 s elapses");
        expect(!g.update(33 * kSec, 0.50), "guard: resumes after 20 s rest");
        // Running cleanly for 60 s resets backoff.
        expect(!g.update(93 * kSec, 0.50), "guard: runs cleanly past stable window");
        expect(g.rest_ns() == 0, "guard: backoff resets after 60 s clean");
        // Cap at 300 s.
        uint64_t t = 100 * kSec;
        for (int i = 0; i < 8; i++) {
            g.pause(t);
            t += g.rest_ns();
            expect(!g.update(t, 0.50), "guard: resumes after capped rest");
        }
        expect(g.rest_ns() == 300 * kSec, "guard: rest capped at 300 s");
        // pause(now, min_rest_ns) honors SmoothClock's rest and reset() clears immediately.
        g.reset();
        expect(!g.paused() && g.rest_ns() == 0, "guard: reset clears pause and backoff");
        g.pause(200 * kSec, 40 * kSec);
        expect(g.paused() && g.rest_ns() == 40 * kSec, "guard: honors min_rest_ns");
        expect(g.update(239 * kSec, 0.10), "guard: stays paused for min_rest_ns");
        expect(!g.update(240 * kSec, 0.10), "guard: resumes after min_rest_ns");
        g.pause(245 * kSec, 10 * kSec);
        expect(g.rest_ns() == 80 * kSec, "guard: subsequent pause doubles past prior 40 s");
        g.pause(246 * kSec, 120 * kSec);
        expect(g.rest_ns() == 120 * kSec, "guard: extends active pause if min_rest_ns is longer");
        g.reset();
        expect(!g.paused(), "guard: reset clears forced pause");
        // Simulate Mac M1 borderline scene over 120 s (base 58 %, active 130 %): at most 4 pauses (10, 20, 40, 80 s).
        const uint64_t frame_ns = ntr::kDsFrameNs;
        double ema = 0.58;
        int transitions = 0;
        bool prev = false;
        g.pause(0, 10 * kSec);  // handoff from smooth_stop()
        prev = g.paused();
        for (uint64_t f = 1; f <= 7200; f++) {
            const double sample = g.paused() ? 0.58 : 1.30;
            ema += (sample - ema) * FramePacer::kWorkSmoothing;
            const bool now_paused = g.update(f * frame_ns, ema);
            if (now_paused != prev) transitions++;
            prev = now_paused;
        }
        expect(transitions <= 8, "guard: borderline 58%/130% scene does not oscillate over 120 s");
    }
    // FramePacer::reset_work() clears stale work averages when returning from SmoothClock.
    {
        FramePacer p;
        p.configure(ntr::kDsFrameNs, true);
        p.restart(1000000);
        p.next(16000000, false, 1, 0);
        expect(p.cycle_work_ns() > 0, "reset_work: work recorded before reset");
        p.reset_work();
        expect(p.cycle_work_ns() < 0, "reset_work: clears averaged work to unmeasured");
    }
    if (g_failures == 0) std::printf("ok\n");
    return g_failures ? 1 : 0;
}
