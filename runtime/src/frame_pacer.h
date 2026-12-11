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
// Pure logic, without SDL: tested alone by tools/tests/cpp/frame_pacer_test.cpp.
#pragma once

#include <algorithm>
#include <cmath>
#include <cstdint>

namespace ntr {

// The DS refresh rate: 263 lines of 355 dots, 6 cycles per dot at 33.513982 MHz.
constexpr double kDsFrameHz = 33513982.0 / (263.0 * 2130);

// A display within 0.5 % of n DS frames per second locks (59.53 to 60.13 Hz, 119.06 to
// 120.25 Hz...): the sound's pitch then moves by 0.5 % at most (9 cents).
constexpr double kLockTolerance = 0.005;

// Refreshes per emulated frame for a display at `refresh_hz` (60 Hz: 1, 120 Hz: 2), or 0 when
// it is not close to a whole multiple of the DS rate, unknown, or needs more than
// `max_interval` refreshes per frame.
inline int lock_interval(double refresh_hz, int max_interval) {
    if (!(refresh_hz > 0)) return 0;
    const int n = int(std::lround(refresh_hz / kDsFrameHz));
    if (n < 1 || n > max_interval) return 0;
    return std::fabs(refresh_hz / (n * kDsFrameHz) - 1) <= kLockTolerance ? n : 0;
}

// The in-between frames of interpolate_3d (gpu3d.cpp, tween_paused) are paused while the shown
// frames' work (`load`, a share of a frame) is above the pacer's overload (90 %), and resume
// under 60 %, so that pausing them, which lowers the load, does not turn them back on at once.
inline bool extra_frames_paused(bool paused, double load) { return paused ? load >= 0.6 : load > 0.9; }

class FramePacer {
public:
    // `period_ns`: one emulated frame; `locked`: the presents wait for the display, which then
    // sets the pace (period_ns is then the display's: n refreshes).
    void configure(uint64_t period_ns, bool locked) {
        period_ = period_ns;
        locked_ = locked;
        skipped_ = 0;
    }

    void restart(uint64_t now) {
        deadline_ = start_ = now;
        skipped_ = 0;
        synced_ = false;
        resume_ = now;
        last_skipped_ = false;
        unsynced_ = 0;
    }

    struct Step {
        uint64_t sleep_ns = 0;      // wait this long before the next frame
        bool skip_present = false;  // run the next frame without showing it (catching up)
    };

    // The frame's work (and its present) is done at `now`; the present waited `waited_ns`
    // (0 when the frame was not shown).
    Step next(uint64_t now, bool fast_forward, int ff_speed, uint64_t waited_ns = 0) {
        Step s;
        measure(now, fast_forward, waited_ns);
        if (!locked_) {
            deadline_ += fast_forward ? period_ / uint64_t(ff_speed) : period_;
            if (deadline_ > now) {
                s.sleep_ns = deadline_ - now;
            } else if (now - deadline_ > 4 * period_) {
                deadline_ = now;  // far behind: start over
            } else if (!fast_forward && overloaded() && now - deadline_ > period_ / 2 && skipped_ < kMaxSkips) {
                s.skip_present = true;  // behind, and the shown frames cost more than a frame
            }
            skipped_ = s.skip_present ? skipped_ + 1 : 0;
            return finish(now, s);
        }
        if (fast_forward) {  // every ff_speed-th frame is shown and waits for the display
            deadline_ = start_ = now;
            skipped_ = 0;
            return finish(now, s);
        }
        deadline_ += period_;
        const int64_t behind = int64_t(now - deadline_);
        const bool waited = waited_ns >= kWaitedNs;
        if (waited) synced_ = true;
        if (behind > int64_t(4 * period_)) {  // far behind: start over
            deadline_ = start_ = now;
            skipped_ = 0;
        } else if ((behind > int64_t(period_) && skipped_ == 0) ||
                   (overloaded() && behind > int64_t(period_ / 2) && skipped_ < kMaxSkips)) {
            // A refresh showed the previous frame again: the next frame catches up without
            // being shown (the deadline stays, so the game, and its sound, keep their time).
            // A smaller delay is made up by the next frames, whose presents wait less.
            // Overloaded (the shown frames take longer than a frame: a 3D resolution too high
            // for the processor), up to kMaxSkips frames in a row catch up, as long as the
            // game is behind.
            s.skip_present = true;
            skipped_++;
            start_ = now;
        } else if (behind <= 0 || (waited && behind < int64_t(period_ / 8))) {
            // On time, or the present waited for a refresh: the display sets the pace (its true
            // rate always differs a little from the one it reports), and the frame starts now.
            // When the present did not wait (a hidden window), a frame starts no earlier than
            // kMarginPermille faster than the display's rate, or at its deadline when making up
            // time; at once until the first present that waited (a few frames: the display's
            // queue fills up and the frames fall in step with its refreshes), and after a frame
            // that was not shown.
            uint64_t earliest = std::min(deadline_, start_ + period_ - period_ * kMarginPermille / 1000);
            if (skipped_ || (!synced_ && ++unsynced_ <= kSyncFrames)) earliest = now;
            // Overloaded, the frames that were not shown ran ahead of their deadline: the next
            // one waits for it, or the game would run faster than the display.
            if (skipped_ && overloaded()) earliest = deadline_;
            start_ = std::max(now, earliest);
            s.sleep_ns = start_ - now;
            deadline_ = start_;
            skipped_ = 0;
        } else {  // late for another reason: its time is made up (no wait)
            start_ = now;
            skipped_ = 0;
        }
        return finish(now, s);
    }

    // The shown frames' work (without the present's wait for the display), averaged: above
    // kOverloadPermille of a frame, the game falls behind whenever a frame is shown.
    bool overloaded() const { return shown_work_ > double(period_) * kOverloadPermille / 1000; }
    double shown_work_ns() const { return shown_work_; }

    // Locked, the present not waiting: frames start at most this much (per thousand) faster
    // than the display's rate.
    static constexpr uint64_t kMarginPermille = 3;
    // A present that took this long waited for the display.
    static constexpr uint64_t kWaitedNs = 500000;
    // After a restart, frames that may start at once until a present waits.
    static constexpr int kSyncFrames = 4;
    // Overloaded: at most this many frames in a row are not shown (at least 15 pictures/s);
    // the shown frames' average work above this share of a frame (per thousand) is overload.
    static constexpr int kMaxSkips = 3;
    static constexpr uint64_t kOverloadPermille = 900;
    // The weight of each shown frame in the average of their work (about 16 frames).
    static constexpr double kWorkSmoothing = 1.0 / 16;

    uint64_t period() const { return period_; }
    // Frames the game is behind at `now` (0 when on time), that the next frames catch up at once
    // (beyond 4 the pacing starts over instead). The frame being run is due one period after
    // the start the last next() set (deadline_).
    int frames_behind(uint64_t now) const {
        const uint64_t due = deadline_ + period_;
        if (!period_ || now <= due) return 0;
        const uint64_t n = (now - due) / period_;
        return n > 4 ? 0 : int(n);
    }
    bool locked() const { return locked_; }

private:
    // The work of the frame that just ended: from when the previous next() let it start to now.
    void measure(uint64_t now, bool fast_forward, uint64_t waited_ns) {
        if (resume_ && !fast_forward && !last_skipped_ && now > resume_) {
            const uint64_t took = now - resume_;
            const double work = double(took - std::min(took, waited_ns));
            shown_work_ = shown_work_ < 0 ? work : shown_work_ + (work - shown_work_) * kWorkSmoothing;
        }
    }
    Step finish(uint64_t now, const Step& s) {
        resume_ = now + s.sleep_ns;
        last_skipped_ = s.skip_present;
        return s;
    }

    uint64_t period_ = 16715000;
    uint64_t deadline_ = 0;
    uint64_t start_ = 0;  // locked: when the last frame started
    bool locked_ = false;
    int skipped_ = 0;  // frames in a row not shown
    uint64_t resume_ = 0;  // when the frame being measured started (0: not yet)
    bool last_skipped_ = false;
    double shown_work_ = -1;  // the shown frames' average work, ns (-1: none yet)
    bool synced_ = false;  // locked: a present waited since the last restart
    int unsynced_ = 0;
};

}  // namespace ntr
