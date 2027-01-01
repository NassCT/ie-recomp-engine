// The games darken and light the picture in 16 steps, the DS's. In a slow fade (IE1, from the tower to Mark's house:
// a step every 8 frames) each one is seen. With video.smooth_fades the picture is drawn without the fade (gpu2d.cpp)
// and the window draws a black veil over it (host.cpp), as dark as SlowFade says: the game's step, and between two of
// them part of the way.
#pragma once

#include <algorithm>

namespace ntr {

class SlowFade {
public:
    static constexpr int kFull = 16;
    static constexpr int kSlowest = 30, kQuickest = 3;  // frames a step: outside of them, the game's steps
    static constexpr int kLargest = 2;                  // levels a step

    void reset() { *this = {}; }

    // Once a frame, with the game's level, 0 to 16: the darkness to show, 0 to 1.
    float frame(int level) {
        held_ = std::min(held_ + 1, 1000);
        if (level_ < 0) {
            level_ = level;
        } else if (level != level_) {
            const int step = level - level_;
            period_ = step_ != 0 && (step > 0) == (step_ > 0) ? held_ : 0;  // one step alone tells no pace
            step_ = step, level_ = level, held_ = 0;
        }
        return (float(level_) + ahead()) / float(kFull);
    }

private:
    int level_ = -1, step_ = 0, period_ = 0, held_ = 0;

    // What is added to the game's level.
    float ahead() const {
        if (period_ < kQuickest || period_ > kSlowest || step_ < -kLargest || step_ > kLargest) return 0;
        const float pace = float(period_), held = float(held_);
        if (step_ < 0) return float(-step_) * std::max(0.0f, 1 - (held + 1) / pace);  // it lights up: from the step before
        // It darkens: on to the next step. None came, the fade stopped there: back to the game's level.
        const float gone = held < pace ? held / pace : (1 - 1 / pace) * std::clamp(2 - held / pace, 0.0f, 1.0f);
        return float(std::min(step_, kFull - level_)) * gone;
    }
};

}  // namespace ntr
