// runtime/src/arm7_sound.cpp on its own: compiled and run by tools/tests/test_sound_mixer.py.
// The driver gets SND command lists in a fake main RAM, as the ARM9 sends them, and its output
// is checked against the DS hardware as GBATEK describes it ("DS Sound").
// Prints one line per failed check and exits with 1 if any failed.
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdarg>
#include <cstdio>
#include <cstring>
#include <functional>
#include <limits>
#include <map>
#include <thread>
#include <vector>

#include "pxi.h"
#include "runtime.h"

namespace ntr {

uint8_t* g_read_pages[1u << 20];
uint8_t* g_write_pages[1u << 20];
uint32_t slow_read32(uint32_t) { return 0; }
uint16_t slow_read16(uint32_t) { return 0; }
uint8_t slow_read8(uint32_t) { return 0; }
void slow_write32(uint32_t, uint32_t) {}
void slow_write16(uint32_t, uint16_t) {}
void slow_write8(uint32_t, uint8_t) {}
void log_printf(const char* fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    std::vprintf(fmt, ap);
    va_end(ap);
}

uint64_t g_now = 0;
uint64_t now_cycles() { return g_now; }

PxiService g_service;
void pxi_register_service(uint32_t tag, PxiService service) {
    if (tag == 7) g_service = std::move(service);
}
std::vector<uint32_t> g_replies;
void pxi_reply(uint32_t, uint32_t data, bool) { g_replies.push_back(data); }

std::vector<int16_t> g_out;  // interleaved L/R
void host_audio_push(const int16_t* frames, size_t count) { g_out.insert(g_out.end(), frames, frames + count * 2); }

std::map<std::string, std::vector<uint8_t>> g_mod_music;  // music/<name>.wav of the "mods"
bool mods_have_music() { return !g_mod_music.empty(); }
bool mods_music_exists(const std::string& name) { return g_mod_music.count(name) != 0; }
bool mods_music(const std::string& name, std::vector<uint8_t>& wav) {
    if (!g_mod_music.count(name)) return false;
    wav = g_mod_music[name];
    return true;
}

}  // namespace ntr

namespace {

using namespace ntr;

constexpr uint32_t kRam = 0x02000000;
std::vector<uint8_t> g_ram(4u << 20);
int g_failures = 0;

void expect(bool ok, const char* what) {
    if (!ok) {
        std::printf("FAIL: %s\n", what);
        g_failures++;
    }
}

void map_ram() {
    for (uint32_t page = 0; page < (4u << 20) / 4096; page++) {
        g_read_pages[(kRam >> 12) + page] = g_ram.data() + page * 4096;
        g_write_pages[(kRam >> 12) + page] = g_ram.data() + page * 4096;
    }
}

// Sends one command list of `cmds` (id and four arguments each), as SNDi_PushCommand would.
struct Cmd {
    uint32_t id, a0, a1, a2, a3;
};
void send(std::initializer_list<Cmd> cmds) {
    const uint32_t base = kRam + 0x1000;
    uint32_t at = base;
    size_t n = 0;
    for (const Cmd& c : cmds) {
        n++;
        const uint32_t next = n < cmds.size() ? at + 0x18 : 0;
        wr32(at, next);
        wr32(at + 4, c.id);
        wr32(at + 8, c.a0);
        wr32(at + 12, c.a1);
        wr32(at + 16, c.a2);
        wr32(at + 20, c.a3);
        at += 0x18;
    }
    g_service(base, false);
}

// Runs `samples` mixed samples and returns them (interleaved L/R).
std::vector<int16_t> run(uint32_t samples) {
    g_out.clear();
    g_now += uint64_t(samples) * kBusCyclesPerSample;
    sound_vblank();
    return g_out;
}

// SND_SetupChannelPcm's arguments.
Cmd setup_pcm(int ch, uint32_t format, uint32_t addr, uint32_t loop, uint32_t loop_words, uint32_t len_words,
        uint32_t volume, uint32_t shift, uint32_t timer, uint32_t pan) {
    return {14, uint32_t(ch) | timer << 16, addr, len_words | shift << 22 | volume << 24,
            loop_words | pan << 16 | format << 24 | loop << 26};
}
Cmd start(uint32_t channels) { return {12, channels, 0, 0, 0}; }
Cmd stop(uint32_t channels) { return {13, channels, 0, 0, 0}; }

void reset() {
    send({stop(0xFFFF)});
    run(64);
}

// A PCM16 ramp, played once with timer 0x200 (IE2's streams): every sample comes out once,
// three samples late, at the volume and panning of the hardware.
void test_pcm16_exact() {
    const uint32_t addr = kRam + 0x10000;
    for (int i = 0; i < 1024; i++) wr16(addr + i * 2, uint16_t(int16_t(i * 31 - 16000)));
    send({setup_pcm(0, 1, addr, 2, 0, 512, 127, 0, 0x200, 0), start(1)});
    std::vector<int16_t> out = run(1100);
    bool exact = true, silent_right = true;
    for (int i = 0; i < 1024; i++) {
        exact &= out[(i + 3) * 2] == int16_t(i * 31 - 16000);
        silent_right &= out[(i + 3) * 2 + 1] == 0;
    }
    expect(out[0] == 0 && out[2] == 0 && out[4] == 0, "PCM starts 3 samples late");
    expect(exact, "PCM16 at timer 0x200: each sample once, unchanged at volume 127 and pan 0");
    expect(silent_right, "pan 0: nothing on the right");
    expect(out[(1024 + 3) * 2] == 0, "one-shot: silent after the end");
    reset();
}

// Volume N/128, divider, panning (128 - N)/128 and N/128, master volume N/128.
void test_levels() {
    const uint32_t addr = kRam + 0x10000;
    for (int i = 0; i < 64; i++) wr16(addr + i * 2, 0x4000);
    send({setup_pcm(0, 1, addr, 1, 0, 32, 64, 1, 0x200, 64), start(1)});
    std::vector<int16_t> out = run(32);
    // 0x4000 / 2 * 64/128 * 64/128 = 0x800 on each side
    expect(out[20] == 0x800 && out[21] == 0x800, "volume 64, divider 2, centre pan");
    send({{20, 1, 127, 3, 0}, {21, 1, 96, 0, 0}});  // volume 127 (= 128/128), divider 16; pan 96
    out = run(8);
    expect(out[0] == 0x100 && out[1] == 0x300, "volume 127 with divider 16, pan 96");
    send({{23, 64, 0, 0, 0}});  // master volume 64
    out = run(8);
    expect(out[0] == 0x80 && out[1] == 0x180, "master volume 64");
    send({{23, 127, 0, 0, 0}});
    reset();
}

// Two full-scale channels on the same side go past 16 bits: the output clips, it does not wrap.
void test_clip() {
    const uint32_t addr = kRam + 0x10000;
    for (int i = 0; i < 64; i++) wr16(addr + i * 2, 0x7000);
    send({setup_pcm(0, 1, addr, 1, 0, 32, 127, 0, 0x200, 0), setup_pcm(1, 1, addr, 1, 0, 32, 127, 0, 0x200, 0), start(3)});
    std::vector<int16_t> out = run(32);
    expect(out[20] == 0x7FFF, "two channels clip at +7FFF");
    reset();
}

// A channel at timer 0x400 gives each sample twice; at 0x100 every other sample.
void test_timer() {
    const uint32_t addr = kRam + 0x10000;
    for (int i = 0; i < 256; i++) wr16(addr + i * 2, uint16_t(i * 100));
    send({setup_pcm(0, 1, addr, 2, 0, 128, 127, 0, 0x400, 0), start(1)});
    std::vector<int16_t> out = run(64);
    bool ok = true;
    for (int k = 0; k < 40; k++) ok &= out[(k + 6) * 2] == int16_t((k / 2) * 100);
    expect(ok, "timer 0x400: each sample twice");
    reset();
    send({setup_pcm(0, 1, addr, 2, 0, 128, 127, 0, 0x100, 0), start(1)});
    out = run(64);
    ok = true;
    for (int k = 0; k < 40; k++) ok &= out[(k + 2) * 2] == int16_t((k * 2 + 1) * 100);
    expect(ok, "timer 0x100: every other sample");
    reset();
}

// PSG square: 8 steps, LOW first, then duty + 1 HIGH; duty 7 is always LOW.
void test_psg() {
    // SND_SetupChannelPsg: arg0 = channel, arg1 = volume | divider << 8, arg2 = pan | timer << 8,
    // arg3 = duty.
    send({{15, 8, 127, 0 | 0x200u << 8, 0}, start(1 << 8)});
    std::vector<int16_t> out = run(40);
    bool ok = out[0] == 0;  // 1 sample of start delay
    for (int k = 0; k < 32; k++) ok &= out[(k + 1) * 2] == ((k & 7) == 7 ? 0x7FFF : -0x7FFF);
    expect(ok, "PSG duty 0: _______-");
    reset();
    send({{15, 8, 127, 0 | 0x200u << 8, 3}, start(1 << 8)});
    out = run(40);
    ok = true;
    for (int k = 0; k < 32; k++) ok &= out[(k + 1) * 2] == ((k & 7) >= 4 ? 0x7FFF : -0x7FFF);
    expect(ok, "PSG duty 3: ____----");
    reset();
    send({{15, 8, 127, 0 | 0x200u << 8, 7}, start(1 << 8)});
    out = run(40);
    ok = true;
    for (int k = 0; k < 32; k++) ok &= out[(k + 1) * 2] == -0x7FFF;
    expect(ok, "PSG duty 7: always LOW");
    reset();
}

// Noise: X = X >> 1, carry -> LOW and X ^= 0x6000, else HIGH; X starts at 0x7FFF.
void test_noise() {
    send({{16, 14, 127, 0 | 0x200u << 8, 0}, start(1 << 14)});
    std::vector<int16_t> out = run(300);
    uint32_t x = 0x7FFF;
    bool ok = out[0] == 0;
    for (int k = 0; k < 290; k++) {
        const bool carry = x & 1;
        x >>= 1;
        if (carry) x ^= 0x6000;
        ok &= out[(k + 1) * 2] == (carry ? -0x7FFF : 0x7FFF);
    }
    expect(ok, "noise LFSR");
    reset();
}

// IMA-ADPCM as GBATEK gives it, with its rounding, and the state saved at the loop start.
const int kIndexTable[8] = {-1, -1, -1, -1, 2, 4, 6, 8};
const int kAdpcmTable[89] = {
    7,     8,     9,     10,    11,    12,    13,    14,    16,    17,    19,    21,    23,    25,    28,
    31,    34,    37,    41,    45,    50,    55,    60,    66,    73,    80,    88,    97,    107,   118,
    130,   143,   157,   173,   190,   209,   230,   253,   279,   307,   337,   371,   408,   449,   494,
    544,   598,   658,   724,   796,   876,   963,   1060,  1166,  1282,  1411,  1552,  1707,  1878,  2066,
    2272,  2499,  2749,  3024,  3327,  3660,  4026,  4428,  4871,  5358,  5894,  6484,  7132,  7845,  8630,
    9493,  10442, 11487, 12635, 13899, 15289, 16818, 18500, 20350, 22385, 24623, 27086, 29794, 32767};

void test_adpcm_loop() {
    const uint32_t addr = kRam + 0x20000;
    // header: sample -1000, index 20; then 8 words of codes (64 samples); loop from word 3
    // (the 17th sample) over 6 words (48 samples).
    wr32(addr, uint32_t(uint16_t(int16_t(-1000))) | 20u << 16);
    uint32_t seed = 12345;
    for (int i = 0; i < 32; i++) {
        seed = seed * 1103515245 + 12345;
        wr8(addr + 4 + i, uint8_t(seed >> 16));
    }
    std::vector<int> ref;  // the decoded samples, 0..63
    int pcm = -1000, index = 20, loop_pcm = 0, loop_index = 0;
    for (int k = 0; k < 64; k++) {
        if (k == 16) loop_pcm = pcm, loop_index = index;
        const int code = (rd8(addr + 4 + k / 2) >> ((k & 1) * 4)) & 15;
        int diff = kAdpcmTable[index] / 8;
        if (code & 1) diff += kAdpcmTable[index] / 4;
        if (code & 2) diff += kAdpcmTable[index] / 2;
        if (code & 4) diff += kAdpcmTable[index];
        pcm = (code & 8) ? std::max(pcm - diff, -0x7FFF) : std::min(pcm + diff, 0x7FFF);
        index = std::clamp(index + kIndexTable[code & 7], 0, 88);
        ref.push_back(pcm);
    }
    // what the loop plays again: samples 16..63 decoded from the state saved at sample 16
    std::vector<int> again;
    pcm = loop_pcm, index = loop_index;
    for (int k = 16; k < 64; k++) {
        const int code = (rd8(addr + 4 + k / 2) >> ((k & 1) * 4)) & 15;
        int diff = kAdpcmTable[index] / 8;
        if (code & 1) diff += kAdpcmTable[index] / 4;
        if (code & 2) diff += kAdpcmTable[index] / 2;
        if (code & 4) diff += kAdpcmTable[index];
        pcm = (code & 8) ? std::max(pcm - diff, -0x7FFF) : std::min(pcm + diff, 0x7FFF);
        index = std::clamp(index + kIndexTable[code & 7], 0, 88);
        again.push_back(pcm);
    }
    send({setup_pcm(0, 2, addr, 1, 3, 6, 127, 0, 0x200, 0), start(1)});
    std::vector<int16_t> out = run(11 + 64 + 48 + 48);
    bool silent = true;
    for (int k = 0; k < 11; k++) silent &= out[k * 2] == 0;
    expect(silent, "ADPCM starts 11 samples late");
    bool first = true, loops = true;
    for (int k = 0; k < 64; k++) first &= out[(11 + k) * 2] == ref[size_t(k)];
    for (int k = 0; k < 96; k++) loops &= out[(11 + 64 + k) * 2] == again[size_t(k % 48)];
    expect(first, "ADPCM decoding");
    expect(loops, "ADPCM loop restarts from the state saved at the loop start");
    reset();

    // DS-2: ADPCM loop with loop_start == 0 (0 words) restarts cleanly from the header state
    // at sample 0 without underflowing adpcm_decoded or reading out of bounds.
    const uint32_t addr0 = kRam + 0x22000;
    wr32(addr0, uint32_t(uint16_t(int16_t(500))) | 15u << 16);
    for (int i = 0; i < 16; i++) wr8(addr0 + 4 + i, uint8_t(0x3A ^ (i * 17)));
    std::vector<int> ref0;
    pcm = 500;
    index = 15;
    for (int k = 0; k < 32; k++) {
        const int code = (rd8(addr0 + 4 + k / 2) >> ((k & 1) * 4)) & 15;
        int diff = kAdpcmTable[index] / 8;
        if (code & 1) diff += kAdpcmTable[index] / 4;
        if (code & 2) diff += kAdpcmTable[index] / 2;
        if (code & 4) diff += kAdpcmTable[index];
        pcm = (code & 8) ? std::max(pcm - diff, -0x7FFF) : std::min(pcm + diff, 0x7FFF);
        index = std::clamp(index + kIndexTable[code & 7], 0, 88);
        ref0.push_back(pcm);
    }
    send({setup_pcm(0, 2, addr0, 1, 0, 4, 127, 0, 0x200, 0), start(1)});
    std::vector<int16_t> out0 = run(11 + 32 * 3);
    bool loop0_ok = true;
    for (int k = 0; k < 32 * 3; k++) loop0_ok &= out0[(11 + k) * 2] == ref0[size_t(k % 32)];
    expect(loop0_ok, "ADPCM loop_start == 0 restarts from header state without OOB");
    reset();
}

// The SND alarm fires every period, in OS ticks of 64 bus cycles.
void test_alarm() {
    g_replies.clear();
    send({{18, 2, 0x2000, 0x2000, 5}, {12, 0, 0, 4, 0}});
    run(512 * 4 + 1);
    expect(g_replies.size() == 4 && g_replies[0] == (2u | 5u << 8), "alarm every 0x2000 ticks = 512 samples");
    send({{13, 0, 0, 4, 0}});
}

// The interpolation option: off by default. At timer 0x200 (one sample per mixed sample) it
// changes nothing; at 0x400 linear gives the midpoints, and cubic follows a straight ramp
// exactly. An ADPCM loop gives the same with the option on as off at timer 0x200.
void test_interpolation() {
    const uint32_t addr = kRam + 0x10000;
    for (int i = 0; i < 256; i++) wr16(addr + i * 2, uint16_t(i * 100));
    for (auto mode : {kInterpolationLinear, kInterpolationCubic}) {
        sound_set_interpolation(mode);
        send({setup_pcm(0, 1, addr, 2, 0, 128, 127, 0, 0x200, 0), start(1)});
        std::vector<int16_t> out = run(64);
        bool same = true;
        for (int k = 0; k < 40; k++) same &= out[(k + 3) * 2] == int16_t(k * 100);
        expect(same, "interpolation at timer 0x200: unchanged");
        reset();
        send({setup_pcm(0, 1, addr, 2, 0, 128, 127, 0, 0x400, 0), start(1)});
        out = run(64);
        bool mid = true;
        for (int k = 2; k < 40; k++) mid &= out[(k + 6) * 2] == int16_t(k * 50);
        expect(mid, mode == kInterpolationLinear ? "linear at timer 0x400: midpoints"
                                                 : "cubic at timer 0x400: a straight ramp stays straight");
        reset();
    }
    const uint32_t adpcm = kRam + 0x20000;  // written by test_adpcm_loop
    std::vector<int16_t> plain, smooth;
    sound_set_interpolation(kInterpolationOff);
    send({setup_pcm(0, 2, adpcm, 1, 3, 6, 127, 0, 0x200, 0), start(1)});
    plain = run(400);
    reset();
    sound_set_interpolation(kInterpolationCubic);
    send({setup_pcm(0, 2, adpcm, 1, 3, 6, 127, 0, 0x200, 0), start(1)});
    smooth = run(400);
    reset();
    expect(plain == smooth, "cubic ADPCM loop at timer 0x200: unchanged");
    // at timer 0x300 the cubic ADPCM output follows the held one, smoothed: closer to it on
    // average than one step of the held output
    sound_set_interpolation(kInterpolationOff);
    send({setup_pcm(0, 2, adpcm, 1, 3, 6, 127, 0, 0x300, 0), start(1)});
    plain = run(400);
    reset();
    sound_set_interpolation(kInterpolationCubic);
    send({setup_pcm(0, 2, adpcm, 1, 3, 6, 127, 0, 0x300, 0), start(1)});
    smooth = run(400);
    double off_by = 0, step = 0;
    for (size_t k = 2; k + 2 < plain.size(); k += 2) {
        off_by += std::abs(smooth[k] - plain[k]);
        step += std::abs(plain[k + 2] - plain[k]);
    }
    expect(smooth != plain && off_by < step, "cubic ADPCM loop at timer 0x300: smoothed");
    sound_set_interpolation(kInterpolationOff);
    reset();
}

// --- music replaced by mods ---------------------------------------------------------------

// A WAV file: `channels` x `bits` samples at `rate`, with a "smpl" loop when loop_last >= 0.
std::vector<uint8_t> make_wav(int channels, int bits, uint32_t rate, const std::vector<double>& samples,
                              int64_t loop_first = -1, int64_t loop_last = -1, bool is_float = false) {
    std::vector<uint8_t> w;
    auto put32 = [&](uint32_t x) { for (int k = 0; k < 4; k++) w.push_back(uint8_t(x >> (8 * k))); };
    auto put16 = [&](uint32_t x) { for (int k = 0; k < 2; k++) w.push_back(uint8_t(x >> (8 * k))); };
    auto tag = [&](const char* t) { w.insert(w.end(), t, t + 4); };
    const uint32_t bytes = uint32_t(samples.size()) * (bits / 8);
    tag("RIFF"); put32(0); tag("WAVE");
    tag("fmt "); put32(16); put16(is_float ? 3 : 1); put16(channels); put32(rate);
    put32(rate * channels * bits / 8); put16(channels * bits / 8); put16(bits);
    if (loop_last >= 0) {
        tag("smpl"); put32(60);
        for (int k = 0; k < 7; k++) put32(0);
        put32(1); put32(0);                           // one loop, no extra data
        put32(0); put32(0); put32(uint32_t(loop_first)); put32(uint32_t(loop_last)); put32(0); put32(0);
    }
    tag("data"); put32(bytes);
    for (double x : samples) {
        if (is_float) {
            float f = float(x);
            uint32_t raw;
            std::memcpy(&raw, &f, 4);
            put32(raw);
        } else if (bits == 8) {
            w.push_back(uint8_t(std::lround(x * 127) + 128));
        } else {
            const int64_t v = std::llround(x * double(1ll << (bits - 1)) * 0.999);
            for (int k = 0; k < bits / 8; k++) w.push_back(uint8_t(v >> (8 * k)));
        }
    }
    const uint32_t riff = uint32_t(w.size() - 8);
    std::memcpy(&w[4], &riff, 4);
    return w;
}

double rms(const MusicTrack& t, int channel, size_t from, size_t to) {
    double sum = 0;
    for (size_t i = from; i < to; i++) sum += double(t.frames[i * 2 + channel]) * t.frames[i * 2 + channel];
    return std::sqrt(sum / double(to - from));
}

// Reading WAV files: rates, sample formats, the loop, and resampling without aliasing.
void test_music_decode() {
    const double pi = 3.14159265358979323846;
    std::vector<double> tone(44100);
    for (size_t i = 0; i < tone.size(); i++) tone[i] = 0.5 * std::sin(2 * pi * 1000 * double(i) / 44100);
    MusicTrack t;
    std::string error;
    expect(music_decode_wav(make_wav(1, 16, 44100, tone, 22050, 44099), t, error), "a 16-bit mono WAV is read");
    const size_t frames = t.frames.size() / 2;
    expect(frames >= 32720 && frames <= 32730, "44100 Hz resampled to the mixer's 32728 Hz");
    expect(t.loop_start >= 16360 && t.loop_start <= 16368 && t.loop_end == frames, "the smpl loop, in mixer samples");
    int crossings = 0;
    for (size_t i = 1001; i + 1000 < frames; i++) crossings += (t.frames[i * 2 - 2] < 0) != (t.frames[i * 2] < 0);
    const double expected = 2 * 1000.0 * (frames - 2001) / kSoundHz;
    expect(std::abs(crossings - expected) <= 2, "the pitch is kept");
    const double level = rms(t, 0, 1000, frames - 1000);
    expect(std::abs(level - 0.5 * 32768 / std::sqrt(2.0)) < 120, "the level is kept");
    expect(rms(t, 1, 1000, frames - 1000) == level, "mono: both sides");

    // 20 kHz lies above the 16.4 kHz the mixer can carry: resampling must remove it.
    std::vector<double> high(2 * 48000);
    for (size_t i = 0; i < high.size() / 2; i++) {
        high[i * 2] = 0.5 * std::sin(2 * pi * 20000 * double(i) / 48000);
        high[i * 2 + 1] = 0.5 * std::sin(2 * pi * 440 * double(i) / 48000);
    }
    expect(music_decode_wav(make_wav(2, 24, 48000, high), t, error), "a 24-bit stereo WAV is read");
    const size_t n = t.frames.size() / 2;
    expect(t.loop_start == 0 && t.loop_end == n, "no smpl chunk: the whole file loops");
    expect(rms(t, 0, 1000, n - 1000) < 0.01 * 32768, "20 kHz, above the mixer's band, is filtered out (no aliasing)");
    expect(std::abs(rms(t, 1, 1000, n - 1000) - 0.5 * 32768 / std::sqrt(2.0)) < 120, "440 Hz on the right is kept");

    std::vector<double> dc(4000, 0.25);
    expect(music_decode_wav(make_wav(1, 32, 22050, dc, -1, -1, true), t, error), "a float WAV is read");
    expect(std::abs(t.frames[2000 * 2] - 8192) <= 16, "float: level");
    expect(music_decode_wav(make_wav(1, 8, 32000, dc), t, error), "an 8-bit WAV is read");
    expect(std::abs(t.frames[1000 * 2] - 8192) <= 300, "8-bit: level");
    expect(!music_decode_wav(std::vector<uint8_t>(100, 0), t, error) && !error.empty(), "not a WAV: an error");

    // DS-6: 1-frame WAV downsampled from 192 kHz produces 0 output samples -> rejected cleanly.
    expect(!music_decode_wav(make_wav(1, 16, 192000, {0.5}, 0, 0), t, error), "0 resampled frames rejected safely");

    // DS-6: extreme float samples (+1e20, -1e20, NaN) clamp cleanly instead of UB in lround.
    // Spaced > 32 samples apart so the 16-tap resampler kernel does not mix the +1e20/-1e20 impulses into the NaN slot.
    {
        std::vector<double> hot(220, 0.0);
        hot[30] = 1e20;
        hot[100] = -1e20;
        hot[170] = std::numeric_limits<double>::quiet_NaN();
        std::vector<uint8_t> wav = make_wav(1, 32, 32728, hot, -1, -1, true);
        expect(music_decode_wav(wav, t, error), "extreme float WAV decodes safely");
        expect(t.frames[30 * 2] == 32767 && t.frames[100 * 2] == -32768 && t.frames[170 * 2] == 0,
               "extreme floats clamp to +32767 / -32768 / 0");
    }

    // DS-6: chunk with size == 0xFFFFFFFF must not wrap around or loop forever.
    {
        std::vector<uint8_t> bad_chunk = make_wav(1, 16, 32728, {0.1, 0.2});
        // Append a bogus trailing chunk with size 0xFFFFFFFF.
        const char tag[4] = {'J', 'U', 'N', 'K'};
        bad_chunk.insert(bad_chunk.end(), tag, tag + 4);
        for (int k = 0; k < 4; k++) bad_chunk.push_back(0xFF);
        expect(music_decode_wav(bad_chunk, t, error), "trailing chunk with size 0xFFFFFFFF terminates cleanly");
    }

    // DS-6: smpl chunk with loop_last == 0xFFFFFFFF clamps safely without size_t wrap.
    {
        std::vector<uint8_t> wav = make_wav(1, 16, 32728, std::vector<double>(100, 0.25), 10, 0xFFFFFFFFu);
        expect(music_decode_wav(wav, t, error) && t.loop_end == t.frames.size() / 2 && t.loop_start < t.loop_end,
               "smpl loop_last == 0xFFFFFFFF clamps safely");
    }
}

// A sequence and its wave bank, as the game loads a track of sound.pkb in main RAM: "smdl"
// then "swdl", with their names at +0x20 and sizes at +8. Returns the bank's sample data.
uint32_t put_bank(uint32_t at, const char* name, bool with_sequence) {
    auto header = [](uint32_t p, const char* magic, uint32_t size, const std::string& file) {
        for (int k = 0; k < 4; k++) wr8(p + k, uint8_t(magic[k]));
        wr32(p + 8, size);
        for (size_t k = 0; k < 16; k++) wr8(p + 0x20 + uint32_t(k), k < file.size() ? uint8_t(file[k]) : 0);
    };
    uint32_t bank = at;
    if (with_sequence) {
        header(at, "smdl", 0x80, std::string(name) + ".SMD");
        bank = at + 0x80;
    }
    header(bank, "swdl", 0x2000, std::string(name) + ".SWD");
    const uint32_t sample = bank + 0x400;
    for (int i = 0; i < 64; i++) wr16(sample + i * 2, 0x1000);
    return sample;
}

// Runs until the mod's track is heard (it is decoded in the background), at most 5 s.
std::vector<int16_t> run_until_heard(uint32_t samples, int16_t level = 8000) {
    for (int tries = 0; tries < 500; tries++) {
        std::vector<int16_t> out = run(samples);
        if (std::any_of(out.begin(), out.end(), [&](int16_t x) { return x == level; })) return out;
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
    }
    return {};
}

// A channel playing a sample of a replaced track is muted and the mod's WAV plays instead,
// until a second after the track's last note; other banks (sound effects) are untouched.
void test_music_replace() {
    const uint32_t music = put_bank(kRam + 0x40000, "TEST", true);
    const uint32_t effect = put_bank(kRam + 0x50000, "SFX", false);
    // channel 0: the track's note (PCM16 0x1000 looped, centre); it would give 0x800 per side
    send({setup_pcm(0, 1, music, 1, 0, 32, 127, 0, 0x200, 64), start(1)});
    std::vector<int16_t> out = run_until_heard(512);
    expect(!out.empty(), "the mod's track plays");
    if (out.empty()) return;
    out = run(1000);
    bool replaced = true;
    for (size_t i = 0; i < out.size(); i += 2) replaced &= out[i] == 8000 && out[i + 1] == -8000;
    expect(replaced, "replaced: the WAV's samples (8000, -8000), not the channel's");

    // a sound effect on channel 1 is mixed as usual
    send({setup_pcm(1, 1, effect, 1, 0, 32, 127, 0, 0x200, 64), start(2)});
    out = run(100);
    expect(out[50 * 2] == 8000 + 0x800 && out[50 * 2 + 1] == -8000 + 0x800, "a sound effect plays over it");
    send({stop(2)});

    // the track's note ends: a second later, the WAV fades out
    send({stop(1)});
    out = run(32728);
    expect(out[100 * 2] == 8000 && out[32000 * 2] == 8000, "kept for a second after the last note");
    out = run(16364 + 10);
    expect(out[8000 * 2] > 1000 && out[8000 * 2] < 7000 && out[(16364 + 5) * 2] == 0, "then faded out in half a second");
    // a note of the track again: it comes back where it was, at once
    send({setup_pcm(0, 1, music, 1, 0, 32, 127, 0, 0x200, 64), start(1)});
    out = run(1000);
    expect(out[999 * 2] == 8000, "comes back with the track's next note");
    reset();
    out = run(4 * 32728);
    expect(out.back() == 0, "silent once the track has stopped");

    // a WAV that cannot be read: the game's track plays again
    const uint32_t bad = put_bank(kRam + 0x60000, "BAD", true);
    send({setup_pcm(0, 1, bad, 1, 0, 32, 127, 0, 0x200, 64), start(1)});
    bool back = false;
    for (int tries = 0; tries < 500 && !back; tries++) {
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
        send({setup_pcm(0, 1, bad, 1, 0, 32, 127, 0, 0x200, 64), start(1)});
        out = run(512);
        back = out[500 * 2] == 0x800;
    }
    expect(back, "an unreadable WAV leaves the game's track");
    reset();
}

// A stream (.SAD file) replaced by name: its ring buffer channels are muted while the WAV
// plays from the start, once if the game's stream does not loop; it stops with them.
void test_stream_replace() {
    const uint32_t ring = kRam + 0x70000;
    for (int i = 0; i < 1024; i++) wr16(ring + i * 2, 0x0400);
    auto play = [&] {
        send({setup_pcm(8, 1, ring, 1, 0, 256, 127, 0, 0x200, 0), setup_pcm(9, 1, ring + 0x400, 1, 0, 256, 127, 0, 0x200, 127),
              start(0x300)});
    };
    // a stream no mod replaces: the ring buffer as usual
    sound_stream_opened("V0101A01", false);
    play();
    std::vector<int16_t> out = run(200);
    expect(out[100 * 2] == 0x400 && out[100 * 2 + 1] == 0x400, "a stream no mod replaces plays");
    send({stop(0x300)});

    // the jingle: 0.5 s of (6000, -6000), not looped in the game
    sound_stream_opened("J01", false);
    play();
    out = run_until_heard(256, 6000);
    expect(!out.empty(), "the mod's stream plays");
    out = run(100);
    expect(out[50 * 2] == 6000 && out[50 * 2 + 1] == -6000, "the stream's channels are muted");
    out = run(32728);
    expect(out.back() == 0 && out[(32728 - 2) * 2 + 1] == 0, "played once, like the game's stream");
    send({stop(0x300)});
    run(10);

    // opened again, this time looping: it starts over and goes on past its end
    sound_stream_opened("J01", true);
    play();
    out = run_until_heard(256, 6000);
    out = run(32728);
    expect(out[out.size() - 2] == 6000 && out.back() == -6000, "a looping stream loops");
    send({{20, 0x300, 64, 0, 0}});  // the game lowers the stream's channels to half
    out = run(100);
    expect(out[50 * 2] == 3000 && out[50 * 2 + 1] == -3000, "a stream follows its channels' volume");
    send({stop(0x300)});
    out = run(4096);
    expect(out[2000 * 2] > 0 && out[2000 * 2] < 3000 && out.back() == 0, "faded out at once when the game stops it");
    // the game reuses the ring buffer for a stream no mod replaces
    sound_stream_opened("V0101A02", false);
    play();
    out = run(200);
    expect(out[100 * 2] == 0x400, "the next stream is the game's");
    send({stop(0x300)});

    // DS-10: a stream that starts at volume 0 (fade-in) stays silent at 0 and scales smoothly
    // as the game raises and lowers its volume.
    sound_stream_opened("J01", true);
    send({setup_pcm(8, 1, ring, 1, 0, 256, 0, 0, 0x200, 0), setup_pcm(9, 1, ring + 0x400, 1, 0, 256, 0, 0, 0x200, 127),
          start(0x300)});
    // Wait for background decode while channel volume is still 0: output must remain silent.
    for (int tries = 0; tries < 20; tries++) {
        out = run(64);
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
    }
    expect(out[out.size() - 2] == 0 && out.back() == 0, "stream fade-in: silent while volume is 0");
    send({{20, 0x300, 64, 0, 0}});  // raise to half volume
    out = run_until_heard(256, 3000);
    expect(!out.empty(), "stream fade-in: scales to half volume (3000) at volume 64");
    send({{20, 0x300, 127, 0, 0}});  // raise to full volume
    out = run(64);
    expect(out[out.size() - 2] == 6000 && out.back() == -6000, "stream fade-in: reaches full volume (6000) at 127");
    send({{20, 0x300, 0, 0, 0}});  // fade back down to 0
    out = run(64);
    expect(out[out.size() - 2] == 0 && out.back() == 0, "stream fade-in: fades back down to 0");
    reset();
}

// --- native music and sound effects ---------------------------------------------------------
//
// The driver's data as arm7_sound.cpp reads it: its globals, one voice (channel 5), its sound effect
// players, the one that plays with its group and track, a bank and a sound effect file.
constexpr uint32_t kDse = kRam + 0x100000, kPlayer = kRam + 0x110010, kTrack = kRam + 0x112000, kGroup = kRam + 0x112100;
constexpr uint32_t kBankObject = kRam + 0x112200, kBank = kRam + 0x120000, kEffects = kRam + 0x130000;
constexpr uint32_t kVoice5 = kDse + 0x740 + 5 * 0x15C;

void text(uint32_t at, const char* s) {
    for (uint32_t k = 0; s[k]; k++) wr8(at + k, uint8_t(s[k]));
}

// Returns the address of the bank's sample: 512 PCM16 samples, a looped square wave.
uint32_t put_driver() {
    for (uint32_t a = kDse; a < kEffects + 0x1000; a += 4) wr32(a, 0);
    // the bank: one sample, one program with one split
    text(kBank, "swdl");
    wr16(kBank + 0x0C, 0x415), wr16(kBank + 0x0E, 0x0A00);
    text(kBank + 0x20, "TEST_SE.SWD");
    wr16(kBank + 0x46, 1), wr16(kBank + 0x48, 1);
    uint32_t p = kBank + 0x50;
    const auto chunk = [&](const char* label, uint32_t size) {
        text(p, label);
        wr32(p + 12, size);
        const uint32_t body = p + 16;
        p = (body + size + 15) & ~15u;
        return body;
    };
    const uint32_t wavi = chunk("wavi", 0x50);
    wr16(wavi, 0x10);
    wr16(wavi + 0x10 + 0x12, 0x100), wr8(wavi + 0x10 + 0x15, 1);
    wr32(wavi + 0x10 + 0x20, 32728), wr32(wavi + 0x10 + 0x2C, 256);
    const uint32_t prgi = chunk("prgi", 0x90);
    wr16(prgi, 0x10);
    const uint32_t program = prgi + 0x10, split = program + 0x20;
    wr16(program + 2, 1), wr8(program + 4, 127), wr8(program + 5, 64);
    wr8(split + 5, 127), wr8(split + 9, 127), wr8(split + 0x18, 127), wr8(split + 0x19, 64);
    wr8(split + 0x20, 1), wr8(split + 0x21, 1), wr8(split + 0x2B, 127), wr8(split + 0x2D, 127);
    const uint32_t pcmd = chunk("pcmd", 1024);
    for (uint32_t i = 0; i < 512; i++) wr16(pcmd + i * 2, uint16_t(int16_t(i / 32 % 2 ? 8000 : -8000)));
    chunk("eod ", 0);
    wr32(kBank + 8, p - kBank);
    // one effect: bank, program, octave, volume, a long note at key 60, a pause, the end
    text(kEffects, "sedl");
    wr16(kEffects + 0x0C, 0x415), wr16(kEffects + 0x0E, 0x0A00);
    text(kEffects + 0x20, "TEST_SE.SED");
    wr16(kEffects + 0x30, 1), wr16(kEffects + 0x40, 0x50);
    const uint32_t entry = kEffects + 0x50, trk = entry + 0x30;
    wr16(entry + 2, 48), wr8(entry + 6, 1), wr8(entry + 7, 1);
    text(trk, "trk ");
    wr8(trk + 8, 4), wr32(trk + 12, 4 + 18);
    const uint8_t events[18] = {0xA8, 0x0A, 0x00, 0xAC, 0, 0xA0, 5, 0xE0, 127, 127, 0xE0, 0, 0xFF, 0xFF, 0x93, 0xFF, 0x7F, 0x98};
    for (uint32_t i = 0; i < 18; i++) wr8(trk + 20 + i, events[i]);
    text(trk + 16 + 24, "eoc ");
    wr32(kEffects + 8, trk + 0x40 - kEffects);
    // the driver
    wr8(kDse, 1), wr16(kDse + 0x28, 10000), wr16(kDse + 0x732, 16);
    wr32(kDse + 0x66C, kPlayer);
    for (uint32_t i = 0; i < 16; i++) wr16(kDse + 0x740 + i * 0x15C + 8, uint16_t(i));
    text(kPlayer - 0x10, "eseq");
    wr32(kPlayer - 0x0C, 2);
    wr8(kPlayer + 4, 1), wr8(kPlayer + 5, 1), wr8(kPlayer + 0x0F, 1);
    wr32(kPlayer + 0x1C, kEffects), wr32(kPlayer + 0x20, entry), wr32(kPlayer + 0x24, kGroup), wr32(kPlayer + 0x28, 0x0A00);
    wr32(kPlayer + 0x30, 1000), wr32(kPlayer + 0x34, 2), wr32(kPlayer + 0x3C, 460000), wr32(kPlayer + 0x48, 0x1000000);
    wr32(kPlayer + 0xA8 + 0x18, trk + 20), wr32(kPlayer + 0xA8 + 0x1C, trk + 20 + 17), wr32(kPlayer + 0xA8 + 0x0C, 0x7FFE);
    wr8(kGroup + 7, 64), wr8(kGroup + 8, 127);
    wr32(kTrack + 0xBC, kBankObject), wr32(kTrack + 0xC4, kGroup);
    wr32(kBankObject, kBank);
    wr32(kVoice5 + 0x30, pcmd), wr32(kVoice5 + 0x14C, 0x8017F), wr32(kVoice5 + 0x158, kTrack);
    return pcmd;
}

double loudness(const std::vector<int16_t>& out, size_t from, size_t to) {
    double sum = 0;
    for (size_t i = from * 2; i < to * 2 && i < out.size(); i++) sum += double(out[i]) * out[i];
    return std::sqrt(sum / double((to - from) * 2));
}

// A few frames, the driver counting its ticks as long as the effect is not suspended.
std::vector<int16_t> frames(int count) {
    static double ticks = 0;
    std::vector<int16_t> out;
    for (int i = 0; i < count; i++) {
        const std::vector<int16_t> part = run(546);
        out.insert(out.end(), part.begin(), part.end());
        ticks += 546 / 327.25;
        if (rd8(kPlayer + 5)) wr32(kPlayer + 0x34, rd32(kPlayer + 0x34) + uint32_t(ticks));
        ticks -= std::floor(ticks);
    }
    return out;
}

// The driver sets channel 5 up with the sample and starts it; the first 4 frames.
std::vector<int16_t> play_effect(uint32_t sample) {
    send({setup_pcm(5, 1, sample, 1, 0, 256, 127, 0, 0x200, 64), start(1u << 5)});
    return frames(4);
}

void test_native() {
    uint32_t sample = put_driver();
    sound_set_native(false, false);
    const std::vector<int16_t> emulated = play_effect(sample);
    reset();
    const double level = loudness(emulated, 100, 2000);
    expect(level > 1000, "native sound off: the channel is heard");
    sound_set_native(true, false);
    put_driver();
    // at the DS mixer's own rate and full volume, nothing to interpolate: the same samples
    expect(play_effect(sample) == emulated, "native sound on: the same sound");
    // the game's volume is followed (the channel's own does not count any more)
    wr8(kGroup + 8, 64);
    frames(3);
    const double half = loudness(frames(3), 0, 1500) / level;
    expect(std::fabs(half - 0.25) < 0.03, "the group's volume at half: a quarter of the level");
    // the driver suspends the effect, then goes on with it
    wr8(kGroup + 8, 127), wr8(kPlayer + 5, 0);
    frames(2);
    expect(loudness(frames(3), 0, 1500) == 0, "suspended: silent");
    wr8(kPlayer + 5, 1);
    wr32(kPlayer + 0x34, rd32(kPlayer + 0x34) + 1);  // in the tick that starts its channel again
    expect(loudness(play_effect(sample), 200, 2000) > level * 0.9, "it goes on: heard again");
    // the channel goes to something else of the game's: the effect's sound ends
    const uint32_t other = kRam + 0x10000;
    for (uint32_t i = 0; i < 64; i++) wr16(other + i * 2, 0);
    send({setup_pcm(5, 1, other, 1, 0, 32, 127, 0, 0x200, 64), start(1u << 5)});
    frames(1);
    expect(loudness(frames(3), 0, 1500) == 0, "its channel taken: the effect ends");
    reset();
    // whatever cannot be followed is heard on its channel, exactly as with the native sound off
    const auto same_as_emulated = [&](const char* what) {
        sound_set_native(false, false);
        sound_set_native(true, false);
        const std::vector<int16_t> out = play_effect(sample);
        expect(out == emulated, what);
        reset();
    };
    wr16(kBank + 0x0C, 0x414);
    same_as_emulated("a bank of another version: the channel plays");
    sample = put_driver();
    wr32(kBankObject, 0);
    same_as_emulated("no bank: the channel plays");
    sample = put_driver();
    wr32(kEffects + 0x50 + 0x30, 0);
    same_as_emulated("a sequence that cannot be read: the channel plays");
    sample = put_driver();
    wr32(kVoice5 + 0x30, sample + 8);
    same_as_emulated("a channel that is not the driver's (a stream): it plays");
    sample = put_driver();
    wr8(kDse, 0);
    same_as_emulated("no driver: the channel plays");
    sound_set_native(false, false);
}

}  // namespace

// IE2's voices with sound_set_native_voices: a ring where every other sample is the average of its neighbours loses
// the mirror above 8 kHz and gets its treble back; its recorded samples, and any other stream, come out as they are.
double energy(const std::vector<int16_t>& out, double hz) {
    double re = 0, im = 0;
    const size_t n = out.size() / 2, from = 400;
    for (size_t i = from; i < n; i++) {
        const double window = 0.5 - 0.5 * std::cos(2 * 3.14159265358979 * double(i - from) / double(n - from));
        const double a = 2 * 3.14159265358979 * hz * double(i) / 32768;
        re += window * out[i * 2] * std::cos(a), im += window * out[i * 2] * std::sin(a);
    }
    return 4 * std::hypot(re, im) / double(n - from);
}
void test_native_voices() {
    constexpr double pi = 3.14159265358979;
    constexpr int kSize = 1024, kLate = 23;
    const uint32_t ring = kRam + 0x80000;
    const auto fill = [&](double hz, bool voice, int first) {  // `hz` a multiple of 32: the ring loops on it
        const auto tone = [&](int i) { return int(std::lround(10000 * std::sin(2 * pi * hz * i / 32768))); };
        for (int i = 0; i < kSize; i++)
            wr16(ring + i * 2, uint16_t(int16_t(!voice || (i + first) % 2 == 0 ? tone(i) : (tone(i - 1) + tone(i + 1)) >> 1)));
    };
    const auto play = [&](bool native, uint32_t loop = 1, uint32_t timer = 0x200) {
        reset();
        sound_set_native_voices(native);
        send({setup_pcm(8, 1, ring, loop, 0, kSize / 2, 127, 0, timer, 0), start(1u << 8)});
        return run(8592);
    };
    const auto same = [&](const std::vector<int16_t>& a, const std::vector<int16_t>& b, int late, int every, int first) {
        bool ok = true;
        for (int i = 64 + first; i < 8000; i += every) ok &= a[i * 2] == b[(i + late) * 2];
        return ok;
    };
    for (int first : {0, 1}) {
        fill(5120, true, first);
        const std::vector<int16_t> game = play(false), voice = play(true);
        expect(std::fabs(energy(game, 5120) - 7778) < 60, "the game's voice: a 5 kHz tone 2.2 dB down");
        expect(energy(game, 16384 - 5120) > 2000, "the game's voice has its mirror");
        expect(std::fabs(energy(voice, 5120) - 10000) < 20, "a native voice: its tone, at its level");
        expect(energy(voice, 16384 - 5120) < 10, "a native voice has no mirror (-60 dB)");
        expect(same(game, voice, kLate, 2, 1 + first), "a native voice: the recorded samples, untouched");
    }
    // a savestate in the middle of a voice: it goes on as if nothing happened
    for (int into : {5000, 7180}) {  // the second just after the ring went round
        play(true);
        run(uint32_t(into));
        std::vector<uint8_t> state;
        StateIo save(state, false);
        sound_state(save);
        const uint64_t now = g_now;
        const std::vector<int16_t> on = run(300);
        g_now = now;
        StateIo load(state, true);
        sound_state(load);
        expect(run(300) == on, "a native voice after a savestate: the same sound");
    }
    fill(3072, false, 0);
    expect(same(play(false), play(true), kLate, 1, 0), "a stream that is no voice: the same, 0.7 ms later");
    fill(5120, true, 0);
    expect(play(false, 2) == play(true, 2), "a sample played once: unchanged");
    expect(play(false, 1, 0x300) == play(true, 1, 0x300), "a ring at another rate: unchanged");
    sound_set_native_voices(false);
    reset();
}

int main() {
    map_ram();
    {
        std::vector<double> stereo(2 * 32728 * 2);
        for (size_t i = 0; i < stereo.size(); i += 2) {
            stereo[i] = 8000.0 / 32768 / 0.999;
            stereo[i + 1] = -8000.0 / 32768 / 0.999;
        }
        g_mod_music["test"] = make_wav(2, 16, 32728, stereo);
        g_mod_music["bad"] = std::vector<uint8_t>(64, 'x');
        std::vector<double> jingle(32728 / 2 * 2);
        for (size_t i = 0; i < jingle.size(); i += 2) {
            jingle[i] = 6000.0 / 32768 / 0.999;
            jingle[i + 1] = -6000.0 / 32768 / 0.999;
        }
        g_mod_music["j01"] = make_wav(2, 16, 32728, jingle);
    }
    ntr::arm7_sound_init();
    send({{29, kRam + 0x100, 0, 0, 0}});  // SNDSharedWork
    test_pcm16_exact();
    test_levels();
    test_clip();
    test_timer();
    test_psg();
    test_noise();
    test_adpcm_loop();
    test_alarm();
    test_interpolation();
    test_music_decode();
    test_music_replace();
    test_stream_replace();
    test_native();
    test_native_voices();
    if (g_failures == 0) std::printf("ok\n");
    return g_failures == 0 ? 0 : 1;
}
