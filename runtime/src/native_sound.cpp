// Native music and sound effects: the DSE sequence ("smdl", "sedl") and wave bank ("swdl")
// formats, and a player for them. See native_sound.h.
//
// Layouts (format version 0x415, the one both games use; all little-endian unless noted):
//   file header (both): "smdl"/"swdl" at +0, file size at +8, version at +0x0C, name at +0x20.
//   swdl: wave slots (u16) at +0x46, program slots (u16) at +0x48, chunks from +0x50, each a
//     16-byte header (label, its data size at +0x0C) and its data, padded to 16 bytes: "wavi" (u16 offsets of the
//     0x40-byte sample entries), "prgi" (u16 offsets of the programs), "kgrp" (key groups, as many as
//     the u8 at +0x4A, 8 bytes each: id +0, voices at most +2, priority +3, first and last voice
//     +4/+5), "pcmd" (sample data), "eod ". The bank's id is at +0x0E.
//   sample entry: id +2, root key +6, format +0x12 (0x000 PCM8, 0x100 PCM16, 0x200 IMA-ADPCM, 0x300 PSG),
//     loops +0x15, rate +0x20, offset in "pcmd" +0x24, loop start and loop length in 32-bit
//     words +0x28 / +0x2C (an ADPCM sample's header word counts in the loop start).
//   program: id +0, split count +2, volume +4, pan +5, LFO count +0x0B (always 4); then the
//     LFOs (16 bytes each: mode +1, destination +2, shape +3, amplitude +4 (s32), period +8,
//     delay +0x0A and fade-in +0x0C in milliseconds; see Lfo), 16 bytes of padding and the
//     0x30-byte key splits: bend range +2, keys
//     +4/+5, velocities +8/+9, sample id +0x12, fine tune +0x14 (1/256 semitone), coarse tune
//     +0x15, root key +0x16, transpose +0x17, volume +0x18, pan +0x19, key group +0x1A, envelope from +0x20
//     (on, multiplier, then at +0x28: attack level, attack, decay, sustain, hold, decay 2,
//     release).
//   smdl: "song" chunk at +0x40 (ticks per quarter note +0x12, track count +0x16), then one
//     "trk " chunk per track (data size at +0x0C, data padded to 4 bytes): a 4-byte preamble
//     (track id, channel), then the events.
//   sedl (sound effects): entry count u16 at +0x30, u16 offsets of the entries from +0x40; an
//     entry: ticks per quarter note +0x02, track count +0x06 in a 0x30-byte header, then its
//     "trk " chunks (their +8 is their alignment) up to "eoc " (Song::parse_se).
//   events: 0x00-0x7F a note (the byte is its velocity; the next byte holds the number of
//     duration bytes in bits 6-7, an octave change - 2 in bits 4-5 and the key in bits 0-3;
//     then the duration, big-endian, or the last one when there is none); 0x80-0x8F a pause of
//     a fixed length; 0x90-0x95 the other pauses; 0x98 end of track; 0x99 loop point; then
//     octave, tempo, program, volume, expression, pan, pitch bend... (event_length()).
// The event lengths were checked on every track of both games (each one ends exactly at its
// end-of-track event) and the envelope tables are the driver's own (its code divides the same
// tables by its tick period).
#include "native_sound.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>
#include <iterator>
#include <memory>
#include <type_traits>

namespace ntr::dse {

namespace {

constexpr uint32_t kVersion = 0x415;

uint16_t le16(const uint8_t* p) { return uint16_t(p[0] | p[1] << 8); }
uint32_t le32(const uint8_t* p) { return uint32_t(p[0] | p[1] << 8 | p[2] << 16 | uint32_t(p[3]) << 24); }

bool fail(std::string* error, const char* what) {
    if (error) *error = what;
    return false;
}

std::string file_name(const uint8_t* p) {
    std::string name;
    for (int i = 0; i < 16 && p[i] >= ' ' && p[i] <= '~'; i++) name += char(p[i]);
    return name;
}

Envelope read_envelope(const uint8_t* on, const uint8_t* levels) {
    Envelope e;
    e.mult = on[1];
    e.attack_level = levels[0];
    e.attack = levels[1];
    e.decay = levels[2];
    e.sustain = levels[3];
    e.hold = levels[4];
    e.decay2 = levels[5];
    e.release = levels[6];
    return e;
}

// IMA-ADPCM as the DS decodes it (the same steps as arm7_sound.cpp).
const int kIndexDelta[8] = {-1, -1, -1, -1, 2, 4, 6, 8};
const int16_t kStepSize[89] = {
    7,     8,     9,     10,    11,    12,    13,    14,    16,    17,    19,    21,    23,    25,    28,
    31,    34,    37,    41,    45,    50,    55,    60,    66,    73,    80,    88,    97,    107,   118,
    130,   143,   157,   173,   190,   209,   230,   253,   279,   307,   337,   371,   408,   449,   494,
    544,   598,   658,   724,   796,   876,   963,   1060,  1166,  1282,  1411,  1552,  1707,  1878,  2066,
    2272,  2499,  2749,  3024,  3327,  3660,  4026,  4428,  4871,  5358,  5894,  6484,  7132,  7845,  8630,
    9493,  10442, 11487, 12635, 13899, 15289, 16818, 18500, 20350, 22385, 24623, 27086, 29794, 32767};

void decode_adpcm(const uint8_t* data, size_t bytes, std::vector<int16_t>& out) {
    if (bytes < 4) return;
    int32_t sample = int16_t(le16(data));
    int32_t index = std::clamp(int32_t(data[2] & 0x7F), 0, 88);
    out.reserve((bytes - 4) * 2);
    for (size_t i = 4; i < bytes; i++) {
        for (int half = 0; half < 2; half++) {
            const uint32_t code = half ? data[i] >> 4 : data[i] & 15;
            const int32_t step = kStepSize[index];
            int32_t delta = step / 8;
            if (code & 1) delta += step / 4;
            if (code & 2) delta += step / 2;
            if (code & 4) delta += step;
            sample = std::clamp(sample + ((code & 8) ? -delta : delta), -0x7FFF, 0x7FFF);
            index = std::clamp(index + kIndexDelta[code & 7], 0, 88);
            out.push_back(int16_t(sample));
        }
    }
}

// The driver's envelope duration tables (milliseconds): the short one is multiplied by the
// envelope's multiplier, the long one is used when the multiplier is 0. Entry 127 means
// "forever" in both.
const uint16_t kShortMs[128] = {
    0,    1,    2,    3,    4,    5,    6,    7,    8,    9,    10,   11,   12,   13,   14,   15,
    16,   17,   18,   19,   20,   21,   22,   23,   24,   25,   26,   27,   28,   29,   30,   31,
    32,   35,   40,   45,   51,   57,   64,   72,   80,   88,   98,   109,  120,  131,  144,  158,
    172,  188,  204,  222,  240,  260,  281,  303,  327,  352,  378,  406,  435,  466,  498,  532,
    568,  606,  645,  686,  729,  775,  822,  871,  923,  977,  1030, 1090, 1150, 1220, 1280, 1350,
    1420, 1570, 1650, 1740, 1820, 1910, 2010, 2100, 2200, 2310, 2410, 2520, 2640, 2750, 2880, 3000,
    3130, 3260, 3400, 3550, 3690, 3840, 4000, 4160, 4330, 4500, 4670, 4850, 5040, 5230, 5430, 5630,
    5840, 6050, 6270, 6490, 6720, 6960, 7200, 7450, 7710, 7970, 8240, 8520, 8800, 9090, 10000, 32767};
const uint32_t kLongMs[128] = {
    0,      4,      7,      10,     15,     21,     28,     36,     46,     58,     72,     87,     104,
    123,    145,    168,    195,    224,    255,    290,    327,    368,    412,    460,    511,    566,
    626,    689,    757,    830,    907,    989,    1076,   1168,   1266,   1369,   1478,   1593,   1714,
    1842,   1976,   2117,   2264,   2419,   2581,   2750,   2928,   3113,   3306,   3507,   3717,   3935,
    4161,   4398,   4643,   4897,   5161,   5435,   5719,   6013,   6318,   6633,   6958,   7295,   7642,
    8001,   8372,   8754,   9147,   9552,   9970,   10399,  10842,  11296,  11764,  12244,  12737,  13244,
    13764,  14298,  14846,  15407,  15983,  16573,  17177,  17796,  18430,  19079,  19743,  20422,  21116,
    21826,  22552,  23294,  24051,  24825,  25615,  26422,  27245,  28085,  28942,  29816,  30707,  31616,
    32542,  33486,  34447,  35426,  36424,  37440,  38474,  39527,  40598,  41688,  42797,  43925,  45073,
    46240,  47426,  48632,  49858,  51104,  52370,  53656,  54962,  2147483647};

// Pauses 0x80-0x8F, in ticks.
const uint8_t kFixedPause[16] = {96, 72, 64, 48, 36, 32, 24, 18, 16, 12, 9, 8, 6, 4, 3, 2};

// Bytes after each event 0x90-0xFF; -1 for the codes the driver does not know.
constexpr std::array<int8_t, 0x70> make_lengths() {
    std::array<int8_t, 0x70> t{};
    for (auto& v : t) v = -1;
    const int known[][2] = {
        {0x90, 0}, {0x91, 1}, {0x92, 1}, {0x93, 2}, {0x94, 3}, {0x95, 1}, {0x98, 0}, {0x99, 0}, {0x9C, 1},
        {0x9D, 0}, {0x9E, 0}, {0xA0, 1}, {0xA1, 1}, {0xA4, 1}, {0xA5, 1}, {0xA8, 2}, {0xA9, 1}, {0xAA, 1},
        {0xAB, 1}, {0xAC, 1}, {0xAF, 3}, {0xB0, 0}, {0xB1, 1}, {0xB2, 1}, {0xB3, 1}, {0xB4, 2}, {0xB5, 1},
        {0xB6, 1}, {0xBC, 1}, {0xBE, 1}, {0xBF, 1}, {0xC0, 0}, {0xC3, 1}, {0xCB, 2}, {0xD0, 1}, {0xD1, 1},
        {0xD2, 1}, {0xD3, 2}, {0xD4, 3}, {0xD5, 2}, {0xD6, 2}, {0xD7, 2}, {0xD8, 2}, {0xDB, 1}, {0xDC, 5},
        {0xDD, 4}, {0xDF, 1}, {0xE0, 1}, {0xE1, 1}, {0xE2, 3}, {0xE3, 1}, {0xE4, 5}, {0xE5, 4}, {0xE7, 1},
        {0xE8, 1}, {0xE9, 1}, {0xEA, 3}, {0xEC, 5}, {0xED, 4}, {0xEF, 1}, {0xF0, 5}, {0xF1, 4}, {0xF2, 2},
        {0xF3, 3}, {0xF6, 1}, {0xF8, 2}};
    for (const auto& k : known) t[size_t(k[0] - 0x90)] = int8_t(k[1]);
    return t;
}
constexpr std::array<int8_t, 0x70> kLengths = make_lengths();

// --- interpolation ----------------------------------------------------------------------

constexpr int kTaps = 8;        // windowed sinc: 4 samples on each side
constexpr int kPhases = 1024;

struct SincTable {
    float w[kPhases + 1][kTaps];
    SincTable() {
        const double pi = 3.14159265358979323846;
        for (int p = 0; p <= kPhases; p++) {
            const double frac = double(p) / kPhases;
            double x[kTaps], window[kTaps], tap[kTaps];
            double sum = 0, window_sum = 0, mean = 0;
            for (int k = 0; k < kTaps; k++) {
                x[k] = double(k - (kTaps / 2 - 1)) - frac;  // taps at -3..+4
                const double a = kTaps / 2.0;
                window[k] = std::fabs(x[k]) >= a ? 0.0 : (x[k] == 0 ? 1.0 : std::sin(pi * x[k] / a) / (pi * x[k] / a));
                tap[k] = window[k] * (x[k] == 0 ? 1.0 : std::sin(pi * x[k]) / (pi * x[k]));
                sum += tap[k];
                window_sum += window[k];
                mean += window[k] * x[k];
            }
            // Exact on a constant and on a straight line: a short sinc alone is a little early or late
            // with the position between two samples (-52 dB of noise on a 1 kHz tone, -75 dB so).
            double slope = 0, spread = 0;
            mean /= window_sum;
            for (int k = 0; k < kTaps; k++) {
                tap[k] /= sum;
                slope += tap[k] * x[k];
                spread += window[k] * (x[k] - mean) * (x[k] - mean);
            }
            for (int k = 0; k < kTaps; k++) w[p][k] = float(tap[k] - slope * window[k] * (x[k] - mean) / spread);
        }
    }
};
const SincTable& sinc_table() {
    static const SincTable table;
    return table;
}

// --- reverb (a small Schroeder-Moorer network) ------------------------------------------

class Reverb {
public:
    void configure(double rate) {
        static const int comb_ms10[4] = {297, 371, 411, 437};  // tenths of ms
        static const int allpass_ms10[2] = {50, 17};
        for (int ch = 0; ch < 2; ch++) {
            for (int i = 0; i < 4; i++) {
                const size_t n = size_t(rate * (comb_ms10[i] + ch * 7) / 10000.0);
                combs_[ch][i].assign(std::max<size_t>(n, 1), 0.f);
                comb_pos_[ch][i] = 0;
                comb_lp_[ch][i] = 0;
            }
            for (int i = 0; i < 2; i++) {
                const size_t n = size_t(rate * (allpass_ms10[i] + ch * 3) / 10000.0);
                allpasses_[ch][i].assign(std::max<size_t>(n, 1), 0.f);
                allpass_pos_[ch][i] = 0;
            }
        }
    }
    void process(float& l, float& r, float wet) {
        const float in = (l + r) * 0.15f;
        float out[2];
        for (int ch = 0; ch < 2; ch++) {
            float acc = 0;
            for (int i = 0; i < 4; i++) {
                std::vector<float>& buf = combs_[ch][i];
                size_t& pos = comb_pos_[ch][i];
                const float y = buf[pos];
                comb_lp_[ch][i] = y * 0.7f + comb_lp_[ch][i] * 0.3f;  // damping
                buf[pos] = in + comb_lp_[ch][i] * 0.82f;
                pos = pos + 1 == buf.size() ? 0 : pos + 1;
                acc += y;
            }
            for (int i = 0; i < 2; i++) {
                std::vector<float>& buf = allpasses_[ch][i];
                size_t& pos = allpass_pos_[ch][i];
                const float b = buf[pos];
                buf[pos] = acc + b * 0.5f;
                acc = b - acc;
                pos = pos + 1 == buf.size() ? 0 : pos + 1;
            }
            out[ch] = acc;
        }
        l += out[0] * wet;
        r += out[1] * wet;
    }

private:
    std::vector<float> combs_[2][4], allpasses_[2][2];
    size_t comb_pos_[2][4] = {}, allpass_pos_[2][2] = {};
    float comb_lp_[2][4] = {};
};

}  // namespace

int event_length(uint8_t code) {
    if (code < 0x80) return 1;  // a note: at least its key byte
    if (code < 0x90) return 0;
    return kLengths[code - 0x90];
}

double envelope_ms(uint8_t param, uint8_t mult) {
    param &= 127;
    if (mult == 0) return double(kLongMs[param]);
    return double(kShortMs[param]) * mult;
}

// --- Bank -------------------------------------------------------------------------------

bool Bank::parse(const uint8_t* d, size_t size, std::string* error) {
    samples_.clear();
    programs_.clear();
    if (size < 0x50 || std::memcmp(d, "swdl", 4) != 0) return fail(error, "not a swdl file");
    if (le16(d + 0x0C) != kVersion) return fail(error, "unsupported swdl version");
    name_ = file_name(d + 0x20);
    id_ = le16(d + 0x0E);
    key_groups_.clear();
    const uint32_t wave_slots = le16(d + 0x46), program_slots = le16(d + 0x48);
    const uint8_t *wavi = nullptr, *prgi = nullptr, *pcmd = nullptr;
    size_t wavi_size = 0, prgi_size = 0, pcmd_size = 0;
    size_t p = 0x50;
    while (p + 16 <= size) {
        const uint32_t len = le32(d + p + 0x0C);
        if (p + 16 + len > size) return fail(error, "chunk past the end of the file");
        const uint8_t* body = d + p + 16;
        if (!std::memcmp(d + p, "wavi", 4)) wavi = body, wavi_size = len;
        else if (!std::memcmp(d + p, "prgi", 4)) prgi = body, prgi_size = len;
        else if (!std::memcmp(d + p, "pcmd", 4)) pcmd = body, pcmd_size = len;
        else if (!std::memcmp(d + p, "kgrp", 4)) {
            for (size_t k = 0; k < std::min<size_t>(d[0x4A], len / 8); k++) {
                const uint8_t* g = body + k * 8;
                key_groups_.push_back({g[0], g[2], g[3], g[4], g[5]});
            }
        } else if (!std::memcmp(d + p, "eod ", 4)) break;
        p = (p + 16 + len + 15) & ~size_t(15);  // chunks start on 16 bytes
    }
    if (!wavi || wave_slots * 2 > wavi_size) return fail(error, "no wave table");
    for (uint32_t i = 0; i < wave_slots; i++) {
        const uint32_t off = le16(wavi + i * 2);
        if (off == 0) continue;
        if (off + 0x40 > wavi_size) return fail(error, "wave entry past its chunk");
        const uint8_t* e = wavi + off;
        Sample s;
        s.id = uint16_t(i);  // the driver goes by slots (the entry's id is the same)
        const uint16_t format = le16(e + 0x12);
        s.loops = e[0x15] != 0;
        s.rate = le32(e + 0x20);
        const uint32_t pos = le32(e + 0x24), loop_words = le32(e + 0x28), len_words = le32(e + 0x2C);
        const uint64_t bytes = uint64_t(loop_words + len_words) * 4;
        if (pcmd) s.offset = uint32_t(pcmd - d) + pos;
        if (pcmd && pos + bytes <= pcmd_size && s.rate != 0) {
            const uint8_t* src = pcmd + pos;
            if (format == 0x200) {
                s.adpcm = true;
                decode_adpcm(src, size_t(bytes), s.pcm);
                s.loop_start = loop_words >= 1 ? (loop_words - 1) * 8 : 0;
            } else if (format == 0x100) {
                for (uint64_t k = 0; k + 1 < bytes; k += 2) s.pcm.push_back(int16_t(le16(src + k)));
                s.loop_start = loop_words * 2;
            } else if (format == 0x000) {
                for (uint64_t k = 0; k < bytes; k++) s.pcm.push_back(int16_t(int8_t(src[k]) * 256));
                s.loop_start = loop_words * 4;
            }
        }
        // Samples without data (PSG, or kept in another bank) stay silent.
        if (s.loop_start >= s.pcm.size()) s.loops = false;
        samples_.push_back(std::move(s));
    }
    if (prgi) {
        if (program_slots * 2 > prgi_size) return fail(error, "program table past its chunk");
        for (uint32_t i = 0; i < program_slots; i++) {
            const uint32_t off = le16(prgi + i * 2);
            if (off == 0) continue;
            if (off + 0x10 > prgi_size) return fail(error, "program past its chunk");
            const uint8_t* h = prgi + off;
            Program prog;
            prog.id = uint16_t(i);
            const uint32_t splits = le16(h + 2);
            prog.volume = h[4];
            prog.pan = h[5];
            // The driver copies the first 4 entries to the track at each program change and
            // sets up those switched on (mode != 0) at each key-on (IE2 0x020467e0, 0x02047d54).
            for (size_t k = 0; k < std::min<size_t>(h[0x0B], 4); k++) {
                if (off + 0x20 + (k + 1) * 0x10 > prgi_size) break;
                const uint8_t* e = h + 0x10 + k * 0x10;
                if (e[1] == 0) continue;
                Lfo& lfo = prog.lfos[k];
                lfo.mode = e[1];
                lfo.dest = e[2];
                lfo.shape = e[3];
                lfo.amplitude = int32_t(le32(e + 4));
                lfo.period_ms = le16(e + 8);
                lfo.delay_ms = le16(e + 0x0A);
                lfo.fade_ms = le16(e + 0x0C);
            }
            const size_t first = off + 0x10 + size_t(h[0x0B]) * 0x10 + 0x10;
            if (first + size_t(splits) * 0x30 > prgi_size) return fail(error, "key splits past their chunk");
            for (uint32_t k = 0; k < splits; k++) {
                const uint8_t* sp = prgi + first + k * 0x30;
                Split s;
                s.bend_range = sp[2];
                s.low_key = sp[4];
                s.high_key = sp[5];
                s.low_vel = sp[8];
                s.high_vel = sp[9];
                s.sample = le16(sp + 0x12);
                s.fine_tune = sp[0x14];
                s.coarse_tune = int8_t(sp[0x15]);
                s.transpose = int8_t(sp[0x17]);
                s.volume = sp[0x18];
                s.pan = sp[0x19];
                s.key_group = sp[0x1A];
                s.env = read_envelope(sp + 0x20, sp + 0x28);
                prog.splits.push_back(s);
            }
            programs_.push_back(std::move(prog));
        }
    }
    std::sort(samples_.begin(), samples_.end(), [](const Sample& a, const Sample& b) { return a.id < b.id; });
    std::sort(programs_.begin(), programs_.end(), [](const Program& a, const Program& b) { return a.id < b.id; });
    return true;
}

const Sample* Bank::sample(uint16_t id) const {
    const auto it = std::lower_bound(samples_.begin(), samples_.end(), id, [](const Sample& s, uint16_t k) { return s.id < k; });
    return it != samples_.end() && it->id == id ? &*it : nullptr;
}

const Sample* Bank::sample_at(uint32_t offset) const {
    for (const Sample& s : samples_) {
        if (s.offset == offset && !s.pcm.empty()) return &s;
    }
    return nullptr;
}

const KeyGroup& Bank::key_group(uint16_t index) const {
    static const KeyGroup kAny;
    if (key_groups_.empty()) return kAny;
    return key_groups_[index < key_groups_.size() ? index : 0];
}

const Program* Bank::program(uint16_t id) const {
    const auto it = std::lower_bound(programs_.begin(), programs_.end(), id, [](const Program& p, uint16_t k) { return p.id < k; });
    return it != programs_.end() && it->id == id ? &*it : nullptr;
}

// --- Song -------------------------------------------------------------------------------

bool Song::parse(const uint8_t* d, size_t size, std::string* error) {
    tracks_.clear();
    if (size < 0x80 || std::memcmp(d, "smdl", 4) != 0) return fail(error, "not a smdl file");
    if (le16(d + 0x0C) != kVersion) return fail(error, "unsupported smdl version");
    if (std::memcmp(d + 0x40, "song", 4) != 0) return fail(error, "no song chunk");
    name_ = file_name(d + 0x20);
    tpqn_ = le16(d + 0x40 + 0x12);
    if (tpqn_ == 0) tpqn_ = 48;
    const uint32_t count = d[0x40 + 0x16];
    size_t p = 0x80;
    for (uint32_t t = 0; t < count; t++) {
        if (p + 16 > size || std::memcmp(d + p, "trk ", 4) != 0) return fail(error, "no track chunk where one is due");
        const uint32_t len = le32(d + p + 0x0C);
        if (len < 4 || p + 16 + len > size) return fail(error, "track past the end of the file");
        Track tr;
        tr.id = d[p + 16];
        tr.channel = d[p + 17];
        tr.offset = uint32_t(p + 20);
        tr.events.assign(d + p + 20, d + p + 16 + len);
        tracks_.push_back(std::move(tr));
        p = (p + 16 + len + 3) & ~size_t(3);
    }
    return true;
}

bool Song::parse_se(const uint8_t* d, size_t size, std::string* error) {
    tracks_.clear();
    name_.clear();
    if (size < 0x30) return fail(error, "sound effect shorter than its header");
    tpqn_ = le16(d + 2);
    if (tpqn_ == 0) tpqn_ = 48;
    const uint32_t count = d[6];
    size_t p = 0x30;
    while (p + 16 <= size) {
        if (std::memcmp(d + p, "eoc ", 4) == 0) break;
        const uint32_t len = le32(d + p + 0x0C);
        const uint32_t align = d[p + 8] ? d[p + 8] : 1;
        if (len > size || p + 16 + len > size) return fail(error, "sound effect chunk past its end");
        if (std::memcmp(d + p, "trk ", 4) == 0) {
            if (len < 4) return fail(error, "sound effect track without its preamble");
            Track tr;
            tr.id = d[p + 16];
            tr.channel = d[p + 17];
            tr.offset = uint32_t(p + 20);
            tr.events.assign(d + p + 20, d + p + 16 + len);
            tracks_.push_back(std::move(tr));
        }
        p = (p + 16 + len + align - 1) / align * align;
    }
    if (tracks_.empty() || tracks_.size() > count) return fail(error, "sound effect tracks do not match its header");
    return true;
}

// --- Player -----------------------------------------------------------------------------
//
// The games' DSE driver, step for step (read in IE2 BEEF, 0x02042994-0x02048258; IE1 has the
// same code): integer arithmetic on its 100 Hz tick. Each tick, in this order:
//   1. the sequence: ticks per quarter note x 10 000 is added to a counter; while it is over a
//      quarter note in microseconds, that is taken off for one tick of the sequence: the held
//      notes count down (at 0 they are released), then the tracks' events;
//   2. every voice's envelope, then its LFOs;
//   3. the timer, volume and panning of the DS channels of the voices that changed;
//   4. the channels started, changed and stopped;
//   5. the voices whose channel is no longer busy (a one-shot sample ended) are free again.
// tools/tests/dse_reference.py runs the driver itself on every sequence and effect of both games
// and compares, tick by tick.
//
// A "voice" is one of the driver's 16 DS channels; a "sound" is a sample we play. A voice has at
// most one sound; a sound cut short (stolen channel, stopped sequence) still fades out for 2 ms.

namespace {

constexpr int kVoices = 16;
constexpr int kSounds = 40;
constexpr int kHeldNotes = 128;                 // the driver's pool, shared by its players
constexpr double kDriverHz = 100.0;             // nominal; tempo_scale has its true rate
constexpr int32_t kDriverTickUs = 10000;
constexpr int32_t kLfoFull = 0x1000000;         // an LFO's fade-in level at its end
constexpr int32_t kBusHalf = 0xFFB0FF;          // the channel timers' clock, 33513982 / 2 Hz
constexpr int32_t kForever = 0x7FFFFFFF;
constexpr double kGlideMs = 4, kCutMs = 2;      // a sound's volume moves / a cut sound fades

// The driver's changes of a voice, applied to its channel at the end of the tick.
enum : uint16_t { kStart = 1, kStop = 2, kTimer = 0x10, kVolume = 0x20, kPan = 0x40 };

struct Repeat {
    uint32_t start = 0, end = 0;
    uint8_t count = 0;
    int8_t octave = 0;
    uint8_t unused[2] = {};
};

struct TrackState {
    uint32_t pos = 0;
    uint32_t wait = 0;                  // ticks of the sequence until the next event
    uint32_t last_pause = 0, last_duration = 0;
    int32_t loop_pos = -1;
    uint8_t channel = 0;                // its channel group (tracks may share one)
    int8_t octave = 4;
    uint8_t gate = 127, last_key = 0;
    uint8_t ended = 0, held = 0;
    uint8_t depth = 0, unused = 0;
    std::array<Repeat, 4> repeats{};
};

struct LfoState {
    uint8_t dest = 0, shape = 0, flags = 0, mode = 0;
    uint16_t period = 0, counter = 0;   // in driver ticks
    int32_t value = 0, amplitude = 0, step = 0;
    uint16_t delay = 0, fade = 0;
    int32_t level = 0, level_step = 0;
};

// A value that slides towards another in 16.16 fixed point.
struct Slide {
    int32_t value = 0, step = 0, target = 0;
    int32_t left = 0;

    void set(int v) { value = target = v * 0x10000, left = 0; }
    void to(int32_t t, int32_t ticks) {
        target = t;
        if (ticks == 0) {
            value = t;
            left = 0;
            return;
        }
        const int32_t d = t - value;
        left = d == 0 ? 0 : ticks;
        if (d != 0) step = d / ticks;
    }
    bool tick() {
        if (left == 0) return false;
        left--;
        value = left == 0 ? target : value + step;
        return true;
    }
    int now() const { return value >> 16; }
};

constexpr uint8_t kNoOverride = 0xFF;

struct ChannelState {
    int32_t program = -1;               // slot; -1: none
    uint16_t number = 0;                // the program asked for last (kept while the bank is not there)
    uint16_t bank = 0;                  // the id its events select
    uint8_t sustain = 0, tie = 0;       // pedal down; the next note continues the last one
    Slide volume, pan, tune;
    int32_t detune = 0, bend = 0;
    int32_t bend_range = 0;             // 0: the split's
    int32_t expression = 127, modulation = 0;
    uint8_t random_low = 0, random_high = 0;
    uint16_t random_detune = 0;
    // envelope bytes set by events, over the splits' (0xFF: the split's)
    uint8_t envelope_set = 0;
    std::array<uint8_t, 8> envelope{kNoOverride, kNoOverride, kNoOverride, kNoOverride,
                                    kNoOverride, kNoOverride, kNoOverride, kNoOverride};
    uint8_t lfo_select = 0;
    std::array<Lfo, 4> lfos{};
    int32_t pitch_sum = 0, volume_sum = 0, pan_sum = 64;  // with the group's, for its voices
};

struct HeldNote {
    int32_t left = 0;                   // ticks of the sequence until it is released
    uint8_t channel = 0, key = 0, velocity = 0, used = 0;
};

enum Stage : uint8_t { kIdle = 0, kSilent = 2, kAttack = 3, kHold = 4, kDecay = 5, kDecay2 = 6, kRelease = 7, kOver = 8 };

struct VoiceState {
    int32_t channel = -1;               // -1: no owner
    uint32_t word = 0;                  // priority << 16 | 0x100 while it starts | envelope level
    uint16_t group = 0, flags = 0;
    uint8_t key = 0, base_volume = 0, split_pan = 64, bend_range = 0;
    int32_t tune = 0, pitch = 0, bend = 0;
    // envelope: level in 8.23 fixed point
    std::array<uint8_t, 8> env{};       // multiplier, attack level, attack, decay, sustain, hold, decay 2, release
    int32_t level = 0, level_step = 0, left = 0;
    uint8_t stage = kIdle, target = 0, active = 0, lfo_count = 0;
    std::array<LfoState, 4> lfos{};
    std::array<int16_t, 4> lfo_out{};   // by destination: 1 pitch, 2 volume, 3 pan
    int32_t sample = -1;
    int32_t timer = 0, volume = 0, pan = 64;
    int32_t sound = -1;                 // the sound its channel plays; -1: not busy
    int32_t note = -1;                  // its entry in the kept notes
};

struct SoundState {
    uint8_t on = 0, fading = 0, unused[2] = {};
    int32_t sample = 0;
    double pos = 0, step = 0;
    uint64_t start = 0;                 // the frame it started at
    float left = 0, right = 0, to_left = 0, to_right = 0, step_left = 0, step_right = 0;
    int32_t glide = 0;                  // frames until to_left / to_right
    int32_t unused2 = 0;
};

static_assert(std::is_trivially_copyable_v<TrackState> && std::is_trivially_copyable_v<ChannelState> &&
              std::is_trivially_copyable_v<HeldNote> && std::is_trivially_copyable_v<VoiceState> &&
              std::is_trivially_copyable_v<SoundState>);

// Everything that moves while a sequence plays: what a savestate keeps.
struct State {
    std::array<HeldNote, kHeldNotes> held{};
    std::array<VoiceState, kVoices> voices{};
    std::array<SoundState, kSounds> sounds{};
    std::array<uint32_t, kVoices> foreign{};
    uint32_t seed = 0xBC614E;           // the driver's own at its start
    int32_t beat_us = 500000, tempo = 120, tempo_rate = 0x100;
    int32_t counter = 0;                // microseconds
    int32_t running = 1;
    uint32_t ticks = 0;                 // driver ticks since the start
    int32_t group_volume = 127, group_pan = 64, group_pitch = 0, group_driven = 0;
    Slide group_slide{127 * 0x10000, 0, 127 * 0x10000, 0};
    double driver_frac = 1;             // driver ticks into the current frame: the first is at once
    double tempo_scale = 1;
    uint64_t frames = 0;
};
static_assert(std::is_trivially_copyable_v<State>);

// One driver tick of an LFO's shape: its new value (the driver's 0x02048060-0x02048258).
int32_t lfo_shape(LfoState& o, uint32_t (*random)(uint32_t&), uint32_t& seed) {
    switch (o.shape) {
        case 0:  // square, 0 and the amplitude
            if (o.counter == 0) {
                o.counter = o.period;
                o.value = o.value != 0 ? 0 : o.amplitude;
            }
            break;
        case 1:  // square, plus and minus the amplitude
            if (o.counter == 0) {
                o.counter = o.period;
                o.value = (o.flags & 2) ? -o.amplitude : o.amplitude;
                o.flags ^= 2;
            }
            break;
        case 2:  // triangle from 0 to the amplitude and back, a period each way
            if (o.counter == 0) {
                o.counter = o.period;
                if (o.flags & 1) o.step = -o.step;
                o.flags |= 1;
            }
            o.value += o.step;
            break;
        case 3:  // triangle around 0: half a period up first, then a period each way
            if (o.counter == 0) {
                o.counter = o.period;
                if (o.flags & 1) o.step = -o.step;
                else o.counter = std::max<uint16_t>(1, uint16_t(o.period >> 1));
                o.flags |= 1;
            }
            o.value += o.step;
            break;
        case 4:  // saw up from 0
            if (o.counter != 0) o.value += o.step;
            else o.counter = o.period, o.value = 0;
            break;
        case 5:  // saw down from the amplitude
            if (o.counter != 0) o.value -= o.step;
            else o.counter = o.period, o.value = o.amplitude;
            break;
        case 6:  // random, 0 to the amplitude
            if (o.counter == 0) {
                o.counter = o.period;
                o.value = int32_t(random(seed)) * (o.amplitude >> 16);
            }
            break;
        case 7:  // random around 0
            if (o.counter == 0) {
                o.counter = o.period;
                o.value = int32_t(random(seed)) * (o.amplitude >> 15) - (o.amplitude >> 1);
            }
            break;
        default: return 0;
    }
    o.counter--;
    return o.value;
}

// The driver's random numbers (0x020410ac), 15 bits.
uint32_t driver_random(uint32_t& seed) {
    seed ^= seed << 17;
    seed ^= uint32_t(int32_t(seed) >> 15);
    return seed & 0x7FFF;
}

// A channel timer for a pitch in 1/256 semitone (key 60 plays a sample at 32 728 Hz whatever its
// own rate): the driver's table of the rates of one octave, cut to whole numbers, shifted to the
// octave, and the timers' clock divided by it (0x02046df0).
int32_t driver_timer(int32_t pitch) {
    static const std::array<uint16_t, 12 * 256> rates = [] {
        std::array<uint16_t, 12 * 256> t{};
        for (size_t i = 0; i < t.size(); i++) t[i] = uint16_t(std::lround(16364.0 * std::exp2(double(i) / 3072.0)));
        return t;
    }();
    const uint32_t word = uint16_t(pitch);
    int key = int(word >> 8) & 127;
    if (key > 116) key = key > 120 ? key - 120 : 0;  // the driver's table of keys ends there
    const uint32_t rate = rates[size_t(key % 12) * 256 + (word & 255)];
    const int octave = key / 12;
    return kBusHalf / int32_t(octave <= 4 ? rate >> (4 - octave) : rate << (octave - 4));
}

}  // namespace

struct Player::Impl {
    std::shared_ptr<const Song> song;
    std::shared_ptr<const Bank> bank;
    PlayerOptions opt;
    std::vector<TrackState> tracks;
    std::vector<ChannelState> channels;
    State s;
    bool keep = false;
    std::vector<NoteEvent> notes;
    Reverb reverb;

    // --- voices ---------------------------------------------------------------------------

    static int32_t envelope_ticks(uint8_t param, uint8_t mult) {
        param &= 127;
        const int64_t ms = mult == 0 ? int64_t(kLongMs[param]) : int64_t(kShortMs[param]) * mult;
        return int32_t(ms * 1000 / kDriverTickUs);
    }

    static void slide_envelope(VoiceState& v, uint8_t target, uint8_t param) {  // 0x020479f8
        if (param == 127) {
            v.level_step = 0;
            v.left = kForever;
            return;
        }
        v.target = target;
        v.left = envelope_ticks(param, v.env[0]);
        v.level_step = v.left == 0 ? 0 : ((int32_t(target) << 23) - v.level) / v.left;
    }

    static void start_envelope(VoiceState& v) {  // 0x02047aac
        const uint8_t attack_level = v.env[1], attack = v.env[2], decay = v.env[3], sustain = v.env[4], hold = v.env[5],
                      decay2 = v.env[6];
        if (attack != 0) {
            v.level = int32_t(attack_level) << 23;
            v.stage = kAttack;
            slide_envelope(v, 127, attack);
        } else {
            v.level = 0x3F800000;
            if (hold != 0) v.stage = kHold, slide_envelope(v, 127, hold);
            else if (decay != 0) v.stage = kDecay, slide_envelope(v, sustain, decay);
            else v.stage = kDecay2, slide_envelope(v, 0, decay2);
        }
        v.active = 1;
    }

    static int step_envelope(VoiceState& v) {  // 0x02047bf4
        if (v.stage > kSilent) {
            if (v.left == 0) {
                v.level = int32_t(v.target) << 23;
                const uint8_t decay = v.env[3], sustain = v.env[4], hold = v.env[5], decay2 = v.env[6];
                uint8_t next = v.stage;
                if (next == kAttack) {
                    if (hold != 0) {
                        slide_envelope(v, 127, hold);
                        v.stage = kHold;
                        return v.level >> 23;
                    }
                    next = kHold;
                }
                if (next == kHold) {
                    if (decay != 0) {
                        slide_envelope(v, sustain, decay);
                        v.stage = kDecay;
                        return v.level >> 23;
                    }
                    v.level = int32_t(sustain) << 23;
                    next = kDecay;
                }
                if (next == kDecay) {
                    if (decay2 != 0) {
                        slide_envelope(v, 0, decay2);
                        v.stage = kDecay2;
                        return v.level >> 23;
                    }
                    next = kDecay2;
                }
                if (next == kDecay2) {
                    slide_envelope(v, 0, 0);
                    v.stage = kSilent;
                } else if (next == kRelease) {
                    v.stage = kOver;
                    v.level = 0;
                    v.left = 0;
                }
            } else {
                v.level = int32_t(std::clamp<int64_t>(int64_t(v.level) + v.level_step, 0, 0x3FFFFFFF));
                v.left--;
            }
        }
        return v.level >> 23;
    }

    static void reset_envelope(VoiceState& v) {
        v.stage = kIdle;
        v.level = v.left = 0;
        v.active = 0;
    }

    void fade_sound(int32_t index) {
        if (index < 0) return;
        SoundState& o = s.sounds[size_t(index)];
        if (!o.on || o.fading) return;
        o.fading = 1;
        glide(o, 0, 0, kCutMs);
    }

    void stop_channel(VoiceState& v) {
        fade_sound(v.sound);
        v.sound = -1;
    }

    // The voice loses its owner and its channel stops (0x02047540).
    void detach(VoiceState& v) {
        stop_channel(v);
        v.channel = -1;
        reset_envelope(v);
        v.word &= 0xFF;
        v.group = 0;
        v.flags = 0;
    }

    void release(VoiceState& v) {  // 0x020474fc
        if (channels[size_t(v.channel)].sustain) return;
        v.word &= 0xFF;
        if (v.stage != kIdle) {
            slide_envelope(v, 0, v.env[7]);
            v.stage = kRelease;
        }
        v.flags &= uint16_t(~kStart);
    }

    void release_key(int channel, uint8_t key) {
        for (VoiceState& v : s.voices) {
            if (v.channel == channel && v.key == key) release(v);
        }
    }

    void cut_channel_group(int channel) {  // 0x020466a8
        for (VoiceState& v : s.voices) {
            if (v.channel == channel) detach(v);
        }
    }

    uint32_t word_of(size_t i) const {
        const VoiceState& v = s.voices[i];
        return v.channel < 0 && v.word == 0 ? s.foreign[i] : v.word;
    }

    // A voice for a note of the key group `g` (0x02047234): with too many voices in the group its
    // least important one, else the first free voice or the least important one in its range.
    VoiceState* allocate(const KeyGroup& g, uint16_t group) {
        const int last = std::min<int>(g.high_voice, kVoices - 1);
        uint32_t limit = (uint32_t(g.priority) << 16) + 0x1FF;
        if (g.id != 0) {
            uint32_t least = limit;
            int count = 0, found = last;
            for (int i = g.low_voice; i <= last; i++) {
                const VoiceState& v = s.voices[size_t(i)];
                if (v.channel >= 0 && v.group == group) {
                    count++;
                    if (least > v.word) least = v.word, found = i;
                    if (count >= g.max_voices) break;
                }
            }
            if (count >= g.max_voices && found >= 0) {
                detach(s.voices[size_t(found)]);
                return &s.voices[size_t(found)];
            }
        }
        int found = -1;
        for (int i = g.low_voice; i <= last; i++) {
            const uint32_t word = word_of(size_t(i));
            if (limit > word) {
                found = i;
                if (word == 0) break;
                limit = word;
            }
        }
        if (found < 0) return nullptr;
        detach(s.voices[size_t(found)]);
        return &s.voices[size_t(found)];
    }

    // The LFOs of a new voice, from its channel's (0x02047d54).
    void start_lfos(VoiceState& v, const ChannelState& c) {
        v.lfo_count = 0;
        const int32_t modulation = c.modulation * 256 / 127;
        for (const Lfo& l : c.lfos) {
            if (l.mode == 0) continue;
            LfoState& o = v.lfos[v.lfo_count++];
            o = LfoState{};
            o.dest = l.dest;
            o.shape = l.shape;
            o.mode = l.mode;
            if (l.mode == 1) {
                o.delay = uint16_t(l.delay_ms * 1000 / kDriverTickUs);
                o.fade = uint16_t(l.fade_ms * 1000 / kDriverTickUs);
                o.level = o.fade ? 0 : kLfoFull;
                o.level_step = o.fade ? kLfoFull / o.fade : 0;
            } else {
                o.level = int32_t(uint32_t(modulation) << 16);
            }
            if (l.period_ms != 0) {
                o.period = uint16_t(std::max(1, l.period_ms * 1000 / kDriverTickUs));
                o.amplitude = int32_t(uint32_t(l.amplitude) << 10);
                o.step = o.amplitude / o.period;
            }
        }
    }

    // One driver tick of a voice's LFOs (0x02047f98): what they changed.
    uint16_t tick_lfos(VoiceState& v) {
        static constexpr uint16_t kChanges[4] = {0, kTimer, kVolume, kPan};
        uint16_t changes = 0;
        v.lfo_out.fill(0);
        for (uint8_t i = 0; i < v.lfo_count; i++) {
            LfoState& o = v.lfos[i];
            if (o.delay) {
                o.delay--;
                continue;
            }
            const int32_t value = lfo_shape(o, driver_random, s.seed) >> 8;
            if (o.fade) {
                if (--o.fade == 0) o.level = kLfoFull;
                else o.level += o.level_step;
            }
            const int32_t add = int32_t(uint32_t(value) * (uint32_t(o.level) >> 8)) >> 16;
            if (o.dest < 4) {
                v.lfo_out[o.dest] = int16_t(v.lfo_out[o.dest] + add);
                changes |= kChanges[o.dest];
            }
        }
        return changes;
    }

    // --- the channel groups' sums ------------------------------------------------------------

    void changed(int channel, uint16_t flag) {
        for (VoiceState& v : s.voices) {
            if (v.channel == channel) v.flags |= flag;
        }
    }
    void sum_pitch(int channel) {
        ChannelState& c = channels[size_t(channel)];
        c.pitch_sum = int16_t(c.detune + c.tune.now() + s.group_pitch);
        changed(channel, kTimer);
    }
    void sum_volume(int channel) {
        ChannelState& c = channels[size_t(channel)];
        c.volume_sum = c.volume.now() * c.expression * s.group_volume / 16129;
        changed(channel, kVolume);
    }
    void sum_pan(int channel) {
        ChannelState& c = channels[size_t(channel)];
        c.pan_sum = c.pan.now() + s.group_pan - 64;
        changed(channel, kPan);
    }
    void sum_all() {
        for (size_t i = 0; i < channels.size(); i++) sum_pitch(int(i)), sum_volume(int(i)), sum_pan(int(i));
    }

    void set_program(ChannelState& c, int id) {  // 0x020467e0
        const bool there = c.bank == bank->id();
        const Program* p = there ? bank->program(uint16_t(id)) : nullptr;
        c.program = p ? id : -1;
        c.number = uint16_t(there ? id : 0);
        if (p) {
            c.bend_range = 0;
            c.lfos = p->lfos;
        }
        c.envelope_set = 0;
        c.envelope.fill(kNoOverride);
    }
    void set_bank(ChannelState& c, int id) {
        c.bank = uint16_t(id);
        c.program = -1;
        if (c.bank == bank->id()) set_program(c, c.number);
    }

    // --- notes --------------------------------------------------------------------------------

    void key_on(int channel, uint8_t track, uint8_t key, uint8_t velocity) {  // 0x02046afc
        const ChannelState& c = channels[size_t(channel)];
        int32_t detune = 0;
        if (c.random_detune) {
            const int32_t range = int16_t(c.random_detune);
            detune = int16_t(range - int32_t(driver_random(s.seed)) * range * 2 / 32768);
        }
        NoteEvent heard;
        heard.frame = s.frames;
        heard.track = track;
        heard.key = key;
        heard.velocity = velocity;
        heard.program = uint16_t(std::max(c.program, 0));
        bool played = false;
        const Program* prog = c.program >= 0 ? bank->program(uint16_t(c.program)) : nullptr;
        if (prog) {
            for (const Split& sp : prog->splits) {
                if (key < sp.low_key || key > sp.high_key || velocity < sp.low_vel || velocity > sp.high_vel) continue;
                const Sample* smp = bank->sample(sp.sample);
                if (!smp || smp->pcm.empty()) continue;
                // a group's limit counts the voices of this channel only
                const uint16_t group = uint16_t(sp.key_group | channel << 8);
                VoiceState* found = allocate(bank->key_group(sp.key_group), group);
                if (!found) continue;
                VoiceState& v = *found;
                const uint32_t word = v.word;
                v = VoiceState{};
                v.channel = channel;
                v.group = group;
                v.key = key;
                v.sample = sp.sample;
                v.tune = detune + sp.fine_tune + (sp.coarse_tune + sp.transpose) * 256;
                v.pitch = int16_t(v.tune + key * 256);
                v.split_pan = sp.pan;
                v.base_volume = uint8_t(int32_t(velocity) * prog->volume * sp.volume / 16129);
                v.bend_range = c.bend_range ? uint8_t(c.bend_range) : sp.bend_range;
                v.bend = bend_of(c, v);
                if (opt.lfos) start_lfos(v, c);
                const Envelope& e = sp.env;
                v.env = {e.mult, e.attack_level, e.attack, e.decay, e.sustain, e.hold, e.decay2, e.release};
                if (c.envelope_set) {
                    for (size_t i = 0; i < v.env.size(); i++) {
                        if (c.envelope[i] <= 127) v.env[i] = c.envelope[i];
                    }
                }
                v.flags = kStart | kTimer | kVolume | kPan;
                v.word = word | ((uint32_t(bank->key_group(sp.key_group).priority) << 16) + 0x1FF);
                start_envelope(v);
                if (keep) {
                    v.note = int32_t(notes.size());
                    heard.sample = sp.sample;
                    notes.push_back(heard);
                }
                played = true;
            }
        }
        if (keep && !played) notes.push_back(heard);
    }

    static int32_t bend_of(const ChannelState& c, const VoiceState& v) { return int16_t(c.bend * 256 * v.bend_range / 8192); }

    // Returns the key played (an event may ask for one at random).
    uint8_t note(int ti, uint8_t velocity, uint8_t key, uint32_t duration) {
        const TrackState& t = tracks[size_t(ti)];
        ChannelState& c = channels[t.channel];
        const uint8_t track = song->tracks()[size_t(ti)].id;
        if (c.tie) {  // the last note goes on at the new key (0x02046a30)
            for (HeldNote& h : s.held) {
                if (h.used && h.channel == t.channel && h.key == t.last_key) {
                    h.key = key, h.velocity = velocity, h.left = int32_t(duration);
                    break;
                }
            }
            for (VoiceState& v : s.voices) {
                if (v.channel != t.channel || v.key != t.last_key) continue;
                v.key = key;
                v.pitch = int16_t(v.tune + key * 256);
                v.flags |= kTimer;
            }
            return key;
        }
        for (HeldNote& h : s.held) {
            if (h.used && h.channel == t.channel && h.key == key) {
                release_key(t.channel, key);
                h.used = 0;
                break;
            }
        }
        c.tune.value = 0;
        if (c.random_high)  // a key at random (0x020468f0)
            key = uint8_t(c.random_low + int32_t(driver_random(s.seed)) * (c.random_high - c.random_low + 1) / 32768);
        for (HeldNote& h : s.held) {
            if (h.used) continue;
            h = {int32_t(duration), t.channel, key, velocity, 1};
            key_on(t.channel, track, key, velocity);
            break;
        }
        return key;
    }

    void tick_held_notes() {  // 0x02043c80
        for (HeldNote& h : s.held) {
            if (!h.used || --h.left > 0) continue;
            const ChannelState& c = channels[h.channel];
            h.left = 0;
            if (c.sustain || c.tie) continue;
            release_key(h.channel, h.key);
            h.used = 0;
        }
    }

    // --- events -------------------------------------------------------------------------------

    static uint32_t read_be(const std::vector<uint8_t>& ev, uint32_t& pos, int n) {
        uint32_t v = 0;
        for (int i = 0; i < n && pos < ev.size(); i++) v = v << 8 | ev[pos++];
        return v;
    }

    void set_tempo() { s.beat_us = 60000000 / std::max(1, s.tempo_rate * s.tempo >> 8); }

    // Runs one event of track `ti`; `silent`: a note changes the track's state but does not
    // sound (seek). Returns whether the event was a pause.
    bool step(int ti, bool silent) {
        TrackState& t = tracks[size_t(ti)];
        ChannelState& c = channels[t.channel];
        const int ch = t.channel;
        const std::vector<uint8_t>& ev = song->tracks()[size_t(ti)].events;
        if (t.pos >= ev.size()) {
            t.ended = 1;
            return false;
        }
        const uint8_t code = ev[t.pos++];
        if (code < 0x80) {
            if (t.pos >= ev.size()) {
                t.ended = 1;
                return false;
            }
            const uint8_t p = ev[t.pos++];
            t.octave = int8_t(t.octave + ((p >> 4) & 3) - 2);
            uint8_t key = uint8_t(t.octave * 12 + (p & 15));
            if (p >> 6) t.last_duration = read_be(ev, t.pos, p >> 6);
            if (!silent) key = note(ti, code, key, t.last_duration * t.gate / 127);
            t.last_key = key;
            c.tie = 0;
            return false;
        }
        if (code < 0x90) {
            t.wait = t.last_pause = kFixedPause[code - 0x80];
            return true;
        }
        const int len = kLengths[code - 0x90];
        if (len < 0 || t.pos + size_t(len) > ev.size()) {  // unknown: the driver stops the track
            t.ended = 1;
            return false;
        }
        const uint8_t* a = ev.data() + t.pos;
        t.pos += uint32_t(len);
        const auto le = [&](int i) { return uint16_t(a[i] | a[i + 1] << 8); };
        const auto be = [&](int i) { return uint16_t(a[i] << 8 | a[i + 1]); };
        const auto pause = [&](uint32_t ticks) {
            t.wait = t.last_pause = ticks;
            return true;
        };
        const auto envelope = [&](size_t i, uint8_t v) {
            c.envelope[i] = v;
            c.envelope_set = std::any_of(c.envelope.begin(), c.envelope.end(), [](uint8_t b) { return b <= 127; });
        };
        const auto lfo = [&](size_t i, uint8_t dest) {
            Lfo& l = c.lfos[i & 3];
            l.mode = 1, l.dest = dest, l.shape = a[4], l.amplitude = int16_t(le(0)), l.period_ms = le(2), l.delay_ms = l.fade_ms = 0;
        };
        const auto lfo_delay = [&](size_t i) { c.lfos[i & 3].delay_ms = le(0), c.lfos[i & 3].fade_ms = le(2); };
        const auto lfo_switch = [&](size_t i, uint8_t dest) {
            c.lfos[i & 3].mode = a[0] == 2 ? 1 : a[0];
            c.lfos[i & 3].dest = a[0] ? dest : 0;
        };
        switch (code) {
            case 0x90: return pause(t.last_pause);
            case 0x91: return pause(t.last_pause + uint32_t(int32_t(int8_t(a[0]))));
            case 0x92: return pause(a[0]);
            case 0x93: return pause(le(0));
            case 0x94: return pause(uint32_t(a[0] | a[1] << 8 | a[2] << 16));
            case 0x95: {  // until this channel's voices are silent, looking again every a[0] ticks
                bool heard = false;
                for (const VoiceState& v : s.voices) heard |= v.channel == ch && (v.word & 0xFF) != 0;
                if (!heard) break;
                t.pos -= 2;
                t.wait = a[0];
                return true;
            }
            case 0x98:
                if (t.loop_pos >= 0) {
                    t.pos = uint32_t(t.loop_pos);
                } else {
                    t.pos--;
                    t.ended = 1;
                    if (!silent) cut_channel_group(ch);
                }
                break;
            case 0x99: t.loop_pos = int32_t(t.pos); break;
            case 0x9C:
                if (t.depth < t.repeats.size()) t.repeats[t.depth++] = {t.pos, 0, a[0], t.octave, {}};
                break;
            case 0x9D:
                if (t.depth > 0) {
                    Repeat& r = t.repeats[size_t(t.depth - 1)];
                    if (--r.count == 0) {
                        t.depth--;
                    } else {
                        r.end = t.pos;
                        t.octave = r.octave;
                        t.pos = r.start;
                    }
                }
                break;
            case 0x9E:  // the last time through, on to the repeat's end
                if (t.depth > 0 && t.repeats[size_t(t.depth - 1)].count == 1) t.pos = t.repeats[size_t(--t.depth)].end;
                break;
            case 0xA0: t.octave = int8_t(a[0]); break;
            case 0xA1: t.octave = int8_t(t.octave + int8_t(a[0])); break;
            case 0xA4:
            case 0xA5:
                s.tempo = a[0];
                set_tempo();
                break;
            case 0xA8: set_bank(c, be(0)); break;
            case 0xA9: set_bank(c, (c.bank & 0xFF) | a[0] << 8); break;
            case 0xAA: set_bank(c, (c.bank & 0xFF00) | a[0]); break;
            case 0xAC: set_program(c, a[0]); break;
            case 0xAF: {  // the whole sequence's volume
                const int32_t ms = le(0);
                s.group_slide.to(a[2] * 0x10000, ms ? std::max(1, ms * 1000 / kDriverTickUs) : 0);
                break;
            }
            case 0xB0: c.envelope_set = 0, c.envelope.fill(kNoOverride); break;
            case 0xB1: envelope(1, a[0]); break;
            case 0xB2: envelope(2, a[0]); break;
            case 0xB3: envelope(5, a[0]); break;
            case 0xB4:
                if (a[0] != 0xFF) envelope(3, a[0]);
                if (a[1] != 0xFF) envelope(4, a[1]);
                break;
            case 0xB5: envelope(6, a[0]); break;
            case 0xB6: envelope(7, a[0]); break;
            case 0xBC: t.gate = a[0]; break;
            case 0xBE:
                c.modulation = int8_t(a[0]);
                for (VoiceState& v : s.voices) {
                    if (v.channel != ch) continue;
                    for (uint8_t i = 0; i < v.lfo_count; i++) {
                        if (v.lfos[i].mode == 3) v.lfos[i].level = int32_t(uint32_t(c.modulation * 256 / 127) << 16);
                    }
                }
                break;
            case 0xBF:
                c.sustain = a[0] >= 0x40;
                if (!c.sustain && !c.tie) {  // the pedal is up: the notes that are over end
                    for (HeldNote& h : s.held) {
                        if (!h.used || h.channel != ch || h.left > 0) continue;
                        release_key(ch, h.key);
                        h.used = 0;
                    }
                }
                break;
            case 0xC0: c.tie = 1; break;
            case 0xD0: c.detune = int8_t(a[0]) * 256, sum_pitch(ch); break;
            case 0xD1: c.detune = int16_t(c.detune + int8_t(a[0]) * 256), sum_pitch(ch); break;
            case 0xD2: c.detune = int16_t(c.detune + int8_t(a[0]) * 4), sum_pitch(ch); break;
            case 0xD3: c.detune = int16_t(c.detune + le(0)), sum_pitch(ch); break;
            case 0xD4:
                if (!c.tie) c.tune.value = 0;
                c.tune.to(int32_t(uint32_t(uint16_t(c.tune.now() + int8_t(a[2]) * 256)) << 16), le(0));
                sum_pitch(ch);
                break;
            case 0xD5: c.random_low = std::min(a[0], a[1]), c.random_high = std::max(a[0], a[1]); break;
            case 0xD6: c.random_detune = le(0); break;
            case 0xD7:
                c.bend = int16_t(be(0));
                for (VoiceState& v : s.voices) {
                    if (v.channel == ch) v.bend = bend_of(c, v), v.flags |= kTimer;
                }
                break;
            case 0xDB: c.bend_range = a[0]; break;
            case 0xDC: lfo(0, 1); break;
            case 0xDD: lfo_delay(0); break;
            case 0xDF: lfo_switch(0, 1); break;
            case 0xE0: c.volume.set(int8_t(a[0])), sum_volume(ch); break;
            case 0xE1: c.volume.set(std::clamp(c.volume.now() + int8_t(a[0]), 0, 127)), sum_volume(ch); break;
            case 0xE2: c.volume.to(int8_t(a[2]) * 0x10000, le(0)); break;
            case 0xE3: c.expression = a[0], sum_volume(ch); break;
            case 0xE4: lfo(1, 2); break;
            case 0xE5: lfo_delay(1); break;
            case 0xE7: lfo_switch(1, 2); break;
            case 0xE8: c.pan.set(std::min<int>(a[0], 127)), sum_pan(ch); break;
            case 0xE9: c.pan.set(std::clamp(c.pan.now() + int8_t(a[0]), 0, 127)), sum_pan(ch); break;
            case 0xEA: c.pan.to(int8_t(a[2]) * 0x10000, le(0)); break;
            case 0xEC: lfo(2, 3); break;
            case 0xED: lfo_delay(2); break;
            case 0xEF: lfo_switch(2, 3); break;
            case 0xF0: lfo(c.lfo_select, c.lfos[c.lfo_select & 3].dest); break;
            case 0xF1: lfo_delay(c.lfo_select); break;
            case 0xF3:
                c.lfo_select = a[0];
                c.lfos[a[0] & 3].mode = a[1] == 2 ? 1 : a[1];
                c.lfos[a[0] & 3].dest = a[2];
                break;
            default: break;  // signals to the game, and what the driver only skips
        }
        return false;
    }

    // Puts track `ti` at event offset `target` as if it had played up to there (from its start,
    // the first time it reaches it), its next pause starting now. False if it never gets there.
    bool seek(int ti, size_t target) {
        TrackState& t = tracks[size_t(ti)];
        const TrackState saved = t;
        const ChannelState channel = channels[t.channel];
        const int32_t tempo = s.tempo;
        t = TrackState{};
        t.channel = saved.channel;
        bool paused = false;
        const size_t limit = song->tracks()[size_t(ti)].events.size() * 2 + 16;
        for (size_t guard = 0; guard < limit && !t.ended; guard++) {
            if (t.pos == target) {
                t.wait = paused ? t.last_pause : 0;
                sum_pitch(t.channel), sum_volume(t.channel), sum_pan(t.channel);
                return true;
            }
            t.wait = 0;
            paused = step(ti, true);
        }
        t = saved;
        channels[t.channel] = channel;
        s.tempo = tempo;
        set_tempo();
        return false;
    }

    // --- the tick -------------------------------------------------------------------------------

    bool all_ended() const {
        return std::all_of(tracks.begin(), tracks.end(), [](const TrackState& t) { return t.ended != 0; });
    }

    void tick_sequence() {
        tick_held_notes();
        for (size_t i = 0; i < channels.size(); i++) {
            ChannelState& c = channels[i];
            if (c.tune.tick()) sum_pitch(int(i));
            if (c.volume.tick()) sum_volume(int(i));
            if (c.pan.tick()) sum_pan(int(i));
        }
        for (size_t i = 0; i < tracks.size(); i++) {
            TrackState& t = tracks[i];
            if (t.ended || t.held) continue;
            for (int guard = 0; !t.ended && t.wait == 0 && guard < 100000; guard++) step(int(i), false);
            t.wait--;
        }
    }

    void tick_driver() {
        if (s.running) {
            s.ticks++;
            if (!s.group_driven && s.group_slide.tick()) {
                s.group_volume = std::clamp(s.group_slide.now(), 0, 127);
                for (size_t i = 0; i < channels.size(); i++) sum_volume(int(i));
            }
            s.counter += (song->ticks_per_beat() >> 3 << 3) * kDriverTickUs;
            for (int guard = 0; s.counter > s.beat_us && guard < 256; guard++) {
                if (!all_ended()) tick_sequence();
                s.counter -= s.beat_us;
            }
        }
        for (VoiceState& v : s.voices) {
            const uint32_t level = uint32_t(step_envelope(v));
            if (v.active) {
                v.flags |= tick_lfos(v);
                if (v.stage == kOver) v.stage = kSilent, v.flags |= kStop;
                if ((v.word & 0xFF) != level) v.flags |= kVolume;
            }
            v.word = (v.word & ~0xFFu) | level;
        }
        for (VoiceState& v : s.voices) {
            if (v.channel >= 0 && v.flags) set_channel(v);
        }
        for (VoiceState& v : s.voices) {
            if (v.flags & kStart) {
                start_sound(v);
                v.word |= 0x1FF;
            } else if (v.flags & kStop) {
                stop_channel(v);
                v.word &= ~0xFF00u;
            } else if (v.flags && v.sound >= 0) {
                aim(s.sounds[size_t(v.sound)], v, kGlideMs);
            }
            v.flags = 0;
        }
        for (VoiceState& v : s.voices) {
            if (v.active && v.sound < 0) {
                reset_envelope(v);
                v.word &= 0xFFFF0000u;
            }
        }
    }

    // The timer, volume and panning of the voice's channel (0x02046db0).
    void set_channel(VoiceState& v) {
        const ChannelState& c = channels[size_t(v.channel)];
        if (v.flags & kTimer) v.timer = driver_timer(c.pitch_sum + v.pitch + v.bend + v.lfo_out[1]);
        if (v.flags & kVolume) {
            const int32_t base = std::clamp(v.base_volume + (v.lfo_out[2] >> 6), 0, 127);
            const int32_t level = int32_t(v.word & 0xFF) * c.volume_sum * base / 8032;
            v.volume = level * level / 512;
        }
        if (v.flags & kPan) v.pan = std::clamp(v.split_pan - 64 + c.pan_sum + (v.lfo_out[3] >> 6), 0, 127);
    }

    // --- the sounds -----------------------------------------------------------------------------

    void glide(SoundState& o, float l, float r, double ms) {
        o.to_left = l, o.to_right = r;
        o.glide = std::max(1, int(opt.rate * ms / 1000));
        o.step_left = (l - o.left) / float(o.glide);
        o.step_right = (r - o.right) / float(o.glide);
    }

    // The sound at its channel's timer, volume and panning, as the DS mixer takes them (127 counts
    // as 128), reached in `ms`.
    void aim(SoundState& o, const VoiceState& v, double ms) {
        const float volume = float(v.volume >= 127 ? 128 : v.volume) / 128.f;
        const float pan = float(v.pan >= 127 ? 128 : v.pan) / 128.f;
        o.step = double(kBusHalf) / std::max(v.timer, 1) / opt.rate;
        const float l = volume * (1.f - pan), r = volume * pan;
        if (ms <= 0) {
            o.left = o.to_left = l, o.right = o.to_right = r;
            o.glide = 0;
        } else if (l != o.to_left || r != o.to_right) {
            glide(o, l, r, ms);
        }
    }

    void start_sound(VoiceState& v) {
        stop_channel(v);
        size_t index = 0;
        while (index < s.sounds.size() && s.sounds[index].on) index++;
        if (index == s.sounds.size()) {  // all taken: a fading one
            for (index = 0; index + 1 < s.sounds.size() && !s.sounds[index].fading;) index++;
        }
        SoundState& o = s.sounds[index];
        o = SoundState{};
        o.on = 1;
        o.sample = v.sample;
        o.start = s.frames;
        // the hardware starts a channel a few samples late (arm7_sound.cpp, start_delay)
        const Sample* smp = bank->sample(uint16_t(v.sample));
        o.pos = smp && smp->adpcm ? -11 : -3;
        aim(o, v, 0);
        v.sound = int32_t(index);
        if (v.note >= 0 && size_t(v.note) < notes.size()) {
            NoteEvent& n = notes[size_t(v.note)];
            n.hz = double(kBusHalf) / std::max(v.timer, 1);
            n.volume = uint8_t(v.volume);
            n.pan = uint8_t(v.pan);
        }
        v.note = -1;
    }

    static float fetch(const Sample& smp, int64_t i) {
        const int64_t n = int64_t(smp.pcm.size());
        if (i < 0) return 0;
        if (i >= n) {
            if (!smp.loops) return 0;
            i = int64_t(smp.loop_start) + (i - n) % (n - int64_t(smp.loop_start));
        }
        return smp.pcm[size_t(i)] * (1.f / 32768.f);
    }

    float sample_at(const Sample& smp, double pos) const {
        const double whole = std::floor(pos);
        const int64_t i = int64_t(whole);
        const double frac = pos - whole;
        switch (opt.interpolation) {
            case Interpolation::kNearest: return fetch(smp, i);
            case Interpolation::kLinear: {
                const float a = fetch(smp, i), b = fetch(smp, i + 1);
                return a + float(frac) * (b - a);
            }
            case Interpolation::kSinc: break;
        }
        const float* w = sinc_table().w[int(frac * kPhases + 0.5)];
        float acc = 0;
        const int64_t first = i - (kTaps / 2 - 1);
        if (first >= 0 && first + kTaps <= int64_t(smp.pcm.size())) {
            const int16_t* p = smp.pcm.data() + first;
            for (int k = 0; k < kTaps; k++) acc += w[k] * p[k];
            return acc * (1.f / 32768.f);
        }
        for (int k = 0; k < kTaps; k++) acc += w[k] * fetch(smp, first + k);
        return acc;
    }

    // The sound ended by itself: its channel is not busy any more.
    void free_channel(size_t index) {
        for (VoiceState& v : s.voices) {
            if (v.sound == int32_t(index)) v.sound = -1;
        }
    }

    void render(float* out, size_t count) {
        std::fill(out, out + count * 2, 0.f);
        const double tick_step = kDriverHz * s.tempo_scale / opt.rate;
        size_t done = 0;
        while (done < count) {
            if (s.driver_frac >= 1) {
                s.driver_frac -= 1;
                tick_driver();
                if (opt.on_tick) opt.on_tick();
            }
            // up to the next driver tick
            size_t n = 0;
            while (done + n < count && s.driver_frac < 1) s.driver_frac += tick_step, n++;
            for (size_t i = 0; i < s.sounds.size(); i++) {
                if (s.sounds[i].on) mix_sound(i, out + done * 2, n);
            }
            done += n;
            s.frames += n;
        }
        if (opt.reverb > 0) {
            for (size_t f = 0; f < count; f++) reverb.process(out[f * 2], out[f * 2 + 1], opt.reverb);
        }
    }

    void mix_sound(size_t index, float* out, size_t count) {
        SoundState& o = s.sounds[index];
        const Sample* smp = bank->sample(uint16_t(o.sample));
        if (!smp || smp->pcm.empty()) {
            o.on = 0;
            free_channel(index);
            return;
        }
        const double size = double(smp->pcm.size()), loop = size - smp->loop_start;
        for (size_t f = 0; f < count; f++) {
            const float x = sample_at(*smp, o.pos);
            out[f * 2] += x * o.left;
            out[f * 2 + 1] += x * o.right;
            o.pos += o.step;
            if (o.glide > 0) {
                if (--o.glide == 0) o.left = o.to_left, o.right = o.to_right;
                else o.left += o.step_left, o.right += o.step_right;
                if (o.glide == 0 && o.fading) {
                    o.on = 0;
                    return;
                }
            }
            if (o.pos >= size) {
                if (smp->loops) {
                    // stay a whole loop past the end once: the filter's taps before the loop point
                    // are then the loop's own
                    if (o.pos >= size + loop) o.pos -= loop * std::floor((o.pos - size) / loop);
                } else {
                    if (!o.fading) free_channel(index);
                    if (o.pos >= size + kTaps) {
                        o.on = 0;
                        return;
                    }
                }
            }
        }
    }

    bool any_sound() const {
        return std::any_of(s.sounds.begin(), s.sounds.end(), [](const SoundState& o) { return o.on != 0; });
    }

    // Whether the indices of the state fit the song and the bank.
    bool valid() const {
        for (size_t i = 0; i < tracks.size(); i++) {
            const TrackState& t = tracks[i];
            const size_t size = song->tracks()[i].events.size();
            if (t.pos > size || t.loop_pos > int64_t(size) || t.channel >= channels.size() || t.depth > t.repeats.size()) return false;
            for (const Repeat& r : t.repeats) {
                if (r.start > size || r.end > size) return false;
            }
        }
        for (const ChannelState& c : channels) {
            if (c.program >= 0 && !bank->program(uint16_t(c.program))) return false;
        }
        for (const HeldNote& h : s.held) {
            if (h.used && h.channel >= channels.size()) return false;
        }
        for (const VoiceState& v : s.voices) {
            if (v.channel >= int32_t(channels.size()) || v.sound >= int32_t(s.sounds.size()) || v.lfo_count > v.lfos.size()) return false;
        }
        for (const SoundState& o : s.sounds) {
            if (o.on && !bank->sample(uint16_t(o.sample))) return false;
        }
        return s.beat_us > 0 && s.tempo_scale > 0 && s.driver_frac >= 0 && s.driver_frac < 16;
    }
};

Player::Player(std::shared_ptr<const Song> song, std::shared_ptr<const Bank> bank, PlayerOptions options)
    : impl_(std::make_unique<Impl>()) {
    Impl& m = *impl_;
    m.song = std::move(song);
    m.bank = std::move(bank);
    m.opt = std::move(options);
    if (m.opt.rate <= 0) m.opt.rate = 48000;
    if (m.opt.tempo_scale > 0) m.s.tempo_scale = m.opt.tempo_scale;
    size_t channels = 0;
    for (const Track& t : m.song->tracks()) {
        TrackState state;
        state.channel = t.channel;
        m.tracks.push_back(state);
        channels = std::max<size_t>(channels, size_t(t.channel) + 1);
    }
    m.channels.resize(channels);
    for (ChannelState& c : m.channels) {
        c.volume.set(100);
        c.pan.set(64);
        m.set_bank(c, 0);
    }
    m.sum_all();
    m.reverb.configure(m.opt.rate);
    m.keep = m.opt.keep_notes;
}

Player::~Player() = default;

void Player::render(float* out, size_t frames) { impl_->render(out, frames); }

size_t Player::track_count() const { return impl_->tracks.size(); }
size_t Player::track_position(size_t i) const { return i < impl_->tracks.size() ? impl_->tracks[i].pos : 0; }
bool Player::seek_track(size_t i, size_t pos) {
    if (i >= impl_->tracks.size() || !impl_->seek(int(i), pos)) return false;
    return true;
}
bool Player::seek_track(size_t i, size_t pos, uint32_t wait) {
    if (!seek_track(i, pos)) return false;
    impl_->tracks[i].wait = wait;
    return true;
}
const Song& Player::song() const { return *impl_->song; }
const Bank* Player::bank() const { return impl_->bank.get(); }
void Player::set_tempo_scale(double scale) { impl_->s.tempo_scale = scale > 0 ? scale : 1.0; }
void Player::set_lfos(bool on) { impl_->opt.lfos = on; }

void Player::set_mix(int volume, int pan, int pitch) {
    State& s = impl_->s;
    volume = std::clamp(volume, 0, 127), pan = std::clamp(pan, 0, 127), pitch = std::clamp(pitch, -0x8000, 0x7FFF);
    s.group_driven = 1;
    if (volume == s.group_volume && pan == s.group_pan && pitch == s.group_pitch) return;
    s.group_volume = volume, s.group_pan = pan, s.group_pitch = pitch;
    impl_->sum_all();
}

void Player::set_random_state(uint32_t state) { impl_->s.seed = state; }

void Player::set_tempo_rate(int rate) {
    rate = std::clamp(rate, 1, 0x7FFF);
    if (rate == impl_->s.tempo_rate) return;
    impl_->s.tempo_rate = rate;
    impl_->set_tempo();
}

void Player::set_driver_counter(int32_t us, uint32_t ticks) {
    impl_->s.counter = us;
    impl_->s.ticks = ticks;
}
uint32_t Player::driver_ticks() const { return impl_->s.ticks; }

void Player::set_foreign_voices(const std::array<uint32_t, 16>& words) { impl_->s.foreign = words; }

void Player::set_running(bool on) {
    Impl& m = *impl_;
    if (on == (m.s.running != 0)) return;
    m.s.running = on;
    if (!on) {
        for (VoiceState& v : m.s.voices) m.detach(v);
        return;
    }
    for (const HeldNote& h : m.s.held) {  // the notes held go on (0x0204611c)
        if (h.used) m.key_on(h.channel, h.channel, h.key, h.velocity);
    }
}
bool Player::resume(uint32_t ticks) {
    Impl& m = *impl_;
    if (m.s.ticks + 1 != ticks) {
        for (HeldNote& h : m.s.held) h.used = 0;
        m.s.running = 1;
        return false;
    }
    set_running(true);
    m.tick_driver();
    m.s.driver_frac = 0;
    return true;
}
bool Player::running() const { return impl_->s.running != 0; }

void Player::stop() {
    Impl& m = *impl_;
    for (VoiceState& v : m.s.voices) m.detach(v);
    for (TrackState& t : m.tracks) t.ended = 1;
    for (HeldNote& h : m.s.held) h.used = 0;
}

bool Player::cut_sound(uint32_t data_offset, uint64_t start, uint64_t tolerance) {
    Impl& m = *impl_;
    for (VoiceState& v : m.s.voices) {
        if (v.sound < 0 || v.sample < 0) continue;
        const Sample* smp = m.bank->sample(uint16_t(v.sample));
        if (!smp || smp->offset != data_offset) continue;
        const uint64_t at = m.s.sounds[size_t(v.sound)].start;
        if ((at > start ? at - start : start - at) > tolerance) continue;
        m.detach(v);
        v.word = 0;
        return true;
    }
    return false;
}

std::vector<uint16_t> Player::held_samples() const {
    std::vector<uint16_t> out;
    for (const VoiceState& v : impl_->s.voices) {
        if (v.sound >= 0 && v.stage != kRelease && v.sample >= 0) out.push_back(uint16_t(v.sample));
    }
    return out;
}

std::array<ChannelView, 16> Player::channel_views() const {
    std::array<ChannelView, 16> out{};
    for (size_t i = 0; i < out.size(); i++) {
        const VoiceState& v = impl_->s.voices[i];
        if (v.sound < 0) continue;
        out[i] = {true, uint16_t(v.sample), v.timer, uint8_t(v.volume), uint8_t(v.pan), impl_->s.sounds[size_t(v.sound)].start};
    }
    return out;
}

bool Player::sounding() const { return impl_->any_sound(); }

void Player::skip_to_first_note() {
    Impl& m = *impl_;
    for (int guard = 0; guard < 1 << 18 && !m.any_sound() && !m.all_ended(); guard++) m.tick_driver();
    if (m.s.driver_frac >= 1) m.s.driver_frac = 0;
}

bool Player::finished() const { return impl_->all_ended() && !impl_->any_sound(); }

uint64_t Player::frames_rendered() const { return impl_->s.frames; }
const std::vector<NoteEvent>& Player::notes() const { return impl_->notes; }
void Player::keep_notes(bool keep) { impl_->keep = keep; }
void Player::set_reverb(float wet) { impl_->opt.reverb = std::clamp(wet, 0.f, 1.f); }
void Player::set_interpolation(Interpolation mode) { impl_->opt.interpolation = mode; }

// --- the player's state (savestates) --------------------------------------------------

namespace {

constexpr uint32_t kStateMagic = 0x534D4E33;  // "3NMS": bump with any change of the structures above

template <class T>
void put(std::vector<uint8_t>& out, const T* v, size_t count) {
    const auto* b = reinterpret_cast<const uint8_t*>(v);
    out.insert(out.end(), b, b + sizeof(T) * count);
}
template <class T>
bool take(const uint8_t*& p, size_t& left, T* v, size_t count) {
    const size_t n = sizeof(T) * count;
    if (left < n) return false;
    if (n) std::memcpy(static_cast<void*>(v), p, n);
    p += n;
    left -= n;
    return true;
}

}  // namespace

std::vector<uint8_t> Player::save_state() const {
    const Impl& m = *impl_;
    std::vector<uint8_t> out;
    const uint32_t head[3] = {kStateMagic, uint32_t(m.tracks.size()), uint32_t(m.channels.size())};
    put(out, head, 3);
    put(out, m.tracks.data(), m.tracks.size());
    put(out, m.channels.data(), m.channels.size());
    const auto state = std::make_unique<State>(m.s);
    for (VoiceState& v : state->voices) v.note = -1;  // the kept notes are not saved
    put(out, state.get(), 1);
    return out;
}

bool Player::load_state(const uint8_t* data, size_t size) {
    Impl& m = *impl_;
    uint32_t head[3] = {};
    if (!data || !take(data, size, head, 3)) return false;
    if (head[0] != kStateMagic || head[1] != m.tracks.size() || head[2] != m.channels.size()) return false;
    const std::vector<TrackState> tracks = m.tracks;
    const std::vector<ChannelState> channels = m.channels;
    const auto state = std::make_unique<State>(m.s);
    if (take(data, size, m.tracks.data(), m.tracks.size()) && take(data, size, m.channels.data(), m.channels.size()) &&
        take(data, size, &m.s, 1) && size == 0 && m.valid())
        return true;
    m.tracks = tracks;
    m.channels = channels;
    m.s = *state;
    return false;
}

std::vector<PackEntry> scan_pack(const uint8_t* data, size_t size) {
    std::vector<PackEntry> out;
    for (size_t p = 0; p + 0x40 <= size; p += 4) {
        if (std::memcmp(data + p, "smdl", 4) != 0 && std::memcmp(data + p, "swdl", 4) != 0) continue;
        if (le32(data + p + 4) != 0 || le16(data + p + 0x0C) != kVersion) continue;
        const uint32_t len = le32(data + p + 8);
        if (len < 0x40 || p + len > size) continue;
        out.push_back({file_name(data + p + 0x20), uint32_t(p), len});
        p += (len & ~3u) - 4;
    }
    return out;
}

}  // namespace ntr::dse
