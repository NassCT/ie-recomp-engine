// Music tracks brought by mods (music/<name>.wav, docs/modding/MODS.md): a WAV file read
// and resampled to the rate of the DS mixer (kSoundHz), for arm7_sound.cpp to play in place
// of the game's track <name>.
#include <algorithm>
#include <cmath>
#include <cstring>

#include "runtime.h"

namespace ntr {

namespace {

uint32_t le32(const uint8_t* p) { return p[0] | p[1] << 8 | p[2] << 16 | uint32_t(p[3]) << 24; }
uint16_t le16(const uint8_t* p) { return uint16_t(p[0] | p[1] << 8); }

// One sample of `bits` bits (8 unsigned, 16, 24 or 32 signed, or 32-bit float), as a float
// from -1 to 1.
float wav_sample(const uint8_t* p, int bits, bool is_float) {
    switch (bits) {
        case 8: return (int(p[0]) - 128) / 128.0f;
        case 16: return int16_t(le16(p)) / 32768.0f;
        case 24: return int32_t(uint32_t(p[0] << 8 | p[1] << 16) | uint32_t(p[2]) << 24) / 2147483648.0f;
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
std::vector<float> resample(const std::vector<float>& in, double rate, size_t loop_first, size_t loop_end) {
    const double step = rate / kSoundHz;  // input samples per output sample
    const size_t count = size_t(std::floor(in.size() / step));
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
        for (int k = 0; k < 2 * half; k++) table[size_t(ph) * (2 * half) + k] = float(table[size_t(ph) * (2 * half) + k] / sum);
    }
    const int64_t first = int64_t(loop_first), end = int64_t(loop_end);
    for (size_t i = 0; i < count; i++) {
        const double t = i * step;
        const int64_t base = int64_t(std::floor(t));
        const int ph = int(std::lround((t - base) * kPhases));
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

int16_t to_pcm16(float x) { return int16_t(std::clamp(std::lround(x * 32768.0f), -32768L, 32767L)); }

}  // namespace

bool music_decode_wav(const std::vector<uint8_t>& wav, MusicTrack& track, std::string& error) {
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
        at = body + size + (size & 1);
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
    if (channels < 1 || rate < 8000 || rate > 192000) {
        error = "unsupported channel count or sample rate";
        return false;
    }
    const size_t frame_bytes = size_t(channels) * (bits / 8);
    const size_t frames = data_size / frame_bytes;
    if (frames == 0) {
        error = "no samples";
        return false;
    }
    std::vector<float> left(frames), right(frames);
    for (size_t i = 0; i < frames; i++) {
        const uint8_t* p = data + i * frame_bytes;
        left[i] = wav_sample(p, bits, is_float);
        right[i] = channels > 1 ? wav_sample(p + bits / 8, bits, is_float) : left[i];
    }
    size_t first = 0, end = frames;  // the loop, in input frames
    if (has_loop && loop_last >= loop_first && loop_first < frames) {
        first = loop_first;
        end = std::min<size_t>(size_t(loop_last) + 1, frames);
    }
    const std::vector<float> l = resample(left, rate, first, end), r = resample(right, rate, first, end);
    track.frames.resize(l.size() * 2);
    for (size_t i = 0; i < l.size(); i++) {
        track.frames[i * 2] = to_pcm16(l[i]);
        track.frames[i * 2 + 1] = to_pcm16(r[i]);
    }
    const size_t length = l.size();
    const double scale = kSoundHz / rate;
    track.loop_start = 0;
    track.loop_end = length;
    if (first != 0 || end != frames) {
        track.loop_start = std::min(length - 1, size_t(std::llround(first * scale)));
        track.loop_end = std::clamp(size_t(std::llround(end * scale)), track.loop_start + 1, length);
    }
    return true;
}

}  // namespace ntr
