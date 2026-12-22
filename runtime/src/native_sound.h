// Native music and sound effects (roadmap 4.9, step 4 of the native port study): IE1 and IE2's
// music and sound effects played by the engine's own sequencer and mixer instead of the DS
// sound channels (a sound effect is one entry of a "sedl" file: Song::parse_se).
//
// Both games play their music with the "DSE" sound driver of their sound middleware, which
// runs on the ARM9 next to the game: a track is a sequence ("smdl", M207.SMD) and a wave bank
// ("swdl", M207.SWD: samples, programs, key splits, envelopes), stored in
// data_iz/sound/<language>/sound.pkb (IE2) or sound.pb (IE1). The driver reads the sequence
// and programs the 16 DS channels note by note (arm7_sound.cpp plays them). These formats are
// not the NitroSDK's SSEQ/SBNK/SWAR: neither game uses the SDK sequencer.
//
// This file reads both formats and plays a sequence with its bank as the driver does, in the same
// whole numbers at the same ticks (checked on every sequence of both games against the driver's own
// code: tools/tests/dse_reference.py), then mixes the samples in floating point at any output rate,
// with band-limited (windowed sinc) interpolation and an optional reverb. It does not depend on
// the rest of the runtime, so it is tested on its own (tools/tests/cpp/native_sound_test.cpp,
// synthetic files only).
#pragma once
#include <array>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <vector>

namespace ntr::dse {

// (The driver plays every envelope, whatever the split's "on" byte says.)
struct Envelope {
    uint8_t mult = 0;      // 0: durations from the long table; else the short table times this
    uint8_t attack_level = 0, attack = 0, hold = 0, decay = 0, sustain = 127, decay2 = 127, release = 0;
};

struct Sample {
    uint16_t id = 0;       // its slot
    // Its own rate, in Hz: informative. The driver plays every sample at 32 728 Hz for key 60; the
    // splits' transpose and tuning make up for the sample's rate and root key.
    uint32_t rate = 0;
    bool adpcm = false;
    bool loops = false;
    uint32_t loop_start = 0;  // in samples
    std::vector<int16_t> pcm; // decoded (PCM8, PCM16 and IMA-ADPCM alike)
    uint32_t offset = 0;      // its data in the file: the bank's address plus this is the address
                              // the driver sets a channel up with
};

struct Split {
    uint8_t low_key = 0, high_key = 127, low_vel = 0, high_vel = 127;
    uint8_t bend_range = 2;
    uint16_t sample = 0;
    // The pitch, in 1/256 semitone: (key + transpose + coarse tune) x 256 + fine tune (unsigned).
    uint8_t fine_tune = 0;
    int8_t coarse_tune = 0;
    int8_t transpose = 0;
    uint8_t volume = 127, pan = 64;
    uint8_t key_group = 0;                  // see KeyGroup
    Envelope env;
};

// Which of the driver's 16 voices the splits of a group may use, how many at once (`id` 0: no
// limit), and their priority: a new note takes the least important voice in its range.
struct KeyGroup {
    uint8_t id = 0, max_voices = 255, priority = 8, low_voice = 0, high_voice = 255;
};

// A low-frequency oscillator of a program (the driver gives each new voice up to 4 of them):
// tremolo, vibrato, auto-pan. Read from the 16-byte entries after the program's header; the
// driver's own routines (IE2 BEEF 0x02047d54 sets one up, 0x02047f98 runs them every driver
// tick, 0x02048060-0x02048258 the 8 shapes) say what the fields mean.
struct Lfo {
    uint8_t mode = 0;          // +1: 0 off; 1 on, after its delay, fading in; 2-3 scaled by the
                               // track's modulation (none of the games' music uses them: full)
    uint8_t dest = 0;          // +2: 1 pitch (1/256 semitone), 2 volume, 3 pan
    uint8_t shape = 0;         // +3: 0-1 square, 2 triangle (0 to amplitude), 3 triangle (+-half),
                               // 4-5 saw up / down, 6-7 random
    int32_t amplitude = 0;     // +4, signed (a tremolo's is negative: it lowers the volume)
    uint16_t period_ms = 0;    // +8: half a cycle for the triangles, a cycle for the others
    uint16_t delay_ms = 0;     // +0x0A: after the key-on
    uint16_t fade_ms = 0;      // +0x0C: fade-in after the delay
};

struct Program {
    uint16_t id = 0;
    uint8_t volume = 127, pan = 64;
    std::array<Lfo, 4> lfos{};  // mode 0: switched off
    std::vector<Split> splits;
};

// A wave bank ("swdl").
class Bank {
public:
    bool parse(const uint8_t* data, size_t size, std::string* error = nullptr);
    const Sample* sample(uint16_t id) const;
    const Sample* sample_at(uint32_t offset) const;  // the sample whose data starts there
    const Program* program(uint16_t id) const;
    const KeyGroup& key_group(uint16_t index) const;  // the first one for an index past the last
    const std::string& name() const { return name_; }
    uint16_t id() const { return id_; }  // the sequences' bank events name it
    size_t sample_count() const { return samples_.size(); }
    size_t program_count() const { return programs_.size(); }

private:
    std::string name_;
    std::vector<Sample> samples_;    // sorted by id
    std::vector<Program> programs_;  // sorted by id
    std::vector<KeyGroup> key_groups_;
    uint16_t id_ = 0;
};

struct Track {
    uint8_t id = 0, channel = 0;
    uint32_t offset = 0;          // of the first event in the file
    std::vector<uint8_t> events;  // after the 4-byte preamble
};

// A sequence ("smdl"), or one sound effect of a "sedl" file (parse_se).
class Song {
public:
    bool parse(const uint8_t* data, size_t size, std::string* error = nullptr);
    // One entry of a "sedl" file (a sound effect), from its 0x30-byte header: ticks per quarter
    // note at +2, track count at +6, then its "trk " chunks (each aligned as its +8 says) up to
    // "eoc " (IE2 BEEF 0x02042994 reads them so). Track offsets count from the entry.
    bool parse_se(const uint8_t* entry, size_t size, std::string* error = nullptr);
    const std::string& name() const { return name_; }
    uint16_t ticks_per_beat() const { return tpqn_; }
    const std::vector<Track>& tracks() const { return tracks_; }

private:
    std::string name_;
    uint16_t tpqn_ = 48;
    std::vector<Track> tracks_;
};

// The number of bytes that follow event `code` (0x90-0xFF) in a track, -1 for an unknown event.
int event_length(uint8_t code);

// The driver's envelope durations, in milliseconds (its two tables: `mult` 0 uses the long one).
double envelope_ms(uint8_t param, uint8_t mult);

enum class Interpolation { kNearest, kLinear, kSinc };

struct PlayerOptions {
    double rate = 48000;                     // output rate, Hz
    Interpolation interpolation = Interpolation::kSinc;
    float reverb = 0;                        // wet level, 0 (off) to 1
    bool keep_notes = false;                 // from the start (see Player::notes)
    // The driver's tick runs on a timer of its own (about 100.01 Hz on the DS for a nominal 100).
    double tempo_scale = 1.0;
    bool lfos = true;                        // the programs' LFOs (tremolo, vibrato, auto-pan)
    std::function<void()> on_tick;           // after each driver tick (the comparisons)
};

// A note as the sequencer played it (for the comparisons with the emulated driver).
struct NoteEvent {
    uint64_t frame = 0;   // output frame it started at
    uint8_t track = 0, key = 0, velocity = 0;
    uint16_t program = 0;
    int32_t sample = -1;  // the sample a voice plays (-1: no key split for the note, or no voice)
    double hz = 0;        // its playback rate at that moment (the DS channel's timer)
    uint8_t volume = 0;   // the DS channel's volume at that moment, 0-127
    uint8_t pan = 64;
};

// What a DS channel would be playing (Player::channel_views).
struct ChannelView {
    bool busy = false;
    uint16_t sample = 0;
    int32_t timer = 0;
    uint8_t volume = 0, pan = 64;
    uint64_t start = 0;   // the frame its sound started at
};

// Plays a sequence with its bank exactly as the driver does (native_sound.cpp, "Player").
class Player {
public:
    Player(std::shared_ptr<const Song> song, std::shared_ptr<const Bank> bank, PlayerOptions options = {});
    ~Player();
    Player(const Player&) = delete;
    Player& operator=(const Player&) = delete;

    // Mixes `frames` interleaved stereo frames into `out` (overwritten), in [-1, 1] at full scale.
    void render(float* out, size_t frames);
    // Skips to the first note of the song (the time before it is dropped, events still apply).
    void skip_to_first_note();
    // All tracks ended (a looped song never ends) and nothing sounds.
    bool finished() const;
    uint64_t frames_rendered() const;
    const std::vector<NoteEvent>& notes() const;  // kept only when keep_notes(true)
    void keep_notes(bool keep);
    void set_reverb(float wet);
    void set_interpolation(Interpolation mode);
    void set_tempo_scale(double scale);
    void set_lfos(bool on);  // on by default; off: as before the driver's LFOs were known

    // What the game asks of the whole sequence, and slides: its volume 0-127 (a factor of the
    // tracks' volumes), its panning 0-127 (64: as written) and its pitch in 1/256 semitone.
    void set_mix(int volume, int pan, int pitch = 0);
    void set_tempo_rate(int rate);  // 0x100: the sequence's own tempo
    // The driver's counter (microseconds) and ticks of a sequence it is already playing.
    void set_driver_counter(int32_t us, uint32_t ticks);
    uint32_t driver_ticks() const;
    // The state of the driver's random numbers, which all its sequences share: what the next
    // random key, detune or LFO step comes from.
    void set_random_state(uint32_t state);
    // The driver shares its 16 voices between its sequences: how important the other sequences'
    // are (their priority << 16 | level; 0: free), so that a note finds the same voice, or none.
    void set_foreign_voices(const std::array<uint32_t, 16>& words);
    // Off: the game suspended the sequence, its sounds stop; on again: the held notes go on.
    void set_running(bool on);
    // The driver has just gone on with a suspended sequence, and counts `ticks` now: set_running(true)
    // and this tick. False when that is not its next one: it goes on without the notes held, to be
    // put where the driver is (seek_track).
    bool resume(uint32_t ticks);
    bool running() const;
    // The game stopped the sequence: its sounds and its tracks end.
    void stop();
    // The driver gave the channel of one of the sounds to another sequence: that sound ends. It
    // is found by where its sample starts in the bank's file and the frame it started at.
    bool cut_sound(uint32_t data_offset, uint64_t start, uint64_t tolerance);
    // Something still sounds.
    bool sounding() const;
    // The samples of the voices that sound and are not released yet.
    std::vector<uint16_t> held_samples() const;
    std::array<ChannelView, 16> channel_views() const;

    // The whole playing state (tracks, voices, envelopes, LFOs, tempo), for the savestates.
    // load_state() needs a player made with the same song and bank (it refers to samples and
    // programs by index); false when the state does not fit them.
    std::vector<uint8_t> save_state() const;
    bool load_state(const uint8_t* data, size_t size);

    // Following the game's own sequencer (arm7_sound.cpp): where each track is (an offset in
    // its events), and moving one there as if it had played up to it, silently; `wait`: the ticks
    // left until its next event (else a whole pause).
    size_t track_count() const;
    size_t track_position(size_t track) const;
    bool seek_track(size_t track, size_t pos);
    bool seek_track(size_t track, size_t pos, uint32_t wait);
    const Song& song() const;
    const Bank* bank() const;

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

// Every "smdl" and "swdl" file inside a sound pack (sound.pkb / sound.pb), by internal name
// ("M207.SMD"): offset and size in the pack.
struct PackEntry {
    std::string name;
    uint32_t offset = 0, size = 0;
};
std::vector<PackEntry> scan_pack(const uint8_t* data, size_t size);

}  // namespace ntr::dse
