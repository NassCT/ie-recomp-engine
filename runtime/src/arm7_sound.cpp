// High-level ARM7 sound driver: answers the NitroSDK SND command lists the ARM9 sends on
// PXI tag 7 and plays the 16 hardware channels they program.
//
// A command list is a chain of SNDCommand records in main RAM:
//   +0x00 next record (0 ends the list), +0x04 command id, +0x08..+0x17 four arguments.
// Once a list is done, the counter at +0 of the shared work area is incremented; the
// ARM9 polls it to know its commands went through.
//
// IE2 never starts the SDK sequencer: its own sequencer, on the ARM9, plays the notes of its
// music and sound effects channel by channel (setup and start commands), mostly IMA-ADPCM
// samples of the track's wave bank. Its streams (.SAD files: the videos' sound, jingles, the
// title theme) are decoded on the ARM9 into a stereo ring buffer of 2 x 1024 PCM16 samples
// that channels 8 (left) and 9 (right) loop at timer 0x200, one sample per mixed sample; an
// SND alarm every 512 samples (PXI message "index | id << 8") wakes the ARM9 to refill the
// half just played. Only the channel, capture, timer and alarm commands therefore do
// something; the sequencer-only ones are accepted silently and unknown ids are logged once.
//
// Mixing follows emulated time like the DS mixer: one stereo sample every 1024 bus cycles
// (kSoundHz, 32728.5 Hz), with the hardware's integer volume, panning and master volume
// stages (GBATEK, "DS Sound"). The samples of each frame are handed to the host at vblank.
#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdlib>
#include <map>
#include <memory>
#include <set>
#include <vector>

#include "native_sound.h"
#include "pxi.h"
#include "runtime.h"

namespace ntr {

struct MusicLoadState;
std::shared_ptr<MusicLoadState> music_load_track_slot(const std::string& name);
bool music_slot_ready(const MusicLoadState& slot);
std::shared_ptr<const MusicTrack> music_slot_take(const MusicLoadState& slot);

namespace {

constexpr uint32_t kSndTag = 7;
constexpr int kVoiceCount = 16;
constexpr int kCaptureCount = 2;
constexpr int kAlarmCount = 8;

constexpr uint32_t kTimerTicksPerSample = kBusCyclesPerSample / 2;  // channel timers tick at half the bus
constexpr uint32_t kTickCycles = 64;                                 // one OS tick = 64 bus cycles

// SND command ids handled here (the sequencer ones, 0-11, are not).
enum SndCommand : uint32_t {
    kCmdStartTimer = 12,
    kCmdStopTimer = 13,
    kCmdSetupPcm = 14,
    kCmdSetupPsg = 15,
    kCmdSetupNoise = 16,
    kCmdSetupCapture = 17,
    kCmdSetupAlarm = 18,
    kCmdChannelTimer = 19,
    kCmdChannelVolume = 20,
    kCmdChannelPan = 21,
    kCmdSurroundDecay = 22,
    kCmdMasterVolume = 23,
    kCmdMasterPan = 24,
    kCmdOutputSelector = 25,
    kCmdLockChannel = 26,
    kCmdUnlockChannel = 27,
    kCmdStopUnlocked = 28,
    kCmdSharedWork = 29,
    kCmdInvalidateSeq = 30,
    kCmdInvalidateBank = 31,
    kCmdInvalidateWave = 32,
    kCmdReadDriverInfo = 33,
};

enum SampleFormat : uint32_t { kPcm8 = 0, kPcm16 = 1, kAdpcm = 2, kPsg = 3 };

// The three structures below are written to savestates as raw bytes: their member
// types, order and initial values are part of the savestate format.
struct Voice {
    bool active = false;
    uint32_t format = kPcm8;
    uint32_t loop = 0;          // repeat mode: 0 manual, 1 loop, 2 one-shot
    uint32_t addr = 0;
    uint32_t loop_start = 0;    // in bytes
    uint32_t length = 0;        // in bytes, counted from loop_start
    uint32_t volume = 127, shift = 0, pan = 64;
    uint32_t timer = 0;         // period in 16.76 MHz ticks, as the SDK passes it
    uint32_t duty = 0;          // PSG duty, (duty + 1) / 8 high
    bool noise = false;

    int32_t index = 0;          // source position, in samples since the start (< 0: start delay)
    uint32_t ticks = 0;         // timer ticks since the sample at `index` began
    int32_t adpcm_sample = 0, adpcm_index = 0, adpcm_decoded = -1;  // ADPCM decoder
    int32_t loop_sample = 0, loop_index = 0;                         // decoder at the loop point
    bool loop_saved = false;
    int16_t recent[4] = {};     // the last 4 decoded ADPCM samples, sample k at [k & 3]
    uint32_t lfsr = 0x7FFF;     // noise generator
    uint32_t noise_steps = 0;
    int16_t noise_out = 0;
};

// The hardware starts a channel a few samples after its start bit is set (GBATEK, "Sound
// delayed Start"): PSG and noise after 1 sample, PCM after 3, ADPCM after 11 (3, plus 8 for
// the header word). The channel outputs nothing meanwhile.
int32_t start_delay(const Voice& v) { return v.format == kPsg ? 1 : v.format == kAdpcm ? 11 : 3; }

struct CaptureUnit {
    bool active = false;
    uint32_t addr = 0, length = 0;  // length in bytes
    bool pcm8 = false, loop = false, from_channel = false, add = false;
    uint32_t pos = 0;
};

struct SndAlarm {
    bool armed = false, running = false;
    uint64_t tick = 0, period = 0;  // OS ticks
    uint32_t id = 0;
    uint64_t next = 0;              // bus cycle of the next message
};

Voice g_voices[kVoiceCount];
CaptureUnit g_captures[kCaptureCount];
SndAlarm g_alarms[kAlarmCount];
uint32_t g_work_area = 0;       // SNDSharedWork in main RAM, 0 until the ARM9 gives it
uint32_t g_master_volume = 127;
uint64_t g_mixed_until = 0;     // bus cycle the mix has reached (a multiple of 1024)
std::vector<int16_t> g_frame_samples;  // interleaved L/R, emptied at each vblank
std::map<uint32_t, bool> g_reported;   // unknown command ids already logged

// Publishes the busy bits of channels (+8) and captures (+10) in the shared work area.
void publish_status() {
    if (g_work_area == 0) return;
    uint16_t voices = 0;
    for (int i = 0; i < kVoiceCount; i++) {
        if (g_voices[i].active) voices |= uint16_t(1u << i);
    }
    wr16(g_work_area + 8, voices);
    uint16_t captures = 0;
    if (g_captures[0].active) captures |= 1;
    if (g_captures[1].active) captures |= 2;
    wr16(g_work_area + 10, captures);
}

// --- IMA-ADPCM --------------------------------------------------------------------------

const int kIndexDelta[8] = {-1, -1, -1, -1, 2, 4, 6, 8};
const int16_t kStepSize[89] = {
    7,     8,     9,     10,    11,    12,    13,    14,    16,    17,    19,    21,    23,    25,    28,
    31,    34,    37,    41,    45,    50,    55,    60,    66,    73,    80,    88,    97,    107,   118,
    130,   143,   157,   173,   190,   209,   230,   253,   279,   307,   337,   371,   408,   449,   494,
    544,   598,   658,   724,   796,   876,   963,   1060,  1166,  1282,  1411,  1552,  1707,  1878,  2066,
    2272,  2499,  2749,  3024,  3327,  3660,  4026,  4428,  4871,  5358,  5894,  6484,  7132,  7845,  8630,
    9493,  10442, 11487, 12635, 13899, 15289, 16818, 18500, 20350, 22385, 24623, 27086, 29794, 32767};

// Applies one 4-bit code to an ADPCM decoder state.
void adpcm_step(int32_t& sample, int32_t& index, uint32_t code) {
    int32_t step = kStepSize[index];
    int32_t delta = step / 8;
    if (code & 1) delta += step / 4;
    if (code & 2) delta += step / 2;
    if (code & 4) delta += step;
    int32_t next = sample + ((code & 8) ? -delta : delta);
    sample = std::clamp(next, -0x7FFF, 0x7FFF);
    index = std::clamp(index + kIndexDelta[code & 7], 0, 88);
}

uint32_t adpcm_code(const Voice& v, int32_t k) {
    const uint8_t pair = rd8(v.addr + 4 + uint32_t(k) / 2);
    return (k & 1) ? uint32_t(pair >> 4) : uint32_t(pair & 15);
}

// Sample `n` of an ADPCM voice (counted after the 4-byte header). The decoder only moves
// forward (the last 4 samples stay at hand); a jump further back means the voice looped, so
// it restarts from the loop point state.
int16_t adpcm_fetch(Voice& v, int32_t n) {
    if (n < 0) return 0;
    if (n <= v.adpcm_decoded && n > v.adpcm_decoded - 4) return v.recent[n & 3];
    const uint32_t loop_point = v.loop_start > 4 ? (v.loop_start - 4) * 2 : 0;  // first sample of the loop
    if (n < v.adpcm_decoded) {
        v.adpcm_sample = v.loop_sample;
        v.adpcm_index = v.loop_index;
        v.adpcm_decoded = int32_t(loop_point) - 1;
        if (v.adpcm_decoded >= 0) v.recent[v.adpcm_decoded & 3] = int16_t(v.loop_sample);
        if (n == v.adpcm_decoded) return int16_t(v.adpcm_sample);
    }
    while (v.adpcm_decoded < n) {
        int32_t k = v.adpcm_decoded + 1;
        adpcm_step(v.adpcm_sample, v.adpcm_index, adpcm_code(v, k));
        v.adpcm_decoded = k;
        v.recent[k & 3] = int16_t(v.adpcm_sample);
        if (!v.loop_saved && uint32_t(k + 1) == loop_point) {
            v.loop_sample = v.adpcm_sample;
            v.loop_index = v.adpcm_index;
            v.loop_saved = true;
        }
    }
    return int16_t(v.adpcm_sample);
}

// --- channels ---------------------------------------------------------------------------

void voice_key_on(Voice& v) {
    v.active = true;
    v.index = -start_delay(v);
    v.ticks = 0;
    v.lfsr = 0x7FFF;
    v.noise_steps = 0;
    v.noise_out = 0;
    if (v.format != kAdpcm) return;
    uint32_t header = rd32(v.addr);  // initial sample (low half) and step index (bits 16-22)
    v.adpcm_sample = int16_t(header);
    v.adpcm_index = std::clamp(int32_t((header >> 16) & 0x7F), 0, 88);
    v.adpcm_decoded = -1;
    v.loop_saved = v.loop_start <= 4;
    v.loop_sample = v.adpcm_sample;
    v.loop_index = v.adpcm_index;
}

// Moves `v` on by one mixed sample: 512 ticks of its timer.
void voice_step(Voice& v) {
    const uint32_t period = v.timer != 0 ? v.timer : 0x10000;
    v.ticks += kTimerTicksPerSample;
    if (v.ticks < period) return;
    v.index += int32_t(v.ticks / period);
    v.ticks %= period;
}

// Square wave or noise at the current position (GBATEK, "PSG Sound"). A square period is 8
// samples, LOW first then (duty + 1) HIGH ones; duty 7 stays LOW. The noise is a 15-bit LFSR.
int32_t psg_output(Voice& v) {
    if (v.index < 0) return 0;
    if (!v.noise) {
        const uint32_t phase = uint32_t(v.index) & 7;
        return v.duty < 7 && phase >= 7 - v.duty ? 0x7FFF : -0x7FFF;
    }
    while (v.noise_steps <= uint32_t(v.index)) {
        v.noise_steps++;
        const bool carry = v.lfsr & 1;
        v.lfsr >>= 1;
        if (carry) v.lfsr ^= 0x6000;
        v.noise_out = carry ? -0x7FFF : 0x7FFF;
    }
    return v.noise_out;
}

// Samples before the loop point (`head`) and in all (`total`) of a PCM or ADPCM voice.
void wave_bounds(const Voice& v, uint32_t& head, uint32_t& total) {
    if (v.format == kAdpcm) {
        head = v.loop_start > 4 ? (v.loop_start - 4) * 2 : 0;
        total = head + v.length * 2;
    } else {
        uint32_t width = v.format == kPcm16 ? 2 : 1;
        head = v.loop_start / width;
        total = head + v.length / width;
    }
}

// The sample at the current position of a PCM or ADPCM voice. A voice that runs past its
// end loops or stops (and gives 0).
int32_t wave_output(Voice& v) {
    uint32_t head, total;
    wave_bounds(v, head, total);
    if (total == 0) {
        v.active = false;
        return 0;
    }
    if (v.index < 0) return 0;
    if (uint32_t(v.index) >= total) {
        if (v.loop != 1 || total <= head) {
            v.active = false;
            return 0;
        }
        v.index = int32_t(head + (uint32_t(v.index) - head) % (total - head));
    }
    const uint32_t index = uint32_t(v.index);
    if (v.format == kPcm8) return int8_t(rd8(v.addr + index)) << 8;
    if (v.format == kPcm16) return int16_t(rd16(v.addr + index * 2));
    return adpcm_fetch(v, int32_t(index));
}

// --- interpolation (an option; the DS has none) ------------------------------------------

int g_interpolation = 0;  // SoundInterpolation; a setting, not saved in savestates

// Sample `p` of a wave voice whose current sample is `v.index` (p from index - 1 to index + 2),
// without moving it: before the start 0, past the end the loop's start again or 0.
int32_t wave_sample(Voice& v, int64_t p) {
    uint32_t head, total;
    wave_bounds(v, head, total);
    if (p < 0 || total == 0) return 0;
    bool wrapped = false;
    if (p >= int64_t(total)) {
        if (v.loop != 1 || total <= head) return 0;
        p = head + (p - head) % (total - head);
        wrapped = true;
    }
    const uint32_t i = uint32_t(p);
    if (v.format == kPcm8) return int8_t(rd8(v.addr + i)) << 8;
    if (v.format == kPcm16) return int16_t(rd16(v.addr + i * 2));
    if (!wrapped) return adpcm_fetch(v, int32_t(i));
    // past the loop end: decode the loop's first samples from the saved state, aside
    int32_t sample = v.loop_sample, index = v.loop_index;
    for (uint32_t k = head; k <= i; k++) adpcm_step(sample, index, adpcm_code(v, int32_t(k)));
    return sample;
}

// The output of a wave voice between its current sample `s0` and the next ones, `frac` of
// the way to the next (0 <= frac < 1).
int32_t interpolate(Voice& v, int32_t s0, double frac) {
    const int32_t s1 = wave_sample(v, int64_t(v.index) + 1);
    if (g_interpolation == kInterpolationLinear) return s0 + int32_t(std::lround((s1 - s0) * frac));
    // cubic: Catmull-Rom spline through the samples before and after
    const int32_t s2 = wave_sample(v, int64_t(v.index) + 2);
    const int32_t sm = wave_sample(v, int64_t(v.index) - 1);
    const double t = frac;
    const double y = s0 + 0.5 * t * (s1 - sm + t * (2.0 * sm - 5.0 * s0 + 4.0 * s1 - s2 + t * (3.0 * (s0 - s1) + s2 - sm)));
    return std::clamp(int32_t(std::lround(y)), -0x8000, 0x7FFF);
}

// Writes one mixed sample to a capture buffer.
void capture_put(CaptureUnit& cap, int16_t sample) {
    if (!cap.active || cap.length == 0) return;
    if (cap.pcm8) {
        wr8(cap.addr + cap.pos, uint8_t(sample >> 8));
        cap.pos += 1;
    } else {
        wr16(cap.addr + cap.pos, uint16_t(sample));
        cap.pos += 2;
    }
    if (cap.pos < cap.length) return;
    cap.pos = 0;
    if (!cap.loop) cap.active = false;
}

// The 7-bit volume, panning and master factors: N/128, where 127 counts as 128.
int32_t factor(uint32_t n) { return n >= 127 ? 128 : int32_t(n); }

const int kShift[4] = {0, 1, 2, 4};  // the channel dividers

// A channel's volume and divider together, 0 to 128.
int32_t channel_level(const Voice& v) { return factor(v.volume) >> kShift[v.shift & 3]; }

// --- music replaced by mods (docs/modding/MODS.md, "Music") --------------------------------
//
// The game's sequencer plays a track's notes on the hardware channels, with the samples of
// the track's wave bank: a "swdl" file loaded in main RAM with its sequence, as stored in
// sound/<language>/sound.pkb (M207.SMD and M207.SWD). A channel set up with a sample inside a
// bank that a mod replaces (music/m207.wav) is muted, and the mod's track plays while channels
// of that bank do: it starts with the bank's first note, fades out a second after its last one,
// and resumes where it was if the bank plays again soon after. Not saved in savestates: after
// a load, the track starts again at the bank's next note.
//
// Streams (.SAD files: title theme, jingles, the videos' sound, voices) are replaced the same
// way, by file name (music/title.wav): the game opens the file, then plays it through its ring
// buffer on two channels (PCM16, looped) until it stops them. The mod's track plays from the
// start with them, loops only if the game's stream loops, and fades out at once when they stop.
//
// Native music ([audio] native_sound, native_sound.cpp) uses the same path: a channel set up
// with a sample of a music track's bank is muted, and the track's sequence and bank, read from
// main RAM where the game loaded them, are played by the native sequencer from the bank's first
// note (its first note too: the silence before it is skipped). A mod's WAV wins over it.
// Unlike a mod's track, it is saved in savestates and rewind states (native_music_state): after
// a load it goes on where it was, notes held and envelopes included.

constexpr uint32_t kSwdlMagic = 0x6C647773;  // "swdl"
constexpr uint32_t kSmdlMagic = 0x6C646D73;  // "smdl"
constexpr uint32_t kRamStart = 0x02000000, kRamEnd = 0x02400000;
constexpr uint32_t kBankHeaderSize = 0x30;   // magic, size (+8), 16-byte name (+0x20..+0x2F)
constexpr uint32_t kBankReach = 0x100000;    // how far before a sample its bank's header is looked for
constexpr uint32_t kSeqReach = 0x20000;
constexpr int kFadeIn = 330;                 // samples (10 ms)
constexpr int kIdleBeforeFade = 32728;       // 1 s without a note of the bank
constexpr int kFadeOut = 16364;              // 0.5 s
constexpr int kIdleBeforeForget = 3 * 32728; // then the track starts over at the bank's next note
constexpr int kStreamFadeOut = 4091;         // a stream's channels stopped: 0.125 s
constexpr int kFollowBlock = 655;            // native music: 20 ms blocks to follow the game's volume
constexpr double kFollowStep = 1.0 / 655;    // the gain moves by at most this much a sample (20 ms full range)

struct MusicPlayer {
    std::string name;
    std::shared_ptr<MusicLoadState> pending;  // lock-free atomic handoff from the background decoder
    std::shared_ptr<const MusicTrack> ready;  // published once decoded
    bool loaded = false;
    size_t pos = 0;        // in frames
    int gain = 0;          // 0 to kFadeOut
    int idle = 0;          // samples since a channel of the bank last sounded
    bool heard = false;    // a channel of the bank sounds in the current sample
    bool stream = false;   // a .SAD stream (else a sequenced track)
    bool loops = true;     // false: plays once (a stream that does not loop)
    int32_t start_volume = 0, volume = 0, level = 0;  // a stream's channels: level at the start, this sample, last heard
    std::shared_ptr<dse::Player> native;  // native music: the sequencer playing the track
    uint32_t bank_header = 0, seq_header = 0;  // its bank and sequence in main RAM
    std::vector<float> rendered;          // its next frames (interleaved), from `next`
    std::vector<float> levels;            // their voices' summed volume (dse::Player::render)
    size_t next = 0;
    // The game's own fades: the bank's channel volumes against the native voices' over a block
    // (kFollowBlock samples), and the gain that follows them.
    double game_sum = 0, native_sum = 0, follow = 1, follow_target = 1;
    int follow_count = 0;
    // The game's sequencer: the words of main RAM that point into each track's events (found
    // when the track starts, kept once they move), to keep the native tracks where the game's
    // are (sync_native).
    struct Pointer {
        uint32_t addr = 0, value = 0;
        int track = -1;
        bool moved = false;
    };
    std::vector<Pointer> pointers;
    std::vector<uint32_t> track_start, track_end;  // each track's events in main RAM
    std::vector<int> mismatch;                     // checks in a row the positions differed
    std::vector<uint8_t> held;                     // a track waiting for the game's to move
    std::vector<uint32_t> last_seen;               // the game's position at the last check
    uint32_t resyncs = 0;
};

bool g_music_on = false;                // a mod replaces music (or NTR_LOG_MUSIC asks for the names)
bool g_music_log = false;
bool g_native = false;                  // [audio] native_sound
bool g_native_reverb = false;           // [audio] native_reverb
std::map<std::string, bool> g_is_music; // bank name -> a music track's (its sequence is in RAM)
std::string g_voice_bank[kVoiceCount];  // the replaced bank each channel plays a sample of ("": none)
std::vector<MusicPlayer> g_players;
std::map<std::string, bool> g_unreadable;  // tracks whose WAV could not be read: the game's plays
std::string g_last_logged;
std::string g_stream;                  // the .SAD file the game opened last (lower case, no extension)
bool g_stream_loops = true;
std::vector<uint32_t> g_stream_ring;   // the ring buffer's addresses, as the channels play it

// The wave bank whose samples hold `addr`: its "swdl" header is the last one before `addr`.
// Returns the bank's name in lower case without its extension ("m207"), and whether its
// sequence ("smdl", same name) lies just before it, which makes it a music track.
std::string bank_at(uint32_t addr, bool& music, uint32_t* header = nullptr) {
    music = false;
    if (addr < kRamStart || addr >= kRamEnd) return {};
    const uint32_t max_header = (kRamEnd - kBankHeaderSize) & ~3u;
    const uint32_t floor = (addr - std::min(addr - kRamStart, kBankReach)) & ~3u;
    uint32_t p = std::min(addr & ~3u, max_header);
    for (;;) {
        if (rd32(p) == kSwdlMagic) {
            if (addr - p >= rd32(p + 8)) return {};  // after the end of the nearest bank: none
            std::string name;
            for (uint32_t k = 0; k < 16; k++) {
                const char ch = char(rd8(p + 0x20 + k));
                if (ch == '\0' || ch == '.') break;
                if (ch < ' ' || ch > '~') return {};
                name += char(std::tolower(static_cast<unsigned char>(ch)));
            }
            // the sequence: a "smdl" that ends before the bank, with the same name
            if (p - kRamStart >= kBankHeaderSize) {
                const uint32_t seq_floor = (p - std::min(p - kRamStart, kSeqReach)) & ~3u;
                for (uint32_t q = p - kBankHeaderSize;; q -= 4) {
                    if (rd32(q) == kSmdlMagic && rd32(q + 8) <= p - q) {
                        std::string seq;
                        for (uint32_t k = 0; k < 16; k++) {
                            const char ch = char(rd8(q + 0x20 + k));
                            if (ch == '\0' || ch == '.') break;
                            seq += char(std::tolower(static_cast<unsigned char>(ch)));
                        }
                        music = seq == name;
                        break;
                    }
                    if (q <= seq_floor || q - kRamStart < 4) break;
                }
            }
            if (header) *header = p;
            return name;
        }
        if (p <= floor || p - kRamStart < 4) break;
        p -= 4;
    }
    return {};
}

// IE1 loads a track's sequence apart from its bank (sound.pb: M01.SMD and M01.SWD, measured
// 1.2 MB apart in main RAM): true when a "smdl" named `name` is anywhere in main RAM. Only for
// the NTR_LOG_MUSIC log, once per bank name.
bool sequence_in_ram(const std::string& name) {
    for (uint32_t q = kRamStart; q + kBankHeaderSize <= kRamEnd; q += 4) {
        if (rd32(q) != kSmdlMagic) continue;
        std::string seq;
        for (uint32_t k = 0; k < 16; k++) {
            const char ch = char(rd8(q + 0x20 + k));
            if (ch == '\0' || ch == '.') break;
            seq += char(std::tolower(static_cast<unsigned char>(ch)));
        }
        if (seq == name) return true;
    }
    return false;
}

// The "smdl" named `name` in main RAM (its header address), 0 when there is none.
uint32_t sequence_address(const std::string& name) {
    for (uint32_t q = kRamStart; q + kBankHeaderSize <= kRamEnd; q += 4) {
        if (rd32(q) != kSmdlMagic) continue;
        std::string seq;
        for (uint32_t k = 0; k < 16; k++) {
            const char ch = char(rd8(q + 0x20 + k));
            if (ch == '\0' || ch == '.') break;
            seq += char(std::tolower(static_cast<unsigned char>(ch)));
        }
        if (seq == name) return q;
    }
    return 0;
}

// The name of the DSE file whose header is at `q` (lower case, without its extension).
std::string dse_name(uint32_t q) {
    std::string out;
    for (uint32_t k = 0; k < 16; k++) {
        const char ch = char(rd8(q + 0x20 + k));
        if (ch == '\0' || ch == '.') break;
        out += char(std::tolower(static_cast<unsigned char>(ch)));
    }
    return out;
}

// The sequence the driver plays with the bank `name` whose header is at `bank` (0 when there is
// none in main RAM). Most have the bank's name (M206.SMD with M206.SWD). The driver itself does
// not go by names: it keeps a list of the banks loaded, each with the id at +0x0E of its file
// (IE2 BEEF 0x02041d94; the list at 0x020fa1e8 + 0x664), and a sequence plays with the bank of
// its own id (+0x0E too). So a sequence of another name is the one with the bank's id: IE2's
// SR_000_D with SR_000, IE1's E01_EDIT with E01. Ids are shared within a group (every SR_ file
// has 0x0002), so one whose name starts with the bank's is taken first, else the only one.
uint32_t sequence_for_bank(uint32_t bank, const std::string& name) {
    if (const uint32_t q = sequence_address(name)) return q;
    if (bank < kRamStart || bank + kBankHeaderSize > kRamEnd) return 0;
    const uint16_t link = rd16(bank + 0x0E);
    uint32_t prefixed = 0, any = 0;
    int prefixed_count = 0, count = 0;
    for (uint32_t q = kRamStart; q + kBankHeaderSize <= kRamEnd; q += 4) {
        if (rd32(q) != kSmdlMagic || rd16(q + 0x0E) != link || rd32(q + 4) != 0) continue;
        count++;
        any = q;
        if (dse_name(q).rfind(name, 0) == 0) {
            prefixed_count++;
            prefixed = q;
        }
    }
    if (prefixed_count == 1) return prefixed;
    return count == 1 ? any : 0;
}

// Whether the bank `name` (header at `bank`) is a music track's: its sequence lies just before
// it (IE2), or is anywhere in main RAM (IE1), or has its id (sequence_for_bank). Looked up once
// per bank name.
bool is_music_bank(const std::string& name, bool next_to_it, uint32_t bank) {
    auto it = g_is_music.find(name);
    if (it != g_is_music.end()) return it->second;
    const bool music = next_to_it || sequence_for_bank(bank, name) != 0;
    g_is_music[name] = music;
    return music;
}

// A copy of the DSE file whose header is at `addr` in main RAM (its size is at +8).
std::vector<uint8_t> ram_file(uint32_t addr) {
    std::vector<uint8_t> out;
    if (addr < kRamStart || addr + 16 > kRamEnd) return out;
    const uint32_t size = rd32(addr + 8);
    if (size < 0x40 || size > kRamEnd - addr) return out;
    out.resize(size);
    for (uint32_t i = 0; i < size; i++) out[i] = rd8(addr + i);
    return out;
}

// The driver's tick timer: SND alarm 0, every `period` OS ticks (64 bus cycles each). The
// driver counts it as 100 Hz; on the DS it runs at 33513982 / 64 / period Hz (period 0x1474:
// 100.0106 Hz), so the game's music is that much faster than its tempo says. Measured: without
// this, the native music falls behind by about 1 ms every 10 s.
double driver_tempo_scale() {
    const SndAlarm& al = g_alarms[0];
    if (!al.armed || al.period < 3000 || al.period > 8000) return 1.0;
    return 33513982.0 / 64.0 / double(al.period) / 100.0;
}

// The player for the bank at `header` and the sequence at `seq` in main RAM; `from_first_note`:
// starts at the song's first note (else as the state given to load_state will say).
std::shared_ptr<dse::Player> native_player_at(uint32_t header, uint32_t seq, const std::string& name, uint32_t* seq_at,
                                              bool from_first_note) {
    const std::vector<uint8_t> bank_bytes = ram_file(header), song_bytes = ram_file(seq);
    auto bank = std::make_shared<dse::Bank>();
    auto song = std::make_shared<dse::Song>();
    std::string error;
    if (!bank->parse(bank_bytes.data(), bank_bytes.size(), &error) || !song->parse(song_bytes.data(), song_bytes.size(), &error)) {
        NTR_LOG("[music] %s: native music unavailable (%s), the game's track plays\n", name.c_str(), error.c_str());
        return nullptr;
    }
    dse::PlayerOptions opt;
    opt.rate = kSoundHz;
    opt.interpolation = dse::Interpolation::kSinc;
    opt.reverb = g_native_reverb ? 0.25f : 0.f;
    opt.tempo_scale = driver_tempo_scale();
    if (seq_at) *seq_at = seq;
    auto player = std::make_shared<dse::Player>(song, bank, opt);
    if (from_first_note) player->skip_to_first_note();
    return player;
}

// Native music: the sequencer for the track whose bank holds the sample at `addr`, from the
// sequence and bank the game loaded in main RAM; null when they cannot be read. `seq_at` gets
// the sequence's address.
// `bank_header` and `seq_at` get the addresses of the bank and the sequence.
std::shared_ptr<dse::Player> native_player(uint32_t addr, const std::string& name, uint32_t* seq_at = nullptr,
                                           uint32_t* bank_header = nullptr) {
    bool music = false;
    uint32_t header = 0;
    if (bank_at(addr, music, &header) != name || header == 0) return nullptr;
    const uint32_t seq = sequence_for_bank(header, name);
    if (seq == 0) return nullptr;
    if (bank_header) *bank_header = header;
    auto player = native_player_at(header, seq, name, seq_at, true);
    if (player) {
        NTR_LOG("[music] %s: native music, sequence %s (%zu tracks; bank at %08X, sequence at %08X, sample %08X, mixed sample %llu)\n",
                name.c_str(), dse_name(seq).c_str(), player->song().tracks().size(), header, seq, addr,
                (unsigned long long)(g_mixed_until / kBusCyclesPerSample));
    }
    return player;
}

// The words of main RAM that point into the native track's events: the game's track pointers
// are among them (the others never move and are dropped).
void find_pointers(MusicPlayer& pl, uint32_t seq, const dse::Song& song) {
    const size_t n = song.tracks().size();
    pl.track_start.assign(n, 0);
    pl.track_end.assign(n, 0);
    pl.mismatch.assign(n, 0);
    pl.held.assign(n, 0);
    pl.last_seen.assign(n, 0);
    for (size_t i = 0; i < n; i++) {
        pl.track_start[i] = seq + song.tracks()[i].offset;
        pl.track_end[i] = pl.track_start[i] + uint32_t(song.tracks()[i].events.size());
    }
    const uint32_t lo = pl.track_start.empty() ? 0 : pl.track_start.front();
    const uint32_t hi = pl.track_end.empty() ? 0 : pl.track_end.back();
    const uint32_t seq_end = seq + rd32(seq + 8);
    for (uint32_t q = kRamStart; q < kRamEnd; q += 4) {
        if (q >= seq && q < seq_end) continue;  // the sequence's own bytes
        const uint32_t v = rd32(q);
        if (v < lo || v > hi) continue;
        for (size_t i = 0; i < n; i++) {
            if (v >= pl.track_start[i] && v <= pl.track_end[i]) {
                pl.pointers.push_back({q, v, int(i), false});
                break;
            }
        }
        if (pl.pointers.size() >= 512) break;
    }
}

// Once a frame: each native track where the game's is. A track whose position differs for 3
// checks in a row (50 ms; the driver's 10 ms ticks and ours only differ briefly) is moved to the
// game's; if the game's track did not move meanwhile (the game paused its music), the native one
// waits for it.
void sync_native(MusicPlayer& pl) {
    std::vector<int32_t> game(pl.track_start.size(), -1);
    for (MusicPlayer::Pointer& ptr : pl.pointers) {
        if (ptr.track < 0) continue;
        const uint32_t v = rd32(ptr.addr);
        const size_t t = size_t(ptr.track);
        if (v != ptr.value) {
            if (v < pl.track_start[t] || v > pl.track_end[t]) {  // not this track's pointer
                ptr.track = -1;
                continue;
            }
            ptr.moved = true;
            ptr.value = v;
        }
        if (ptr.moved && game[t] < 0) game[t] = int32_t(v - pl.track_start[t]);
    }
    for (size_t t = 0; t < game.size(); t++) {
        if (game[t] < 0) continue;
        const uint32_t pos = uint32_t(game[t]);
        const bool game_moved = pos != pl.last_seen[t];
        pl.last_seen[t] = pos;
        if (pl.held[t]) {
            if (!game_moved) continue;
            pl.held[t] = 0;  // the game's track goes on: the native one from there
            pl.native->seek_track(t, pos);
            continue;
        }
        if (pl.native->track_position(t) == pos) {
            pl.mismatch[t] = 0;
            continue;
        }
        if (++pl.mismatch[t] < 3) continue;
        pl.mismatch[t] = 0;
        if (pl.native->seek_track(t, pos)) {
            pl.resyncs++;
            if (!game_moved) {
                pl.held[t] = 1;
                pl.native->hold_track(t);
            }
            if (g_music_log) NTR_LOG("[music] %s: track %zu follows the game's (event %u)\n", pl.name.c_str() + 1, t, pos);
        }
    }
}

// --- native sound effects ([audio] native_sound) ----------------------------------------
//
// A sound effect is one entry of a "sedl" file (2D_000.SED: menus, SY_001.SED: system sounds,
// 3D_xxx.SED: a scene's sounds), played with the wave bank of the same name ("swdl") that the
// game loads next to it. The driver plays it on one of its sound effect players: 4 blocks tagged
// "eseq" on the heap (IE2 BEEF: allocated by 0x02042e1c, listed from 0x020fa1e8 + 0x66C), which
// 0x02043168 (the game's "play this sound": id, then options) fills in:
//   +0x04 u8   playing (0 once its tracks ended or the game stopped it)
//   +0x0F u8   track count;  +0x1C the "sedl" file;  +0x20 the entry;  +0x24 its channel group
//   +0x28 u32  the id: the file's id (+0x0E of the "sedl", e.g. 0x0A00) and the entry's index << 16
//   +0x30 u32  the driver's tick count when it started (a new start of the same sound differs)
//   +0x3C u32  its sequence counter (microseconds; see dse::PlayerOptions::driver_ticks)
//   +0xA8      the tracks, 0x5C bytes each: +0x18 the first event, +0x1C the next one
//   group +0x07 the pan asked for (64: as written), +0x08 the volume (the game's volume, slid
//   by the call's options 0x020423b8, times the sound's volume class, over 127)
// No hook is needed: when the driver sets a channel up with a sample of a sound effect bank,
// the channel is muted; when it starts it (the sound's first note, the very tick the driver
// started the sound), the players are read and each new sound gets a native player from its
// first note. Once a frame, each native sound takes the volume and pan of the game's, follows
// its tracks (as the music, sync_native) and is released when the game's player stops.

constexpr uint32_t kSedlMagic = 0x6C646573;  // "sedl"
constexpr uint32_t kEseqMagic = 0x71657365;  // "eseq"
constexpr uint32_t kSePlayerSize = 0x570;    // between two players' blocks
constexpr uint32_t kSeTrackStride = 0x5C;
constexpr int kSfxBlock = 64;                // frames rendered at a time (2 ms)

struct SfxSound {
    uint32_t player = 0;                      // the driver's player (its data, after the tag)
    uint32_t start_tick = 0, entry = 0, sed = 0, bank_header = 0, id = 0;
    std::shared_ptr<dse::Player> native;
    std::vector<float> rendered;              // its next frames (interleaved), from `next`
    size_t next = 0;
    bool stopping = false;                    // the game's player stopped: its notes are released
    std::vector<int32_t> mismatch;            // per track, checks in a row the positions differed
    std::vector<uint32_t> last_seen;          // the game's position at the last check
    uint64_t first_sample = 0;                // the output sample it started at (NTR_LOG_MUSIC)
    int volume = 127;                         // the game's volume for it (se_mix)
    size_t notes_logged = 0;
};

std::vector<SfxSound> g_sfx;
std::vector<uint32_t> g_se_players;           // the driver's players found ("eseq" + 0x10)
bool g_se_searched = false;
uint64_t g_sfx_started = 0, g_sfx_resyncs = 0;

// Which parts are native: [audio] native_sound plays both the music and the sound effects
// natively; for the comparisons, NTR_NATIVE_SOUND=music or =sfx keeps the other part on the
// channels, and =mute / =sfxmute play the native part silent (compare_native_sound.py).
struct NativeParts {
    bool music = true, sfx = true, mute_music = false, mute_sfx = false;
};
const NativeParts& native_parts() {
    static const NativeParts parts = [] {
        NativeParts p;
        const char* e = std::getenv("NTR_NATIVE_SOUND");
        const std::string v = e ? e : "";
        if (v == "music") p.sfx = false;
        if (v == "sfx" || v == "sfxmute") p.music = false;
        if (v == "mute") p.mute_music = p.mute_sfx = true;
        if (v == "sfxmute") p.mute_sfx = true;
        return p;
    }();
    return parts;
}

bool sfx_native_on() { return g_native && native_parts().sfx; }

// The driver's sound effect players: the "eseq" blocks of the heap, looked for once (and again
// if one of them is gone).
const std::vector<uint32_t>& se_players() {
    bool valid = g_se_searched;
    for (uint32_t p : g_se_players) valid &= rd32(p - 0x10) == kEseqMagic;
    if (valid) return g_se_players;
    g_se_searched = true;
    g_se_players.clear();
    for (uint32_t q = kRamStart; q + kSePlayerSize <= kRamEnd; q += 4) {
        if (rd32(q) != kEseqMagic || rd32(q + 4) != 2) continue;  // the heap's tag, not the code's literal
        const uint32_t sed = rd32(q + 0x10 + 0x1C);
        if (sed != 0 && (sed < kRamStart || sed >= kRamEnd)) continue;
        g_se_players.push_back(q + 0x10);
        if (g_se_players.size() >= 16) break;
    }
    if (g_music_log) NTR_LOG("[sfx] %zu sound effect players found\n", g_se_players.size());
    return g_se_players;
}

// The DSE file with this magic and name in main RAM (its header address), 0 when there is none.
uint32_t dse_file_named(uint32_t magic, const std::string& name) {
    for (uint32_t q = kRamStart; q + kBankHeaderSize <= kRamEnd; q += 4) {
        if (rd32(q) == magic && rd32(q + 4) == 0 && dse_name(q) == name) return q;
    }
    return 0;
}

// The bank `name` (header at `bank`) holds sound effects: a "sedl" of the same name ends just
// before it, as IE2 loads them (2D_000.SED, then 2D_000.SWD), or is elsewhere in main RAM (IE1
// loads them apart: SY_001.SWD before SY_001.SED). Looked up once per bank.
bool is_se_bank(const std::string& name, uint32_t bank) {
    static std::map<uint32_t, std::pair<std::string, bool>> known;  // header -> name, answer
    auto it = known.find(bank);
    if (it != known.end() && it->second.first == name) return it->second.second;
    bool se = false;
    if (bank >= kRamStart + kBankHeaderSize) {
        const uint32_t floor = (bank - std::min(bank - kRamStart, kSeqReach)) & ~3u;
        for (uint32_t q = bank - 4; q > floor; q -= 4) {
            if (rd32(q) == kSedlMagic && rd32(q + 4) == 0) {
                se = rd32(q + 8) <= bank - q && dse_name(q) == name;
                break;
            }
            if (rd32(q) == kSwdlMagic || rd32(q) == kSmdlMagic) break;
        }
        if (!se) se = dse_file_named(kSedlMagic, name) != 0;
    }
    known[bank] = {name, se};
    return se;
}

// The wave bank of the "sedl" at `sed`: the "swdl" of the same name, right after it (IE2) or
// elsewhere in main RAM (IE1; the last one found is kept while it is still there).
uint32_t se_bank_of(uint32_t sed) {
    if (sed < kRamStart || sed + kBankHeaderSize > kRamEnd) return 0;
    const std::string name = dse_name(sed);
    const uint32_t end = sed + rd32(sed + 8);
    for (uint32_t q = (end + 3) & ~3u; q < end + 0x40 && q + kBankHeaderSize <= kRamEnd; q += 4) {
        if (rd32(q) == kSwdlMagic && dse_name(q) == name) return q;
    }
    static std::map<std::string, uint32_t> found;
    auto it = found.find(name);
    if (it != found.end() && rd32(it->second) == kSwdlMagic && rd32(it->second + 4) == 0 && dse_name(it->second) == name)
        return it->second;
    const uint32_t q = dse_file_named(kSwdlMagic, name);
    if (q) found[name] = q;
    return q;
}

// Banks already read, by address (a bank of the same name, size and bytes is not read again).
std::shared_ptr<const dse::Bank> se_bank(uint32_t header) {
    struct Cached {
        uint32_t size = 0;
        uint64_t hash = 0;
        std::shared_ptr<const dse::Bank> bank;
    };
    static std::map<uint32_t, Cached> cache;
    const std::vector<uint8_t> bytes = ram_file(header);
    if (bytes.empty()) return nullptr;
    uint64_t hash = 0xcbf29ce484222325ull;
    for (uint8_t b : bytes) hash = (hash ^ b) * 0x100000001b3ull;
    Cached& c = cache[header];
    if (c.bank && c.size == bytes.size() && c.hash == hash) return c.bank;
    auto bank = std::make_shared<dse::Bank>();
    std::string error;
    if (!bank->parse(bytes.data(), bytes.size(), &error)) {
        NTR_LOG("[sfx] %s: bank unreadable (%s), its sounds stay on the channels\n", dse_name(header).c_str(), error.c_str());
        c.bank.reset();
        return nullptr;
    }
    c = {uint32_t(bytes.size()), hash, bank};
    if (g_music_log)  // for compare_native_sound.py: the samples of this bank are sound effects'
        NTR_LOG("[sfx] bank %s at %08X, %u bytes\n", dse_name(header).c_str(), header, uint32_t(bytes.size()));
    return c.bank;
}

// `addr` is where a sample of the sound effect bank at `header` starts (not a stream's ring buffer
// that the game put over an old bank: IE1's title screen).
bool is_se_sample(uint32_t header, uint32_t addr) {
    const auto bank = se_bank(header);
    if (!bank || addr < header) return false;
    return bank->sample_at(addr - header) != nullptr;
}

// The game's position in track `t` of the player `p` (an offset in its events), -1 if unknown.
int64_t se_track_position(uint32_t p, size_t t) {
    const uint32_t tr = p + 0xA8 + uint32_t(t) * kSeTrackStride;
    const uint32_t first = rd32(tr + 0x18), at = rd32(tr + 0x1C);
    if (first < kRamStart || at < first || at - first > 0x10000) return -1;
    return int64_t(at - first);
}

// A native player for the sound the driver's player `p` just started; null when it cannot be
// read (the sound then stays on the channels).
std::shared_ptr<dse::Player> se_native(uint32_t p, uint32_t sed, uint32_t entry, uint32_t& bank_header) {
    bank_header = se_bank_of(sed);
    if (bank_header == 0) return nullptr;
    auto bank = se_bank(bank_header);
    if (!bank) return nullptr;
    const uint32_t sed_end = sed + rd32(sed + 8);
    if (entry < sed || entry >= sed_end) return nullptr;
    std::vector<uint8_t> bytes(std::min<uint32_t>(sed_end - entry, 0x4000));
    for (size_t i = 0; i < bytes.size(); i++) bytes[i] = rd8(entry + uint32_t(i));
    auto song = std::make_shared<dse::Song>();
    std::string error;
    if (!song->parse_se(bytes.data(), bytes.size(), &error) || song->tracks().size() != rd8(p + 0x0F)) {
        if (g_music_log) NTR_LOG("[sfx] %s %08X: sound unreadable (%s)\n", dse_name(sed).c_str(), rd32(p + 0x28), error.c_str());
        return nullptr;
    }
    dse::PlayerOptions opt;
    opt.rate = kSoundHz;
    opt.interpolation = dse::Interpolation::kSinc;
    opt.max_voices = 16;
    opt.tempo_scale = driver_tempo_scale();
    opt.driver_ticks = true;
    opt.ds_timer_pitch = true;
    opt.keep_notes = g_music_log;  // its notes in the log (the first may play as it is made)
    return std::make_shared<dse::Player>(song, bank, opt);
}

// The volume and pan the game gives player `p`'s sound now (its channel group).
void se_mix(uint32_t p, int& volume, int& pan, int& pitch) {
    const uint32_t group = rd32(p + 0x24);
    volume = 127;
    pan = 64;
    pitch = 0;
    if (group < kRamStart || group >= kRamEnd) return;
    volume = std::clamp<int>(int8_t(rd8(group + 8)), 0, 127);
    pan = std::clamp<int>(int8_t(rd8(group + 7)), 0, 127);
    pitch = int16_t(rd16(group + 4));
}

// A channel of a sound effect bank starts: the sounds the driver started since are given
// native players, from their first note (this one). Returns whether a playing sound has the
// channel's bank (if none does, the channel is not muted: the game's own sound plays).
bool sfx_key_on(int ch) {
    const std::string bank = g_voice_bank[ch].substr(1);
    bool covered = false;
    for (uint32_t p : se_players()) {
        if (rd8(p + 4) == 0) continue;
        const uint32_t sed = rd32(p + 0x1C), entry = rd32(p + 0x20), tick = rd32(p + 0x30);
        if (sed < kRamStart || sed >= kRamEnd) continue;
        const bool same_bank = dse_name(sed) == bank;
        bool known = false;
        for (SfxSound& s : g_sfx) {
            if (s.player != p) continue;
            if (!s.stopping && s.start_tick == tick && s.entry == entry) known = true;
            else if (!s.stopping) {  // the player started another sound: the old one is released
                s.native->release_all();
                s.stopping = true;
            }
        }
        if (known) {
            covered |= same_bank;
            continue;
        }
        // Not sounding yet (the sound's first note is still to come): wait for its key-on.
        bool begun = false;
        for (size_t t = 0, n = rd8(p + 0x0F); t < n && t < 8; t++) begun |= se_track_position(p, t) > 0;
        if (!begun) continue;
        SfxSound s;
        s.player = p;
        s.start_tick = tick;
        s.entry = entry;
        s.sed = sed;
        s.id = rd32(p + 0x28);
        s.native = se_native(p, sed, entry, s.bank_header);
        if (!s.native) continue;
        s.native->skip_to_first_note();
        // The driver may give it no channel (they are all taken by sounds of a higher priority):
        // it starts when one of its first notes is the sample this channel was set up with.
        if (same_bank) {
            const dse::Bank* b = s.native->bank();
            bool keyed = false;
            for (uint16_t id : s.native->held_samples()) {
                const dse::Sample* smp = b ? b->sample(id) : nullptr;
                keyed |= smp && s.bank_header + smp->offset == g_voices[ch].addr;
            }
            if (!keyed) continue;
        } else {
            continue;  // its own channel's key-on starts it
        }
        s.native->set_driver_counter(rd32(p + 0x3C));  // the driver's own, this tick
        s.first_sample = g_mixed_until / kBusCyclesPerSample;
        int volume = 127, pan = 64, pitch = 0;
        se_mix(p, volume, pan, pitch);
        s.native->set_mix(volume, pan, pitch);
        s.volume = volume;
        s.mismatch.assign(s.native->track_count(), 0);
        s.last_seen.assign(s.native->track_count(), 0);
        if (g_music_log)
            NTR_LOG("[sfx] %s %04X:%u native (bank at %08X, %u bytes; volume %d, pan %d, pitch %d, sample %llu)\n",
                    dse_name(sed).c_str(), s.id & 0xFFFF, s.id >> 16, s.bank_header, rd32(s.bank_header + 8), volume, pan, pitch,
                    (unsigned long long)(g_mixed_until / kBusCyclesPerSample));
        g_sfx_started++;
        covered |= same_bank;
        g_sfx.push_back(std::move(s));
    }
    return covered;
}

// Once a frame: each native sound takes its volume and pan, follows the game's tracks and is
// released when the game's player stops it (or plays another sound).
void sfx_update() {
    for (SfxSound& s : g_sfx) {
        if (s.stopping) continue;
        const uint32_t p = s.player;
        if (rd8(p + 4) == 0 || rd32(p + 0x30) != s.start_tick || rd32(p + 0x20) != s.entry) {
            s.native->release_all();
            s.stopping = true;
            continue;
        }
        int volume = 127, pan = 64, pitch = 0;
        se_mix(p, volume, pan, pitch);
        s.native->set_mix(volume, pan, pitch);
        s.volume = volume;
        for (size_t t = 0; t < s.native->track_count(); t++) {
            const int64_t game = se_track_position(p, t);
            if (game < 0) continue;
            const uint32_t pos = uint32_t(game);
            const bool moved = pos != s.last_seen[t];
            s.last_seen[t] = pos;
            if (s.native->track_position(t) == pos || !moved) {  // in step, or the game's waits
                s.mismatch[t] = 0;
                continue;
            }
            if (++s.mismatch[t] < 3) continue;
            s.mismatch[t] = 0;
            if (s.native->seek_track(t, pos)) g_sfx_resyncs++;
        }
    }
    std::erase_if(g_sfx, [](const SfxSound& s) { return (s.stopping || s.native->finished()) && !s.native->sounding(); });
}

// Adds the native sounds' next sample to the mix (16.8 fixed point, as the channels).
void sfx_mix(int64_t& sum_l, int64_t& sum_r) {
    const double scale = native_parts().mute_sfx ? 0.0 : 32768.0 * 256.0;
    for (SfxSound& s : g_sfx) {
        if (s.next * 2 >= s.rendered.size()) {
            s.rendered.resize(kSfxBlock * 2);
            s.native->render(s.rendered.data(), kSfxBlock);
            s.next = 0;
            if (g_music_log) {  // its notes, for compare_native_sound.py
                const std::vector<dse::NoteEvent>& notes = s.native->notes();
                for (; s.notes_logged < notes.size(); s.notes_logged++) {
                    const dse::NoteEvent& n = notes[s.notes_logged];
                    const double mix = double(s.volume) * s.volume / (127.0 * 127.0);  // as set_mix
                    NTR_LOG("[sfx] note %s %d %.3f %.4f %u @%llu\n", dse_name(s.sed).c_str(), n.sample, n.hz, n.gain * mix,
                            unsigned(n.pan), (unsigned long long)(s.first_sample + n.frame));
                }
            }
        }
        sum_l += int64_t(std::lround(s.rendered[s.next * 2] * scale));
        sum_r += int64_t(std::lround(s.rendered[s.next * 2 + 1] * scale));
        s.next++;
    }
}

// Decodes music/<name>.wav on the shared joinable music loader thread (mod_music.cpp) and
// publishes completion through a lock-free atomic slot.
std::shared_ptr<MusicLoadState> load_track(const std::string& name) { return music_load_track_slot(name); }

// Channel `ch` (set up as `v`) plays the stream's ring buffer: a looped PCM16 sample outside
// the wave banks, the first ones after the file was opened, or at the same address.
bool plays_stream(const Voice& v) {
    if (g_stream.empty() || v.format != kPcm16 || v.loop != 1) return false;
    if (std::find(g_stream_ring.begin(), g_stream_ring.end(), v.addr) != g_stream_ring.end()) return true;
    if (g_stream_ring.size() >= 2) return false;
    g_stream_ring.push_back(v.addr);
    return true;
}

// Channel `ch` is set up to play the sample at `addr`.
void music_setup(int ch, uint32_t addr) {
    g_voice_bank[ch].clear();
    if (!g_music_on && !g_native) return;
    bool music = false;
    uint32_t header = 0;
    const std::string name = bank_at(addr, music, &header);
    if (name.empty() && plays_stream(g_voices[ch])) {
        if (mods_music_exists(g_stream) && !g_unreadable.count("\x01" + g_stream)) g_voice_bank[ch] = "\x01" + g_stream;
        return;
    }
    if (g_music_log) {  // each bank once, then each change of music track
        static std::map<std::string, bool> seen;  // bank name -> it is a music track
        static std::set<std::string> logged;
        static int misses = 0;
        if (!name.empty()) {
            if (!seen.count(name)) seen[name] = music || sequence_in_ram(name);
            music = seen[name];
        }
        if (name.empty() && misses < 8) {
            misses++;
            NTR_LOG("[music] channel %d: sample %08X is in no wave bank\n", ch, addr);
        } else if (!name.empty() && (!logged.count(name) || (music && name != g_last_logged))) {
            logged.insert(name);
            NTR_LOG("[music] %s: %s%s\n", name.c_str(), music ? "music track" : "sound bank",
                    mods_music_exists(name) ? ", replaced by a mod" : "");
            if (music) g_last_logged = name;
        }
    }
    if (!name.empty() && mods_music_exists(name) && !g_unreadable.count(name)) {
        g_voice_bank[ch] = name;
    } else if (g_native && native_parts().music && !name.empty() && is_music_bank(name, music, header) &&
               !g_unreadable.count("\x02" + name)) {
        g_voice_bank[ch] = "\x02" + name;  // native music
    } else if (sfx_native_on() && !name.empty() && !music && is_se_bank(name, header) && !se_players().empty() &&
               is_se_sample(header, addr)) {
        g_voice_bank[ch] = "\x03" + name;  // a native sound effect
    }
}

// Channel `ch` starts: the mod's track starts too, or comes back. A stream's track is named
// "\x01<file>" in g_voice_bank and g_players, apart from the sequenced tracks.
void music_key_on(int ch) {
    const std::string& name = g_voice_bank[ch];
    if (name.empty()) return;
    if (name[0] == '\x03') {  // a sound effect: no native sound has its bank, the game's plays
        if (!sfx_key_on(ch)) g_voice_bank[ch].clear();
        return;
    }
    for (MusicPlayer& pl : g_players) {
        if (pl.name == name) {
            pl.idle = 0;
            return;
        }
    }
    MusicPlayer pl;
    pl.name = name;
    if (name[0] == '\x02') {  // native music
        uint32_t seq = 0;
        pl.native = native_player(g_voices[ch].addr, name.substr(1), &seq, &pl.bank_header);
        pl.seq_header = seq;
        if (pl.native) find_pointers(pl, seq, pl.native->song());
        if (!pl.native) {
            g_unreadable[name] = true;
            for (std::string& bank : g_voice_bank) {
                if (bank == name) bank.clear();
            }
            return;
        }
        pl.loaded = true;
        g_players.push_back(std::move(pl));
        return;
    }
    pl.stream = name[0] == '\x01';
    pl.loops = !pl.stream || g_stream_loops;
    pl.start_volume = channel_level(g_voices[ch]);
    const std::string file = pl.stream ? name.substr(1) : name;
    NTR_LOG("[music] %s: the mod's track starts\n", file.c_str());
    pl.pending = load_track(file);
    g_players.push_back(std::move(pl));
}

// Polls pending background decodes via lock-free atomic acquire loads once per mix block,
// avoiding any synchronization inside the 32,728 Hz sample loop.
void music_poll_pending() {
    for (MusicPlayer& pl : g_players) {
        if (pl.loaded || !pl.pending || pl.native) continue;
        if (!music_slot_ready(*pl.pending)) continue;
        pl.ready = music_slot_take(*pl.pending);
        pl.pending.reset();
        pl.loaded = true;
    }
}

// Adds the mod tracks' next sample to the mix (16.8 fixed point, as the channels).
void music_mix(int64_t& sum_l, int64_t& sum_r) {
    for (size_t i = 0; i < g_players.size();) {
        MusicPlayer& pl = g_players[i];
        const int32_t game_volume = pl.heard ? pl.volume : 0;  // native music: the bank's channels this sample
        pl.idle = pl.heard ? 0 : pl.idle + 1;
        if (pl.heard) pl.level = pl.volume;  // stopped: the fade goes on from the last volume
        pl.heard = false;
        pl.volume = 0;
        if (pl.idle >= kIdleBeforeForget) {
            g_players.erase(g_players.begin() + ptrdiff_t(i));
            continue;
        }
        i++;
        if (pl.stream && pl.idle > 0 && pl.gain == 0) {  // a stream is over once stopped and faded
            g_players.erase(g_players.begin() + ptrdiff_t(i - 1));
            i--;
            continue;
        }
        const bool fading = pl.idle >= (pl.stream ? 1 : kIdleBeforeFade);
        if (fading && pl.gain == 0) continue;  // silent: keeps its place
        if (!pl.loaded) continue;
        if (pl.native) {
            pl.gain = fading ? std::max(0, pl.gain - 1) : kFadeOut;  // starts with its first note: no fade-in
            if (pl.next * 2 >= pl.rendered.size()) {
                pl.rendered.resize(256 * 2);
                pl.levels.resize(256);
                pl.native->render(pl.rendered.data(), 256, pl.levels.data());
                pl.next = 0;
            }
            float l = pl.rendered[pl.next * 2], r = pl.rendered[pl.next * 2 + 1];
            // The game fades or stops its music by lowering its channels: over each block, the
            // channels' volume against the native voices' gives the share to keep. Measured equal
            // within a few percent while the game plays normally (compare_native_sound.py), so
            // only a clear drop is followed; the gain moves smoothly towards it.
            pl.game_sum += game_volume / 128.0;
            pl.native_sum += pl.levels[pl.next];
            if (++pl.follow_count >= kFollowBlock) {
                if (pl.native_sum > 0.02 * kFollowBlock || pl.game_sum < 0.002 * kFollowBlock) {
                    const double ratio = pl.native_sum > 1e-9 ? pl.game_sum / pl.native_sum : 0.0;
                    pl.follow_target = ratio < 0.85 ? std::max(0.0, ratio) : 1.0;
                }  // both near silent: the last share stays
                pl.game_sum = pl.native_sum = 0;
                pl.follow_count = 0;
            }
            pl.follow += std::clamp(pl.follow_target - pl.follow, -kFollowStep, kFollowStep);
            l *= float(pl.follow);
            r *= float(pl.follow);
            pl.next++;
            // full scale (1.0) is a full-scale channel's level (16.8 fixed point); NTR_NATIVE_SOUND=mute
            // (comparisons) keeps the music silent: the rest of the sound alone
            static const bool mute = [] {
                const char* e = std::getenv("NTR_NATIVE_SOUND");
                return e && std::string(e) == "mute";
            }();
            const double scale = mute || native_parts().mute_music ? 0.0 : 32768.0 * 256.0 * pl.gain / kFadeOut;
            sum_l += int64_t(std::lround(l * scale));
            sum_r += int64_t(std::lround(r * scale));
            continue;
        }
        const std::shared_ptr<const MusicTrack>& track = pl.ready;
        if (!track || track->loop_end == 0) {  // unreadable: the game's track again
            g_unreadable[pl.name] = true;
            for (std::string& bank : g_voice_bank) {
                if (bank == pl.name) bank.clear();
            }
            pl.idle = kIdleBeforeForget - 1;  // dropped at the next sample
            continue;
        }
        const int down = pl.stream ? kFadeOut / kStreamFadeOut : 1;
        pl.gain = fading ? std::max(0, pl.gain - down) : std::min(kFadeOut, pl.gain + kFadeOut / kFadeIn + 1);
        if (pl.pos >= track->loop_end) {
            if (!pl.loops) continue;  // played once: silent until its channels stop
            pl.pos = track->loop_start;
        }
        const int64_t l = track->frames[pl.pos * 2], r = track->frames[pl.pos * 2 + 1];
        pl.pos++;
        int64_t gain = pl.gain;
        if (pl.stream) {
            // A stream that starts silent (fade-in) scales against full DS channel level (128).
            const int32_t ref = pl.start_volume > 0 ? pl.start_volume : 128;
            gain = gain * std::min(pl.level, ref) / ref;
        }
        sum_l += (l * gain << 8) / kFadeOut;
        sum_r += (r * gain << 8) / kFadeOut;
    }
}

// Marks the track of a replaced bank as heard this sample.
// A stream follows its channels' volume (the game fades a stream out by lowering it).
void music_heard(const std::string& name, const Voice& v) {
    for (MusicPlayer& pl : g_players) {
        if (pl.name != name) continue;
        pl.heard = true;
        // native music follows the bank's channels together; a stream its loudest one
        pl.volume = pl.native ? pl.volume + channel_level(v) : std::max(pl.volume, channel_level(v));
    }
}


// Produces one stereo output sample and feeds the captures, with the stages of the DS mixer
// (GBATEK, "Channel/Mixer Bit-Widths"): each channel is divided (1, 2, 4 or 16), multiplied by
// its volume and its panning, and loses all but 8 fraction bits; the 16 channels are added,
// the captures get that sum clipped to 16 bits, and the speakers get it times the master
// volume, clipped. The DS then keeps 10 bits for its speakers; we keep 16 (the same level, a
// full-scale channel panned to one side fills one speaker), without its rounding noise.
void mix_sample(int16_t out[2]) {
    int64_t sum_l = 0, sum_r = 0;  // 20.8 fixed point
    for (Voice& v : g_voices) {
        if (!v.active) continue;
        int32_t raw = v.format == kPsg ? psg_output(v) : wave_output(v);
        if (g_interpolation != kInterpolationOff && v.format != kPsg && v.active && v.index >= -1) {
            const uint32_t period = v.timer != 0 ? v.timer : 0x10000;
            raw = interpolate(v, raw, double(v.ticks) / period);
        }
        voice_step(v);
        if (!g_voice_bank[&v - g_voices].empty()) {  // replaced by a mod's track
            const std::string& bank = g_voice_bank[&v - g_voices];
            if (bank[0] == '\x03') continue;  // a native sound effect
            if (v.active && (v.volume != 0 || bank[0] == '\x01')) music_heard(g_voice_bank[&v - g_voices], v);
            continue;
        }
        if (raw == 0) continue;
        const int64_t level = int64_t((raw * 16) >> kShift[v.shift & 3]) * factor(v.volume);  // 16.11
        const int32_t pan = factor(v.pan & 127);
        sum_l += (level * (128 - pan)) >> 10;  // 16.18 -> 16.8
        sum_r += (level * pan) >> 10;
    }
    if (!g_players.empty()) music_mix(sum_l, sum_r);
    if (!g_sfx.empty()) sfx_mix(sum_l, sum_r);
    // Capture 0 records the left mixer, capture 1 the right one, before the master volume.
    auto to16 = [](int64_t x) { return int16_t(std::clamp<int64_t>(x >> 8, -0x8000, 0x7FFF)); };
    capture_put(g_captures[0], to16(sum_l));
    capture_put(g_captures[1], to16(sum_r));
    const int32_t master = factor(g_master_volume);
    out[0] = to16(sum_l * master / 128);
    out[1] = to16(sum_r * master / 128);
}

// --- commands ---------------------------------------------------------------------------

template <int N, class F>
void each_bit(uint32_t mask, F&& fn) {
    for (int i = 0; i < N; i++) {
        if (mask & (1u << i)) fn(i);
    }
}

// SND_StartTimer / SND_StopTimer: channels, then captures, then alarms.
void set_running(const uint32_t* arg, bool start) {
    each_bit<kVoiceCount>(arg[0], [&](int i) {
        if (start) {
            voice_key_on(g_voices[i]);
            music_key_on(i);
        } else {
            g_voices[i].active = false;
        }
    });
    each_bit<kCaptureCount>(arg[1], [&](int i) {
        g_captures[i].active = start;
        g_captures[i].pos = 0;
    });
    each_bit<kAlarmCount>(arg[2], [&](int i) {
        SndAlarm& al = g_alarms[i];
        al.running = start && al.armed;
        if (al.running) al.next = now_cycles() + al.tick * kTickCycles;
    });
    publish_status();
}

void setup_pcm(const uint32_t* arg) {
    Voice& v = g_voices[arg[0] & 15];
    v.timer = arg[0] >> 16;
    v.addr = arg[1];
    v.length = (arg[2] & 0x3FFFFF) * 4;
    v.shift = (arg[2] >> 22) & 3;
    v.volume = (arg[2] >> 24) & 127;
    v.loop_start = (arg[3] & 0xFFFF) * 4;
    v.pan = (arg[3] >> 16) & 127;
    v.format = (arg[3] >> 24) & 3;
    v.loop = (arg[3] >> 26) & 3;
    v.noise = false;
    music_setup(int(arg[0] & 15), v.addr);
}

void setup_psg(const uint32_t* arg, bool noise) {
    Voice& v = g_voices[arg[0] & 15];
    g_voice_bank[arg[0] & 15].clear();
    v.format = kPsg;
    v.noise = noise;
    v.volume = arg[1] & 127;
    v.shift = (arg[1] >> 8) & 3;
    v.pan = arg[2] & 127;
    v.timer = (arg[2] >> 8) & 0xFFFF;
    v.duty = noise ? 0 : arg[3] & 7;
}

void setup_capture(const uint32_t* arg) {
    CaptureUnit& cap = g_captures[(arg[2] >> 31) & 1];
    cap.addr = arg[0];
    cap.length = (arg[1] & 0xFFFF) * 4;
    cap.pcm8 = (arg[2] >> 30) & 1;
    cap.loop = ((arg[2] >> 29) & 1) == 0;  // the SDK flag means one-shot
    cap.from_channel = (arg[2] >> 28) & 1;
    cap.add = (arg[2] >> 27) & 1;
}

void setup_alarm(const uint32_t* arg) {
    SndAlarm& al = g_alarms[arg[0] & 7];
    al.armed = true;
    al.running = false;
    al.tick = arg[1];
    al.period = arg[2];
    al.id = arg[3] & 0xFF;
}

void run_command(uint32_t id, const uint32_t* arg) {
    switch (id) {
        case kCmdStartTimer: set_running(arg, true); return;
        case kCmdStopTimer: set_running(arg, false); return;
        case kCmdSetupPcm: setup_pcm(arg); return;
        case kCmdSetupPsg: setup_psg(arg, false); return;
        case kCmdSetupNoise: setup_psg(arg, true); return;
        case kCmdSetupCapture: setup_capture(arg); return;
        case kCmdSetupAlarm: setup_alarm(arg); return;
        case kCmdChannelTimer:
            each_bit<kVoiceCount>(arg[0], [&](int i) { g_voices[i].timer = arg[1] & 0xFFFF; });
            return;
        case kCmdChannelVolume:
            each_bit<kVoiceCount>(arg[0], [&](int i) {
                g_voices[i].volume = arg[1] & 127;
                g_voices[i].shift = arg[2] & 3;
            });
            return;
        case kCmdChannelPan:
            each_bit<kVoiceCount>(arg[0], [&](int i) { g_voices[i].pan = arg[1] & 127; });
            return;
        case kCmdMasterVolume: g_master_volume = arg[0] & 127; return;
        case kCmdSharedWork: g_work_area = arg[0]; return;
        // Sequencer bookkeeping: nothing to do without the sequencer.
        case kCmdSurroundDecay:
        case kCmdMasterPan:
        case kCmdOutputSelector:
        case kCmdLockChannel:
        case kCmdUnlockChannel:
        case kCmdStopUnlocked:
        case kCmdInvalidateSeq:
        case kCmdInvalidateBank:
        case kCmdInvalidateWave:
            return;
        default:
            if (!g_reported[id]) {
                g_reported[id] = true;
                NTR_LOG("[snd] command %u is not implemented\n", id);
            }
            return;
    }
}

bool trace_enabled() {
    static const bool trace = std::getenv("NTR_DUMP_SND");
    return trace;
}

void on_snd_message(uint32_t list, bool) {
    const bool trace = trace_enabled();
    uint32_t record = list;
    for (int count = 0; record != 0 && count < 1024; count++) {
        uint32_t id = rd32(record + 4);
        uint32_t arg[4];
        for (int k = 0; k < 4; k++) arg[k] = rd32(record + 8 + 4 * k);
        sound_advance();  // mix up to now first: the command takes effect at this moment
        if (trace) {  // with the output sample it takes effect at
            NTR_LOG("[snd] cmd %2u %08X %08X %08X %08X @%llu\n", id, arg[0], arg[1], arg[2], arg[3],
                    (unsigned long long)(g_mixed_until / kBusCyclesPerSample));
        }
        run_command(id, arg);
        record = rd32(record);
    }
    if (g_work_area != 0) wr32(g_work_area, rd32(g_work_area) + 1);
    publish_status();
}

}  // namespace

void arm7_sound_init() {
    pxi_register_service(kSndTag, on_snd_message);
    g_music_log = std::getenv("NTR_LOG_MUSIC") != nullptr;
    g_music_on = mods_have_music() || g_music_log;
}

void sound_set_interpolation(SoundInterpolation mode) { g_interpolation = mode; }

void sound_set_native(bool on, bool reverb) {
    if (on == g_native && reverb == g_native_reverb) return;
    g_native = on;
    g_native_reverb = reverb;
    // the tracks playing go back to the channels; the next notes pick the new way
    std::erase_if(g_players, [](const MusicPlayer& pl) { return pl.native != nullptr; });
    g_sfx.clear();
    for (int ch = 0; ch < kVoiceCount; ch++) {
        if (g_voices[ch].format != kPsg) music_setup(ch, g_voices[ch].addr);
    }
}

void sound_stream_opened(const std::string& name, bool loops) {
    if (!g_music_on) return;
    std::string lower;
    for (char ch : name) lower += char(std::tolower(static_cast<unsigned char>(ch)));
    if (g_music_log) NTR_LOG("[music] %s: stream%s\n", lower.c_str(), mods_music_exists(lower) ? ", replaced by a mod" : "");
    g_stream = lower;
    g_stream_loops = loops;
    g_stream_ring.clear();
    // the same stream opened again starts over
    const std::string key = "\x01" + lower;
    std::erase_if(g_players, [&](const MusicPlayer& pl) { return pl.name == key; });
}

// Section NMUS: the native music players, so that a savestate or a rewind goes on with the
// music where it was (the sequence and bank are read again from the restored main RAM at the
// same addresses). Loading replaces g_players with them: the mods' tracks start over.
void native_music_state(StateIo& io) {
    io.section("NMUS");
    uint32_t count = 0;
    if (!io.loading()) {
        for (const MusicPlayer& pl : g_players) count += pl.native ? 1 : 0;
    }
    io.value(count);
    if (io.loading()) g_players.clear();
    for (size_t i = 0, k = 0; io.ok() && k < count; i++) {
        MusicPlayer saved;
        MusicPlayer& pl = io.loading() ? saved : g_players[i];
        if (!io.loading() && !pl.native) continue;
        k++;
        std::vector<char> name(pl.name.begin(), pl.name.end());
        std::vector<uint8_t> player;
        if (!io.loading()) player = pl.native->save_state();
        io.vector(name);
        io.value(pl.bank_header);
        io.value(pl.seq_header);
        io.vector(player);
        uint8_t heard = pl.heard;
        io.value(heard);
        io.value(pl.gain);
        io.value(pl.idle);
        io.value(pl.volume);
        io.value(pl.level);
        io.value(pl.start_volume);
        uint64_t next = pl.next;
        io.value(next);
        io.value(pl.game_sum);
        io.value(pl.native_sum);
        io.value(pl.follow);
        io.value(pl.follow_target);
        io.value(pl.follow_count);
        io.value(pl.resyncs);
        io.vector(pl.rendered);
        io.vector(pl.levels);
        std::vector<uint32_t> ptr_words;
        for (const MusicPlayer::Pointer& p : pl.pointers)
            ptr_words.insert(ptr_words.end(), {p.addr, p.value, uint32_t(p.track), uint32_t(p.moved)});
        io.vector(ptr_words);
        io.vector(pl.track_start);
        io.vector(pl.track_end);
        io.vector(pl.mismatch);
        io.vector(pl.held);
        io.vector(pl.last_seen);
        if (!io.loading() || !io.ok()) continue;
        pl.name.assign(name.begin(), name.end());
        pl.heard = heard != 0;
        pl.next = size_t(next);
        pl.pointers.clear();
        for (size_t w = 0; w + 4 <= ptr_words.size(); w += 4)
            pl.pointers.push_back({ptr_words[w], ptr_words[w + 1], int32_t(ptr_words[w + 2]), ptr_words[w + 3] != 0});
        if (!g_native || pl.name.size() < 2 || pl.name[0] != '\x02') continue;  // switched off since
        const size_t tracks = pl.track_start.size();
        if (pl.track_end.size() != tracks || pl.mismatch.size() != tracks || pl.held.size() != tracks ||
            pl.last_seen.size() != tracks || pl.next * 2 > pl.rendered.size() || pl.levels.size() * 2 != pl.rendered.size())
            continue;
        pl.native = native_player_at(pl.bank_header, pl.seq_header, pl.name.substr(1), nullptr, false);
        if (!pl.native || pl.native->track_count() != tracks || !pl.native->load_state(player.data(), player.size())) {
            NTR_LOG("[music] %s: the native music could not be restored, it starts again with its next note\n", pl.name.c_str() + 1);
            continue;
        }
        pl.loaded = true;
        g_players.push_back(std::move(pl));
    }
}

// Section NSFX: the native sound effects playing (their players' state; the sound and its bank
// are read again from the restored main RAM at the same addresses).
void native_sfx_state(StateIo& io) {
    io.section("NSFX");
    uint32_t count = uint32_t(g_sfx.size());
    io.value(count);
    std::vector<SfxSound> loaded;
    for (uint32_t i = 0; io.ok() && i < count; i++) {
        SfxSound saved;
        SfxSound& s = io.loading() ? saved : g_sfx[i];
        std::vector<uint8_t> player;
        if (!io.loading()) player = s.native->save_state();
        io.value(s.player);
        io.value(s.start_tick);
        io.value(s.entry);
        io.value(s.sed);
        io.value(s.bank_header);
        io.value(s.id);
        io.vector(player);
        io.vector(s.rendered);
        uint64_t next = s.next;
        io.value(next);
        uint8_t stopping = s.stopping;
        io.value(stopping);
        io.vector(s.mismatch);
        io.vector(s.last_seen);
        if (!io.loading() || !io.ok()) continue;
        s.next = size_t(next);
        s.stopping = stopping != 0;
        if (!sfx_native_on() || s.next * 2 > s.rendered.size()) continue;
        uint32_t bank = 0;
        s.native = se_native(s.player, s.sed, s.entry, bank);
        if (!s.native || bank != s.bank_header || s.mismatch.size() != s.native->track_count() ||
            s.last_seen.size() != s.native->track_count() || !s.native->load_state(player.data(), player.size()))
            continue;  // the sound is over (the game's channels are muted until its next sound)
        loaded.push_back(std::move(s));
    }
    if (io.loading()) {
        if (g_music_log && io.ok()) NTR_LOG("[sfx] %u sound(s) in the state, %zu restored\n", count, loaded.size());
        g_sfx = std::move(loaded);
        g_se_searched = false;  // the players are looked for again in the restored memory
    } else if (g_music_log && count) {
        NTR_LOG("[sfx] %u sound(s) saved in the state\n", count);
    }
}

void sound_state(StateIo& io) {
    io.section("SND ");
    io.value(g_voices);
    io.value(g_captures);
    io.value(g_alarms);
    io.value(g_work_area);
    io.value(g_master_volume);
    native_music_state(io);  // before the clock and the frame's samples, which end the section
    native_sfx_state(io);
    io.value(g_mixed_until);
    io.vector(g_frame_samples);
    if (io.loading()) {  // the channels' banks again; the mods' tracks start over
        g_stream.clear();  // the stream playing is the game's until the next one
        g_stream_ring.clear();
        for (int ch = 0; ch < kVoiceCount; ch++) {
            if (g_voices[ch].format == kPsg) g_voice_bank[ch].clear();
            else music_setup(ch, g_voices[ch].addr);
        }
    }
}

void sound_advance() {
    const uint64_t now = now_cycles();
    if (!g_players.empty()) music_poll_pending();
    uint32_t mixed = 0;
    for (; now >= g_mixed_until && now - g_mixed_until >= kBusCyclesPerSample; g_mixed_until += kBusCyclesPerSample) {
        if ((++mixed & 255u) == 0 && !g_players.empty()) music_poll_pending();
        int16_t pair[2];
        mix_sample(pair);
        g_frame_samples.push_back(pair[0]);
        g_frame_samples.push_back(pair[1]);
    }
    for (int i = 0; i < kAlarmCount; i++) {
        SndAlarm& al = g_alarms[i];
        while (al.running && now >= al.next) {
            if (trace_enabled()) NTR_LOG("[snd] alarm %d @%llu\n", i, (unsigned long long)(al.next / kBusCyclesPerSample));
            pxi_reply(kSndTag, uint32_t(i) | al.id << 8);
            if (al.period == 0) {  // one-shot
                al.running = false;
            } else {
                const uint64_t step = al.period * kTickCycles;
                if (step > ~uint64_t(0) - al.next) al.running = false;
                else al.next += step;
            }
        }
    }
}

void sound_vblank() {
    sound_advance();
    for (MusicPlayer& pl : g_players) {
        if (pl.native) sync_native(pl);
    }
    if (!g_sfx.empty()) sfx_update();
    publish_status();
    if (!g_frame_samples.empty()) host_audio_push(g_frame_samples.data(), g_frame_samples.size() / 2);
    g_frame_samples.clear();
}

std::string sound_bank_at(uint32_t addr, bool& music) { return bank_at(addr, music); }

}  // namespace ntr
