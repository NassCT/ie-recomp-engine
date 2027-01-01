// How much the weather painted by the processor is lightened on a machine that does not keep up (docs/graphics/SKY.md,
// "Cost"): from 0 to `most` steps of sky.h's `ease`, reached little by little so that nothing is seen to jump.
//
// Each shown frame gives its work over the presentation cycle; every half second (a window) is judged by its average:
//   - a step lighter: two windows in a row above 88 % of a frame;
//     (under the 90 % of res_auto.h, or the resolution would go down first);
//   - a step back: 10 seconds under 68 %. When that step is needed again within 20 seconds, the next try waits twice as
//     long (at most 8 minutes): it does not come and go.
// A change takes two seconds a step, and is not judged meanwhile.
// It comes before the automatic 3D resolution goes to x1, where there is no weather at all (`first`).
// Pure logic, without SDL: tested alone by tools/tests/cpp/sky_effort_test.cpp.
#pragma once

#include <algorithm>
#include <cstdint>

namespace ntr {

class SkyEffort {
public:
    static constexpr uint64_t kSecond = 1000000000ull;
    static constexpr uint64_t kWindowNs = kSecond / 2, kGlideNs = 2 * kSecond, kGap = kSecond / 4;
    static constexpr uint64_t kTrialNs = 20 * kSecond, kRestNs = 10 * kSecond, kMaxRestNs = 480 * kSecond;
    static constexpr int kMinFrames = 8, kOverWindows = 2, kOverPermille = 880, kUnderPermille = 680;

    explicit SkyEffort(int most) : most_(most) {}

    // A shown frame ended at `now`. `may_lighten`: false while something else goes down first (the 3D resolution).
    // True when a step is taken (step()).
    bool frame(uint64_t now, uint64_t work, uint64_t period, bool may_lighten = true) {
        const uint64_t since = now - last_;
        last_ = now;
        if (since > kGap) {  // paused, or the weather was not there
            clear(now);
            over_ = 0, under_since_ = now;
            return false;
        }
        const float way = float(double(since) / double(kGlideNs)), to = float(step_);
        ease_ = ease_ < to ? std::min(to, ease_ + way) : std::max(to, ease_ - way);
        if (ease_ != to || !period) {
            clear(now);
            over_ = 0, under_since_ = now;
            return false;
        }
        frames_++, work_ += double(work);
        if (now - window_ < kWindowNs || frames_ < kMinFrames) return false;
        const double share = work_ / frames_ * 1000 / double(period);
        mean_ = work_ / frames_;
        clear(now);
        over_ = share > kOverPermille ? over_ + 1 : 0;
        if (share > kUnderPermille) under_since_ = now;
        if (over_ >= kOverWindows && step_ < most_ && may_lighten) {
            if (tried_ && now - tried_ < kTrialNs) rest_ = std::min(rest_ * 2, kMaxRestNs);
            tried_ = 0, over_ = 0;
            step_++;
            return true;
        }
        if (step_ > 0 && now - under_since_ >= rest_) {
            tried_ = now, under_since_ = now;
            step_--;
            return true;
        }
        return false;
    }

    int step() const { return step_; }
    float ease() const { return ease_; }
    double work_ns() const { return mean_; }  // of the last window, for the log
    // The automatic 3D resolution leaves the scale as it is: this one is not done yet, or is enough.
    bool first() const { return ease_ != float(step_) || (step_ < most_ ? step_ > 0 || over_ > 0 : over_ == 0); }

private:
    void clear(uint64_t now) { window_ = now, frames_ = 0, work_ = 0; }
    int most_, step_ = 0, frames_ = 0, over_ = 0;
    float ease_ = 0;
    double work_ = 0, mean_ = 0;
    uint64_t last_ = 0, window_ = 0, under_since_ = 0, tried_ = 0, rest_ = kRestNs;
};

}  // namespace ntr
