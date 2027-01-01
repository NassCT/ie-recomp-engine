// How the game's sound reaches the audio device (host_audio_push in host.cpp).
//
// The game makes one frame of sound per emulated frame (about 547 stereo samples); the device
// plays them on its own clock, which never runs at exactly the same speed as the frame pacing.
// The pacer keeps the queue between the two near `target` samples (about 67 ms, 4 frames; more
// for a device that takes its sound in large blocks):
//   - the device's playback rate follows the queue by at most +-0.5 % (a slow device clock,
//     or the game's catch-up after a late frame, no longer piles up latency, and a fast one no
//     longer drains the queue): no dropped or repeated sound, a pitch change nobody hears;
//   - when the queue gets low (under two fifths of the target: a machine too slow for the game), the frames are
//     made longer at the same pitch until it is back at the target (Decision::stretch, sound_stretch.h);
//   - when the device ran out of sound all the same (a frame much too late; SDL tells it through the stream's
//     get callback, with how much was missing), the sound has gone on from itself and faded out slowly;
//     the next frame is blended into it, without silence (but after a fifth of a second: nothing was heard any more).
//     The target grows by what was missing (at
//     least a frame) and a frame more, up to 200 ms, so that one hiccup is enough to cover the
//     next like it (a frame at a time took 3 or 4 cuts).
//     It comes back down by half a frame after each 5 minutes without running out, and only
//     while the queue never went below a frame in those minutes: a margin that was used stays;
//   - a queue far above the target (the game ran far ahead, or the device stopped taking sound
//     for a while) drops whole frames, emitting a mirrored fade-to-zero tail (Decision::fade_tail,
//     audio_tail) on the first dropped frame so the stream ramps smoothly to 0 before the gap and
//     fades cleanly back in on resume;
//   - pure digital silence at cold boot/restart or after sustained loading silence (>= target)
//     refills cleanly without growing the target or logging false underruns, while real mid-audio
//     hiccups still grow the target and count as underruns;
//   - fast forward keeps only the frames that fit in the target (one in 2 to 10), each faded
//     in and out, so the sound follows the picture and the latency is the same after it;
//   - a gap made on purpose (a savestate loaded, a rewind let go, the pause: restart()) is
//     refilled like a starved device, without raising the target: only real hiccups make it
//     grow, and only those count as underruns (stats(), in the NTR_PACING_LOG lines);
//   - set_speed: the frames come faster than a DS's (the game locked to a 60 Hz display,
//     frame_pacer.h); the device's rate follows, so the correction keeps its whole range.
// Pure logic, without SDL: tested alone by tools/tests/cpp/audio_pacer_test.cpp.
#pragma once

#include <algorithm>
#include <cstdint>

namespace ntr {

constexpr int kTailSamples = 128;       // ~3.9 ms at 32728 Hz (underrun / overflow tail)
constexpr int kPauseFadeSamples = 164;  // ~5.0 ms at 32728 Hz (pause / savestate fade-out)

class AudioPacer {
public:
    // `target`: wanted queue in stereo samples; `base_ratio`: the true rate over the rate the
    // device was opened with (the DS rate is not a whole number of Hz).
    AudioPacer(int target, double base_ratio)
        : configured_min_(std::max(1, target)),
          min_target_(configured_min_),
          max_target_(min_target_ * 3),
          target_(min_target_),
          base_ratio_(base_ratio > 0.0 ? base_ratio : 1.0) {}

    // What happened since the start, for the log.
    struct Stats {
        uint32_t underruns = 0;  // the device ran out of sound (not on purpose)
        uint32_t refills = 0;    // gaps made on purpose and refilled (restart())
        uint32_t dropped = 0;    // frames dropped because the queue was far above the target
        uint32_t longer = 0;  //    frames made longer, which would have run out without it
        uint64_t missing = 0;    // samples the device wanted and did not get, in underruns
    };

    struct Decision {
        bool push = true;        // hand this frame to the device
        int stretch = 0;         // stereo samples more to make of this frame, or about (sound_stretch.h)
        int silence = 0;         // stereo samples of silence to queue before it
        bool fade_in = false;    // ramp the frame's start up from 0
        bool fade_out = false;   // ramp the frame's end down to 0
        bool fade_tail = false;  // emit a mirrored fade-to-zero tail before dropping frames
        double ratio = 1.0;      // device playback rate for the stream
    };

    // One frame of `count` stereo samples is ready; `queued` are still waiting in the stream;
    // `missing`: the stereo samples the device asked for and the stream did not have since the
    // last frame (0: it never ran out); `coming`: the stereo samples of the frames the game is
    // about to run at once to catch up after a late frame (frame_pacer.h), which refill the
    // queue by themselves; `silent_frame`: true when every sample in this frame is digitally 0.
    Decision next(int queued, int count, bool fast_forward, int missing, int coming = 0, bool silent_frame = false) {
        queued = std::max(0, queued);
        count = std::max(1, count);
        missing = std::max(0, missing);
        coming = std::max(0, coming);

        if (!started_) {
            started_ = true;
            if (silent_frame) awaiting_audio_ = true;
        }

        const bool starved = missing > 0;
        if (!fast_forward && !starved && !restart_) release_device_margin(count);
        Decision d;
        const double base = base_ratio_ * speed_;
        d.ratio = base;
        if (fast_forward) {
            d.push = queued < target_;
            d.fade_in = d.fade_out = true;
            smoothed_ = -1;
            // Every fast-forward frame either drops or fades out to 0, so the first normal frame
            // after fast-forward must fade in to avoid a click.
            dropped_ = true;
            pushed_ = false;
            restart_ = false;  // fast forward refills the queue itself
            return d;
        }
        if (queued > target_ * 3) {  // far ahead: drop the frame
            d.push = false;
            d.fade_tail = !dropped_ && pushed_;
            dropped_ = true;
            pushed_ = false;
            stats_.dropped++;
            d.ratio = base * (1 + kMaxAdjust);
            return d;
        }
        d.fade_in = dropped_;
        dropped_ = false;
        if (starved || restart_) {  // start again from the target, with silence
            const bool on_purpose = restart_;  // a savestate, a rewind: no catch-up follows
            const bool silent_gap = !on_purpose && (awaiting_audio_ || silent_samples_ >= target_);
            if (on_purpose) {
                stats_.refills++;
            } else if (!silent_gap) {  // a real hiccup: enough margin for the same one again, and a frame
                device_release_ = 0;
                release_credit_ = 0;
                target_ = std::min(target_ + std::max(count, missing) + count, std::max({max_target_, min_target_, target_}));
                stats_.underruns++;
                stats_.missing += uint64_t(missing);
            }
            calm_frames_ = 0;
            calm_min_ = 1 << 30;
            restart_ = false;
            // A gap made on purpose (or silence while something loads) is refilled up to the target. After a real
            // hiccup the sound has gone on from itself (sound_stretch.h): silence now would be a second cut.
            if (on_purpose || silent_gap) {
                d.silence = std::max(0, target_ - count - queued);
                d.fade_in = true;
            } else {
                slow_ = kSlowFrames;
                if (missing > kGoneFrames) {  // it had faded out: a little more silence, for what comes to last
                    d.silence = std::max(0, min_target_ / 2 - count - queued - coming);
                    d.fade_in = true;
                }
            }
            smoothed_ = -1;
            integral_ = std::min(integral_, 0.0);  // never keep draining faster after running out
        } else {
            calm_min_ = std::min(calm_min_, queued);
            if (++calm_frames_ >= kCalmFrames) {
                // lower only a margin that was not needed: the queue kept a frame at its lowest
                if (target_ > min_target_ && calm_min_ >= count) target_ = std::max(min_target_, target_ - count / 2);
                calm_frames_ = 0;
                calm_min_ = 1 << 30;
            }
        }
        // Too slow for the device, or about to run out: longer sound (sound_stretch.h), up to the target, until
        // a second has passed without needing any. The frames about to be caught up count, but not for more than
        // a quarter of a second: a machine that is always late never catches up.
        const int level = queued + d.silence + count;
        const int soon = slow_for_ < kSlowFrames / 4 ? level + coming : level;
        if (level + coming < target_ * 2 / 5 || level < count * 5 / 4) slow_ = kSlowFrames;
        slow_for_ = slow_ > 0 ? std::min(slow_for_ + count, kSlowFrames) : 0;
        if (slow_ > 0 && !silent_frame) {
            slow_ -= count;
            if (target_ - soon > count / 2) {
                d.stretch = target_ - soon + count / 2;  // half a frame over: far enough back to find the same note
                stats_.longer++;
                slow_ = kSlowFrames;
            }
        }
        const double after = double(level + d.stretch);
        smoothed_ = smoothed_ < 0 ? after : smoothed_ + (after - smoothed_) * kSmoothing;
        // proportional and integral: the integral settles a steady clock difference, so the
        // queue comes back to the target instead of staying off by the difference
        const double error = (smoothed_ - target_) / target_;
        if (slow_ <= 0)
            integral_ = std::clamp(integral_ + error * kIntegral, -kMaxAdjust, kMaxAdjust);
        d.ratio = base * (1 + std::clamp(error * kGain + integral_, -kMaxAdjust, kMaxAdjust));
        if (silent_frame) {
            const int cap = std::max({max_target_, min_target_, target_});
            silent_samples_ = int(std::min<int64_t>(cap, int64_t(silent_samples_) + count));
        } else {
            silent_samples_ = 0;
            awaiting_audio_ = false;
        }
        pushed_ = !d.fade_out;
        return d;
    }

    // The sound was cut on purpose (the stream cleared, or nothing pushed for a while): the
    // next frame refills the queue up to the target, faded in, and the target does not grow.
    void restart() {
        restart_ = true;
        awaiting_audio_ = true;
        silent_samples_ = 0;
        pushed_ = false;
    }

    // Emulated frames per second over the DS's (1 unless the game is locked to the display).
    void set_speed(double speed) {
        if (speed > 0.0) speed_ = speed;
    }

    // A device may require two larger blocks and a game frame. When changing
    // to a lower-latency device, release only the obsolete hardware margin,
    // leaving any margin learned from real underruns. Drain gradually; do not
    // clear the stream or trigger an overflow drop by abruptly shrinking it.
    void set_min_target(int samples) {
        const int next = std::max(configured_min_, samples);
        if (next == min_target_) return;
        if (next < min_target_) {
            const int planned = device_release_ ? device_release_ : target_;
            device_release_ = std::max(next, planned - (min_target_ - next));
        } else {
            device_release_ = 0;
        }
        release_credit_ = 0;
        calm_frames_ = 0;
        calm_min_ = 1 << 30;
        min_target_ = next;
        target_ = std::max(target_, min_target_);
        if (device_release_ >= target_) device_release_ = 0;
    }

    int target() const { return target_; }
    const Stats& stats() const { return stats_; }

    static constexpr double kMaxAdjust = 0.005;  // +-0.5 % at most (about 9 cents)
    static constexpr int kSlowFrames = 32728;    // a second
    static constexpr int kGoneFrames = 6500;     // as long as the sound goes on by itself (sound_stretch.h)
    static constexpr double kGain = 0.005;       // the full adjustment for a queue twice the target
    static constexpr double kSmoothing = 0.02;   // about one second of averaging, at 60 frames/s
    static constexpr double kIntegral = 1e-5;    // a steady error of 50 % is settled in about 10 s
    static constexpr int kCalmFrames = 18000;    // 5 minutes without running out lower the target

private:
    int configured_min_;
    int min_target_;
    int max_target_;  // 3 times the first target: 200 ms
    int target_;
    int device_release_ = 0;     // requested target after releasing obsolete hardware buffering
    double release_credit_ = 0; // fractional samples, independent of callback block size
    void release_device_margin(int count) {
        if (!device_release_) return;
        if (target_ <= device_release_) {
            device_release_ = 0;
            release_credit_ = 0;
            return;
        }
        // The target moves by at most 0.25% of audio time, half of the
        // frequency controller's allowed correction. Real playback catches up
        // naturally even when the new device has much smaller blocks.
        release_credit_ += double(count) * kMaxAdjust * .5;
        const int step = int(release_credit_);
        release_credit_ -= step;
        target_ = std::max(device_release_, target_ - step);
        if (target_ == device_release_) {
            device_release_ = 0;
            release_credit_ = 0;
        }
    }
    int calm_frames_ = 0;
    int calm_min_ = 1 << 30;  // the smallest queue in this calm stretch
    double base_ratio_;
    double speed_ = 1;
    double smoothed_ = -1;
    double integral_ = 0;
    int silent_samples_ = 0;
    bool dropped_ = false;
    bool pushed_ = false;
    bool started_ = false;
    bool awaiting_audio_ = false;
    bool restart_ = false;
    int slow_ = 0;  // samples left before the sound is no longer made longer
    int slow_for_ = 0;  // since when it is
    Stats stats_;
};

// The last stereo samples handed to the device, so that sound cut short (the device ran out,
// the pause, a savestate loaded) can end in a short fade instead of a hard cut, which clicks
// like a jack pulled out. Filled by the game's thread; read under the stream's lock.
class AudioHistory {
public:
    static constexpr int kSize = 16384;  // stereo samples: 500 ms, more than the largest queue

    void push(const int16_t* frames, int count) {
        if (!frames || count <= 0) return;
        for (int i = 0; i < count; i++) {
            buf_[pos_ * 2] = frames[i * 2];
            buf_[pos_ * 2 + 1] = frames[i * 2 + 1];
            pos_ = (pos_ + 1) % kSize;
        }
        filled_ = std::min(kSize, filled_ + count);
    }

    // `len` stereo samples starting `back` samples before the newest end (back >= len for
    // samples that were all pushed); the ones never pushed read as silence.
    void copy(int back, int len, int16_t* out) const {
        if (!out || len <= 0) return;
        for (int i = 0; i < len; i++) {
            const int age = back - i;  // 1 = the newest sample
            if (age < 1 || age > filled_) {
                out[i * 2] = out[i * 2 + 1] = 0;
                continue;
            }
            const int at = ((pos_ - age) % kSize + kSize) % kSize;
            out[i * 2] = buf_[at * 2];
            out[i * 2 + 1] = buf_[at * 2 + 1];
        }
    }

    void clear() { filled_ = 0; }
    int filled() const { return filled_; }

private:
    int16_t buf_[kSize * 2] = {};
    int pos_ = 0;
    int filled_ = 0;
};

// Returns true if every sample in `frames` stereo s16 frames is digitally zero.
inline bool is_silent_frames(const int16_t* samples, int frames) {
    if (!samples || frames <= 0) return true;
    const int n = frames * 2;
    for (int i = 0; i < n; i++) {
        if (samples[i] != 0) return false;
    }
    return true;
}

// The device ran out of sound or a frame was dropped on queue overflow: what to play instead of
// a hard cut. `last` holds the newest `n` stereo samples pushed; `out` gets `len` samples that
// continue smoothly from them, mirrored (the waveform turns back instead of jumping), and ramp
// linearly down to exact 0 at sample `len - 1`.
inline void audio_tail(const int16_t* last, int n, int16_t* out, int len) {
    if (!out || len <= 0) return;
    const int denom = std::max(1, len - 1);
    for (int i = 0; i < len; i++) {
        if (!last || n <= 0) {
            out[i * 2] = 0;
            out[i * 2 + 1] = 0;
            continue;
        }
        const int from = n - 1 - (i % n);
        const int gain = (len > 1) ? (len - 1 - i) : 0;  // 1.0 at start -> exact 0.0 at end
        out[i * 2] = int16_t(int64_t(last[from * 2]) * gain / denom);
        out[i * 2 + 1] = int16_t(int64_t(last[from * 2 + 1]) * gain / denom);
    }
}

// Ramps the first (fade_in) or last (fade_out) `len` stereo samples of `frames` from or to 0.
inline void audio_fade(int16_t* frames, int count, bool fade_in, bool fade_out, int len = 64) {
    if (!frames || count <= 0 || len <= 0 || (!fade_in && !fade_out)) return;
    const int limit = (fade_in && fade_out) ? count / 2 : count;
    len = std::min(len, limit);
    if (len <= 0) return;
    for (int i = 0; i < len; i++) {
        if (fade_in) {  // gain i / len
            frames[i * 2] = int16_t(int64_t(frames[i * 2]) * i / len);
            frames[i * 2 + 1] = int16_t(int64_t(frames[i * 2 + 1]) * i / len);
        }
        if (fade_out) {
            const int j = count - 1 - i;
            frames[j * 2] = int16_t(int64_t(frames[j * 2]) * i / len);
            frames[j * 2 + 1] = int16_t(int64_t(frames[j * 2 + 1]) * i / len);
        }
    }
}

// Builds a smooth fade-out from the unplayed queue head in `history` (when `queued_samples > 0`),
// or a mirrored tail if the queue just drained without a tail yet (`!tail_played`).
// Returns the number of stereo frames written to `out`.
inline int prepare_pause_fade(const AudioHistory& history, int queued_samples, bool tail_played, int16_t* out,
                              int max_len = kPauseFadeSamples) {
    if (!out || max_len <= 0 || history.filled() <= 0) return 0;
    const int queued = std::min(std::max(0, queued_samples), AudioHistory::kSize);
    if (queued > 0) {
        const int len = std::min(queued, max_len);
        history.copy(queued, len, out);
        audio_fade(out, len, false, true, len);
        return len;
    }
    if (!tail_played) {
        const int n = std::min(history.filled(), kTailSamples);
        const int len = std::min(max_len, kTailSamples);
        int16_t last[kTailSamples * 2];
        history.copy(n, n, last);
        audio_tail(last, n, out, len);
        return len;
    }
    return 0;
}

}  // namespace ntr
