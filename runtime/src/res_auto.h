// The automatic 3D resolution ([video] resolution_3d = auto): the highest 3D resolution the
// processor keeps at full speed, chosen while the game runs (roadmap 1.8.b, PERFORMANCE.md).
//
// The 3D, and the enlarged pictures built over it, are drawn by the processor on the game's
// thread: their cost grows with the square of the scale, the rest of the frame (the game, the
// sound, the native pictures) does not. For each frame that is shown, the host gives the
// frame's work (without the present's wait for the display) and the part of it spent drawing
// at the 3D resolution. Every half second (a window), the controller averages them, W and S,
// and predicts the work at another scale n from the current one c: (W - S) + S * n² / c².
//   - Down, fast: two windows in a row (1 s) above 90 % of a frame, or one above 150 %: the
//     highest scale predicted under 70 % of a frame (at least one step lower). The scale left
//     is then not tried again for 30 s, twice as long after each new failure (at most 8 min).
//     Within 10 s of a step up (a trial that failed), back to the scale before it.
//   - Up, slow: the next scale predicted under 70 % of a frame in 10 windows that drew 3D
//     (5 s), at least 10 s after the last change, and not blocked: one step up.
// Windows with little 3D (menus, 2D screens) do not count towards going up: their cost says
// nothing about a 3D scene. After a change, and when the pacing starts over (pause, menu,
// savestate), the samples of the first half second are left out (new buffers, the old size's
// frame still on screen), as are frames shown at another scale than the one chosen.
// The scales are those of the menu, from ×1 to ×8 (×10 is never chosen alone).
// Pure logic, without SDL: tested alone by tools/tests/cpp/res_auto_test.cpp.
#pragma once

#include <algorithm>
#include <array>
#include <cstdint>

namespace ntr {

class AutoResolution {
public:
    static constexpr std::array<int, 6> kSteps{1, 2, 3, 4, 6, 8};
    static constexpr int kStartScale = 2;  // the default resolution: where Auto starts
    static constexpr uint64_t kSecond = 1000000000ull;
    static constexpr uint64_t kWindowNs = kSecond / 2;
    static constexpr int kMinWindowFrames = 8;   // fewer shown frames: the window is not judged
    static constexpr uint64_t kSettleNs = kSecond / 2;
    static constexpr int kTargetPermille = 700;    // the predicted work aimed at, per thousand of a frame
    static constexpr int kOverPermille = 900;      // a window above this is over budget
    static constexpr int kFarOverPermille = 1500;  // one window above this: down at once
    static constexpr int kOverWindows = 2;         // windows in a row over budget: down
    static constexpr int kUpWindows = 10;          // windows with 3D under target at the next scale: up
    static constexpr uint64_t kCooldownNs = 10 * kSecond;  // since the last change, before going up
    static constexpr uint64_t kBlockNs = 30 * kSecond;     // a scale left for being too slow...
    static constexpr uint64_t kMaxBlockNs = 480 * kSecond;  // ...doubling up to this
    static constexpr int k3dPermille = 250;  // a window drew 3D in at least this share of its frames

    // Starts from the step closest to `start` (at most `max_scale`), at `now`.
    void configure(uint64_t now, int start = kStartScale, int max_scale = 8) {
        max_ = std::clamp(max_scale, 1, kSteps.back());
        index_ = 0;
        for (size_t i = 0; i < kSteps.size(); i++)
            if (kSteps[i] <= std::min(start, max_)) index_ = int(i);
        blocked_until_.fill(0);
        block_ns_.fill(kBlockNs);
        went_up_ = false;
        changed_at_ = now;
        restart(now);
    }

    // The pacing starts over (pause, menu, savestate): the window too, after settling.
    void restart(uint64_t now) {
        settle_until_ = now + kSettleNs;
        clear_window(now);
        over_ = 0;
        under_ = 0;
    }

    // A shown frame ended at `now`: its work and the part spent at the 3D resolution (ns),
    // whether it drew 3D, the scale it was shown at and a frame's period. True when the scale
    // changed (scale()).
    bool frame(uint64_t now, uint64_t work_ns, uint64_t scaled_ns, bool drew_3d, int shown_scale,
               uint64_t period_ns) {
        if (shown_scale != scale() || now < settle_until_ || !period_ns) return false;
        if (!frames_) window_start_ = now;
        frames_++;
        work_ += double(work_ns);
        scaled_ += double(std::min(scaled_ns, work_ns));
        frames_3d_ += drew_3d ? 1 : 0;
        if (now - window_start_ < kWindowNs || frames_ < kMinWindowFrames) return false;
        return judge(now, double(period_ns));
    }

    int scale() const { return kSteps[size_t(index_)]; }
    // The last window's averages (ns), for the log.
    double work_ns() const { return last_work_; }
    double scaled_ns() const { return last_scaled_; }
    // The work predicted at `scale` from the last window (ns).
    double predicted(int scale) const {
        const double c = this->scale(), rest = std::max(0.0, last_work_ - last_scaled_);
        return rest + last_scaled_ * (double(scale) * scale) / (c * c);
    }

private:
    bool judge(uint64_t now, double period) {
        last_work_ = work_ / frames_;
        last_scaled_ = scaled_ / frames_;
        const bool drew_3d = frames_3d_ * 1000 >= frames_ * k3dPermille;
        clear_window(now);
        const double target = period * kTargetPermille / 1000;
        over_ = last_work_ > period * kOverPermille / 1000 ? over_ + 1 : 0;
        if (index_ > 0 && (over_ >= kOverWindows || last_work_ > period * kFarOverPermille / 1000)) {
            int to = 0;
            for (int i = index_ - 1; i > 0; i--) {
                if (predicted(kSteps[size_t(i)]) <= target) {
                    to = i;
                    break;
                }
            }
            // Just after a step up, the scale left was a trial that failed: back to the one before.
            if (went_up_ && now - changed_at_ < kCooldownNs) to = std::max(to, index_ - 1);
            blocked_until_[size_t(index_)] = now + block_ns_[size_t(index_)];
            block_ns_[size_t(index_)] = std::min(block_ns_[size_t(index_)] * 2, kMaxBlockNs);
            change(now, to);
            return true;
        }
        const int up = index_ + 1;
        if (up >= int(kSteps.size()) || kSteps[size_t(up)] > max_) return false;
        if (!drew_3d) return false;  // says nothing about a 3D scene: neither for nor against
        if (predicted(kSteps[size_t(up)]) > target) {
            under_ = 0;
            return false;
        }
        under_++;
        if (under_ >= kUpWindows && now - changed_at_ >= kCooldownNs && now >= blocked_until_[size_t(up)]) {
            change(now, up);
            return true;
        }
        return false;
    }

    void change(uint64_t now, int to) {
        went_up_ = to > index_;
        index_ = to;
        changed_at_ = now;
        restart(now);
    }

    void clear_window(uint64_t now) {
        window_start_ = now;
        frames_ = frames_3d_ = 0;
        work_ = scaled_ = 0;
    }

    int index_ = 1;
    int max_ = 8;
    uint64_t changed_at_ = 0, settle_until_ = 0, window_start_ = 0;
    int frames_ = 0, frames_3d_ = 0;
    double work_ = 0, scaled_ = 0;
    double last_work_ = 0, last_scaled_ = 0;
    int over_ = 0, under_ = 0;
    bool went_up_ = false;  // the last change was a step up
    std::array<uint64_t, kSteps.size()> blocked_until_{};
    std::array<uint64_t, kSteps.size()> block_ns_{};
};

}  // namespace ntr
