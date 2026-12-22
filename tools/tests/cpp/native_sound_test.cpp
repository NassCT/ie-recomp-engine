// runtime/src/native_sound.cpp on its own: compiled and run by tools/tests/test_native_sound.py.
// Builds small synthetic wave banks ("swdl") and sequences ("smdl") in memory, in the layout the
// games use, and checks what the native player makes of them: parsing, note timing and tempo,
// pitch, envelopes, volume and panning, loops, interpolation, reverb. No game data.
// Prints one line per failed check and exits with 1 if any failed.
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <memory>
#include <string>
#include <vector>

#include "native_sound.h"

using namespace ntr::dse;

namespace {

int g_failures = 0;
#define CHECK(cond)                                                       \
    do {                                                                  \
        if (!(cond)) {                                                    \
            std::printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond);   \
            g_failures++;                                                 \
        }                                                                 \
    } while (0)

using Bytes = std::vector<uint8_t>;
void put16(Bytes& b, size_t at, uint16_t v) { b[at] = uint8_t(v), b[at + 1] = uint8_t(v >> 8); }
void put32(Bytes& b, size_t at, uint32_t v) {
    for (int i = 0; i < 4; i++) b[at + size_t(i)] = uint8_t(v >> (8 * i));
}
void header(Bytes& b, const char* magic, const char* name) {
    std::memcpy(b.data(), magic, 4);
    put16(b, 0x0C, 0x415);
    std::memcpy(b.data() + 0x20, name, std::strlen(name));
}
// A chunk: a wave bank's start on 16 bytes, a sequence's on 4.
void chunk(Bytes& b, const char* label, const Bytes& body, size_t align = 4) {
    const size_t at = b.size();
    b.resize(at + 16);
    std::memcpy(b.data() + at, label, 4);
    put32(b, at + 0x0C, uint32_t(body.size()));
    b.insert(b.end(), body.begin(), body.end());
    while (b.size() % align) b.push_back(0);
}

struct BankSpec {
    uint32_t rate = 32000;
    double tone_hz = 1000;      // a sine of this frequency at the sample's rate
    uint32_t frames = 3200;
    bool loops = true;
    uint8_t root = 60;          // the sample's root key
    int8_t transpose = 0, coarse = 0, fine = 0;
    int8_t sample_coarse = 0, sample_fine = 0;  // the sample's own tuning (+4 fine, +5 coarse)
    uint8_t split_volume = 127, split_pan = 64, program_volume = 127;
    bool env_on = true;
    uint8_t mult = 1, attack_level = 0, attack = 0, hold = 0, decay = 0, sustain = 127, decay2 = 127, release = 0;
    std::vector<Bytes> lfos;    // the program's LFO entries (16 bytes each, up to 4)
};

// An LFO entry as the banks store it.
Bytes lfo_entry(uint8_t mode, uint8_t dest, uint8_t shape, int32_t amplitude, uint16_t period_ms, uint16_t delay_ms = 0,
                uint16_t fade_ms = 0) {
    Bytes e(16, 0);
    e[1] = mode, e[2] = dest, e[3] = shape;
    put32(e, 4, uint32_t(amplitude));
    put16(e, 8, period_ms);
    put16(e, 0x0A, delay_ms);
    put16(e, 0x0C, fade_ms);
    return e;
}

// One PCM16 sample (id 0) and one program (id 1) with one split over every key.
Bytes make_bank(const BankSpec& s) {
    Bytes b(0x50, 0);
    header(b, "swdl", "TEST.SWD");
    put16(b, 0x46, 1);  // wave slots
    put16(b, 0x48, 2);  // program slots (slot 0 empty)
    // wavi: one offset, then the entry
    Bytes wavi(0x10 + 0x40, 0);
    put16(wavi, 0, 0x10);
    uint8_t* e = wavi.data() + 0x10;
    e[0] = 0x01, e[1] = 0xAA;
    e[0x12 + 1] = 0x01;           // format 0x100: PCM16
    e[0x15] = s.loops ? 1 : 0;
    e[6] = s.root;
    e[4] = uint8_t(s.sample_fine), e[5] = uint8_t(s.sample_coarse);
    put32(wavi, 0x10 + 0x20, s.rate);
    put32(wavi, 0x10 + 0x24, 0);              // offset in pcmd
    put32(wavi, 0x10 + 0x28, 0);              // loop start (words)
    put32(wavi, 0x10 + 0x2C, s.frames / 2);   // loop length (words): the whole sample
    // prgi: two slots, program 1 at its offset
    Bytes prgi(0x10, 0);
    put16(prgi, 2, 0x10);
    const size_t lfo_bytes = s.lfos.size() * 0x10;
    Bytes prog(0x10 + lfo_bytes + 0x10 + 0x30, 0);
    put16(prog, 0, 1);
    put16(prog, 2, 1);
    prog[4] = s.program_volume;
    prog[5] = 64;
    prog[0x0B] = uint8_t(s.lfos.size());
    for (size_t k = 0; k < s.lfos.size(); k++) std::memcpy(prog.data() + 0x10 + k * 0x10, s.lfos[k].data(), 16);
    uint8_t* sp = prog.data() + 0x20 + lfo_bytes;
    sp[2] = 2;           // bend range
    sp[4] = 0, sp[5] = 127, sp[8] = 0, sp[9] = 127;
    sp[0x12] = 0;        // sample 0
    sp[0x14] = uint8_t(s.fine);
    sp[0x15] = uint8_t(s.coarse);
    sp[0x16] = uint8_t(s.root - s.transpose);  // as the games store it: root + transpose = the sample's
    sp[0x17] = uint8_t(s.transpose);
    sp[0x18] = s.split_volume;
    sp[0x19] = s.split_pan;
    sp[0x20] = s.env_on, sp[0x21] = s.mult;
    sp[0x28] = s.attack_level, sp[0x29] = s.attack, sp[0x2A] = s.decay, sp[0x2B] = s.sustain;
    sp[0x2C] = s.hold, sp[0x2D] = s.decay2, sp[0x2E] = s.release;
    prgi.insert(prgi.end(), prog.begin(), prog.end());
    Bytes pcmd(size_t(s.frames) * 2);
    for (uint32_t i = 0; i < s.frames; i++)
        put16(pcmd, i * 2, uint16_t(int16_t(std::lround(16000 * std::sin(2 * 3.14159265358979 * s.tone_hz * i / s.rate)))));
    // sizes that are not multiples of 16, as the games' (the padding must be skipped)
    wavi.resize(wavi.size() + 4);
    chunk(b, "wavi", wavi, 16);
    chunk(b, "prgi", prgi, 16);
    chunk(b, "kgrp", Bytes(20, 0), 16);
    pcmd.resize(pcmd.size() + 8);
    chunk(b, "pcmd", pcmd, 16);
    chunk(b, "eod ", {}, 16);
    put32(b, 8, uint32_t(b.size()));
    return b;
}

// A sequence whose tracks have the given events (after the preamble).
Bytes make_song(const std::vector<Bytes>& tracks, uint16_t tpqn = 48) {
    Bytes b(0x40, 0);
    header(b, "smdl", "TEST.SMD");
    b.resize(0x80, 0);
    std::memcpy(b.data() + 0x40, "song", 4);
    put16(b, 0x40 + 0x12, tpqn);
    b[0x40 + 0x16] = uint8_t(tracks.size());
    for (size_t i = 0; i < tracks.size(); i++) {
        Bytes body = {uint8_t(i), uint8_t(i), 0, 0};
        body.insert(body.end(), tracks[i].begin(), tracks[i].end());
        chunk(b, "trk ", body);
    }
    chunk(b, "eoc ", {});
    put32(b, 8, uint32_t(b.size()));
    return b;
}

// A note: velocity, key (0-11) with no octave change, duration in ticks (1 byte).
Bytes note(uint8_t velocity, uint8_t key, uint8_t duration) { return {velocity, uint8_t(0x40 | 0x20 | key), duration}; }
Bytes cat(std::initializer_list<Bytes> parts) {
    Bytes out;
    for (const Bytes& p : parts) out.insert(out.end(), p.begin(), p.end());
    return out;
}

struct Rendered {
    std::vector<float> mix;
    std::vector<NoteEvent> notes;
    bool finished = false;
};

Rendered render(const Bytes& song_bytes, const Bytes& bank_bytes, double seconds, PlayerOptions opt = {}) {
    auto song = std::make_shared<Song>();
    auto bank = std::make_shared<Bank>();
    std::string error;
    if (!song->parse(song_bytes.data(), song_bytes.size(), &error)) std::printf("song: %s\n", error.c_str());
    if (!bank->parse(bank_bytes.data(), bank_bytes.size(), &error)) std::printf("bank: %s\n", error.c_str());
    opt.keep_notes = true;
    Player p(song, bank, opt);
    Rendered r;
    r.mix.resize(size_t(seconds * opt.rate) * 2);
    p.render(r.mix.data(), r.mix.size() / 2);
    r.notes = p.notes();
    r.finished = p.finished();
    return r;
}

double rms(const std::vector<float>& mix, size_t from, size_t to, int ch) {
    double s = 0;
    size_t n = 0;
    for (size_t i = from; i < to && i * 2 + 1 < mix.size(); i++, n++) s += double(mix[i * 2 + size_t(ch)]) * mix[i * 2 + size_t(ch)];
    return n ? std::sqrt(s / double(n)) : 0;
}

// Frequency from the rising zero crossings of the left channel between two frames.
double frequency(const std::vector<float>& mix, size_t from, size_t to, double rate) {
    size_t first = 0, last = 0, count = 0;
    for (size_t i = from + 1; i < to; i++) {
        if (mix[(i - 1) * 2] < 0 && mix[i * 2] >= 0) {
            if (!count) first = i;
            last = i;
            count++;
        }
    }
    return count > 1 ? (count - 1) * rate / double(last - first) : 0;
}

void test_formats() {
    CHECK(event_length(0x92) == 1);
    CHECK(event_length(0x93) == 2);
    CHECK(event_length(0x94) == 3);
    CHECK(event_length(0x98) == 0);
    CHECK(event_length(0xD7) == 2);
    CHECK(event_length(0xE3) == 1);
    CHECK(event_length(0x85) == 0);
    CHECK(event_length(0x96) == -1);
    CHECK(envelope_ms(0, 1) == 0);
    CHECK(envelope_ms(33, 1) == 35);
    CHECK(envelope_ms(33, 2) == 70);
    CHECK(envelope_ms(10, 0) == 72);

    const Bytes bank = make_bank({});
    Bank b;
    CHECK(b.parse(bank.data(), bank.size()));
    CHECK(b.sample_count() == 1 && b.program_count() == 1);
    CHECK(b.sample(0) && b.sample(0)->pcm.size() == 3200 && b.sample(0)->rate == 32000);
    CHECK(b.program(1) && b.program(1)->splits.size() == 1);
    CHECK(!b.program(0));
    Bank bad;
    Bytes broken = bank;
    broken[0] = 'x';
    CHECK(!bad.parse(broken.data(), broken.size()));
    Bytes truncated(bank.begin(), bank.begin() + 0x70);
    CHECK(!bad.parse(truncated.data(), truncated.size()));

    const Bytes song = make_song({cat({{0xAC, 1}, note(100, 0, 24), {0x98}})});
    Song s;
    CHECK(s.parse(song.data(), song.size()));
    CHECK(s.tracks().size() == 1 && s.ticks_per_beat() == 48);
    CHECK(s.name() == "TEST.SMD");

    // a pack holding both, between other bytes
    Bytes pack(64, 0xEE);
    const size_t at_song = pack.size();
    pack.insert(pack.end(), song.begin(), song.end());
    while (pack.size() % 4) pack.push_back(0);
    const size_t at_bank = pack.size();
    pack.insert(pack.end(), bank.begin(), bank.end());
    const std::vector<PackEntry> entries = scan_pack(pack.data(), pack.size());
    CHECK(entries.size() == 2);
    if (entries.size() == 2) {
        CHECK(entries[0].name == "TEST.SMD" && entries[0].offset == at_song && entries[0].size == song.size());
        CHECK(entries[1].name == "TEST.SWD" && entries[1].offset == at_bank);
    }
}

void test_adpcm() {
    // header: sample 0, index 0; codes 7 then 15: +11, then -11 (step 7 -> index 7 -> 16 ...)
    Bytes b = make_bank({});
    Bank parsed;
    // Turn the sample into a 2-word IMA-ADPCM one: header + 8 codes.
    // Find the wavi entry (chunk at 0x50, data at 0x60, entry at +0x10).
    const size_t e = 0x60 + 0x10;
    b[e + 0x12] = 0x00, b[e + 0x13] = 0x02;
    put32(b, e + 0x28, 1);   // loop start: the header word
    put32(b, e + 0x2C, 1);   // one word of codes
    // pcmd data starts after wavi, prgi, kgrp chunks: find it
    size_t p = 0x50;
    while (std::memcmp(b.data() + p, "pcmd", 4) != 0) p = (p + 16 + (b[p + 12] | b[p + 13] << 8) + 15) & ~size_t(15);
    uint8_t* d = b.data() + p + 16;
    d[0] = 0, d[1] = 0, d[2] = 0, d[3] = 0;
    d[4] = 0x87;  // codes 7, then 8 (sign only: -0)
    d[5] = d[6] = d[7] = 0;
    CHECK(parsed.parse(b.data(), b.size()));
    const Sample* s = parsed.sample(0);
    CHECK(s && s->pcm.size() == 8);
    if (s && s->pcm.size() == 8) {
        CHECK(s->pcm[0] == 11);  // 7/8 + 7/4 + 7/2 + 7 = 0 + 1 + 3 + 7
        // index 0 + 8 = 8 (step 16): code 8 = sign, delta 16/8 = 2
        CHECK(s->pcm[1] == 9);
        CHECK(s->loop_start == 0);
    }
}

void test_timing_and_pitch() {
    // tempo 120, 48 ticks a beat: 96 ticks a second, a tick every 500 frames at 48 kHz
    const Bytes song = make_song({cat({{0xA4, 120}, {0xAC, 1}, {0xA0, 5}, note(127, 0, 40), {0x92, 48},
                                       note(127, 0, 40), {0x92, 48}, {0xA0, 6}, note(127, 0, 40), {0x92, 96}, {0x98}})});
    const Bytes bank = make_bank({});
    const Rendered r = render(song, bank, 2.0);
    CHECK(r.notes.size() == 3);
    if (r.notes.size() == 3) {
        CHECK(r.notes[0].frame == 0);
        CHECK(std::llabs(int64_t(r.notes[1].frame) - 24000) <= 500);
        CHECK(std::llabs(int64_t(r.notes[2].frame) - 48000) <= 500);
        CHECK(r.notes[0].key == 60 && r.notes[2].key == 72);
        CHECK(r.notes[0].sample == 0 && std::fabs(r.notes[0].hz - 32000) < 1e-6);
        CHECK(std::fabs(r.notes[2].hz - 64000) < 1e-6);
        CHECK(std::fabs(r.notes[0].gain - std::pow(127.0 / 128, 10)) < 1e-5 && r.notes[0].pan == 64);  // 5 bytes at 127
    }
    // key 60 = root: the tone as recorded (1 kHz); key 72: an octave up
    const double f1 = frequency(r.mix, 1000, 15000, 48000);
    const double f3 = frequency(r.mix, 49000, 63000, 48000);
    CHECK(std::fabs(f1 - 1000) < 2);
    CHECK(std::fabs(f3 - 2000) < 4);
    // the note lasts 40 ticks (20 000 frames) then stops (release 0)
    CHECK(rms(r.mix, 21000, 23500, 0) < 1e-4);
    CHECK(rms(r.mix, 5000, 15000, 0) > 0.05);

    // the split's transpose moves the pitch (an octave up here); its tuning counts against the
    // sample's, as in the driver (measured on the games' sound effects)
    BankSpec tuned;
    tuned.transpose = 12;
    const Rendered up = render(make_song({cat({{0xAC, 1}, {0xA0, 5}, note(127, 0, 40), {0x98}})}), make_bank(tuned), 0.3);
    CHECK(std::fabs(frequency(up.mix, 500, 12000, 48000) - 2000) < 4);
    BankSpec fine;
    fine.fine = 42, fine.coarse = 5, fine.sample_fine = 42, fine.sample_coarse = 5;  // the same: no change
    const Rendered same = render(make_song({cat({{0xAC, 1}, {0xA0, 5}, note(127, 0, 40), {0x98}})}), make_bank(fine), 0.3);
    CHECK(std::fabs(frequency(same.mix, 500, 12000, 48000) - 1000) < 2);
    BankSpec detuned;
    detuned.fine = -123, detuned.coarse = -1;  // fine 133/256 unsigned: -0.48 semitone
    const Rendered low = render(make_song({cat({{0xAC, 1}, {0xA0, 5}, note(127, 0, 40), {0x98}})}), make_bank(detuned), 0.3);
    CHECK(std::fabs(frequency(low.mix, 500, 12000, 48000) - 1000 * std::exp2((-1 + 133 / 256.0) / 12)) < 2);

    // pitch bend: +8191 with range 2 = two semitones up
    const Rendered bent = render(make_song({cat({{0xAC, 1}, {0xA0, 5}, {0xD7, 0x1F, 0xFF}, note(127, 0, 40), {0x98}})}), make_bank({}), 0.3);
    CHECK(std::fabs(frequency(bent.mix, 500, 12000, 48000) - 1000 * std::exp2(2.0 * 8191 / 8192 / 12)) < 4);

    // a faster tempo: 240 bpm halves the gap
    const Rendered fast = render(make_song({cat({{0xA4, 240}, {0xAC, 1}, {0xA0, 5}, note(127, 0, 10), {0x92, 48}, note(127, 0, 10), {0x98}})}),
                                 bank, 1.0);
    CHECK(fast.notes.size() == 2 && std::llabs(int64_t(fast.notes.back().frame) - 12000) <= 250);

    // a 44.1 kHz output: same pitch
    PlayerOptions o;
    o.rate = 44100;
    const Rendered r441 = render(make_song({cat({{0xAC, 1}, {0xA0, 5}, note(127, 0, 40), {0x98}})}), bank, 0.3, o);
    CHECK(std::fabs(frequency(r441.mix, 500, 11000, 44100) - 1000) < 2);
}

void test_loops_and_end() {
    const Bytes bank = make_bank({});
    // no loop point: the song ends
    const Rendered once = render(make_song({cat({{0xAC, 1}, {0xA0, 5}, note(127, 0, 10), {0x92, 20}, {0x98}})}), bank, 1.0);
    CHECK(once.finished);
    // a loop point: the note comes back every 30 ticks, forever
    const Rendered loop = render(make_song({cat({{0xAC, 1}, {0xA0, 5}, {0x99}, note(127, 0, 10), {0x92, 30}, {0x98}})}), bank, 1.0);
    CHECK(!loop.finished);
    CHECK(loop.notes.size() >= 2);
    if (loop.notes.size() >= 2) CHECK(std::llabs(int64_t(loop.notes[1].frame - loop.notes[0].frame) - 15000) <= 500);
    // octave changes in the note byte stay for the next notes
    const Bytes up = {127, uint8_t(0x40 | 0x30 | 0), 10};  // +1 octave
    const Rendered oct = render(make_song({cat({{0xAC, 1}, {0xA0, 5}, {0x92, 1}, up, {0x92, 10}, note(127, 0, 10), {0x92, 10}, {0x98}})}), bank, 0.5);
    CHECK(oct.notes.size() == 2 && oct.notes[0].key == 72 && oct.notes[1].key == 72);
    // a key no split covers: heard, no voice
    const Rendered none = render(make_song({cat({{0xAC, 9}, {0xA0, 5}, note(127, 0, 10), {0x98}})}), bank, 0.1);
    CHECK(none.notes.size() == 1 && none.notes[0].sample == -1 && rms(none.mix, 0, 4800, 0) == 0);
    // a note without duration bytes keeps the last duration
    const Bytes same = {127, uint8_t(0x20 | 0)};
    const Rendered dur = render(make_song({cat({{0xAC, 1}, {0xA0, 5}, note(127, 0, 10), {0x92, 30}, same, {0x92, 60}, {0x98}})}), bank, 0.8);
    CHECK(rms(dur.mix, 15500, 19500, 0) > 0.05);  // the second note, 10 ticks from frame 15 000
    CHECK(rms(dur.mix, 21000, 29000, 0) < 1e-4);
}

void test_envelope_volume_pan() {
    // attack 35 ms from 0: quiet at the start, full after
    BankSpec slow;
    slow.attack = 33;  // 35 ms
    const Rendered a = render(make_song({cat({{0xAC, 1}, {0xA0, 5}, note(127, 0, 90), {0x98}})}), make_bank(slow), 0.5);
    const double early = rms(a.mix, 0, 240, 0), full = rms(a.mix, 3000, 9000, 0);
    CHECK(early < full * 0.05);
    CHECK(full > 0.05);
    // release 100 ms (param 42 = 98 ms): still sounding 50 ms after the note ends, silent after 150
    BankSpec rel;
    rel.release = 42;
    const Rendered r = render(make_song({cat({{0xAC, 1}, {0xA0, 5}, note(127, 0, 48), {0x92, 96}, {0x98}})}), make_bank(rel), 1.0);
    CHECK(rms(r.mix, 24000 + 1200, 24000 + 2400, 0) > 0.01);
    CHECK(rms(r.mix, 24000 + 7500, 24000 + 9000, 0) < 1e-4);
    // decay to a sustain level of 64: about a quarter of the amplitude (levels are squared)
    BankSpec sus;
    sus.decay = 20, sus.sustain = 64;  // 20 ms
    const Rendered s = render(make_song({cat({{0xAC, 1}, {0xA0, 5}, note(127, 0, 90), {0x98}})}), make_bank(sus), 0.5);
    const double ratio = rms(s.mix, 6000, 12000, 0) / full;
    CHECK(std::fabs(ratio - (64.0 / 127) * (64.0 / 127)) < 0.03);  // levels are squared
    // track volume and expression multiply (squared levels)
    const Rendered v = render(make_song({cat({{0xAC, 1}, {0xA0, 5}, {0xE0, 64}, {0xE3, 64}, note(127, 0, 90), {0x98}})}), make_bank({}), 0.5);
    CHECK(std::fabs(rms(v.mix, 3000, 9000, 0) / full - std::pow(64.0 / 127, 4)) < 0.01);
    // panning: hard left and hard right
    const Rendered left = render(make_song({cat({{0xAC, 1}, {0xA0, 5}, {0xE8, 0}, note(127, 0, 90), {0x98}})}), make_bank({}), 0.3);
    CHECK(rms(left.mix, 3000, 9000, 1) < 1e-4 && rms(left.mix, 3000, 9000, 0) > 0.05);
    const Rendered right = render(make_song({cat({{0xAC, 1}, {0xA0, 5}, {0xE8, 127}, note(127, 0, 90), {0x98}})}), make_bank({}), 0.3);
    CHECK(rms(right.mix, 3000, 9000, 0) < 1e-4 && rms(right.mix, 3000, 9000, 1) > 0.05);
    // centre: half on each side, as the DS mixer
    CHECK(std::fabs(rms(a.mix, 3000, 9000, 0) - rms(a.mix, 3000, 9000, 1)) < 1e-4);
}

void test_interpolation_and_reverb() {
    // A 1 kHz tone at 32 kHz played at 48 kHz: the sinc output is closer to a pure sine than
    // the nearest-sample one.
    const Bytes song = make_song({cat({{0xAC, 1}, {0xA0, 5}, note(127, 0, 90), {0x98}})});
    const Bytes bank = make_bank({});
    auto error_of = [&](Interpolation mode) {
        PlayerOptions o;
        o.interpolation = mode;
        const Rendered r = render(song, bank, 0.3, o);
        double peak = 0;
        for (size_t i = 2000; i < 12000; i++) peak = std::max(peak, double(std::fabs(r.mix[i * 2])));
        // residual against the next sample prediction of a pure sine: x[n+1] = 2cos(w)x[n] - x[n-1]
        const double c = 2 * std::cos(2 * 3.14159265358979 * 1000 / 48000);
        double err = 0;
        for (size_t i = 2001; i < 12000; i++) {
            const double pred = c * r.mix[i * 2] - r.mix[(i - 1) * 2];
            err += std::fabs(r.mix[(i + 1) * 2] - pred);
        }
        return err / peak;
    };
    const double nearest = error_of(Interpolation::kNearest), linear = error_of(Interpolation::kLinear),
                 sinc = error_of(Interpolation::kSinc);
    CHECK(sinc < linear);
    CHECK(linear < nearest);
    CHECK(sinc < nearest / 20);

    // reverb: a tail after a short note, none without it
    const Bytes shortnote = make_song({cat({{0xAC, 1}, {0xA0, 5}, note(127, 0, 10), {0x92, 96}, {0x98}})});
    const Rendered dry = render(shortnote, bank, 0.5);
    PlayerOptions wet;
    wet.reverb = 0.5f;
    const Rendered rev = render(shortnote, bank, 0.5, wet);
    CHECK(rms(dry.mix, 7000, 9000, 0) < 1e-4);
    CHECK(rms(rev.mix, 7000, 9000, 0) > 1e-3);
}

void test_following_the_game() {
    // A track of notes every 24 ticks (12 000 frames at 48 kHz): events at offsets 0 (program),
    // 2 (octave), 4 (note), 7 (pause), 9 (note), 12 (pause), 14 (note), 17 (pause), 19 (end).
    const Bytes song_bytes = make_song({cat({{0xAC, 1}, {0xA0, 5}, note(127, 0, 10), {0x92, 24}, note(127, 2, 10), {0x92, 24},
                                             note(127, 4, 10), {0x92, 24}, {0x98}})});
    auto song = std::make_shared<Song>();
    auto bank = std::make_shared<Bank>();
    const Bytes bank_bytes = make_bank({});
    CHECK(song->parse(song_bytes.data(), song_bytes.size()));
    CHECK(bank->parse(bank_bytes.data(), bank_bytes.size()));
    CHECK(song->tracks()[0].offset == 0x80 + 16 + 4);
    PlayerOptions opt;
    opt.keep_notes = true;
    Player p(song, bank, opt);
    CHECK(p.track_count() == 1);
    CHECK(p.track_position(0) == 9);  // tick 0 ran up to the first pause
    std::vector<float> buf(2 * 6000);
    std::vector<float> levels(6000);
    p.render(buf.data(), 6000, levels.data());
    // one voice at full volume: the summed level is its gain times its envelope (127 here)
    CHECK(std::fabs(levels[3000] - std::pow(127.0 / 128, 12)) < 1e-4);
    // back to the second note's pause: the next note comes a whole pause later
    CHECK(p.seek_track(0, 12));
    CHECK(p.track_position(0) == 12);
    CHECK(!p.seek_track(0, 13));  // not the start of an event
    CHECK(p.track_position(0) == 12);
    std::vector<float> more(2 * 13000);
    p.render(more.data(), 13000);
    CHECK(p.notes().size() == 2);
    if (p.notes().size() == 2) {
        CHECK(p.notes()[1].key == 64);  // the third note: the second one was skipped
        CHECK(std::llabs(int64_t(p.notes()[1].frame) - (6000 + 12000)) <= 500);
    }
    // held: no event until the next seek
    p.hold_track(0);
    const size_t held_notes = p.notes().size();
    std::vector<float> long_buf(2 * 48000);
    p.render(long_buf.data(), 48000);
    CHECK(p.notes().size() == held_notes);
    CHECK(p.seek_track(0, 7));
    p.render(long_buf.data(), 13000);
    CHECK(p.notes().size() == held_notes + 1 && p.notes().back().key == 62);

    // the driver's faster tick: tempo scale 2 halves the time between notes
    PlayerOptions fast;
    fast.keep_notes = true;
    fast.tempo_scale = 2;
    Player q(song, bank, fast);
    std::vector<float> b2(2 * 8000);
    q.render(b2.data(), 8000);
    CHECK(q.notes().size() == 2 && std::llabs(int64_t(q.notes()[1].frame) - 6000) <= 250);
}

void test_lfos() {
    const Bytes song = make_song({cat({{0xAC, 1}, {0xA0, 5}, note(127, 0, 250), {0x98}})});  // 1000 Hz
    PlayerOptions opt;
    // parsing: the entries switched on, their fields
    {
        BankSpec spec;
        spec.lfos = {lfo_entry(1, 2, 2, -220, 120, 240, 480), lfo_entry(0, 3, 3, 800, 1000), lfo_entry(1, 3, 3, 800, 1000)};
        const Bytes bytes = make_bank(spec);
        Bank bank;
        CHECK(bank.parse(bytes.data(), bytes.size()));
        const Program* prog = bank.program(1);
        CHECK(prog && prog->lfos.size() == 2 && prog->splits.size() == 1);
        if (prog && prog->lfos.size() == 2) {
            const Lfo& l = prog->lfos[0];
            CHECK(l.mode == 1 && l.dest == 2 && l.shape == 2 && l.amplitude == -220 && l.period_ms == 120 && l.delay_ms == 240 &&
                  l.fade_ms == 480);
            CHECK(prog->lfos[1].dest == 3);
        }
    }
    // tremolo: shape 2 goes from 0 to the amplitude in a period (10 ticks) and back; -640 is
    // -2560 at its peak, -40 on the volume byte: 127 -> 87, (87/127)^2 = 0.47 of the level
    {
        BankSpec spec;
        spec.lfos = {lfo_entry(1, 2, 2, -640, 100)};
        const Rendered on = render(song, make_bank(spec), 1.0);
        opt.lfos = false;
        const Rendered off = render(song, make_bank(spec), 1.0, opt);
        opt.lfos = true;
        double lo = 1e9, hi = 0;
        for (size_t w = 4800; w + 480 <= 43200; w += 480) {  // 10 ms windows
            const double r = rms(on.mix, w, w + 480, 0);
            lo = std::min(lo, r), hi = std::max(hi, r);
        }
        const double flat = rms(off.mix, 4800, 43200, 0);
        CHECK(std::fabs(hi / flat - 1) < 0.03);
        CHECK(std::fabs(lo / flat - 0.47) < 0.04);
        // its cycle is two periods: 200 ms
        CHECK(std::fabs(rms(on.mix, 9600 + 4800, 9600 + 5280, 0) - rms(on.mix, 4800, 5280, 0)) < 0.02 * flat);
    }
    // delay and fade-in: nothing for 200 ms, then a slow start
    {
        BankSpec spec;
        spec.lfos = {lfo_entry(1, 2, 2, -640, 100, 200, 300)};
        const Rendered r = render(song, make_bank(spec), 1.0);
        opt.lfos = false;
        const Rendered flat = render(song, make_bank(spec), 1.0, opt);
        opt.lfos = true;
        CHECK(std::fabs(rms(r.mix, 1000, 9000, 0) - rms(flat.mix, 1000, 9000, 0)) < 1e-6);
        CHECK(rms(r.mix, 30000, 48000, 0) < rms(flat.mix, 30000, 48000, 0) * 0.95);
    }
    // auto-pan: shape 3 swings both ways around the centre
    {
        BankSpec spec;
        spec.lfos = {lfo_entry(1, 3, 3, 1000, 200)};
        const Rendered r = render(song, make_bank(spec), 1.0);
        double most_left = 0, most_right = 0;
        for (size_t w = 0; w + 480 <= 48000; w += 480) {
            const double bal = rms(r.mix, w, w + 480, 1) - rms(r.mix, w, w + 480, 0);
            most_left = std::min(most_left, bal), most_right = std::max(most_right, bal);
        }
        CHECK(most_left < -0.05 && most_right > 0.05);
    }
    // vibrato: a square of 1 semitone (64 -> 256/256) every 200 ms
    {
        BankSpec spec;
        spec.lfos = {lfo_entry(1, 1, 0, 64, 200)};
        const Rendered r = render(song, make_bank(spec), 1.0);
        const double a = frequency(r.mix, 960, 8640, 48000), b = frequency(r.mix, 10560, 18240, 48000);
        const double hz_up = 1000 * std::exp2(1 / 12.0);
        CHECK((std::fabs(a - hz_up) < 3 && std::fabs(b - 1000) < 3) || (std::fabs(a - 1000) < 3 && std::fabs(b - hz_up) < 3));
    }
}

void test_state() {
    BankSpec spec;
    spec.lfos = {lfo_entry(1, 2, 2, -640, 100, 50, 100), lfo_entry(1, 3, 3, 1000, 200)};
    spec.attack = 20, spec.decay = 30, spec.sustain = 90;
    const Bytes bank_bytes = make_bank(spec);
    const Bytes song_bytes = make_song({cat({{0xAC, 1}, {0xA0, 5}, {0x99}, note(127, 0, 30), {0x92, 20}, note(100, 4, 40), {0x92, 30},
                                             {0xD7, 0x10, 0x00}, note(90, 7, 20), {0x92, 25}, {0x98}})});
    auto song = std::make_shared<Song>();
    auto bank = std::make_shared<Bank>();
    CHECK(song->parse(song_bytes.data(), song_bytes.size()));
    CHECK(bank->parse(bank_bytes.data(), bank_bytes.size()));
    Player whole(song, bank), first(song, bank), second(song, bank);
    std::vector<float> a(2 * 60000), b(2 * 60000);
    whole.render(a.data(), 60000);
    first.render(b.data(), 23456);
    std::vector<uint8_t> state = first.save_state();
    CHECK(second.load_state(state.data(), state.size()));
    CHECK(second.save_state() == state);
    second.render(b.data() + 2 * 23456, 60000 - 23456);
    bool same = true;
    for (size_t i = 0; i < a.size(); i++) same &= a[i] == b[i];
    CHECK(same);
    CHECK(second.frames_rendered() == 60000);
    // a state that does not fit is refused, the player left as it was
    std::vector<uint8_t> cut(state.begin(), state.end() - 3);
    CHECK(!second.load_state(cut.data(), cut.size()));
    CHECK(!second.load_state(nullptr, 0));
    const Bytes other_song = make_song({cat({{0xAC, 1}, {0x98}}), cat({{0x98}})});
    auto two = std::make_shared<Song>();
    CHECK(two->parse(other_song.data(), other_song.size()));
    Player other(two, bank);
    CHECK(!other.load_state(state.data(), state.size()));
    CHECK(second.frames_rendered() == 60000);
}

// A sound effect entry of a "sedl" file: the 0x30-byte header (ticks per quarter note at +2,
// track count at +6), its "trk " chunks and "eoc ".
Bytes make_se(const std::vector<Bytes>& tracks, uint16_t tpqn = 48) {
    Bytes b(0x30, 0);
    put16(b, 0, 1);
    put16(b, 2, tpqn);
    b[6] = uint8_t(tracks.size());
    b[7] = uint8_t(tracks.size());
    for (size_t i = 0; i < tracks.size(); i++) {
        Bytes body = {uint8_t(i + 1), uint8_t(i), 0, 0};
        body.insert(body.end(), tracks[i].begin(), tracks[i].end());
        const size_t at = b.size();
        chunk(b, "trk ", body);
        b[at + 8] = 4;  // the chunk's alignment, as the games store it
    }
    chunk(b, "eoc ", {});
    return b;
}

void test_sound_effects() {
    BankSpec spec;
    spec.loops = false;
    spec.frames = 3200;  // 0.1 s at 32 kHz
    spec.release = 10;
    const Bytes bank_bytes = make_bank(spec);
    auto bank = std::make_shared<Bank>();
    CHECK(bank->parse(bank_bytes.data(), bank_bytes.size()));
    // the menu sounds' shape: a one-shot note (duration 0xFFFFFF), then 0x95 waits for its end
    const Bytes one_shot = {127, uint8_t(0xC0 | 0x20 | 0), 0xFF, 0xFF, 0xFF};
    const Bytes se = make_se({cat({{0xE3, 0x7A}, {0xA8, 0x14, 0x00}, {0xAC, 1}, {0xE0, 0x7F}, {0xA0, 5}, one_shot,
                                   {0x92, 1}, {0x95, 0x8B}, {0x98}})});
    auto song = std::make_shared<Song>();
    std::string error;
    CHECK(song->parse_se(se.data(), se.size(), &error));
    CHECK(song->tracks().size() == 1 && song->ticks_per_beat() == 48 && song->tracks()[0].offset == 0x30 + 20);
    Bytes cut(se.begin(), se.begin() + 0x40);
    CHECK(!Song().parse_se(cut.data(), cut.size()));
    Bytes too_many = se;
    too_many[6] = 0;  // fewer tracks than chunks
    CHECK(!Song().parse_se(too_many.data(), too_many.size()));
    // a sample is found by where its data starts in the file (the address the driver gives a channel)
    const Sample* first = bank->sample(0);
    CHECK(first && bank->sample_at(first->offset) == first && !bank->sample_at(first->offset + 2));
    CHECK(first && first->offset >= 0x50 && first->offset < bank_bytes.size());
    PlayerOptions opt;
    opt.keep_notes = true;
    Player p(song, bank, opt);
    p.skip_to_first_note();
    std::vector<float> a(2 * 9600);
    p.render(a.data(), 9600);  // 0.2 s: the sample ends after 0.1 s, then the track goes on and ends
    CHECK(p.notes().size() == 1);
    CHECK(rms(a, 0, 4000, 0) > 0.02);
    CHECK(rms(a, 5500, 9600, 0) < 1e-4);
    CHECK(!p.sounding());
    CHECK(p.finished());  // 0x95 did not wait for the 0xFFFFFF ticks of the note
    // the call's volume (squared, as the other volume bytes) and pan, and the game stopping it
    auto looped_bank = std::make_shared<Bank>();
    BankSpec loops = spec;
    loops.loops = true;
    const Bytes looped_bytes = make_bank(loops);
    CHECK(looped_bank->parse(looped_bytes.data(), looped_bytes.size()));
    Player full(song, looped_bank), half(song, looped_bank), left(song, looped_bank);
    half.set_mix(64, 64);
    left.set_mix(127, 0);
    std::vector<float> f(2 * 4800), h(2 * 4800), l(2 * 4800);
    full.render(f.data(), 4800);
    half.render(h.data(), 4800);
    left.render(l.data(), 4800);
    const double ratio = rms(h, 1000, 4800, 0) / rms(f, 1000, 4800, 0);
    CHECK(std::fabs(ratio - (64.0 * 64.0) / (127.0 * 127.0)) < 0.01);
    CHECK(rms(l, 1000, 4800, 1) < 1e-4 && rms(l, 1000, 4800, 0) > rms(f, 1000, 4800, 0));
    CHECK(full.sounding());
    full.release_all();
    full.render(f.data(), 4800);
    CHECK(!full.sounding() && full.finished());
    // the driver's ticks: 24 ticks of the sequence after the first note come with the driver's
    // 100 Hz ticks, the counter taking a quarter note (500 000 us) off while it is over one
    PlayerOptions drv;
    drv.driver_ticks = true;
    drv.ds_timer_pitch = true;
    drv.keep_notes = true;
    drv.lfos = false;
    const Bytes two = make_se({cat({{0xAC, 1}, {0xA0, 5}, note(127, 0, 4), {0x92, 24}, note(127, 9, 4), {0x92, 4}, {0x98}})});
    auto two_song = std::make_shared<Song>();
    CHECK(two_song->parse_se(two.data(), two.size()));
    Player ticks(two_song, looped_bank, drv);
    std::vector<float> t(2 * 48000);
    ticks.render(t.data(), 48000);
    int driver = 0, seq = 0;
    for (long acc = 0; seq < 24; driver++) {
        acc += 480000;
        while (acc > 500000) acc -= 500000, seq++;
    }
    CHECK(ticks.notes().size() == 2);
    if (ticks.notes().size() == 2) CHECK(std::llabs(int64_t(ticks.notes()[1].frame) - driver * 480) <= 1);
    // the DS timer: key 69 (A) plays the 32 kHz sample at 32 000 x 2^(9/12), cut to a whole timer
    if (ticks.notes().size() == 2) {
        const double exact = 32000 * std::exp2(9 / 12.0), timer = std::floor(33513982.0 / 2 / exact);
        CHECK(std::fabs(ticks.notes()[1].hz - 33513982.0 / 2 / timer) < 1e-6);
    }
    // the mix is in the state
    std::vector<uint8_t> state = half.save_state();
    Player again(song, looped_bank);
    CHECK(again.load_state(state.data(), state.size()));
    std::vector<float> h2(2 * 2000), a2(2 * 2000);
    half.render(h2.data(), 2000);
    again.render(a2.data(), 2000);
    CHECK(h2 == a2);
}

}  // namespace

int main() {
    test_formats();
    test_adpcm();
    test_timing_and_pitch();
    test_loops_and_end();
    test_envelope_volume_pan();
    test_interpolation_and_reverb();
    test_following_the_game();
    test_lfos();
    test_state();
    test_sound_effects();
    if (g_failures) {
        std::printf("%d failed\n", g_failures);
        return 1;
    }
    std::printf("ok\n");
    return 0;
}
