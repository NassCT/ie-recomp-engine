// The native player (runtime/src/native_sound.cpp) against the games' own sound driver, tick by
// tick. A development tool, run by tools/tests/dse_reference.py, which executes the driver's code
// from your own cartridge and writes what it asks of the DS channels ("trace"): nothing of the
// game goes in the repository.
//
//   native_sound_compare <trace> <sequence.smd | effects.sed> <bank.swd> <entry | -1> <ticks> [<out prefix>]
//
// Prints one line: key-ons of the driver, of the native player, identical ones (same tick, same
// channel, sample, timer, volume and panning), then channel ticks compared and those that differ.
// With a prefix, writes both as raw 32-bit float stereo at the DS mixer's rate: <prefix>.ref (the
// trace played as the DS channels do) and <prefix>.nat (the native player). NATIVE_COMPARE_SHOW=n
// prints the first n differences. NATIVE_COMPARE_HOLD=1 plays the native samples held, as the DS
// does, instead of interpolated: what is left is not the interpolation's. NATIVE_COMPARE_OPTIONS=
// "rate,pitch,volume,pan": what the game asked of the sequence, as the trace was made with.
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <iterator>
#include <string>
#include <vector>

#include "native_sound.h"

using namespace ntr::dse;

namespace {

constexpr double kRate = 33513982.0 / 1024;
constexpr double kTickRate = 33513982.0 / 64 / 0x1474;
constexpr double kClock = 33513982.0 / 2;

std::vector<uint8_t> read_file(const char* path) {
    std::ifstream in(path, std::ios::binary);
    return {(std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>()};
}

// One line of a trace: tick, command, channel (a mask of channels for kTimer and after),
// arguments (tools/tests/dse_reference.py).
struct Command {
    int32_t tick, id, channel, a[9];
};
enum { kSetup, kStart, kStop, kTimer, kVolume, kPan };

struct Channel {
    bool busy = false;
    const Sample* sample = nullptr;
    int32_t timer = 1, volume = 0, pan = 64;
    double pos = 0;
};

float ds_factor(int32_t n) { return float(n >= 127 ? 128 : n) / 128.f; }

}  // namespace

int main(int argc, char** argv) {
    if (argc < 6) return 2;
    const std::vector<uint8_t> trace_bytes = read_file(argv[1]), song_bytes = read_file(argv[2]), bank_bytes = read_file(argv[3]);
    const int entry = std::atoi(argv[4]), ticks = std::atoi(argv[5]);
    std::vector<Command> trace(trace_bytes.size() / sizeof(Command));
    if (!trace.empty()) std::memcpy(trace.data(), trace_bytes.data(), trace.size() * sizeof(Command));
    auto song = std::make_shared<Song>();
    auto bank = std::make_shared<Bank>();
    std::string error;
    bool ok = bank->parse(bank_bytes.data(), bank_bytes.size(), &error);
    if (ok && entry < 0) ok = song->parse(song_bytes.data(), song_bytes.size(), &error);
    if (ok && entry >= 0) {
        const size_t at = 0x40 + size_t(entry) * 2;
        const size_t off = at + 2 <= song_bytes.size() ? size_t(song_bytes[at] | song_bytes[at + 1] << 8) : 0;
        ok = off && off < song_bytes.size() && song->parse_se(song_bytes.data() + off, song_bytes.size() - off, &error);
    }
    if (!ok) {
        std::printf("unreadable: %s\n", error.c_str());
        return 1;
    }

    PlayerOptions opt;
    opt.rate = kRate;
    opt.tempo_scale = kTickRate / 100.0;
    if (std::getenv("NATIVE_COMPARE_HOLD")) opt.interpolation = Interpolation::kNearest;  // as the DS: each sample held
    Player* self = nullptr;
    int tick = -1;
    std::array<Channel, 16> ds{};
    std::array<uint64_t, 16> native_start{};
    native_start.fill(~uint64_t(0));
    size_t next = 0;
    long keyons = 0, native_keyons = 0, same_keyons = 0, compared = 0, different = 0;
    int show = std::getenv("NATIVE_COMPARE_SHOW") ? std::atoi(std::getenv("NATIVE_COMPARE_SHOW")) : 0;
    std::vector<float> ref, nat;
    opt.on_tick = [&] {
        tick++;
        std::array<bool, 16> started{};
        for (; next < trace.size() && trace[next].tick <= tick; next++) {
            const Command& c = trace[next];
            if (c.id >= kTimer) {
                for (size_t i = 0; i < 16; i++) {
                    if (!(c.channel >> i & 1)) continue;
                    if (c.id == kTimer) ds[i].timer = c.a[0];
                    if (c.id == kVolume) ds[i].volume = c.a[0];
                    if (c.id == kPan) ds[i].pan = c.a[0];
                }
                continue;
            }
            Channel& ch = ds[size_t(c.channel & 15)];
            if (c.id == kSetup) {
                ch.sample = bank->sample_at(uint32_t(c.a[0]));
                ch.volume = c.a[5], ch.timer = c.a[7], ch.pan = c.a[8];
                ch.busy = false;
            } else if (c.id == kStart) {
                ch.busy = ch.sample != nullptr;
                ch.pos = ch.sample && ch.sample->adpcm ? -11 : -3;
                started[size_t(c.channel & 15)] = true;
            } else {
                ch.busy = false;
            }
        }
        const std::array<ChannelView, 16> native = self->channel_views();
        for (size_t i = 0; i < 16; i++) {
            const bool on = native[i].busy && native[i].start != native_start[i];
            if (native[i].busy) native_start[i] = native[i].start;
            keyons += started[i];
            native_keyons += on;
            const Sample* smp = native[i].busy ? bank->sample(native[i].sample) : nullptr;
            const bool same = smp && ds[i].sample && smp->offset == ds[i].sample->offset && native[i].timer == ds[i].timer &&
                              native[i].volume == ds[i].volume && native[i].pan == ds[i].pan;
            if (started[i] && on && same) same_keyons++;
            // a one-shot sample's end may fall on either side of a tick
            const bool ending = ds[i].sample && !ds[i].sample->loops &&
                                std::fabs(ds[i].pos - double(ds[i].sample->pcm.size())) < 2 * kClock / ds[i].timer / 100;
            if ((ds[i].busy || native[i].busy) && !(ds[i].busy != native[i].busy && ending)) {
                compared++;
                if (!same || !ds[i].busy) {
                    different++;
                    if (show-- > 0) {
                        std::printf("tick %d channel %zu: driver %d sample %d timer %d volume %d pan %d%s, native %d sample %d timer %d volume %d pan %d%s\n",
                                    tick, i, ds[i].busy, ds[i].sample ? ds[i].sample->id : -1, ds[i].timer, ds[i].volume, ds[i].pan,
                                    started[i] ? " (key-on)" : "", native[i].busy, native[i].sample, native[i].timer, native[i].volume,
                                    native[i].pan, on ? " (key-on)" : "");
                    }
                }
            }
        }
    };
    Player player(song, bank, opt);
    self = &player;
    int rate = 0, pitch = 0, volume = 0, pan = 0;
    const char* options = std::getenv("NATIVE_COMPARE_OPTIONS");
    if (options && std::sscanf(options, "%d,%d,%d,%d", &rate, &pitch, &volume, &pan) == 4) {
        player.set_tempo_rate(rate);
        player.set_mix(volume, pan, pitch);
    }
    const bool audio = argc > 6;
    float block[2 * 16];
    while (tick < ticks) {
        // a frame at a time: the trace's channels are mixed between the same ticks
        player.render(block, 1);
        if (audio) nat.insert(nat.end(), block, block + 2);
        float l = 0, r = 0;
        for (Channel& ch : ds) {
            if (!ch.busy) continue;
            const Sample& s = *ch.sample;
            const double size = double(s.pcm.size());
            if (ch.pos >= 0) {
                const float x = float(s.pcm[size_t(ch.pos)]) / 32768.f * ds_factor(ch.volume);
                l += x * (1.f - ds_factor(ch.pan));
                r += x * ds_factor(ch.pan);
            }
            ch.pos += kClock / std::max(ch.timer, 1) / kRate;
            if (ch.pos >= size) {
                if (s.loops) ch.pos -= (size - s.loop_start) * std::floor((ch.pos - size) / (size - s.loop_start) + 1);
                else ch.busy = false;
            }
        }
        if (audio) ref.push_back(l), ref.push_back(r);
    }
    std::printf("%ld %ld %ld %ld %ld\n", keyons, native_keyons, same_keyons, compared, different);
    if (audio) {
        const std::string prefix = argv[6];
        std::ofstream(prefix + ".ref", std::ios::binary).write(reinterpret_cast<const char*>(ref.data()), std::streamsize(ref.size() * 4));
        std::ofstream(prefix + ".nat", std::ios::binary).write(reinterpret_cast<const char*>(nat.data()), std::streamsize(nat.size() * 4));
    }
    return 0;
}
