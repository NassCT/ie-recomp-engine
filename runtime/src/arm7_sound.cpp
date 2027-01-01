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
#include <array>
#include <cctype>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <map>
#include <memory>
#include <set>
#include <vector>

#include "native_sound.h"
#include "pxi.h"
#include "runtime.h"
#include "weather_sound.h"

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

// What a 4-bit code does at each step: worked out once, every voice decodes up to 32 768 of them a second.
struct AdpcmStep {
    int32_t delta;
    int32_t next_index;
};
const auto g_adpcm_steps = [] {
    std::array<std::array<AdpcmStep, 16>, 89> steps{};
    for (int32_t index = 0; index < 89; index++) {
        for (uint32_t code = 0; code < 16; code++) {
            const int32_t step = kStepSize[index];
            int32_t delta = step / 8;
            if (code & 1) delta += step / 4;
            if (code & 2) delta += step / 2;
            if (code & 4) delta += step;
            steps[size_t(index)][code] = {(code & 8) ? -delta : delta, std::clamp(index + kIndexDelta[code & 7], 0, 88)};
        }
    }
    return steps;
}();

// Applies one 4-bit code to an ADPCM decoder state.
void adpcm_step(int32_t& sample, int32_t& index, uint32_t code) {
    const AdpcmStep step = g_adpcm_steps[size_t(index)][code];
    sample = std::clamp(sample + step.delta, -0x7FFF, 0x7FFF);
    index = step.next_index;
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

// --- the music's and the effects' own volume ([audio] music_volume, effects_volume) ---------
//
// What each channel plays is known when the game sets it up: a note belongs to one of the driver's music players or
// sound effect players (dse_owner), a stream to what its file is (stream_kind). Both levels lower what is heard only:
// the captures, which write in the game's memory, get the whole sound.
enum class SoundKind : uint8_t { kOther, kMusic, kEffect };
SoundKind g_voice_kind[kVoiceCount] = {};
SoundKind g_stream_kind = SoundKind::kOther;  // of the .SAD file the game opened last
int32_t g_kind_level[3] = {256, 256, 256};    // by SoundKind, 256: as the game plays it; a setting, not saved in savestates

// IE1 and IE2 name their streams alike: TITLE, the jingles (J01) and the credits' song (bg_end) are music; so is the videos'
// sound (op00, a2m02, am0101), music and voices in one, as in Inazuma Eleven 3; the others are the voices.
SoundKind stream_kind(const std::string& lower) {
    const bool music = lower == "title" || lower == "bg_end" || lower[0] == 'j' || lower[0] == 'a' || lower.starts_with("op");
    return music ? SoundKind::kMusic : SoundKind::kEffect;
}

// One output sample in the making (20.8 fixed point).
struct Mix {
    int64_t l = 0, r = 0;            // all of it
    int64_t less_l = 0, less_r = 0;  // what the levels take away from it
    void add(SoundKind kind, int64_t dl, int64_t dr) {
        l += dl;
        r += dr;
        const int32_t level = g_kind_level[size_t(kind)];
        if (level == 256) return;
        less_l += dl - dl * level / 256;
        less_r += dr - dr * level / 256;
    }
};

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
// (Native music and sound effects, below, know their channels by the driver's own data; a mod's WAV
// wins over them.)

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
    SoundKind kind = SoundKind::kOther;
    int32_t start_volume = 0, volume = 0, level = 0;  // a stream's channels: level at the start, this sample, last heard
};

bool g_music_on = false;                // a mod replaces music (or NTR_LOG_MUSIC asks for the names)
bool g_music_log = false;
bool g_native = false;                  // [audio] native_sound
bool g_native_reverb = false;           // [audio] native_reverb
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

// A copy of the DSE file whose header is at `addr` in main RAM (its size is at +8).
std::vector<uint8_t> ram_file(uint32_t addr) {
    std::vector<uint8_t> out;
    if (addr < kRamStart || addr + 16 > kRamEnd) return out;
    const uint32_t size = rd32(addr + 8);
    if (size < 0x40 || size > kRamEnd - addr) return out;
    out.resize(size);
    uint32_t i = 0;
    for (; (addr & 3) == 0 && i + 4 <= size; i += 4) {
        const uint32_t word = rd32(addr + i);
        std::memcpy(out.data() + i, &word, 4);
    }
    for (; i < size; i++) out[i] = rd8(addr + i);
    return out;
}

// --- native music and sound effects ([audio] native_sound) ------------------------------
//
// The games' DSE driver runs on the ARM9 and programs the 16 channels note by note. Its data in
// main RAM says what every channel plays, so nothing is hooked and no address is known in
// advance: its globals are found by its sound effect players, blocks tagged "eseq" on its heap
// (IE2 BEEF, globals at 0x020fa1e8):
//   globals: +0x00 u8 started, +0x28 s16 its tick (10 000 us), +0x668 the list of the music players
//     ("mseq" blocks), +0x66C the list of the 4 sound effect players, +0x732 u16 how many voices it
//     uses, +0x740 its 16 voices, 0x15C bytes each, one per DS channel
//   voice: +0x08 u16 its channel, +0x30 the sample's address, +0x14C its priority and level (see
//     dse::Player::set_foreign_voices), +0x158 its track's channel, null when free
//   track's channel: +0xBC its bank (whose first word is the "swdl" file's address), +0xC4 its group
//   group: +0x04 s16 pitch, +0x07 pan (64: as written), +0x08 volume (the game's volume, slid, times
//     the volume class's, over 127), +0x09 u8 silenced
//   player: +0x04 u8 playing, +0x05 u8 not suspended, +0x0F track count, +0x1C the "smdl" or "sedl"
//     file, +0x20 a sound effect's entry in it, +0x24 its group, +0x28 the id (a sound effect: its
//     file's and the entry's index << 16), +0x30 the driver's tick count when it started (tells a
//     new start of the same sequence), +0x34 its ticks since, +0x3C its counter in microseconds,
//     +0x48 its tempo rate (16.16, 0x100: as written), +0xA4 the next player, +0xA8 the tracks, 0x5C
//     bytes each: +0x0C ticks until the next event, +0x18 the first event, +0x1C the next one
//
// When the driver sets a channel up, its voice says which player it belongs to. When it starts it,
// that player's sequence is given a native player (dse::Player), from its first note, in this very
// tick; the channel is muted as long as a native player covers it. Whatever cannot be followed (no
// driver found, a file that cannot be read, a stream) stays on the channels, audible.
//
// After each of the driver's command lists, each native player takes what the game asks of the
// sequence (volume, panning, pitch, tempo rate), is suspended or stopped with it, and knows how
// important the other sequences' voices are, to find the same voices the driver finds. When a
// channel goes from one sequence to another, the sound it played ends. Once a frame the driver's
// tick count is checked: a native player that is not at the same tick is put there.
// Savestates and rewind states keep the native players whole (section NSND).

constexpr uint32_t kEseqMagic = 0x71657365;  // "eseq"
constexpr uint32_t kMseqMagic = 0x7165736D;  // "mseq"
constexpr uint32_t kDseMusic = 0x668, kDseEffects = 0x66C, kDseVoices = 0x740, kDseVoiceSize = 0x15C;
constexpr uint32_t kDseTracks = 0xA8, kDseTrackSize = 0x5C;
constexpr uint32_t kDseRandom = 0x34;        // the state of its random numbers
constexpr uint32_t kDseFirstRandom = 0xBC614E;  // and its first value
constexpr size_t kNativeBlock = 64;          // frames rendered at a time (2 ms)

struct NativeSound {
    uint32_t player = 0;                     // the driver's player
    uint32_t start_tick = 0, file = 0, entry = 0, bank_header = 0;
    bool music = false;
    std::shared_ptr<dse::Player> native;
    std::vector<float> rendered;             // its next frames (interleaved), from `next`
    size_t next = 0;
    bool stopping = false;                   // the game's is over: its last sounds fade out
    uint64_t first_sample = 0;               // the output sample of its frame 0
    uint64_t joined = ~uint64_t(0);          // put in the middle of the sequence at this output sample: the
                                             // notes of that moment are the channels'
    int32_t mismatch = 0;                    // checks in a row the ticks differed
    uint32_t cuts = 0, resyncs = 0;
    size_t notes_logged = 0;
};

std::vector<NativeSound> g_natives;
uint32_t g_dse = 0;                          // the driver's globals, 0: not found
uint32_t g_dse_random = kDseFirstRandom;     // its random state after its last tick but one..
uint32_t g_dse_random_now = kDseFirstRandom; // ..and after its last one
int g_dse_wait = 0;                          // frames before they are looked for again
uint32_t g_native_owner[kVoiceCount] = {};   // the driver's player a muted channel belongs to
uint32_t g_native_address[kVoiceCount] = {}; // the sample it plays, and the output sample it
uint64_t g_native_start[kVoiceCount] = {};   // started at
uint32_t g_native_refused[2] = {};           // a player (and its start) that could not be read

// Which parts are native: [audio] native_sound plays both the music and the sound effects
// natively; for the comparisons, NTR_NATIVE_SOUND=music or =sfx keeps the other part on the
// channels, and =mute / =sfxmute play the native part silent (compare_native_sound.py).
struct NativeParts {
    bool music = true, sfx = true, mute = false;
};
const NativeParts& native_parts() {
    static const NativeParts parts = [] {
        NativeParts p;
        const char* e = std::getenv("NTR_NATIVE_SOUND");
        const std::string v = e ? e : "";
        if (v == "music") p.sfx = false;
        if (v == "sfx" || v == "sfxmute") p.music = false;
        p.mute = v == "mute" || v == "sfxmute";
        return p;
    }();
    return parts;
}

bool in_ram(uint32_t p, uint32_t size = 4) { return p >= kRamStart && p < kRamEnd && kRamEnd - p >= size && (p & 3) == 0; }

bool is_dse_player(uint32_t p, uint32_t magic) { return in_ram(p, kDseTracks) && p >= kRamStart + 0x10 && rd32(p - 0x10) == magic; }

bool is_dse(uint32_t g) {
    return in_ram(g, kDseVoices + 16 * kDseVoiceSize) && rd8(g) == 1 && rd16(g + 0x28) == 10000 &&
           is_dse_player(rd32(g + kDseEffects), kEseqMagic) && rd16(g + kDseVoices + 5 * kDseVoiceSize + 8) == 5;
}

// The driver's globals; looked for in all of main RAM when they are not known (at most every
// half second).
uint32_t dse_globals() {
    if (g_dse != 0 && is_dse(g_dse)) return g_dse;
    g_dse = 0;
    if (g_dse_wait > 0) return 0;
    g_dse_wait = 30;
    for (uint32_t q = kRamStart + kDseEffects; q < kRamEnd; q += 4) {
        if (is_dse_player(rd32(q), kEseqMagic) && is_dse(q - kDseEffects)) {
            g_dse = q - kDseEffects;
            if (g_music_log) NTR_LOG("[sfx] sound driver found at %08X\n", g_dse);
            break;
        }
    }
    return g_dse;
}

uint32_t dse_voice(uint32_t g, int ch) { return g + kDseVoices + uint32_t(ch) * kDseVoiceSize; }

// The group the driver's voice `ch` belongs to, 0 when it is free.
uint32_t dse_group(uint32_t g, int ch) {
    const uint32_t track = rd32(dse_voice(g, ch) + 0x158);
    return in_ram(track, 0xC8) ? rd32(track + 0xC4) : 0;
}

// The driver's player that set channel `ch` up with the sample at `addr`, 0 when none did.
uint32_t dse_owner(int ch, uint32_t addr, bool& music) {
    const uint32_t g = dse_globals();
    if (g == 0 || rd32(dse_voice(g, ch) + 0x30) != addr) return 0;
    const uint32_t group = dse_group(g, ch);
    if (group == 0) return 0;
    for (const uint32_t list : {kDseMusic, kDseEffects}) {
        music = list == kDseMusic;
        uint32_t p = rd32(g + list);
        for (int guard = 0; guard < 64 && is_dse_player(p, music ? kMseqMagic : kEseqMagic); guard++, p = rd32(p + 0xA4)) {
            if (rd32(p + 0x24) == group) return p;
        }
    }
    return 0;
}

bool same_start(const NativeSound& s) {
    return is_dse_player(s.player, s.music ? kMseqMagic : kEseqMagic) && rd32(s.player + 0x30) == s.start_tick &&
           rd32(s.player + 0x1C) == s.file && rd32(s.player + 0x20) == s.entry;
}

// Banks already read, by address (a bank of the same size and bytes is not read again).
std::shared_ptr<const dse::Bank> dse_bank(uint32_t header) {
    struct Cached {
        uint64_t hash = 0;
        std::shared_ptr<const dse::Bank> bank;
    };
    static std::map<uint32_t, Cached> cache;
    if (!in_ram(header, kBankHeaderSize) || rd32(header) != kSwdlMagic) return nullptr;
    const std::vector<uint8_t> bytes = ram_file(header);
    if (bytes.empty()) return nullptr;
    uint64_t hash = 0xcbf29ce484222325ull ^ bytes.size();
    for (size_t i = 0; i + 8 <= bytes.size(); i += 8) {
        uint64_t word = 0;
        std::memcpy(&word, bytes.data() + i, 8);
        hash = (hash ^ word) * 0x100000001b3ull;
        hash ^= hash >> 32;
    }
    Cached& c = cache[header];
    if (c.bank && c.hash == hash) return c.bank;
    auto bank = std::make_shared<dse::Bank>();
    std::string error;
    if (!bank->parse(bytes.data(), bytes.size(), &error)) {
        NTR_LOG("[music] %s: bank unreadable (%s), its sounds stay on the channels\n", dse_name(header).c_str(), error.c_str());
        cache.erase(header);
        return nullptr;
    }
    if (cache.size() > 24) cache.clear();
    cache[header] = {hash, bank};
    return bank;
}

// The driver's tick timer: SND alarm 0, every `period` OS ticks (64 bus cycles each). The
// driver counts it as 100 Hz; on the DS it runs at 33513982 / 64 / period Hz (period 0x1474:
// 100.0106 Hz), so the game's music is that much faster than its tempo says.
double driver_tempo_scale() {
    const SndAlarm& al = g_alarms[0];
    if (!al.armed || al.period < 3000 || al.period > 8000) return 1.0;
    return 33513982.0 / 64.0 / double(al.period) / 100.0;
}

// A native player for the driver's sequence `s` (its player, file, entry and bank), at the start of the
// sequence; null when something cannot be read.
std::shared_ptr<dse::Player> native_player(const NativeSound& s) {
    const auto bank = dse_bank(s.bank_header);
    if (!bank || !in_ram(s.file, kBankHeaderSize)) return nullptr;
    auto song = std::make_shared<dse::Song>();
    std::string error;
    bool ok = false;
    if (s.music) {
        const std::vector<uint8_t> bytes = ram_file(s.file);
        ok = song->parse(bytes.data(), bytes.size(), &error);
    } else {
        const uint32_t size = rd32(s.file + 8);
        const uint32_t end = size < kRamEnd - s.file ? s.file + size : kRamEnd;
        if (s.entry < s.file || s.entry >= end) return nullptr;
        std::vector<uint8_t> bytes(std::min<uint32_t>(end - s.entry, 0x4000));
        for (size_t i = 0; i < bytes.size(); i++) bytes[i] = rd8(s.entry + uint32_t(i));
        ok = song->parse_se(bytes.data(), bytes.size(), &error);
    }
    if (!ok || song->tracks().size() != rd8(s.player + 0x0F)) {
        NTR_LOG("[music] %s: sequence unreadable (%s), it stays on the channels\n", dse_name(s.file).c_str(), error.c_str());
        return nullptr;
    }
    dse::PlayerOptions opt;
    opt.rate = kSoundHz;
    opt.interpolation = dse::Interpolation::kSinc;
    opt.reverb = s.music && g_native_reverb ? 0.25f : 0.f;
    opt.tempo_scale = driver_tempo_scale();
    opt.keep_notes = g_music_log;
    return std::make_shared<dse::Player>(song, bank, opt);
}

// What the game asks of the sequence now, and the other sequences' voices.
void native_follow(NativeSound& s) {
    const uint32_t group = rd32(s.player + 0x24);
    if (!in_ram(group, 0x10)) return;
    const int volume = rd8(group + 9) ? 0 : int8_t(rd8(group + 8));
    s.native->set_mix(volume, int8_t(rd8(group + 7)), int16_t(rd16(group + 4)));
    s.native->set_tempo_rate(int(rd32(s.player + 0x48) >> 16));
    std::array<uint32_t, 16> words{};
    if (const uint32_t g = dse_globals()) {
        const int voices = rd16(g + 0x732);
        for (int ch = 0; ch < 16; ch++) {
            const uint32_t owner = dse_group(g, ch);
            if (ch >= voices) words[size_t(ch)] = ~0u;  // not the driver's now
            if (owner != 0 && owner != group) words[size_t(ch)] = rd32(dse_voice(g, ch) + 0x14C);
        }
    }
    s.native->set_foreign_voices(words);
}

uint32_t driver_ticks(const NativeSound& s) { return rd32(s.player + 0x34); }

// Puts the native player where the driver's sequence is; the notes already sounding there are not
// known, they come back with the next ones.
void native_join(NativeSound& s) {
    for (size_t t = 0; t < s.native->track_count(); t++) {
        const uint32_t track = s.player + kDseTracks + uint32_t(t) * kDseTrackSize;
        const uint32_t first = rd32(track + 0x18), at = rd32(track + 0x1C);
        if (at >= first && at - first < 0x20000) s.native->seek_track(t, at - first, rd32(track + 0x0C));
    }
    s.native->set_driver_counter(int32_t(rd32(s.player + 0x3C)), driver_ticks(s));
    s.joined = g_mixed_until / kBusCyclesPerSample;
}

// Channel `ch`, set up by the driver's player `p`, starts. Returns whether a native player has
// this note (else the channel plays it).
bool native_key_on(int ch, uint32_t p, bool music) {
    const uint64_t now = g_mixed_until / kBusCyclesPerSample;
    for (NativeSound& s : g_natives) {
        if (s.player != p || s.stopping) continue;
        if (!same_start(s)) {  // the driver's player has another sequence
            s.native->stop();
            s.stopping = true;
            continue;
        }
        if (!s.native->running()) {  // the game goes on with a suspended sequence, in this tick
            native_follow(s);
            const bool goes_on = s.native->resume(driver_ticks(s));
            s.next = s.rendered.size() / 2;
            s.first_sample = now - s.native->frames_rendered();
            if (!goes_on) native_join(s);
        }
        return s.joined != now;
    }
    const uint32_t start = rd32(p + 0x30);
    if (g_native_refused[0] == p && g_native_refused[1] == start) return false;
    NativeSound s;
    s.player = p;
    s.music = music;
    s.start_tick = start;
    s.file = rd32(p + 0x1C);
    s.entry = rd32(p + 0x20);
    const uint32_t bank = rd32(rd32(dse_voice(g_dse, ch) + 0x158) + 0xBC);
    s.bank_header = in_ram(bank) ? rd32(bank) : 0;
    s.native = native_player(s);
    if (!s.native) {
        g_native_refused[0] = p, g_native_refused[1] = start;
        return false;
    }
    native_follow(s);
    s.native->set_random_state(g_dse_random_now);  // the driver has drawn this tick's already
    s.native->skip_to_first_note();
    s.first_sample = now;
    const bool from_start = s.native->driver_ticks() == driver_ticks(s);
    if (!from_start) {  // the native sound was off when it started, or its first notes had no channel
        s.native = native_player(s);
        if (!s.native) return false;
        native_follow(s);
        native_join(s);
    }
    if (g_music_log) {
        if (music)
            NTR_LOG("[music] %s: native music, sequence %s (%zu tracks; bank at %08X, sequence at %08X, %s, mixed sample %llu)\n",
                    dse_name(s.bank_header).c_str(), dse_name(s.file).c_str(), s.native->track_count(), s.bank_header, s.file,
                    from_start ? "from its start" : "joined", (unsigned long long)now);
        else
            NTR_LOG("[sfx] %s %04X:%u native (bank at %08X, %u bytes; %s, sample %llu)\n", dse_name(s.file).c_str(),
                    rd32(p + 0x28) & 0xFFFF, rd32(p + 0x28) >> 16, s.bank_header, rd32(s.bank_header + 8),
                    from_start ? "from its start" : "joined", (unsigned long long)now);
    }
    // A suspended sequence the game never went on with is forgotten.
    if (g_natives.size() >= 12)
        std::erase_if(g_natives, [](const NativeSound& o) { return !o.native->running() && !o.native->sounding(); });
    g_natives.push_back(std::move(s));
    return from_start;
}

// Channel `ch` is about to be set up: with a sample of the driver's player `owner` (0: something
// else). The sound another sequence had on it ends.
void native_taken(int ch, uint32_t owner) {
    const uint32_t before = g_native_owner[ch];
    g_native_owner[ch] = 0;
    if (before == 0 || before == owner) return;
    for (NativeSound& s : g_natives) {
        if (s.player != before || s.stopping || !g_voices[ch].active) continue;
        if (g_native_start[ch] < s.first_sample) continue;
        if (s.native->cut_sound(g_native_address[ch] - s.bank_header, g_native_start[ch] - s.first_sample, 400)) s.cuts++;
    }
}

// The driver's players may have changed: `tick`, right after one of its ticks (its commands were just
// run); else once a frame.
void native_update(bool tick) {
    if (tick && g_dse != 0) {
        g_dse_random = g_dse_random_now;
        g_dse_random_now = rd32(g_dse + kDseRandom);
    }
    for (NativeSound& s : g_natives) {
        if (s.stopping) continue;
        if (!same_start(s)) {
            s.native->stop();
            s.stopping = true;
            continue;
        }
        const bool plays = rd8(s.player + 4) == 1 && rd8(s.player + 5) == 1;
        if (!plays) {
            s.native->set_running(false);  // it may go on later
            continue;
        }
        if (!s.native->running()) continue;  // from its next note (native_key_on)
        native_follow(s);
        const int64_t ahead = int64_t(s.native->driver_ticks()) - int64_t(driver_ticks(s));
        if (tick) {  // the numbers its next tick draws: the driver's, if it has not played this one yet
            s.native->set_random_state(ahead < 0 ? g_dse_random : g_dse_random_now);
            continue;
        }
        if (ahead >= -3 && ahead <= 3) {
            s.mismatch = 0;
        } else if (++s.mismatch >= 3) {
            s.mismatch = 0;
            s.resyncs++;
            native_join(s);
            if (g_music_log) NTR_LOG("[music] %s: put at the driver's tick %u\n", dse_name(s.file).c_str(), driver_ticks(s));
        }
    }
    std::erase_if(g_natives, [](const NativeSound& s) {
        const bool over = s.stopping ? !s.native->sounding() : s.native->finished();
        if (over && g_music_log && s.cuts + s.resyncs)
            NTR_LOG("[music] %s: %u sounds gave way to other sequences, %u moves\n", dse_name(s.file).c_str(), s.cuts, s.resyncs);
        return over;
    });
}

// Adds the native players' next sample to the mix (16.8 fixed point, as the channels; 1.0 is a
// full-scale channel).
void native_mix(Mix& mix) {
    const float scale = native_parts().mute ? 0.f : 32768.f * 256.f;
    for (NativeSound& s : g_natives) {
        if (s.next * 2 >= s.rendered.size()) {
            if (!s.native->running() && !s.native->sounding()) continue;  // suspended
            s.rendered.resize(kNativeBlock * 2);
            s.native->render(s.rendered.data(), kNativeBlock);
            s.next = 0;
            if (g_music_log) {  // its notes, for compare_native_sound.py
                const std::vector<dse::NoteEvent>& notes = s.native->notes();
                for (; s.notes_logged < notes.size(); s.notes_logged++) {
                    const dse::NoteEvent& n = notes[s.notes_logged];
                    NTR_LOG("[%s] note %s %d %.3f %u %u @%llu\n", s.music ? "music" : "sfx", dse_name(s.bank_header).c_str(), n.sample,
                            n.hz, unsigned(n.volume), unsigned(n.pan), (unsigned long long)(s.first_sample + n.frame));
                }
            }
        }
        mix.add(s.music ? SoundKind::kMusic : SoundKind::kEffect, std::lround(s.rendered[s.next * 2] * scale),
                std::lround(s.rendered[s.next * 2 + 1] * scale));
        s.next++;
    }
}

// --- native voices (NTR_NATIVE_VOICES) ----------------------------------------------------
//
// IE2's voices are recorded at 16 364 Hz. The game brings them to the mixer's rate itself, each sample followed by the
// average of it and the next one: that dulls them from 4 kHz on, and leaves a mirror of them above 8 kHz. The samples
// between are worked out again here, from the 24 recorded ones around with a band-limited filter. A stream is a looped
// PCM16 ring outside the wave banks, one sample per mixed sample; whether it is a voice is read in its samples, so it
// needs no file name and holds after a savestate or with a mod's voice: every other one, over the filter's whole
// reach, is that average. Any other sample goes out as it is. The ring ahead may not be written yet, so what is played
// is kVoiceDelay behind it (0.7 ms), for every stream alike: both sides stay together.
constexpr int kVoiceReach = 24;                   // recorded samples in the filter
constexpr int kVoiceDelay = kVoiceReach - 1;
constexpr int kVoicePast = kVoiceReach * 2 - 1;  // samples it spans, the averages included

struct NativeVoice {
    bool on = false;
    bool loaded = false;                // after a savestate: `past` is to be read back from the ring
    int32_t past[kVoicePast * 2] = {};  // twice, so that kVoicePast in a row are always there
    int at = 0;                         // of the oldest
    int averages[2] = {};               // in a row that are one, up to the last sample: every other sample
};
NativeVoice g_native_voice[kVoiceCount];
bool g_native_voices = [] {
    const char* e = std::getenv("NTR_NATIVE_VOICES");
    return e && *e == '1';
}();

// Channel `ch` starts, or is playing after a savestate.
void native_voice_start(int ch, bool loaded = false) {
    const Voice& v = g_voices[ch];
    bool music = false;
    g_native_voice[ch] = {};
    g_native_voice[ch].on = g_native_voices && v.format == kPcm16 && v.loop == 1 && bank_at(v.addr, music).empty();
    g_native_voice[ch].loaded = loaded;
}

// Takes the sample channel `ch` is at and returns the one to play.
int32_t native_voice(NativeVoice& s, int32_t raw) {
    static const std::array<float, kVoiceReach> filter = [] {
        const double pi = 3.14159265358979323846, beta = 7;
        const auto bessel = [](double x) {
            double sum = 1, term = 1;
            for (int k = 1; k < 32; k++) sum += term *= (x / (2 * k)) * (x / (2 * k));
            return sum;
        };
        std::array<double, kVoiceReach> tap{};
        double sum = 0;
        for (int k = 0; k < kVoiceReach; k++) {
            const double x = k - kVoiceReach / 2 + 0.5, r = x / (kVoiceReach / 2);
            sum += tap[k] = std::sin(pi * x) / (pi * x) * bessel(beta * std::sqrt(1 - r * r));
        }
        std::array<float, kVoiceReach> out{};
        for (int k = 0; k < kVoiceReach; k++) out[k] = float(tap[k] / sum);
        return out;
    }();
    s.past[s.at] = s.past[s.at + kVoicePast] = raw;
    s.at = (s.at + 1) % kVoicePast;
    const int32_t* const past = s.past + s.at;  // the oldest first
    // the sample before `raw`: the average of its neighbours, however the game rounds it?
    const int32_t off = 2 * past[kVoicePast - 2] - past[kVoicePast - 3] - raw;
    std::swap(s.averages[0], s.averages[1]);
    s.averages[0] = off >= -1 && off <= 1 ? std::min(s.averages[0] + 1, kVoiceDelay) : 0;
    const int32_t middle = past[kVoiceDelay];
    if (s.averages[0] < kVoiceDelay) return middle;
    float out = 0;
    for (int k = 0; k < kVoiceReach; k++) out += filter[k] * float(past[k * 2]);
    return std::clamp(int32_t(std::lround(out)), -0x8000, 0x7FFF);
}

// After a savestate: what channel `v` played before its sample `index` is still in its ring, just behind.
void native_voice_reload(NativeVoice& s, const Voice& v, int32_t index) {
    s.loaded = false;
    uint32_t head, total;
    wave_bounds(v, head, total);
    if (total < head + kVoicePast) return;
    for (int32_t p = index - kVoicePast; p < index; p++) {
        const int32_t i = p < int32_t(head) ? p + int32_t(total - head) : p;
        native_voice(s, index < 0 ? 0 : int16_t(rd16(v.addr + uint32_t(i) * 2)));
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
    bool dse_music = false;
    const uint32_t owner = dse_owner(ch, addr, dse_music);
    const Voice& v = g_voices[ch];
    g_voice_kind[ch] = owner != 0                               ? dse_music ? SoundKind::kMusic : SoundKind::kEffect
                       : v.format == kPcm16 && v.loop == 1 ? g_stream_kind
                                                                : SoundKind::kOther;
    native_taken(ch, g_native ? owner : 0);
    if (g_native && owner != 0 && (dse_music ? native_parts().music : native_parts().sfx)) {
        g_native_owner[ch] = owner;
        g_native_address[ch] = addr;
    }
    if (!g_music_on) return;
    bool music = false;
    const std::string name = bank_at(addr, music);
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
        g_native_owner[ch] = 0;
    }
}

// Channel `ch` starts: the mod's track starts too, or comes back. A stream's track is named
// "\x01<file>" in g_voice_bank and g_players, apart from the sequenced tracks.
void music_key_on(int ch) {
    if (g_native_owner[ch] != 0) {
        bool music = false;
        const uint32_t owner = dse_owner(ch, g_native_address[ch], music);
        g_native_start[ch] = g_mixed_until / kBusCyclesPerSample;
        if (owner != g_native_owner[ch] || !native_key_on(ch, owner, music)) g_native_owner[ch] = 0;  // the channel plays
        return;
    }
    const std::string& name = g_voice_bank[ch];
    if (name.empty()) return;
    for (MusicPlayer& pl : g_players) {
        if (pl.name == name) {
            pl.idle = 0;
            return;
        }
    }
    MusicPlayer pl;
    pl.name = name;
    pl.stream = name[0] == '\x01';
    pl.loops = !pl.stream || g_stream_loops;
    pl.start_volume = channel_level(g_voices[ch]);
    pl.kind = g_voice_kind[ch];
    const std::string file = pl.stream ? name.substr(1) : name;
    NTR_LOG("[music] %s: the mod's track starts\n", file.c_str());
    pl.pending = load_track(file);
    g_players.push_back(std::move(pl));
}

// Polls pending background decodes via lock-free atomic acquire loads once per mix block,
// avoiding any synchronization inside the 32,728 Hz sample loop.
void music_poll_pending() {
    for (MusicPlayer& pl : g_players) {
        if (pl.loaded || !pl.pending) continue;
        if (!music_slot_ready(*pl.pending)) continue;
        pl.ready = music_slot_take(*pl.pending);
        pl.pending.reset();
        pl.loaded = true;
    }
}

// Adds the mod tracks' next sample to the mix (16.8 fixed point, as the channels).
void music_mix(Mix& mix) {
    for (size_t i = 0; i < g_players.size();) {
        MusicPlayer& pl = g_players[i];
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
        mix.add(pl.kind, (l * gain << 8) / kFadeOut, (r * gain << 8) / kFadeOut);
    }
}

// Marks the track of a replaced bank as heard this sample.
// A stream follows its channels' volume (the game fades a stream out by lowering it).
void music_heard(const std::string& name, const Voice& v) {
    for (MusicPlayer& pl : g_players) {
        if (pl.name != name) continue;
        pl.heard = true;
        pl.volume = std::max(pl.volume, channel_level(v));  // a stream: its loudest channel
    }
}


// Produces one stereo output sample and feeds the captures, with the stages of the DS mixer
// (GBATEK, "Channel/Mixer Bit-Widths"): each channel is divided (1, 2, 4 or 16), multiplied by
// its volume and its panning, and loses all but 8 fraction bits; the 16 channels are added,
// the captures get that sum clipped to 16 bits, and the speakers get it times the master
// volume, clipped. The DS then keeps 10 bits for its speakers; we keep 16 (the same level, a
// full-scale channel panned to one side fills one speaker), without its rounding noise.
void mix_sample(int16_t out[2]) {
    Mix mix;
    for (Voice& v : g_voices) {
        if (!v.active) continue;
        int32_t raw = v.format == kPsg ? psg_output(v) : wave_output(v);
        if (g_interpolation != kInterpolationOff && v.format != kPsg && v.active && v.index >= -1) {
            const uint32_t period = v.timer != 0 ? v.timer : 0x10000;
            raw = interpolate(v, raw, double(v.ticks) / period);
        }
        voice_step(v);
        if (g_native_owner[&v - g_voices] != 0) continue;  // a native player has it
        if (!g_voice_bank[&v - g_voices].empty()) {  // replaced by a mod's track
            const std::string& bank = g_voice_bank[&v - g_voices];
            if (v.active && (v.volume != 0 || bank[0] == '\x01')) music_heard(g_voice_bank[&v - g_voices], v);
            continue;
        }
        if (NativeVoice& s = g_native_voice[&v - g_voices]; s.on && v.timer == kTimerTicksPerSample) {
            if (s.loaded) native_voice_reload(s, v, v.index - 1);  // already stepped
            raw = native_voice(s, raw);
        }
        if (raw == 0) continue;
        const int64_t level = int64_t((raw * 16) >> kShift[v.shift & 3]) * factor(v.volume);  // 16.11
        const int32_t pan = factor(v.pan & 127);
        mix.add(g_voice_kind[&v - g_voices], (level * (128 - pan)) >> 10, (level * pan) >> 10);  // 16.18 -> 16.8
    }
    if (!g_players.empty()) music_mix(mix);
    if (!g_natives.empty()) native_mix(mix);
    // Capture 0 records the left mixer, capture 1 the right one, before the master volume.
    auto to16 = [](int64_t x) { return int16_t(std::clamp<int64_t>(x >> 8, -0x8000, 0x7FFF)); };
    capture_put(g_captures[0], to16(mix.l));
    capture_put(g_captures[1], to16(mix.r));
    const int32_t master = factor(g_master_volume);
    out[0] = to16((mix.l - mix.less_l) * master / 128);
    out[1] = to16((mix.r - mix.less_r) * master / 128);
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
            native_voice_start(i);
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
    native_taken(int(arg[0] & 15), 0);
    g_voice_bank[arg[0] & 15].clear();
    g_voice_kind[arg[0] & 15] = SoundKind::kOther;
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
    if (g_native) native_update(true);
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

void sound_set_levels(int music, int effects) {
    g_kind_level[size_t(SoundKind::kMusic)] = std::clamp(music, 0, 100) * 256 / 100;
    g_kind_level[size_t(SoundKind::kEffect)] = std::clamp(effects, 0, 100) * 256 / 100;
}

void sound_set_native_voices(bool on) {
    g_native_voices = on;
    if (!on)
        for (NativeVoice& s : g_native_voice) s.on = false;
}

void sound_set_native(bool on, bool reverb) {
    if (on == g_native && reverb == g_native_reverb) return;
    g_native = on;
    g_native_reverb = reverb;
    // what plays goes back to the channels; the next notes pick the new way
    g_natives.clear();
    std::fill(std::begin(g_native_owner), std::end(g_native_owner), 0u);
    g_native_refused[0] = 0;
    g_dse_wait = 0;
}

void sound_stream_opened(const std::string& name, bool loops) {
    std::string lower;
    for (char ch : name) lower += char(std::tolower(static_cast<unsigned char>(ch)));
    g_stream_kind = stream_kind(lower);
    if (!g_music_on) return;
    if (g_music_log) NTR_LOG("[music] %s: stream%s\n", lower.c_str(), mods_music_exists(lower) ? ", replaced by a mod" : "");
    g_stream = lower;
    g_stream_loops = loops;
    g_stream_ring.clear();
    // the same stream opened again starts over
    const std::string key = "\x01" + lower;
    std::erase_if(g_players, [&](const MusicPlayer& pl) { return pl.name == key; });
}

// Section NSND: the native players, so that a savestate or a rewind goes on with the sound where
// it was (the sequences and banks are read again from the restored main RAM at the same
// addresses), and the channels they cover. A sound that cannot be restored plays on its channels.
void native_state(StateIo& io) {
    io.section("NSND");
    io.value(g_dse_random);
    io.value(g_dse_random_now);
    uint32_t count = uint32_t(g_natives.size());
    io.value(count);
    std::vector<NativeSound> loaded;
    std::vector<uint32_t> lost;  // the players of those that cannot be restored
    if (io.loading()) g_dse_wait = 0;
    for (uint32_t i = 0; io.ok() && i < count; i++) {
        NativeSound saved;
        NativeSound& s = io.loading() ? saved : g_natives[i];
        std::vector<uint8_t> player;
        if (!io.loading()) player = s.native->save_state();
        io.value(s.player);
        io.value(s.start_tick);
        io.value(s.file);
        io.value(s.entry);
        io.value(s.bank_header);
        io.vector(player);
        io.vector(s.rendered);
        uint64_t next = s.next;
        io.value(next);
        uint8_t flags = uint8_t(s.stopping ? 1 : 0) | uint8_t(s.music ? 2 : 0);
        io.value(flags);
        io.value(s.first_sample);
        io.value(s.joined);
        io.value(s.mismatch);
        if (!io.loading() || !io.ok()) continue;
        s.next = size_t(next);
        s.stopping = flags & 1;
        s.music = flags & 2;
        lost.push_back(s.player);
        if (!g_native || !(s.music ? native_parts().music : native_parts().sfx) || s.next * 2 > s.rendered.size() ||
            !same_start(s))
            continue;
        s.native = native_player(s);
        if (!s.native || !s.native->load_state(player.data(), player.size())) {
            NTR_LOG("[music] %s: the native sound could not be restored, it goes on with its next note\n", dse_name(s.file).c_str());
            continue;
        }
        lost.pop_back();
        loaded.push_back(std::move(s));
    }
    io.value(g_native_owner);
    io.value(g_native_address);
    io.value(g_native_start);
    if (!io.loading()) {
        if (g_music_log && count) NTR_LOG("[sfx] %u native player(s) saved in the state\n", count);
        return;
    }
    if (g_music_log && io.ok()) NTR_LOG("[sfx] %u native player(s) in the state, %zu restored\n", count, loaded.size());
    g_natives = std::move(loaded);
    for (uint32_t& owner : g_native_owner) {  // their channels are heard
        if (!g_native || std::find(lost.begin(), lost.end(), owner) != lost.end()) owner = 0;
    }
}

void sound_state(StateIo& io) {
    io.section("SND ");
    io.value(g_voices);
    io.value(g_captures);
    io.value(g_alarms);
    io.value(g_work_area);
    io.value(g_master_volume);
    io.value(g_voice_kind);
    io.value(g_stream_kind);
    native_state(io);  // before the clock and the frame's samples, which end the section
    io.value(g_mixed_until);
    io.vector(g_frame_samples);
    if (io.loading()) {  // the channels' banks again; the mods' tracks start over
        g_players.clear();
        g_stream.clear();  // the stream playing is the game's until the next one
        g_stream_ring.clear();
        for (int ch = 0; ch < kVoiceCount; ch++) {
            g_voice_bank[ch].clear();
            native_voice_start(ch, true);
            if (!g_music_on || g_voices[ch].format == kPsg) continue;
            bool music = false;
            const std::string name = bank_at(g_voices[ch].addr, music);
            if (!name.empty() && mods_music_exists(name) && !g_unreadable.count(name)) g_voice_bank[ch] = name;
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

// Over what the game plays, and only in what is heard: nothing of it is in a savestate.
WeatherSound g_weather(kSoundHz);
void sound_weather(float rain, float storm, float wind) { g_weather.set(rain, storm, wind); }
void sound_thunder(float delay, float closeness) { g_weather.strike(delay, closeness); }

void sound_vblank() {
    sound_advance();
    if (g_dse_wait > 0) g_dse_wait--;
    if (!g_natives.empty()) native_update(false);
    publish_status();
    g_weather.mix(g_frame_samples.data(), g_frame_samples.size() / 2, float(g_kind_level[size_t(SoundKind::kEffect)]) / 256);
    if (!g_frame_samples.empty()) host_audio_push(g_frame_samples.data(), g_frame_samples.size() / 2);
    g_frame_samples.clear();
}

std::string sound_bank_at(uint32_t addr, bool& music) { return bank_at(addr, music); }

}  // namespace ntr
