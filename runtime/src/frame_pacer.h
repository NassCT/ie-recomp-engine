// How the windowed game paces its frames (wait_frame in host.cpp), and whether it shows them
// in step with the display ([video] vsync).
//
// The DS draws 59.8261 frames per second; a common display refreshes 60 times per second (or
// 59.94, 120...). Paced by its own clock and shown without vsync, each frame reaches the
// screen at a time that slowly slides against the display's refreshes: about every 4.6 s on a
// 60 Hz display a refresh shows the same frame twice, and while a frame is ready close to a
// refresh, the small jitter of each frame's work makes some refreshes show a frame twice and
// the next one skip one (the judder of a scrolling picture), or, where the system lets the
// picture tear (borderless full screen on Windows), a tear line that crawls over the screen.
//
// Locked to the display (lock_interval: its refresh rate is within kLockTolerance of n times
// the DS rate), the game shows each frame with vsync, every n refreshes, and runs at the
// display's pace: 60 Hz makes it 0.29 % faster than a DS, which nobody sees or hears (the
// sound follows: AudioPacer::set_speed). The present waits for the display, and that wait is
// the pacing; the pacer's own clock only:
//   - holds about the display's rate when the present did not wait (a hidden window), and
//     makes up the time of late frames;
//   - catches up after a frame that missed a refresh: the next frame runs without being shown,
//     so the game, and its sound, keep their speed (never two frames in a row);
//   - starts over when far behind (more than 4 frames), as without the lock.
// Not locked (vsync off, or a display at 75, 144 Hz...), the game keeps the DS rate on its own
// clock, catching up after late frames, as before; with vsync on the presents then also wait
// for the display (no tearing; a frame now and then shows twice).
// Overloaded (the frames that are shown take longer than a frame on average: a 3D resolution
// too high for the processor), up to kMaxSkips frames in a row run without being shown while the
// game is behind, locked or not. Such a frame is light (host_light_frame: 3D at native size, no
// enlarged picture, no upload), so the game and its sound keep their speed and only the
// picture loses frames; without it the whole game slowed down and the sound ran out.
// Presentation cap ([video] fps_cap = 30, present_div = 2): only every second emulated frame is
// shown (light frames in between), while simulation, input and audio keep full 60 Hz DS speed.
// Locked to a 60 / 90 / 120 Hz display (2 / 3 / 4 refreshes per shown frame), each presented
// frame locks to the display's 30 Hz cadence; unlocked, the DS clock paces the 60 Hz steps so
// presents land cleanly every two DS frames (33.43 ms), ideal for external frame generation.
// Pure logic, without SDL: tested alone by tools/tests/cpp/frame_pacer_test.cpp.
#pragma once

#include <algorithm>
#include <cmath>
#include <cstdint>

namespace ntr {

// The DS refresh rate: 263 lines of 355 dots, 6 cycles per dot at 33.513982 MHz.
constexpr double kDsFrameHz = 33513982.0 / (263.0 * 2130);
constexpr uint64_t kDsFrameNs = 1000000000ull * 263 * 2130 / 33513982;

// A display within 0.5 % of n presented frames per second locks (59.53 to 60.13 Hz, 119.06 to
// 120.25 Hz...): the sound's pitch then moves by 0.5 % at most (9 cents).
constexpr double kLockTolerance = 0.005;

// Refreshes per presented frame for a display at `refresh_hz`, or 0 when it is not close to a
// whole multiple of the presentation rate (`kDsFrameHz / present_div`), unknown, or needs more
// than `max_interval` refreshes per presented frame.
// present_div = 1 (60 fps): 60 Hz -> 1, 120 Hz -> 2, 180 Hz -> 3, 240 Hz -> 4.
// present_div = 2 (30 fps): 30 Hz -> 1, 60 Hz -> 2, 90 Hz -> 3, 120 Hz -> 4.
inline int lock_interval(double refresh_hz, int max_interval, int present_div = 1) {
    if (!(refresh_hz > 0) || present_div < 1) return 0;
    const double target_hz = kDsFrameHz / present_div;
    const int n = int(std::lround(refresh_hz / target_hz));
    if (n < 1 || n > max_interval) return 0;
    return std::fabs(refresh_hz / (n * target_hz) - 1) <= kLockTolerance ? n : 0;
}

// [video] vsync setting.
enum class VsyncMode { Auto, On, Off };

// Output of plan_vsync() for host.cpp's apply_vsync() (R-28).
// When the display runs at an integer multiple of the presentation rate (e.g. 120/180/240 Hz
// for 60 fps, or 60/90/120/180/240 Hz for 30 fps) and the renderer only supports swap interval
// 1 (SDL_GPU: Vulkan / D3D12 / Metal), plan_vsync() keeps hardware vsync = 1 (tear-free) and
// enables cadence_sync so the pacer aligns presents to every `interval`-th refresh at the
// display's exact rate instead of turning vsync off and falling back to the drifting DS clock.
struct VsyncPlan {
    int hw_vsync = 0;                 // interval passed to SDL_SetRenderVSync (0, 1, or lock interval)
    int interval = 0;                 // display refreshes per shown frame (0 = unlocked DS clock)
    bool locked = false;              // true when hardware vsync itself waits `interval` refreshes
    bool cadence_sync = false;        // true when hw_vsync == 1 + software cadence holds `interval` refreshes
    uint64_t period_ns = kDsFrameNs;  // emulated frame period
    uint64_t refresh_ns = 0;          // one display refresh period (ns), 0 when unknown
    double audio_speed = 1.0;         // AudioPacer::set_speed ratio
};

inline VsyncPlan plan_vsync(VsyncMode mode, double refresh_hz, int present_div, bool throttle,
                            bool hw_multi_interval, bool hw_vsync1) {
    VsyncPlan plan;
    const int div = std::max(1, present_div);
    if (!throttle || mode == VsyncMode::Off) return plan;

    // 60 fps: up to 4 refreshes (60 / 120 / 180 / 240 Hz).
    // 30 fps cap (div = 2): up to 8 refreshes (30 / 60 / 90 / 120 / 180 / 240 Hz); hardware
    // multi-interval stays capped at 4 while cadence_sync with hw_vsync = 1 handles up to 8.
    const int desired = lock_interval(refresh_hz, 4 * div, div);
    if (desired > 0) {
        const uint64_t refresh_ns = uint64_t(std::llround(1e9 / refresh_hz));
        const uint64_t period_ns = uint64_t(desired * 1e9 / (refresh_hz * div));
        const double audio_speed = (refresh_hz * div / desired) / kDsFrameHz;
        if (desired == 1) {
            if (hw_vsync1) {
                plan.hw_vsync = 1;
                plan.interval = 1;
                plan.locked = true;
                plan.period_ns = period_ns;
                plan.refresh_ns = refresh_ns;
                plan.audio_speed = audio_speed;
            }
            return plan;
        }
        if (desired <= 4 && hw_multi_interval) {
            plan.hw_vsync = desired;
            plan.interval = desired;
            plan.locked = true;
            plan.period_ns = period_ns;
            plan.refresh_ns = refresh_ns;
            plan.audio_speed = audio_speed;
            return plan;
        }
        if (hw_vsync1) {
            plan.hw_vsync = 1;
            plan.interval = desired;
            plan.cadence_sync = true;
            plan.period_ns = period_ns;
            plan.refresh_ns = refresh_ns;
            plan.audio_speed = audio_speed;
            return plan;
        }
        return plan;
    }

    if (mode == VsyncMode::On && hw_vsync1) {
        plan.hw_vsync = 1;
    }
    return plan;
}

// The in-between frames of interpolate_3d (gpu3d.cpp, tween_paused) are paused while the shown
// frames' work (`load`, a share of a frame) is above the pacer's overload (90 %), and resume
// under 60 %, so that pausing them, which lowers the load, does not turn them back on at once.
inline bool extra_frames_paused(bool paused, double load) { return paused ? load >= 0.6 : load > 0.9; }

// Adds exponential backoff (matching SmoothClock: 10 s doubling up to 300 s, reset after 60 s
// running cleanly) on top of extra_frames_paused(), so a machine whose base frame load sits just
// under 60 % does not pause and resume in-between frames every second.
class ExtraFramesGuard {
public:
    static constexpr uint64_t kSecondNs = 1000000000ull;
    static constexpr uint64_t kFirstRestNs = 10 * kSecondNs;
    static constexpr uint64_t kLongestRestNs = 300 * kSecondNs;
    static constexpr uint64_t kStableNs = 60 * kSecondNs;

    bool paused() const { return paused_; }
    uint64_t rest_ns() const { return rest_ns_; }

    void reset() {
        paused_ = false;
        rest_ns_ = 0;
        resume_at_ = 0;
        running_since_ = 0;
    }

    void pause(uint64_t now, uint64_t min_rest_ns = 0) {
        const uint64_t clamped_min = std::min(min_rest_ns, kLongestRestNs);
        if (!paused_) {
            rest_ns_ = rest_ns_ ? std::min(rest_ns_ * 2, kLongestRestNs) : kFirstRestNs;
            if (clamped_min > rest_ns_) rest_ns_ = clamped_min;
            resume_at_ = now + rest_ns_;
            paused_ = true;
            running_since_ = 0;
        } else if (clamped_min > 0 && now + clamped_min > resume_at_) {
            resume_at_ = now + clamped_min;
            if (clamped_min > rest_ns_) rest_ns_ = clamped_min;
        }
    }

    // `load < 0`: unmeasured or managed by SmoothClock; keep the current state untouched.
    bool update(uint64_t now, double load) {
        if (load < 0) return paused_;
        if (!paused_) {
            if (extra_frames_paused(false, load)) {
                pause(now);
                return true;
            }
            if (!running_since_) running_since_ = now;
            else if (now - running_since_ >= kStableNs) rest_ns_ = 0;
            return false;
        }
        if (now < resume_at_ || extra_frames_paused(true, load)) return true;
        paused_ = false;
        running_since_ = now;
        return false;
    }

private:
    bool paused_ = false;
    uint64_t rest_ns_ = 0;
    uint64_t resume_at_ = 0;
    uint64_t running_since_ = 0;
};

class FramePacer {
public:
    // `period_ns`: one emulated frame; `locked`: hardware vsync itself waits `interval` refreshes
    // and sets the pace; `present_div`: emulated frames per presented frame (1 = 60 fps, 2 = 30 fps);
    // `cadence_sync`: hardware vsync is 1 on a multi-refresh display (e.g. SDL_GPU at 120/180/240 Hz)
    // and pre_present_sleep_ns() holds each present to the final refresh window of its slot.
    void configure(uint64_t period_ns, bool locked, int present_div = 1, bool cadence_sync = false,
                   uint64_t refresh_ns = 0) {
        period_ = period_ns;
        locked_ = locked;
        cadence_sync_ = !locked && cadence_sync;
        refresh_ns_ = refresh_ns;
        present_div_ = std::max(1, present_div);
        skipped_ = 0;
        phase_ = 0;
    }

    void restart(uint64_t now) {
        deadline_ = start_ = now;
        skipped_ = 0;
        phase_ = 0;
        synced_ = false;
        resume_ = now;
        last_skipped_ = false;
        last_capped_ = false;
        unsynced_ = 0;
    }

    // Mobile devices can have sustained very long shown frames (e.g. GPU or
    // thermal contention). Retain bounded catch-up debt instead of giving up
    // every time the game falls four frames behind. Never change its chosen
    // resolution or stretch the clock; give the game/audio light frames first.
    void set_mobile_recovery(bool on) { mobile_recovery_ = on; }

    // Clears the averaged work estimates (e.g. when returning from SmoothClock to FramePacer).
    void reset_work() { shown_work_ = light_work_ = -1; }

    struct Step {
        uint64_t sleep_ns = 0;      // wait this long before the next frame
        bool skip_present = false;  // run the next frame without showing it (catching up)
        bool cap_present = false;   // run the next frame without showing it (fps cap)
    };

    // When cadence_sync_ is active (hw_vsync == 1 on a 120/180/240 Hz display or 30 fps cap
    // under SDL_GPU), returns how long to wait right before SDL_RenderPresent() so presentation
    // always lands in the final refresh window of the frame's slot regardless of CPU work jitter.
    uint64_t pre_present_sleep_ns(uint64_t now, bool fast_forward) const {
        if (!cadence_sync_ || fast_forward || period_ == 0) return 0;
        const uint64_t lead = std::min(refresh_ns_ / 2, period_ / 2);
        const uint64_t target = deadline_ + period_ - lead;
        return target > now ? target - now : 0;
    }

    // The frame's work (and its present) is done at `now`; the present waited `waited_ns`
    // (0 when the frame was not shown).
    Step next(uint64_t now, bool fast_forward, int ff_speed, uint64_t waited_ns = 0) {
        Step s;
        measure(now, fast_forward, waited_ns);
        if (fast_forward) {  // locked: every (ff_speed * present_div_)-th frame waits for the display
            phase_ = 0;
            if (!locked_) {
                deadline_ += period_ / uint64_t(ff_speed);
                if (deadline_ > now) {
                    s.sleep_ns = deadline_ - now;
                } else if (now - deadline_ > 4 * period_) {
                    deadline_ = now;  // far behind: start over
                }
            } else {
                deadline_ = start_ = now;
            }
            skipped_ = 0;
            return finish(now, s);
        }
        const bool was_shown = !last_skipped_ && !last_capped_;
        const int next_phase = (phase_ + 1) % present_div_;
        const bool next_capped = next_phase != 0;
        phase_ = next_phase;
        s.cap_present = next_capped;
        if (!locked_) {
            deadline_ += period_;
            if (deadline_ > now) {
                s.sleep_ns = deadline_ - now;
            } else if (now - deadline_ > 4 * period_) {
                if (mobile_recovery_ && overloaded()) {
                    deadline_ = now - std::min(now, 3 * period_);
                    s.skip_present = !next_capped && skipped_ < kMaxSkips;
                } else {
                    deadline_ = now;  // isolated long hitch: start over
                }
            } else if (!next_capped && overloaded() && now - deadline_ > period_ / 2 && skipped_ < kMaxSkips) {
                s.skip_present = true;  // behind, and the presentation cycle costs more than its budget
            }
            if (!next_capped) skipped_ = s.skip_present ? skipped_ + 1 : 0;
            return finish(now, s);
        }
        deadline_ += period_;
        const int64_t behind = int64_t(now - deadline_);
        const bool waited = was_shown && waited_ns >= kWaitedNs;
        const bool just_synced = waited && !synced_;
        if (waited) synced_ = true;
        if (behind > int64_t(4 * period_)) {  // far behind
            start_ = now;
            if (mobile_recovery_ && overloaded()) {
                deadline_ = now - std::min(now, 3 * period_);
                s.skip_present = !next_capped && skipped_ < kMaxSkips;
                if (!next_capped) skipped_ = s.skip_present ? skipped_ + 1 : 0;
            } else {
                deadline_ = now;  // isolated long hitch: start over
                skipped_ = 0;
            }
        } else if (!next_capped && !just_synced &&
                   ((behind > int64_t(cycle_period()) && skipped_ == 0) ||
                    (overloaded() && behind > int64_t(period_ / 2) && skipped_ < kMaxSkips))) {
            // A refresh showed the previous frame again: the next presented slot catches up without
            // being shown (the deadline stays, so the game, and its sound, keep their time).
            // A smaller delay is made up by the next frames, whose presents wait less.
            // Overloaded (the presentation cycle takes longer than its budget: a 3D resolution too
            // high for the processor), up to kMaxSkips presentation slots in a row catch up, as
            // long as the game is behind.
            s.skip_present = true;
            skipped_++;
            start_ = now;
        } else if (behind <= 0 || just_synced || (waited && behind < int64_t(period_ * uint64_t(present_div_) / 8))) {
            // On time, or the present waited for a refresh: the display sets the pace (its true
            // rate always differs a little from the one it reports), and the frame starts now.
            // When the present did not wait (a hidden window, or a capped light frame), a frame
            // starts no earlier than kMarginPermille faster than the display's rate, or at its
            // deadline when making up time; at once until the first present that waited (a few
            // frames: the display's queue fills up and the frames fall in step with its refreshes),
            // and after a frame that was skipped to catch up.
            uint64_t earliest = std::min(deadline_, start_ + period_ - period_ * kMarginPermille / 1000);
            if (was_shown && !synced_ && !skipped_) unsynced_++;
            if (skipped_ || just_synced || (!synced_ && unsynced_ <= kSyncFrames)) earliest = now;
            // Overloaded, the frames that were not shown ran ahead of their deadline: the next
            // one waits for it, or the game would run faster than the display.
            if (skipped_ && overloaded()) earliest = deadline_;
            start_ = std::max(now, earliest);
            s.sleep_ns = start_ - now;
            deadline_ = start_;
            if (!next_capped) skipped_ = 0;
        } else {  // late for another reason: its time is made up (no wait)
            start_ = now;
            if (!next_capped) skipped_ = 0;
        }
        return finish(now, s);
    }

    // Total CPU work over one presentation cycle (one shown frame plus any capped light frames
    // between presents), averaged: above kOverloadPermille of the cycle's budget, the game falls
    // behind whenever a frame is shown.
    double cycle_work_ns() const {
        if (shown_work_ < 0) return -1;
        const double light = present_div_ > 1 && light_work_ > 0 ? light_work_ * (present_div_ - 1) : 0;
        return shown_work_ + light;
    }
    bool overloaded() const {
        return cycle_work_ns() > double(cycle_period()) * kOverloadPermille / 1000;
    }
    double shown_work_ns() const { return shown_work_; }
    double light_work_ns() const { return light_work_; }

    // Locked, the present not waiting: frames start at most this much (per thousand) faster
    // than the display's rate.
    static constexpr uint64_t kMarginPermille = 3;
    // A present that took this long waited for the display.
    static constexpr uint64_t kWaitedNs = 500000;
    // After a restart, presented frames that may start at once until a present waits.
    static constexpr int kSyncFrames = 4;
    // Overloaded: at most this many presentation slots in a row are not shown (at least 15
    // pictures/s at 60 fps); the cycle's average work above this share of its budget (per
    // thousand) is overload.
    static constexpr int kMaxSkips = 3;
    static constexpr uint64_t kOverloadPermille = 900;
    // The weight of each frame in the average of their work (about 16 frames).
    static constexpr double kWorkSmoothing = 1.0 / 16;

    uint64_t period() const { return period_; }
    uint64_t cycle_period() const { return period_ * uint64_t(present_div_); }
    int present_div() const { return present_div_; }
    // Frames the game is behind at `now` (0 when on time), that the next frames catch up at once
    // (beyond 4 the pacing starts over instead). The frame being run is due one period after
    // the start the last next() set (deadline_).
    int frames_behind(uint64_t now) const {
        const uint64_t due = deadline_ + period_;
        if (!period_ || now <= due) return 0;
        const uint64_t n = (now - due) / period_;
        return n > 4 ? (mobile_recovery_ && overloaded() ? std::max(0, kMaxSkips - skipped_) : 0) : int(n);
    }
    bool locked() const { return locked_; }
    bool cadence_sync() const { return cadence_sync_; }

private:
    // The work of the frame that just ended: from when the previous next() let it start to now.
    void measure(uint64_t now, bool fast_forward, uint64_t waited_ns) {
        if (resume_ && !fast_forward && now > resume_) {
            const uint64_t took = now - resume_;
            const double work = double(took - std::min(took, waited_ns));
            if (!last_skipped_ && !last_capped_) {
                shown_work_ = shown_work_ < 0 ? work : shown_work_ + (work - shown_work_) * kWorkSmoothing;
            } else if (last_capped_) {
                light_work_ = light_work_ < 0 ? work : light_work_ + (work - light_work_) * kWorkSmoothing;
            }
        }
    }
    Step finish(uint64_t now, const Step& s) {
        resume_ = now + s.sleep_ns;
        last_skipped_ = s.skip_present;
        last_capped_ = s.cap_present;
        return s;
    }

    uint64_t period_ = 16715000;
    uint64_t deadline_ = 0;
    uint64_t start_ = 0;       // locked: when the last frame started
    uint64_t refresh_ns_ = 0;  // cadence_sync: one display refresh period (ns)
    bool locked_ = false;
    bool cadence_sync_ = false;
    bool mobile_recovery_ = false;
    int present_div_ = 1;  // emulated frames per presented frame (1 = 60 fps, 2 = 30 fps)
    int phase_ = 0;        // 0 = presentation slot, 1..present_div_-1 = capped light frame
    int skipped_ = 0;      // presentation slots in a row not shown (catching up)
    uint64_t resume_ = 0;  // when the frame being measured started (0: not yet)
    bool last_skipped_ = false;
    bool last_capped_ = false;
    double shown_work_ = -1;  // the shown frames' average work, ns (-1: none yet)
    double light_work_ = -1;  // the capped light frames' average work, ns (-1: none yet)
    bool synced_ = false;     // locked: a present waited since the last restart
    int unsynced_ = 0;
};

}  // namespace ntr
