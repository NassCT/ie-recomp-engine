// When each picture is shown on a display faster than the game ([video] interpolate_3d at 75, 120,
// 144 Hz...): one at every refresh, the pictures between two 3D frames (frame_between.h) drawn for the
// moment they are shown at.
//
// Time is counted in DS frames. The refreshes are `step` of a DS frame apart (0.5 at 120 Hz, 0.4155
// at 144 Hz); a DS frame runs when the next refresh falls in it, so the game keeps its own pace
// (frame_pacer.h), and every refresh shows a picture one step further than the one before: no judder
// although 144 is not a multiple of 60. The presents wait for the display and give the pace; the
// clock follows their true rate, leaves out the refreshes missed, and holds a present that
// did not wait (a hidden window).
//
// The first thing to go when the PC does not follow: keep() is asked once per DS frame, and once it says no
// the game goes back to one picture per DS frame, for longer each time.
// Pure logic, without SDL: tested alone by tools/tests/cpp/frame_between_test.cpp.
#pragma once

#include <algorithm>
#include <cmath>
#include <cstdint>

namespace ntr {

class SmoothClock {
public:
    // Below, one picture per DS frame is already one per refresh, or nearly.
    static constexpr double kFromHz = 70;
    static constexpr int kMaxUnseen = 3;       // DS frames in a row run without being shown, to catch up
    static constexpr double kMostLoad = 0.85;  // of a DS frame, all its pictures together
    static constexpr double kMostMissed = 0.1; // of the refreshes of a second, two seconds in a row
    static constexpr uint64_t kWaitedNs = 500000;  // a present that took this long waited for the display
    static constexpr uint64_t kSecondNs = 1000000000, kFirstRestNs = 10 * kSecondNs, kLongestRestNs = 300 * kSecondNs;

    struct Next {
        enum What { Between, Run, RunUnseen } what = Run;
        double offset = 0;       // when the picture is shown, in DS frames from the start of its DS frame
        double next_offset = 0;  // Run: the first picture of the DS frame after it
    };

    void configure(uint64_t now, uint64_t period_ns, double refresh_hz) {
        period_ = double(period_ns);
        refresh_ = 1e9 / refresh_hz;
        step_ = refresh_ / period_;
        load_ = -1;
        judged_ = 0;
        second_ = now;
        refreshes_ = missed_ = 0;
        bad_seconds_ = 0;
        restart(now);
    }

    // The next DS frame starts now (a pause, a menu, a savestate).
    void restart(uint64_t now) {
        frame_ = 0;
        phase_ = 0;
        origin_ = double(now);
        fresh_ = true;
        unseen_ = 0;
        pending_ = run(0);
    }

    double step() const { return step_; }
    const Next& next() const { return pending_; }
    double load() const { return std::max(0.0, load_); }

    // How long to hold the present about to be made: none is made more than a refresh and a half early (the
    // display's own queue takes one).
    uint64_t hold_ns(uint64_t now) const {
        const double due = origin_ + phase_ * period_;
        return !fresh_ && due - double(now) > 1.5 * refresh_ ? uint64_t(due - double(now) - refresh_) : 0;
    }
    // The time the present is planned at (tests, NTR_PRESENT_DUMP).
    uint64_t due() const { return uint64_t(std::llround(origin_ + phase_ * period_)); }

    // The picture at the present phase was presented; the present came back at `now` after `waited_ns`.
    const Next& shown(uint64_t now, uint64_t waited_ns) {
        if (fresh_) origin_ = double(now) - phase_ * period_;
        fresh_ = false;
        const double late = double(now) - (origin_ + phase_ * period_);
        refreshes_++;
        if (late <= 0.75 * refresh_) {
            if (waited_ns >= kWaitedNs) origin_ += late * 0.1;  // the display's true rate, its jitter smoothed
        } else {
            miss(late, now);
        }
        return go(phase_ + step_);
    }

    // The DS frame ran without being shown.
    const Next& unseen(uint64_t now) {
        const double late = double(now) - (origin_ + phase_ * period_);
        if (late > 0.75 * refresh_) miss(late, now);
        return go(phase_);
    }

    // Once a DS frame, with the work it took, all its pictures together: false when the PC does not follow.
    bool keep(uint64_t now, uint64_t work_ns) {
        const double load = double(work_ns) / period_;
        load_ = load_ < 0 ? load : load_ + (load - load_) / 16;
        judged_++;
        if (now - second_ >= kSecondNs) {
            bad_seconds_ = refreshes_ && missed_ > kMostMissed * (refreshes_ + missed_) ? bad_seconds_ + 1 : 0;
            second_ = now;
            refreshes_ = missed_ = 0;
        }
        if (bad_seconds_ < 2 && !(judged_ > 32 && load_ > kMostLoad)) {
            if (judged_ > 3600) rest_ = 0;  // a minute without trouble
            return true;
        }
        rest_ = rest_ ? std::min(rest_ * 2, kLongestRestNs) : kFirstRestNs;
        again_ = now + rest_;
        return false;
    }
    bool resting(uint64_t now) const { return now < again_; }
    uint64_t rest_ns() const { return rest_; }
    void forget() { again_ = rest_ = 0; }  // another setting: tried again at once

private:
    static constexpr double kEps = 1e-6;

    void miss(double late, uint64_t now) {
        const double lost = std::floor(late / refresh_ + 0.5);
        missed_ += lost;
        if (lost * step_ > kMaxUnseen + 1) {  // far behind: the game goes on from here
            origin_ = double(now) - phase_ * period_;
        } else {
            phase_ += lost * step_;
        }
    }

    const Next& go(double phase) {
        phase_ = phase;
        if (phase < double(frame_ + 1) - kEps) return pending_ = {Next::Between, phase - double(frame_), 0};
        frame_++;
        if (phase >= double(frame_ + 1) - kEps) {
            if (unseen_ < kMaxUnseen) {
                unseen_++;
                return pending_ = {Next::RunUnseen, 0, 0};
            }
            const double back = std::floor(phase - double(frame_) + kEps);  // too many: the lost time stays lost
            phase_ -= back;
            origin_ += back * period_;
        }
        unseen_ = 0;
        return pending_ = run(std::max(0.0, phase_ - double(frame_)));
    }

    Next run(double offset) const {
        const double left = std::ceil((1 - offset) / step_ - kEps);  // refreshes until the DS frame after it
        return {Next::Run, offset, std::max(0.0, offset + left * step_ - 1)};
    }

    double period_ = 1, refresh_ = 1, step_ = 1;
    double origin_ = 0;  // when DS frame 0 starts
    double phase_ = 0;   // of the refresh being prepared
    int64_t frame_ = 0;  // the DS frame running
    bool fresh_ = true;  // nothing presented since restart()
    int unseen_ = 0;
    Next pending_;
    double load_ = -1;
    int64_t judged_ = 0;
    uint64_t second_ = 0;
    double refreshes_ = 0, missed_ = 0;
    int bad_seconds_ = 0;
    uint64_t rest_ = 0, again_ = 0;
};

}  // namespace ntr
