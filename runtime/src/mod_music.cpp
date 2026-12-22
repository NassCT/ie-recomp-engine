// Music tracks brought by mods (music/<name>.wav, docs/modding/MODS.md): a WAV file read
// and resampled to the rate of the DS mixer (kSoundHz), for arm7_sound.cpp to play in place
// of the game's track <name>.
#include <algorithm>
#include <atomic>
#include <cmath>
#include <condition_variable>
#include <cstdlib>
#include <cstring>
#include <deque>
#include <future>
#include <limits>
#include <memory>
#include <mutex>
#include <thread>

#include "runtime.h"

namespace ntr {

// Lock-free one-shot handoff from the background WAV decoder to the audio mixer: the worker
// writes `track` once and publishes it with a release store on `ready`; the mixer reads
// `ready` with an acquire load and only reads `track` once ready is true.
struct MusicLoadState {
    std::atomic<bool> ready{false};
    std::shared_ptr<const MusicTrack> track;
};

namespace {

constexpr int kMaxChannels = 8;
constexpr size_t kMaxInputFrames = 32u * 1024u * 1024u;
constexpr size_t kMaxOutputFrames = 32u * 1024u * 1024u;

uint32_t le32(const uint8_t* p) {
    return uint32_t(p[0]) | (uint32_t(p[1]) << 8) | (uint32_t(p[2]) << 16) | (uint32_t(p[3]) << 24);
}
uint16_t le16(const uint8_t* p) { return uint16_t(uint32_t(p[0]) | (uint32_t(p[1]) << 8)); }

// One sample of `bits` bits (8 unsigned, 16, 24 or 32 signed, or 32-bit float), as a float
// from -1 to 1.
float wav_sample(const uint8_t* p, int bits, bool is_float) {
    switch (bits) {
        case 8: return (int(p[0]) - 128) / 128.0f;
        case 16: return int16_t(le16(p)) / 32768.0f;
        case 24:
            return int32_t((uint32_t(p[0]) << 8) | (uint32_t(p[1]) << 16) | (uint32_t(p[2]) << 24)) / 2147483648.0f;
        default: {
            const uint32_t raw = le32(p);
            if (!is_float) return int32_t(raw) / 2147483648.0f;
            float f;
            std::memcpy(&f, &raw, 4);
            return std::isfinite(f) ? f : 0.0f;
        }
    }
}

constexpr double kPi = 3.14159265358979323846;

// Windowed-sinc resampling of one channel from `rate` to kSoundHz. Downsampling filters out
// what lies above the new Nyquist frequency, so nothing folds back into the audible band.
// Past the loop's end (`loop_end`), the input goes on from `loop_first`, as it will play.
std::vector<float> resample(const std::vector<float>& in, double rate, size_t loop_first, size_t loop_end,
                            const std::atomic<bool>* cancel) {
    if (in.empty() || !(rate > 0.0) || loop_first >= loop_end || loop_end > in.size()) return {};
    const double step = rate / kSoundHz;  // input samples per output sample
    const double exact_count = std::floor(double(in.size()) / step);
    if (!(exact_count >= 1.0) || exact_count > double(kMaxOutputFrames)) return {};
    const size_t count = size_t(exact_count);
    std::vector<float> out(count);
    if (std::abs(step - 1.0) < 1e-9) {
        std::copy(in.begin(), in.begin() + std::min(count, in.size()), out.begin());
        return out;
    }
    const double cutoff = std::min(1.0, 1.0 / step) * 0.95;  // of the input's Nyquist frequency
    const int half = int(std::ceil(16 / cutoff));             // taps on each side
    // The kernel at 512 fractional positions between two input samples.
    constexpr int kPhases = 512;
    std::vector<float> table(size_t(kPhases + 1) * (2 * half));
    for (int ph = 0; ph <= kPhases; ph++) {
        const double frac = double(ph) / kPhases;
        for (int k = 0; k < 2 * half; k++) {
            const double x = k - (half - 1) - frac;  // distance from the output point
            const double sinc = x == 0 ? 1.0 : std::sin(kPi * cutoff * x) / (kPi * cutoff * x);
            const double w = x / half;               // Blackman window over [-1, 1]
            const double window = std::abs(w) >= 1 ? 0.0 : 0.42 + 0.5 * std::cos(kPi * w) + 0.08 * std::cos(2 * kPi * w);
            table[size_t(ph) * (2 * half) + k] = float(cutoff * sinc * window);
        }
        // a constant stays the same constant
        double sum = 0;
        for (int k = 0; k < 2 * half; k++) sum += table[size_t(ph) * (2 * half) + k];
        if (sum != 0.0) {
            for (int k = 0; k < 2 * half; k++) table[size_t(ph) * (2 * half) + k] = float(table[size_t(ph) * (2 * half) + k] / sum);
        }
    }
    const int64_t first = int64_t(loop_first), end = int64_t(loop_end);
    for (size_t i = 0; i < count; i++) {
        if (cancel && (i & 1023u) == 0 && cancel->load(std::memory_order_relaxed)) return {};
        const double t = i * step;
        const int64_t base = int64_t(std::floor(t));
        const int ph = std::clamp(int(std::lround((t - base) * kPhases)), 0, kPhases);
        const float* kernel = &table[size_t(ph) * (2 * half)];
        double acc = 0;
        for (int k = 0; k < 2 * half; k++) {
            int64_t j = std::max<int64_t>(0, base - (half - 1) + k);
            if (j >= end) j = first + (j - end) % (end - first);
            acc += kernel[k] * in[size_t(j)];
        }
        out[i] = float(acc);
    }
    return out;
}

int16_t to_pcm16(float x) {
    if (!std::isfinite(x)) return 0;
    const double clamped = std::clamp(double(x), -1.0, 1.0);
    return int16_t(std::clamp(std::llround(clamped * 32768.0), -32768LL, 32767LL));
}

bool decode_wav_impl(const std::vector<uint8_t>& wav, MusicTrack& track, std::string& error,
                     const std::atomic<bool>* cancel) {
    if (wav.size() < 12 || std::memcmp(wav.data(), "RIFF", 4) != 0 || std::memcmp(&wav[8], "WAVE", 4) != 0) {
        error = "not a WAV file";
        return false;
    }
    const uint8_t* fmt = nullptr;
    size_t fmt_size = 0;
    const uint8_t* data = nullptr;
    size_t data_size = 0;
    bool has_loop = false;
    uint32_t loop_first = 0, loop_last = 0;
    for (size_t at = 12; at + 8 <= wav.size();) {
        const uint32_t size = le32(&wav[at + 4]);
        const size_t body = at + 8, available = std::min<size_t>(size, wav.size() - body);
        if (std::memcmp(&wav[at], "fmt ", 4) == 0 && available >= 16) {
            fmt = &wav[body];
            fmt_size = available;
        }
        if (std::memcmp(&wav[at], "data", 4) == 0) {
            data = &wav[body];
            data_size = available;
        }
        // "smpl": the first loop (36 + 24 * n: type, start, end, both in sample frames, end included)
        if (std::memcmp(&wav[at], "smpl", 4) == 0 && available >= 60 && le32(&wav[body + 28]) > 0) {
            has_loop = true;
            loop_first = le32(&wav[body + 36 + 8]);
            loop_last = le32(&wav[body + 36 + 12]);
        }
        const uint64_t advance = uint64_t(size) + (size & 1u);
        if (advance > wav.size() - body) break;
        at = body + size_t(advance);
    }
    if (!fmt || !data) {
        error = "no fmt or data chunk";
        return false;
    }
    uint16_t format = le16(fmt);
    const int channels = le16(fmt + 2);
    const uint32_t rate = le32(fmt + 4);
    const int bits = le16(fmt + 14);
    if (format == 0xFFFE && fmt_size >= 40) format = le16(fmt + 24);  // WAVE_FORMAT_EXTENSIBLE
    const bool is_float = format == 3;
    if ((format != 1 && format != 3) || (is_float && bits != 32) ||
        (bits != 8 && bits != 16 && bits != 24 && bits != 32)) {
        error = "only PCM (8, 16, 24 or 32 bits) and 32-bit float WAV files are supported";
        return false;
    }
    if (channels < 1 || channels > kMaxChannels || rate < 8000 || rate > 192000) {
        error = "unsupported channel count or sample rate";
        return false;
    }
    const size_t frame_bytes = size_t(channels) * size_t(bits / 8);
    const size_t frames = data_size / frame_bytes;
    if (frames == 0) {
        error = "no samples";
        return false;
    }
    const double scale = kSoundHz / double(rate);
    const double out_frames = std::floor(double(frames) * scale);
    if (frames > kMaxInputFrames || !(out_frames <= double(kMaxOutputFrames))) {
        error = "track too long";
        return false;
    }
    if (out_frames < 1.0) {
        error = "no samples";
        return false;
    }
    std::vector<float> left(frames), right(frames);
    for (size_t i = 0; i < frames; i++) {
        if (cancel && (i & 4095u) == 0 && cancel->load(std::memory_order_relaxed)) return false;
        const uint8_t* p = data + i * frame_bytes;
        left[i] = wav_sample(p, bits, is_float);
        right[i] = channels > 1 ? wav_sample(p + bits / 8, bits, is_float) : left[i];
    }
    size_t first = 0, end = frames;  // the loop, in input frames
    if (has_loop && loop_last >= loop_first && loop_first < frames) {
        first = loop_first;
        const uint64_t loop_end_u64 = uint64_t(loop_last) + 1;
        end = loop_end_u64 < frames ? size_t(loop_end_u64) : frames;
    }
    const std::vector<float> l = resample(left, rate, first, end, cancel);
    if (cancel && cancel->load(std::memory_order_relaxed)) return false;
    const std::vector<float> r = resample(right, rate, first, end, cancel);
    if (cancel && cancel->load(std::memory_order_relaxed)) return false;
    const size_t length = l.size();
    if (length == 0 || r.size() != length) {
        error = "no samples";
        return false;
    }
    if (length > kMaxOutputFrames || length > std::numeric_limits<size_t>::max() / 2) {
        error = "track too long";
        return false;
    }
    track.frames.resize(length * 2);
    for (size_t i = 0; i < length; i++) {
        track.frames[i * 2] = to_pcm16(l[i]);
        track.frames[i * 2 + 1] = to_pcm16(r[i]);
    }
    track.loop_start = 0;
    track.loop_end = length;
    if (first != 0 || end != frames) {
        const long long raw_start = std::llround(double(first) * scale);
        const long long raw_end = std::llround(double(end) * scale);
        track.loop_start = std::min(length - 1, raw_start > 0 ? size_t(raw_start) : size_t(0));
        track.loop_end = std::clamp(raw_end > 0 ? size_t(raw_end) : size_t(0), track.loop_start + 1, length);
    }
    return true;
}

// Single joinable background worker that decodes mod WAV tracks on demand and cancels cleanly
// during shutdown so no detached decoder thread can outlive static destructors on exit.
struct MusicLoader {
    struct Job {
        std::string name;
        std::shared_ptr<std::promise<std::shared_ptr<const MusicTrack>>> promise;
        std::shared_ptr<MusicLoadState> slot;
    };

    std::mutex mutex;
    std::condition_variable cv;
    std::deque<Job> queue;
    std::atomic<bool> stop{false};
    std::thread worker;

    ~MusicLoader() { shutdown(); }

    static void publish(Job& job, std::shared_ptr<const MusicTrack> value) {
        if (job.slot) {
            job.slot->track = value;
            job.slot->ready.store(true, std::memory_order_release);
        }
        if (job.promise) {
            job.promise->set_value(std::move(value));
        }
    }

    void push_job(Job job) {
        {
            std::lock_guard lock(mutex);
            stop.store(false, std::memory_order_release);
            queue.push_back(std::move(job));
            if (!worker.joinable()) {
                worker = std::thread([this] { run(); });
            }
        }
        cv.notify_one();
    }

    MusicTrackFuture enqueue(const std::string& name) {
        auto promise = std::make_shared<std::promise<std::shared_ptr<const MusicTrack>>>();
        MusicTrackFuture future = promise->get_future().share();
        push_job(Job{name, std::move(promise), nullptr});
        return future;
    }

    std::shared_ptr<MusicLoadState> enqueue_slot(const std::string& name) {
        auto slot = std::make_shared<MusicLoadState>();
        push_job(Job{name, nullptr, slot});
        return slot;
    }

    void shutdown() {
        std::thread to_join;
        std::deque<Job> cancelled;
        {
            std::lock_guard lock(mutex);
            stop.store(true, std::memory_order_release);
            cancelled.swap(queue);
            if (worker.joinable() && worker.get_id() != std::this_thread::get_id()) {
                to_join = std::move(worker);
            }
        }
        for (Job& job : cancelled) {
            publish(job, nullptr);
        }
        cv.notify_all();
        if (to_join.joinable()) to_join.join();
    }

    void run() {
        for (;;) {
            Job job;
            {
                std::unique_lock lock(mutex);
                cv.wait(lock, [this] { return stop.load(std::memory_order_acquire) || !queue.empty(); });
                if (stop.load(std::memory_order_acquire)) break;
                job = std::move(queue.front());
                queue.pop_front();
            }
            std::vector<uint8_t> wav;
            auto track = std::make_shared<MusicTrack>();
            std::string error;
            if (stop.load(std::memory_order_acquire)) {
                publish(job, nullptr);
                break;
            }
            if (!mods_music(job.name, wav)) {
                publish(job, nullptr);
            } else if (stop.load(std::memory_order_acquire)) {
                publish(job, nullptr);
                break;
            } else if (!decode_wav_impl(wav, *track, error, &stop)) {
                if (!stop.load(std::memory_order_acquire)) {
                    NTR_LOG("[music] music/%s.wav: %s\n", job.name.c_str(), error.c_str());
                }
                publish(job, nullptr);
            } else {
                publish(job, std::move(track));
            }
        }
    }
};

MusicLoader& music_loader() {
    static MusicLoader loader;
    return loader;
}

}  // namespace

bool music_decode_wav(const std::vector<uint8_t>& wav, MusicTrack& track, std::string& error) {
    return decode_wav_impl(wav, track, error, nullptr);
}

MusicTrackFuture music_load_track_async(const std::string& name) { return music_loader().enqueue(name); }

std::shared_ptr<MusicLoadState> music_load_track_slot(const std::string& name) {
    return music_loader().enqueue_slot(name);
}

bool music_slot_ready(const MusicLoadState& slot) { return slot.ready.load(std::memory_order_acquire); }

std::shared_ptr<const MusicTrack> music_slot_take(const MusicLoadState& slot) {
    if (!slot.ready.load(std::memory_order_acquire)) return nullptr;
    return slot.track;
}

void music_loader_shutdown() { music_loader().shutdown(); }

}  // namespace ntr
