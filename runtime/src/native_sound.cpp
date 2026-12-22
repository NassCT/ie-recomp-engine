// Native music and sound effects: the DSE sequence ("smdl", "sedl") and wave bank ("swdl")
// formats, and a player for them. See native_sound.h.
//
// Layouts (format version 0x415, the one both games use; all little-endian unless noted):
//   file header (both): "smdl"/"swdl" at +0, file size at +8, version at +0x0C, name at +0x20.
//   swdl: wave slots (u16) at +0x46, program slots (u16) at +0x48, chunks from +0x50, each a
//     16-byte header (label, its data size at +0x0C) and its data, padded to 16 bytes: "wavi" (u16 offsets of the
//     0x40-byte sample entries), "prgi" (u16 offsets of the programs), "kgrp", "pcmd" (sample
//     data), "eod ".
//   sample entry: id +2, root key +6, format +0x12 (0x000 PCM8, 0x100 PCM16, 0x200 IMA-ADPCM, 0x300 PSG),
//     loops +0x15, rate +0x20, offset in "pcmd" +0x24, loop start and loop length in 32-bit
//     words +0x28 / +0x2C (an ADPCM sample's header word counts in the loop start).
//   program: id +0, split count +2, volume +4, pan +5, LFO count +0x0B (always 4); then the
//     LFOs (16 bytes each: mode +1, destination +2, shape +3, amplitude +4 (s32), period +8,
//     delay +0x0A and fade-in +0x0C in milliseconds; see Lfo), 16 bytes of padding and the
//     0x30-byte key splits: bend range +2, keys
//     +4/+5, velocities +8/+9, sample id +0x12, fine tune +0x14 (1/256 semitone), coarse tune
//     +0x15, root key +0x16, transpose +0x17, volume +0x18, pan +0x19, envelope from +0x20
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
    e.on = on[0] != 0;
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
        {0xDD, 4}, {0xDE, 1}, {0xE0, 1}, {0xE1, 1}, {0xE2, 3}, {0xE3, 1}, {0xE4, 5}, {0xE5, 4}, {0xE6, 1},
        {0xE8, 1}, {0xE9, 1}, {0xEA, 3}, {0xEC, 5}, {0xED, 4}, {0xEE, 1}, {0xF0, 5}, {0xF1, 4}, {0xF2, 2},
        {0xF3, 3}, {0xF6, 1}, {0xF8, 2}};
    for (const auto& k : known) t[size_t(k[0] - 0x90)] = int8_t(k[1]);
    return t;
}
constexpr std::array<int8_t, 0x70> kLengths = make_lengths();

// --- interpolation ----------------------------------------------------------------------

constexpr int kTaps = 8;        // windowed sinc: 4 samples on each side
constexpr int kPhases = 256;

struct SincTable {
    float w[kPhases + 1][kTaps];
    SincTable() {
        const double pi = 3.14159265358979323846;
        for (int p = 0; p <= kPhases; p++) {
            const double frac = double(p) / kPhases;
            double sum = 0;
            for (int k = 0; k < kTaps; k++) {
                const double x = double(k - (kTaps / 2 - 1)) - frac;  // taps at -3..+4
                const double sinc = x == 0 ? 1.0 : std::sin(pi * x) / (pi * x);
                const double a = kTaps / 2.0;
                const double win = std::fabs(x) >= a ? 0.0 : (x == 0 ? 1.0 : std::sin(pi * x / a) / (pi * x / a));
                w[p][k] = float(sinc * win);
                sum += sinc * win;
            }
            for (int k = 0; k < kTaps; k++) w[p][k] = float(w[p][k] / sum);  // unity gain at DC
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

// A volume byte (0-127) as an amplitude factor. Measured against the driver (the channel volume
// it sets at each key-on, tools/tests/compare_native_sound.py): each byte counts as its square,
// over 128 (velocity, track volume, expression, split and program volumes, envelope level).
float level(int v) {
    const float x = float(std::clamp(v, 0, 127)) / 128.f;
    return x * x;
}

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
        else if (!std::memcmp(d + p, "eod ", 4)) break;
        p = (p + 16 + len + 15) & ~size_t(15);  // chunks start on 16 bytes
    }
    if (!wavi || wave_slots * 2 > wavi_size) return fail(error, "no wave table");
    for (uint32_t i = 0; i < wave_slots; i++) {
        const uint32_t off = le16(wavi + i * 2);
        if (off == 0) continue;
        if (off + 0x40 > wavi_size) return fail(error, "wave entry past its chunk");
        const uint8_t* e = wavi + off;
        Sample s;
        s.id = le16(e + 2);
        s.root_key = e[6];
        s.fine_tune = e[4];
        s.coarse_tune = int8_t(e[5]);
        const uint16_t format = le16(e + 0x12);
        s.loops = e[0x15] != 0;
        s.rate = le32(e + 0x20);
        const uint32_t pos = le32(e + 0x24), loop_words = le32(e + 0x28), len_words = le32(e + 0x2C);
        const uint64_t bytes = uint64_t(loop_words + len_words) * 4;
        if (pcmd) s.offset = uint32_t(pcmd - d) + pos;
        if (pcmd && pos + bytes <= pcmd_size && s.rate != 0) {
            const uint8_t* src = pcmd + pos;
            if (format == 0x200) {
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
            prog.id = le16(h);
            const uint32_t splits = le16(h + 2);
            prog.volume = h[4];
            prog.pan = h[5];
            // The driver copies the first 4 entries to the track at each program change and
            // sets up those switched on (mode != 0) at each key-on (IE2 0x020467e0, 0x02047d54).
            for (size_t k = 0; k < std::min<size_t>(h[0x0B], 4); k++) {
                if (off + 0x20 + (k + 1) * 0x10 > prgi_size) break;
                const uint8_t* e = h + 0x10 + k * 0x10;
                if (e[1] == 0) continue;
                Lfo lfo;
                lfo.mode = e[1];
                lfo.dest = e[2];
                lfo.shape = e[3];
                lfo.amplitude = int32_t(le32(e + 4));
                lfo.period_ms = le16(e + 8);
                lfo.delay_ms = le16(e + 0x0A);
                lfo.fade_ms = le16(e + 0x0C);
                prog.lfos.push_back(lfo);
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
                s.root_key = sp[0x16];
                s.transpose = int8_t(sp[0x17]);
                s.volume = sp[0x18];
                s.pan = sp[0x19];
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

namespace {

struct TrackState {
    const Track* track = nullptr;
    size_t pos = 0;
    bool ended = false;
    int64_t loop_pos = -1;
    double wait = 0;          // ticks until the next event
    int octave = 4;
    uint32_t last_duration = 0, last_pause = 0;
    uint16_t program = 0;
    int volume = 127, expression = 127, pan = 64;
    int bend = 0;             // -8192..8191
    int bend_range = -1;      // semitones; -1: the split's
    bool wait_release = false; // event 0x95: waits for its notes to be released or to end
};

enum class Stage { kAttack, kHold, kDecay, kSustain, kRelease, kDone };

// The driver's tick (a 100 Hz timer; tempo_scale has its true rate) and its period in
// microseconds, by which it divides the LFOs' and envelopes' milliseconds.
constexpr double kDriverHz = 100.0;
constexpr int32_t kDriverTickUs = 10000;
constexpr int32_t kLfoFull = 0x1000000;  // an LFO's fade-in level at its end

// One LFO of a voice, as the driver keeps it (IE2 0x02047d54 sets it up at the key-on). Its
// value is the amplitude in 1/1024 units; each tick adds (value >> 8) times the fade-in level
// to its destination: 1/256 semitone (pitch), 1/64 volume or pan step.
struct LfoState {
    uint8_t dest = 0, shape = 0, flags = 0, unused = 0;  // no padding: saved as bytes
    uint16_t period = 0, counter = 0;  // in driver ticks
    int32_t value = 0, amplitude = 0, step = 0;
    uint16_t delay = 0, fade = 0;
    int32_t level = 0, level_step = 0;
};

// The driver's random numbers (its 0x020410ac) are not known; only the random shapes 6 and 7
// use them, and none of the games' music does. A 16-bit generator in their place.
uint32_t lfo_random(uint32_t& seed) {
    seed = seed * 1103515245u + 12345u;
    return (seed >> 16) & 0xFFFF;
}

// One driver tick of an LFO's shape: its new value (the driver's 0x02048060-0x02048258).
int32_t lfo_shape(LfoState& o, uint32_t& seed) {
    switch (o.shape) {
        case 0:  // square, 0 and the amplitude
            if (o.counter == 0) {
                o.counter = o.period;
                o.value = o.value != 0 ? 0 : o.amplitude;
            }
            o.counter--;
            return o.value;
        case 1:  // square, plus and minus the amplitude
            if (o.counter == 0) {
                o.counter = o.period;
                o.value = (o.flags & 2) ? -o.amplitude : o.amplitude;
                o.flags ^= 2;
            }
            o.counter--;
            return o.value;
        case 2:  // triangle from 0 to the amplitude and back, a period each way
            if (o.counter == 0) {
                o.counter = o.period;
                if (o.flags & 1) o.step = -o.step;
                o.flags |= 1;
            }
            o.counter--;
            o.value += o.step;
            return o.value;
        case 3: {  // triangle around 0: half a period up first, then a period each way
            uint16_t c = o.counter;
            if (c == 0) {
                c = o.period;
                if (o.flags & 1) o.step = -o.step;
                else c = std::max<uint16_t>(1, uint16_t(o.period >> 1));
                o.flags |= 1;
            }
            o.counter = uint16_t(c - 1);
            o.value += o.step;
            return o.value;
        }
        case 4:  // saw up from 0
            if (o.counter != 0) o.value += o.step;
            else o.counter = o.period, o.value = 0;
            o.counter--;
            return o.value;
        case 5:  // saw down from the amplitude
            if (o.counter != 0) o.value -= o.step;
            else o.counter = o.period, o.value = o.amplitude;
            o.counter--;
            return o.value;
        case 6:  // random, 0 to the amplitude
            if (o.counter == 0) {
                o.counter = o.period;
                o.value = int32_t(lfo_random(seed)) * (o.amplitude >> 16);
            }
            o.counter--;
            return o.value;
        case 7:  // random around 0
            if (o.counter == 0) {
                o.counter = o.period;
                o.value = int32_t(lfo_random(seed)) * (o.amplitude >> 15) - (o.amplitude >> 1);
            }
            o.counter--;
            return o.value;
        default: return 0;
    }
}

struct VoiceState {
    bool on = false;
    int track = 0;
    const Sample* sample = nullptr;
    const Split* split = nullptr;
    const Program* program = nullptr;
    uint8_t key = 0, velocity = 0;
    double pos = 0, base_step = 0;
    double hold_ticks = 0;     // ticks until the note is released
    bool released = false;
    Stage stage = Stage::kAttack;
    double env = 0;            // 0..127
    double env_delta = 0, env_target = 0;
    double stage_frames = 0;   // frames left in the current slide or hold
    uint64_t age = 0;
    int64_t note = -1;         // its entry in the kept notes (keep_notes)
    uint64_t frames = 0;       // played so far
    // The driver's volume byte for the voice: velocity, program and split volumes together
    // (IE2 0x02046ca0); a volume LFO moves it.
    int combined = 127;
    uint8_t lfo_count = 0;
    std::array<LfoState, 4> lfos{};
    int16_t lfo_out[4] = {};   // by destination: 1 pitch, 2 volume, 3 pan (as the driver's halfwords)
};

}  // namespace

struct Player::Impl {
    std::shared_ptr<const Song> song;
    std::shared_ptr<const Bank> bank;
    PlayerOptions opt;
    std::vector<TrackState> tracks;
    std::vector<VoiceState> voices;
    double tempo = 120;         // beats per minute
    double tick_frac = 0;       // ticks into the current frame
    uint64_t frames = 0;
    uint64_t next_age = 0;
    bool keep = false;
    std::vector<NoteEvent> notes;
    uint64_t trace_step = 480;  // a level every 10 ms in the kept notes
    Reverb reverb;
    bool all_ended = false;
    double driver_frac = 0;     // driver ticks into the current frame (the LFOs)
    uint32_t seed = 1;          // the random LFO shapes
    // set_mix: a sound effect's volume and panning; `gain` moves towards level(mix_volume)
    int mix_volume = 127, mix_pan = 64, mix_pitch = 0;
    float gain = 1.f;
    double seq_acc = 0;         // driver_ticks: the driver's counter, in microseconds

    double frames_for_ms(double ms) const { return ms * opt.rate / 1000.0; }

    // Starts the slide of the envelope towards `target` over `param` (the driver's tables).
    void slide(VoiceState& v, double target, uint8_t param, Stage stage) {
        v.stage = stage;
        v.env_target = target;
        const Envelope& e = v.split->env;
        if (param >= 127) {  // forever
            v.env_delta = 0;
            v.stage_frames = 1e18;
            return;
        }
        const double n = frames_for_ms(envelope_ms(param, e.mult));
        if (n < 1) {
            v.env = target;
            v.env_delta = 0;
            v.stage_frames = 0;
            return;
        }
        v.env_delta = (target - v.env) / n;
        v.stage_frames = n;
    }

    void next_stage(VoiceState& v) {
        const Envelope& e = v.split->env;
        switch (v.stage) {
            case Stage::kAttack:
                v.stage = Stage::kHold;
                v.env_delta = 0;
                v.stage_frames = e.hold >= 127 ? 1e18 : frames_for_ms(envelope_ms(e.hold, e.mult));
                break;
            case Stage::kHold: slide(v, e.sustain, e.decay, Stage::kDecay); break;
            case Stage::kDecay: slide(v, 0, e.decay2, Stage::kSustain); break;
            case Stage::kSustain: v.stage = Stage::kDone; break;
            case Stage::kRelease: v.stage = Stage::kDone; break;
            case Stage::kDone: break;
        }
    }

    void release(VoiceState& v) {
        if (v.released) return;
        v.released = true;
        if (!v.split->env.on) {
            v.stage = Stage::kRelease;
            v.env_target = 0;
            const double n = frames_for_ms(8);
            v.env_delta = -v.env / n;
            v.stage_frames = n;
            return;
        }
        slide(v, 0, v.split->env.release, Stage::kRelease);
    }

    VoiceState& allocate() {
        for (VoiceState& v : voices) {
            if (!v.on) return v;
        }
        // all busy: the oldest released voice, else the oldest one
        VoiceState* best = nullptr;
        for (VoiceState& v : voices) {
            if (v.released && (!best || v.age < best->age)) best = &v;
        }
        if (!best) {
            for (VoiceState& v : voices) {
                if (!best || v.age < best->age) best = &v;
            }
        }
        return *best;
    }

    void note_on(int ti, uint8_t key, uint8_t velocity, uint32_t duration) {
        TrackState& t = tracks[size_t(ti)];
        NoteEvent heard;
        heard.frame = frames;
        heard.track = uint8_t(t.track->id);
        heard.key = key;
        heard.velocity = velocity;
        heard.program = t.program;
        const Program* prog = bank->program(t.program);
        if (!prog) {
            if (keep) notes.push_back(heard);
            return;
        }
        bool played = false;
        for (const Split& s : prog->splits) {
            if (key < s.low_key || key > s.high_key || velocity < s.low_vel || velocity > s.high_vel) continue;
            const Sample* smp = bank->sample(s.sample);
            if (!smp || smp->pcm.empty()) continue;
            VoiceState& v = allocate();
            v = VoiceState{};
            v.on = true;
            v.track = ti;
            v.sample = smp;
            v.split = &s;
            v.program = prog;
            v.key = key;
            v.velocity = velocity;
            // Measured against the driver (every note of a track, tools/tests/compare_native_sound.py):
            // the pitch is the key plus the split's transpose against the sample's root key, and
            // the split's tuning against the sample's; the split's root key does not change it.
            const double semis = double(key) + s.transpose - smp->root_key + (s.coarse_tune + s.fine_tune / 256.0) -
                                 (smp->coarse_tune + smp->fine_tune / 256.0);
            v.base_step = smp->rate * std::exp2(semis / 12.0) / opt.rate;
            v.hold_ticks = duration;
            v.age = next_age++;
            if (keep) {
                NoteEvent e = heard;
                e.sample = smp->id;
                const int range = t.bend_range >= 0 ? t.bend_range : s.bend_range;
                e.hz = smp->rate * std::exp2((semis + t.bend / 8192.0 * range + mix_pitch / 256.0) / 12.0);
                if (opt.ds_timer_pitch) e.hz = 33513982.0 / 2 / std::max(1.0, std::floor(33513982.0 / 2 / e.hz));
                e.gain = level(velocity) * level(t.volume) * level(t.expression) * level(s.volume) * level(prog->volume);
                e.pan = uint8_t(std::clamp(t.pan + s.pan - 64 + prog->pan - 64, 0, 127));
                v.note = int64_t(notes.size());
                notes.push_back(e);
                played = true;
            }
            v.combined = int(velocity) * prog->volume * s.volume / 16129;
            if (opt.lfos) start_lfos(v, *prog);
            if (s.env.on) {
                v.env = s.env.attack_level;
                slide(v, 127, s.env.attack, Stage::kAttack);
            } else {
                v.env = 127;
                v.stage = Stage::kSustain;
                v.stage_frames = 1e18;
            }
        }
        if (keep && !played) notes.push_back(heard);
    }

    static int32_t ms_to_ticks(uint32_t ms) { return int32_t(ms * 1000 / kDriverTickUs); }

    // The program's LFOs on a new voice (IE2 0x02047d54).
    void start_lfos(VoiceState& v, const Program& prog) {
        v.lfo_count = 0;
        for (const Lfo& l : prog.lfos) {
            if (v.lfo_count >= v.lfos.size()) break;
            LfoState& o = v.lfos[v.lfo_count++];
            o = LfoState{};
            o.dest = l.dest;
            o.shape = l.shape;
            if (l.mode == 1) {
                o.delay = uint16_t(ms_to_ticks(l.delay_ms));
                o.fade = uint16_t(ms_to_ticks(l.fade_ms));
                o.level = o.fade ? 0 : kLfoFull;
                o.level_step = o.fade ? kLfoFull / o.fade : 0;
            } else {
                o.level = kLfoFull;  // the track's modulation, never set in the games' music
            }
            if (l.period_ms != 0) {
                int32_t period = ms_to_ticks(l.period_ms);
                if (period == 0) period = 1;
                o.period = uint16_t(period);
                o.amplitude = int32_t(uint32_t(l.amplitude) << 10);
                o.step = o.amplitude / period;
            }
        }
    }

    // One driver tick of a voice's LFOs (IE2 0x02047f98).
    void tick_lfos(VoiceState& v) {
        std::fill(std::begin(v.lfo_out), std::end(v.lfo_out), int16_t(0));
        for (uint8_t i = 0; i < v.lfo_count; i++) {
            LfoState& o = v.lfos[i];
            if (o.delay) {
                o.delay--;
                continue;
            }
            const int32_t value = lfo_shape(o, seed) >> 8;
            if (o.fade) {
                if (--o.fade == 0) o.level = kLfoFull;
                else o.level += o.level_step;
            }
            const int32_t add = int32_t(uint32_t(value) * (uint32_t(o.level) >> 8)) >> 16;
            if (o.dest >= 1 && o.dest <= 3) v.lfo_out[o.dest] = int16_t(v.lfo_out[o.dest] + add);
        }
    }

    uint32_t read_be(const std::vector<uint8_t>& ev, size_t& pos, int n) {
        uint32_t v = 0;
        for (int i = 0; i < n && pos < ev.size(); i++) v = v << 8 | ev[pos++];
        return v;
    }

    // Runs one event of track `ti`; `silent`: a note changes the track's state but does not
    // sound (seek_track). Returns whether the event was a pause.
    bool step(int ti, bool silent) {
        TrackState& t = tracks[size_t(ti)];
        const std::vector<uint8_t>& ev = t.track->events;
        if (t.pos >= ev.size()) {
            t.ended = true;
            return false;
        }
        const uint8_t code = ev[t.pos++];
        if (code < 0x80) {
            if (t.pos >= ev.size()) {
                t.ended = true;
                return false;
            }
            const uint8_t p = ev[t.pos++];
            const int extra = p >> 6;
            t.octave += ((p >> 4) & 3) - 2;
            const int key = t.octave * 12 + (p & 15);
            if (extra) t.last_duration = read_be(ev, t.pos, extra);
            if (!silent && key >= 0 && key < 128) note_on(ti, uint8_t(key), code, t.last_duration);
            return false;
        }
        if (code < 0x90) {
            t.last_pause = kFixedPause[code - 0x80];
            t.wait += t.last_pause;
            return true;
        }
        const int len = kLengths[code - 0x90];
        if (len < 0 || t.pos + size_t(len) > ev.size()) {  // unknown: the driver stops the track
            t.ended = true;
            return false;
        }
        const uint8_t* a = ev.data() + t.pos;
        t.pos += size_t(len);
        if (code >= 0x90 && code <= 0x95) {
            switch (code) {
                case 0x90: t.wait += t.last_pause; break;
                case 0x91: t.last_pause += a[0]; t.wait += t.last_pause; break;
                case 0x92: t.last_pause = a[0]; t.wait += t.last_pause; break;
                case 0x93: t.last_pause = uint32_t(a[0] | a[1] << 8); t.wait += t.last_pause; break;
                case 0x94: t.last_pause = uint32_t(a[0] | a[1] << 8 | a[2] << 16); t.wait += t.last_pause; break;
                default: {  // 0x95: until this track's notes are released (or end)
                    double longest = 0;
                    for (const VoiceState& v : voices) {
                        if (v.on && v.track == ti && !v.released) longest = std::max(longest, v.hold_ticks);
                    }
                    t.wait += longest > 0 ? longest : a[0];
                    // A sound effect's one-shot note (duration 0xFFFFFF) ends with its sample:
                    // the driver goes on then (tick() looks again each tick).
                    t.wait_release = longest > 0;
                    break;
                }
            }
            return true;
        }
        {
            switch (code) {
                case 0x98:
                    if (t.loop_pos >= 0) t.pos = size_t(t.loop_pos);
                    else t.ended = true;
                    break;
                case 0x99: t.loop_pos = int64_t(t.pos); break;
                case 0xA0: t.octave = a[0]; break;
                case 0xA1: t.octave += int8_t(a[0]); break;
                case 0xA4:
                case 0xA5: tempo = a[0] ? a[0] : 1; break;
                case 0xAC: t.program = a[0]; break;
                case 0xD7: t.bend = int16_t(uint16_t(a[0] << 8 | a[1])); break;
                case 0xDB: t.bend_range = a[0]; break;
                case 0xE0: t.volume = a[0] & 127; break;
                case 0xE1: t.volume = std::clamp(t.volume + int8_t(a[0]), 0, 127); break;
                case 0xE3: t.expression = a[0] & 127; break;
                case 0xE8: t.pan = a[0] & 127; break;
                case 0xE9: t.pan = std::clamp(t.pan + int8_t(a[0]), 0, 127); break;
                default: break;  // bank changes, the LFO events (unused by the music) and the rest
            }
        }
        return false;
    }

    // Runs the events of track `ti` that are due (its wait is over).
    void run_track(int ti) {
        TrackState& t = tracks[size_t(ti)];
        for (int guard = 0; !t.ended && t.wait <= 0 && guard < 100000; guard++) step(ti, false);
    }

    // Puts track `ti` at event offset `target` as if it had played up to there (from its start,
    // the first time it reaches it), its next pause starting now. False if it never gets there.
    bool seek(int ti, size_t target) {
        TrackState& t = tracks[size_t(ti)];
        const TrackState saved = t;
        TrackState fresh;
        fresh.track = t.track;
        t = fresh;
        bool paused = false;
        const size_t limit = t.track->events.size() * 2 + 16;
        for (size_t guard = 0; guard < limit && !t.ended; guard++) {
            if (t.pos == target) {
                t.wait = paused ? t.last_pause : 0;
                return true;
            }
            t.wait = 0;
            paused = step(ti, true);
        }
        t = saved;
        return false;
    }

    void tick(double ticks) {
        for (VoiceState& v : voices) {
            if (!v.on || v.released) continue;
            v.hold_ticks -= ticks;
            if (v.hold_ticks <= 0) release(v);
        }
        bool any = false;
        for (size_t i = 0; i < tracks.size(); i++) {
            TrackState& t = tracks[i];
            if (t.ended) continue;
            if (t.wait_release) {
                bool held = false;
                for (const VoiceState& v : voices) held |= v.on && v.track == int(i) && !v.released;
                if (!held) {
                    t.wait_release = false;
                    t.wait = std::min(t.wait, ticks);
                }
            }
            t.wait -= ticks;
            run_track(int(i));
            any |= !t.ended;
        }
        all_ended = !any;
    }

    float fetch(const VoiceState& v, int64_t i) const {
        const Sample& s = *v.sample;
        const int64_t n = int64_t(s.pcm.size());
        if (i < 0) return 0;
        if (i >= n) {
            if (!s.loops) return 0;
            const int64_t loop = n - int64_t(s.loop_start);
            i = int64_t(s.loop_start) + (i - n) % loop;
        }
        return s.pcm[size_t(i)] * (1.f / 32768.f);
    }

    float voice_sample(VoiceState& v) {
        const int64_t i = int64_t(v.pos);
        const double frac = v.pos - double(i);
        switch (opt.interpolation) {
            case Interpolation::kNearest: return fetch(v, i);
            case Interpolation::kLinear: {
                const float a = fetch(v, i), b = fetch(v, i + 1);
                return a + float(frac) * (b - a);
            }
            case Interpolation::kSinc: break;
        }
        const float* w = sinc_table().w[int(frac * kPhases + 0.5)];
        float acc = 0;
        for (int k = 0; k < kTaps; k++) acc += w[k] * fetch(v, i + k - (kTaps / 2 - 1));
        return acc;
    }

    void render(float* out, size_t count, float* levels) {
        for (size_t f = 0; f < count; f++) {
            if (!opt.driver_ticks) {
                tick_frac += tempo * opt.tempo_scale * song->ticks_per_beat() / 60.0 / opt.rate;
                if (tick_frac >= 1) {  // whole ticks: events land on the tick grid, as in the driver
                    const double whole = std::floor(tick_frac);
                    tick_frac -= whole;
                    tick(whole);
                }
            }
            if (opt.lfos || opt.driver_ticks) {
                driver_frac += kDriverHz * opt.tempo_scale / opt.rate;
                if (driver_frac >= 1) {
                    driver_frac -= 1;
                    if (opt.driver_ticks) {
                        seq_acc += double(song->ticks_per_beat()) * kDriverTickUs;
                        const double beat_us = std::floor(60e6 / std::max(1.0, tempo));
                        int whole = 0;
                        for (; seq_acc > beat_us && whole < 64; whole++) seq_acc -= beat_us;  // over, not equal
                        if (whole) tick(whole);
                    }
                    if (opt.lfos) {
                        for (VoiceState& v : voices) {
                            if (v.on && v.lfo_count) tick_lfos(v);
                        }
                    }
                }
            }
            if (mix_volume != 127 || gain != 1.f) {  // set_mix: about 5 ms from one level to another
                const float target = level(mix_volume) / level(127);
                const float step = float(200.0 / opt.rate);
                gain = target > gain ? std::min(target, gain + step) : std::max(target, gain - step);
            }
            float l = 0, r = 0, sum = 0;
            for (VoiceState& v : voices) {
                if (!v.on) continue;
                const TrackState& t = tracks[size_t(v.track)];
                const int range = t.bend_range >= 0 ? t.bend_range : v.split->bend_range;
                const double semis = (t.bend ? t.bend / 8192.0 * range : 0.0) + (v.lfo_out[1] + mix_pitch) / 256.0;
                double step = v.base_step * (semis != 0 ? std::exp2(semis / 12.0) : 1.0);
                if (opt.ds_timer_pitch) {  // the channel's timer, a whole number of bus cycles / 2
                    constexpr double kTimerHz = 33513982.0 / 2;
                    const double timer = std::max(1.0, std::floor(kTimerHz / (step * opt.rate)));
                    step = kTimerHz / timer / opt.rate;
                }
                const float s = voice_sample(v);
                v.pos += step;
                if (!v.sample->loops && v.pos >= double(v.sample->pcm.size()) + kTaps) v.stage = Stage::kDone;
                // envelope
                if (v.stage != Stage::kDone) {
                    v.env += v.env_delta;
                    if (--v.stage_frames <= 0) {
                        v.env = v.env_target;
                        if (v.stage == Stage::kHold) v.env = v.env;  // the level stays
                        next_stage(v);
                    }
                }
                if (v.stage == Stage::kDone || (v.released && v.env <= 0)) {
                    v.on = false;
                    continue;
                }
                float amp = level(v.velocity) * level(t.volume) * level(t.expression) * level(v.split->volume) *
                            level(v.program->volume) * level(int(std::lround(v.env))) * gain;
                if (v.lfo_out[2] != 0) {  // the driver adds a volume LFO to the voice's volume byte
                    const int moved = std::clamp(v.combined + (v.lfo_out[2] >> 6), 0, 127);
                    amp *= v.combined > 0 ? level(moved) / level(v.combined) : 0.f;
                }
                sum += amp;
                if (v.note >= 0 && v.frames++ % trace_step == 0 && notes[size_t(v.note)].levels.size() < 300)
                    notes[size_t(v.note)].levels.push_back(amp);
                const int pan = std::clamp(t.pan + v.split->pan - 64 + v.program->pan - 64 + (v.lfo_out[3] >> 6) + mix_pan - 64, 0, 127);
                const float p = pan >= 127 ? 1.f : pan / 128.f;
                l += s * amp * (1.f - p);
                r += s * amp * p;
            }
            if (opt.reverb > 0) reverb.process(l, r, opt.reverb);
            out[f * 2] = l;
            out[f * 2 + 1] = r;
            if (levels) levels[f] = sum;
            frames++;
        }
    }
};

Player::Player(std::shared_ptr<const Song> song, std::shared_ptr<const Bank> bank, PlayerOptions options)
    : impl_(std::make_unique<Impl>()) {
    Impl& m = *impl_;
    m.song = std::move(song);
    m.bank = std::move(bank);
    m.opt = options;
    if (m.opt.rate <= 0) m.opt.rate = 48000;
    m.voices.resize(size_t(std::max(1, m.opt.max_voices)));
    for (const Track& t : m.song->tracks()) {
        TrackState s;
        s.track = &t;
        m.tracks.push_back(s);
    }
    m.reverb.configure(m.opt.rate);
    m.keep = m.opt.keep_notes;
    m.trace_step = std::max<uint64_t>(1, uint64_t(m.opt.rate / 100));
    // tick 0: the events before the first pause
    for (size_t i = 0; i < m.tracks.size(); i++) m.run_track(int(i));
}

Player::~Player() = default;

void Player::render(float* out, size_t frames, float* levels) { impl_->render(out, frames, levels); }

size_t Player::track_count() const { return impl_->tracks.size(); }
size_t Player::track_position(size_t i) const { return i < impl_->tracks.size() ? impl_->tracks[i].pos : 0; }
bool Player::seek_track(size_t i, size_t pos) { return i < impl_->tracks.size() && impl_->seek(int(i), pos); }
void Player::hold_track(size_t i) {
    if (i < impl_->tracks.size()) impl_->tracks[i].wait = 1e300;
}
const Song& Player::song() const { return *impl_->song; }
const Bank* Player::bank() const { return impl_->bank.get(); }
void Player::set_tempo_scale(double scale) { impl_->opt.tempo_scale = scale > 0 ? scale : 1.0; }
void Player::set_lfos(bool on) { impl_->opt.lfos = on; }

void Player::set_mix(int volume, int pan, int pitch) {
    impl_->mix_volume = std::clamp(volume, 0, 127);
    impl_->mix_pan = std::clamp(pan, 0, 127);
    impl_->mix_pitch = std::clamp(pitch, -0x8000, 0x7FFF);
}

void Player::set_driver_counter(double us) { impl_->seq_acc = us; }

void Player::release_all() {
    Impl& m = *impl_;
    for (VoiceState& v : m.voices) {
        if (v.on) m.release(v);
    }
    for (TrackState& t : m.tracks) t.ended = true;
    m.all_ended = true;
}

std::vector<uint16_t> Player::held_samples() const {
    std::vector<uint16_t> out;
    for (const VoiceState& v : impl_->voices) {
        if (v.on && !v.released) out.push_back(v.sample->id);
    }
    return out;
}

bool Player::sounding() const {
    for (const VoiceState& v : impl_->voices) {
        if (v.on) return true;
    }
    return false;
}

void Player::skip_to_first_note() {
    Impl& m = *impl_;
    for (int guard = 0; guard < 1 << 20; guard++) {
        for (const VoiceState& v : m.voices) {
            if (v.on) return;
        }
        if (m.all_ended) return;
        m.tick(1);
    }
}

bool Player::finished() const {
    if (!impl_->all_ended) return false;
    for (const VoiceState& v : impl_->voices) {
        if (v.on) return false;
    }
    return true;
}

uint64_t Player::frames_rendered() const { return impl_->frames; }
const std::vector<NoteEvent>& Player::notes() const { return impl_->notes; }
void Player::keep_notes(bool keep) { impl_->keep = keep; }
void Player::set_reverb(float wet) { impl_->opt.reverb = std::clamp(wet, 0.f, 1.f); }
void Player::set_interpolation(Interpolation mode) { impl_->opt.interpolation = mode; }

// --- the player's state (savestates) --------------------------------------------------

namespace {

constexpr uint32_t kStateMagic = 0x534D4E32;    // "2NMS": bump with any change of the layout below
constexpr uint32_t kStateMagicV1 = 0x534D4E31;  // "1NMS": without the trailer (set_mix), still read

struct StateWriter {
    std::vector<uint8_t> out;
    template <class T>
    void put(const T& v) {
        static_assert(std::is_trivially_copyable_v<T>);
        const auto* b = reinterpret_cast<const uint8_t*>(&v);
        out.insert(out.end(), b, b + sizeof v);
    }
};

struct StateReader {
    const uint8_t* p;
    size_t left;
    bool ok = true;
    template <class T>
    T get() {
        static_assert(std::is_trivially_copyable_v<T>);
        T v{};
        if (!ok || left < sizeof v) {
            ok = false;
            return v;
        }
        std::memcpy(&v, p, sizeof v);
        p += sizeof v;
        left -= sizeof v;
        return v;
    }
};

}  // namespace

std::vector<uint8_t> Player::save_state() const {
    const Impl& m = *impl_;
    StateWriter w;
    w.put(kStateMagic);
    w.put(uint32_t(m.tracks.size()));
    w.put(uint32_t(m.voices.size()));
    w.put(m.tempo);
    w.put(m.tick_frac);
    w.put(m.frames);
    w.put(m.next_age);
    w.put(uint8_t(m.all_ended));
    w.put(m.driver_frac);
    w.put(m.seed);
    w.put(m.opt.tempo_scale);
    for (const TrackState& t : m.tracks) {
        w.put(uint64_t(t.pos));
        w.put(uint8_t(t.ended));
        w.put(t.loop_pos);
        w.put(t.wait);
        w.put(int32_t(t.octave));
        w.put(t.last_duration);
        w.put(t.last_pause);
        w.put(t.program);
        const int32_t ints[6] = {t.volume, t.expression, t.pan, t.bend, t.bend_range, int32_t(t.wait_release)};
        w.put(ints);
    }
    for (const VoiceState& v : m.voices) {
        w.put(uint8_t(v.on));
        if (!v.on) continue;
        w.put(int32_t(v.track));
        w.put(v.sample->id);
        w.put(v.program->id);
        w.put(uint32_t(v.split - v.program->splits.data()));
        w.put(v.key);
        w.put(v.velocity);
        w.put(v.pos);
        w.put(v.base_step);
        w.put(v.hold_ticks);
        w.put(uint8_t(v.released));
        w.put(uint8_t(v.stage));
        w.put(v.env);
        w.put(v.env_delta);
        w.put(v.env_target);
        w.put(v.stage_frames);
        w.put(v.age);
        w.put(v.frames);
        w.put(int32_t(v.combined));
        w.put(v.lfo_count);
        w.put(v.lfos);
        w.put(v.lfo_out);
    }
    w.put(int32_t(m.mix_volume));
    w.put(int32_t(m.mix_pan));
    w.put(int32_t(m.mix_pitch));
    w.put(m.gain);
    w.put(m.seq_acc);
    return std::move(w.out);
}

bool Player::load_state(const uint8_t* data, size_t size) {
    Impl& m = *impl_;
    StateReader r{data, size};
    const uint32_t magic = r.get<uint32_t>();
    if ((magic != kStateMagic && magic != kStateMagicV1) || r.get<uint32_t>() != m.tracks.size() ||
        r.get<uint32_t>() != m.voices.size())
        return false;
    // read into copies: the player is left as it was when the state does not fit
    std::vector<TrackState> tracks = m.tracks;
    std::vector<VoiceState> voices(m.voices.size());
    const double tempo = r.get<double>(), tick_frac = r.get<double>();
    const uint64_t frames = r.get<uint64_t>(), next_age = r.get<uint64_t>();
    const bool all_ended = r.get<uint8_t>() != 0;
    const double driver_frac = r.get<double>();
    const uint32_t seed = r.get<uint32_t>();
    const double tempo_scale = r.get<double>();
    for (TrackState& t : tracks) {
        t.pos = size_t(r.get<uint64_t>());
        t.ended = r.get<uint8_t>() != 0;
        t.loop_pos = r.get<int64_t>();
        t.wait = r.get<double>();
        t.octave = r.get<int32_t>();
        t.last_duration = r.get<uint32_t>();
        t.last_pause = r.get<uint32_t>();
        t.program = r.get<uint16_t>();
        const auto ints = r.get<std::array<int32_t, 6>>();
        t.volume = ints[0];
        t.expression = ints[1];
        t.pan = ints[2];
        t.bend = ints[3];
        t.bend_range = ints[4];
        t.wait_release = ints[5] != 0;
        if (t.pos > t.track->events.size() || t.loop_pos > int64_t(t.track->events.size())) return false;
    }
    for (VoiceState& v : voices) {
        v.on = r.get<uint8_t>() != 0;
        if (!v.on) continue;
        v.track = r.get<int32_t>();
        v.sample = m.bank->sample(r.get<uint16_t>());
        v.program = m.bank->program(r.get<uint16_t>());
        const uint32_t split = r.get<uint32_t>();
        if (!r.ok || !v.sample || !v.program || split >= v.program->splits.size() || v.track < 0 ||
            size_t(v.track) >= tracks.size())
            return false;
        v.split = &v.program->splits[split];
        v.key = r.get<uint8_t>();
        v.velocity = r.get<uint8_t>();
        v.pos = r.get<double>();
        v.base_step = r.get<double>();
        v.hold_ticks = r.get<double>();
        v.released = r.get<uint8_t>() != 0;
        const uint8_t stage = r.get<uint8_t>();
        if (stage > uint8_t(Stage::kDone)) return false;
        v.stage = Stage(stage);
        v.env = r.get<double>();
        v.env_delta = r.get<double>();
        v.env_target = r.get<double>();
        v.stage_frames = r.get<double>();
        v.age = r.get<uint64_t>();
        v.frames = r.get<uint64_t>();
        v.combined = r.get<int32_t>();
        v.lfo_count = std::min<uint8_t>(r.get<uint8_t>(), 4);
        v.lfos = r.get<std::array<LfoState, 4>>();
        const auto out = r.get<std::array<int16_t, 4>>();
        std::copy(out.begin(), out.end(), v.lfo_out);
        v.note = -1;
    }
    int32_t mix_volume = 127, mix_pan = 64, mix_pitch = 0;
    float gain = 1.f;
    double seq_acc = 0;
    if (magic == kStateMagic) {
        mix_volume = r.get<int32_t>();
        mix_pan = r.get<int32_t>();
        mix_pitch = r.get<int32_t>();
        gain = r.get<float>();
        seq_acc = r.get<double>();
    }
    if (!r.ok || r.left != 0) return false;
    m.mix_volume = std::clamp(mix_volume, 0, 127);
    m.mix_pan = std::clamp(mix_pan, 0, 127);
    m.mix_pitch = std::clamp(mix_pitch, -0x8000, 0x7FFF);
    m.gain = gain;
    m.seq_acc = seq_acc;
    m.tracks = std::move(tracks);
    m.voices = std::move(voices);
    m.tempo = tempo;
    m.tick_frac = tick_frac;
    m.frames = frames;
    m.next_age = next_age;
    m.all_ended = all_ended;
    m.driver_frac = driver_frac;
    m.seed = seed;
    m.opt.tempo_scale = tempo_scale;
    return true;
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
