// How the game's sound reaches the audio device (host_audio_push in host.cpp).
//
// The game makes one frame of sound per emulated frame (about 547 stereo samples); the device
// plays them on its own clock, which never runs at exactly the same speed as the frame pacing.
// The pacer keeps the queue between the two near `target` samples (about 50 ms):
//   - the device's playback rate follows the queue by at most +-0.5 % (a slow device clock,
//     or the game's catch-up after a late frame, no longer piles up latency, and a fast one no
//     longer drains the queue): no dropped or repeated sound, a pitch change nobody hears;
//   - when the device ran out of sound (a frame much too late; SDL tells it through the stream's
//     get callback), the queue is refilled with silence up to the target at once, instead of
//     running dry again at every frame, and the sound after it fades in instead of clicking.
//     The target also grows by a frame, up to 4 times its start (a busy machine needs more
//     margin), and comes back down by half a frame after each 5 minutes without running out;
//   - a queue far above the target (the game ran far ahead) drops whole frames; the sound
//     after them fades in;
//   - fast forward keeps only the frames that fit in the target (one in 2 to 10), each faded
//     in and out, so the sound follows the picture and the latency is the same after it;
//   - a gap made on purpose (a savestate loaded, a rewind let go: restart()) is refilled like
//     a starved device, without raising the target: only real hiccups make it grow;
//   - set_speed: the frames come faster than a DS's (the game locked to a 60 Hz display,
//     frame_pacer.h); the device's rate follows, so the correction keeps its whole range.
// Pure logic, without SDL: tested alone by tools/tests/cpp/audio_pacer_test.cpp.
#pragma once

#include <algorithm>
#include <cstdint>

namespace ntr {

class AudioPacer {
public:
    // `target`: wanted queue in stereo samples; `base_ratio`: the true rate over the rate the
    // device was opened with (the DS rate is not a whole number of Hz).
    AudioPacer(int target, double base_ratio) : min_target_(target), target_(target), base_ratio_(base_ratio) {}

    struct Decision {
        bool push = true;       // hand this frame to the device
        int silence = 0;        // stereo samples of silence to queue before it
        bool fade_in = false;   // ramp the frame's start up from 0
        bool fade_out = false;  // ramp the frame's end down to 0
        double ratio = 1.0;     // device playback rate for the stream
    };

    // One frame of `count` stereo samples is ready; `queued` are still waiting in the stream;
    // `starved`: the device asked for more than the stream had since the last frame.
    Decision next(int queued, int count, bool fast_forward, bool starved) {
        Decision d;
        const double base = base_ratio_ * speed_;
        d.ratio = base;
        if (fast_forward) {
            d.push = queued < target_;
            d.fade_in = d.fade_out = true;
            smoothed_ = -1;
            dropped_ = !d.push;
            restart_ = false;  // fast forward refills the queue itself
            return d;
        }
        if (queued > target_ * 3) {  // far ahead: drop the frame
            d.push = false;
            dropped_ = true;
            d.ratio = base * (1 + kMaxAdjust);
            return d;
        }
        d.fade_in = dropped_;
        dropped_ = false;
        if (starved || restart_) {  // start again from the target, with silence
            if (!restart_) {  // a real hiccup: more margin
                target_ = std::min(target_ + count, min_target_ * 4);
                calm_frames_ = 0;
            }
            restart_ = false;
            d.silence = std::max(0, target_ - count - queued);
            d.fade_in = true;
            smoothed_ = -1;
            integral_ = std::min(integral_, 0.0);  // never keep draining faster after running out
        } else if (++calm_frames_ >= kCalmFrames && target_ > min_target_) {
            target_ = std::max(min_target_, target_ - count / 2);
            calm_frames_ = 0;
        }
        const double after = double(queued + d.silence + count);
        smoothed_ = smoothed_ < 0 ? after : smoothed_ + (after - smoothed_) * kSmoothing;
        // proportional and integral: the integral settles a steady clock difference, so the
        // queue comes back to the target instead of staying off by the difference
        const double error = (smoothed_ - target_) / target_;
        integral_ = std::clamp(integral_ + error * kIntegral, -kMaxAdjust, kMaxAdjust);
        d.ratio = base * (1 + std::clamp(error * kGain + integral_, -kMaxAdjust, kMaxAdjust));
        return d;
    }

    // The sound was cut on purpose (the stream cleared, or nothing pushed for a while): the
    // next frame refills the queue up to the target, faded in, and the target does not grow.
    void restart() { restart_ = true; }

    // Emulated frames per second over the DS's (1 unless the game is locked to the display).
    void set_speed(double speed) { speed_ = speed; }

    int target() const { return target_; }

    static constexpr double kMaxAdjust = 0.005;  // +-0.5 % at most (about 9 cents)
    static constexpr double kGain = 0.005;       // the full adjustment for a queue twice the target
    static constexpr double kSmoothing = 0.02;   // about one second of averaging, at 60 frames/s
    static constexpr double kIntegral = 1e-5;    // a steady error of 50 % is settled in about 10 s
    static constexpr int kCalmFrames = 18000;    // 5 minutes without running out lower the target

private:
    int min_target_;
    int target_;
    int calm_frames_ = 0;
    double base_ratio_;
    double speed_ = 1;
    double smoothed_ = -1;
    double integral_ = 0;
    bool dropped_ = false;
    bool restart_ = false;
};

// Ramps the first (fade_in) or last (fade_out) `len` stereo samples of `frames` from or to 0.
inline void audio_fade(int16_t* frames, int count, bool fade_in, bool fade_out, int len = 64) {
    len = std::min(len, count / 2);
    for (int i = 0; i < len; i++) {
        if (fade_in) {  // gain i / len
            frames[i * 2] = int16_t(frames[i * 2] * i / len);
            frames[i * 2 + 1] = int16_t(frames[i * 2 + 1] * i / len);
        }
        if (fade_out) {
            const int j = count - 1 - i;
            frames[j * 2] = int16_t(frames[j * 2] * i / len);
            frames[j * 2 + 1] = int16_t(frames[j * 2 + 1] * i / len);
        }
    }
}

}  // namespace ntr
