// Renders one track of a sound pack with the native music player (runtime/src/native_sound.cpp)
// to a WAV file, to listen to it or compare it with the emulated sound
// (tools/tests/compare_native_sound.py). A development tool: the pack comes from your own
// cartridge (tools/extract.py) and the WAV stays out of the repository.
//
//   native_sound_render <sound.pkb|sound.pb> <track, e.g. M207> <seconds> <out.wav>
//                       [rate=48000] [nearest|linear|sinc] [reverb 0..1] [notes.tsv] [tempo scale]
//                       [nolfo]
// The tempo scale defaults to the DS driver's (its tick timer runs at 100.0106 Hz for 100).
// A sequence played with a bank of another name: <sequence>:<bank> (SR_000_D:SR_000).
// "nolfo" leaves out the programs' LFOs (to hear what they do).
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <iterator>
#include <string>
#include <vector>

#include "native_sound.h"

using namespace ntr::dse;

namespace {

void put32(std::FILE* f, uint32_t v) {
    const unsigned char b[4] = {uint8_t(v), uint8_t(v >> 8), uint8_t(v >> 16), uint8_t(v >> 24)};
    std::fwrite(b, 1, 4, f);
}
void put16(std::FILE* f, uint16_t v) {
    const unsigned char b[2] = {uint8_t(v), uint8_t(v >> 8)};
    std::fwrite(b, 1, 2, f);
}

}  // namespace

int main(int argc, char** argv) {
    if (argc < 5) {
        std::fprintf(stderr, "usage: %s <pack> <track> <seconds> <out.wav> [rate] [nearest|linear|sinc] [reverb] [notes.tsv]\n", argv[0]);
        return 2;
    }
    std::ifstream in(argv[1], std::ios::binary);
    const std::vector<uint8_t> pack((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    std::string track = argv[2], bank_name = track;
    if (const size_t colon = track.find(':'); colon != std::string::npos) {
        bank_name = track.substr(colon + 1);
        track.resize(colon);
    }
    const double seconds = std::atof(argv[3]);
    PlayerOptions opt;
    if (argc > 5) opt.rate = std::atof(argv[5]);
    if (argc > 6) {
        const std::string m = argv[6];
        opt.interpolation = m == "nearest" ? Interpolation::kNearest : m == "linear" ? Interpolation::kLinear : Interpolation::kSinc;
    }
    if (argc > 7) opt.reverb = float(std::atof(argv[7]));
    opt.tempo_scale = argc > 9 && std::atof(argv[9]) > 0 ? std::atof(argv[9]) : 33513982.0 / 64.0 / 0x1474 / 100.0;
    opt.lfos = !(argc > 10 && std::string(argv[10]) == "nolfo");

    auto song = std::make_shared<Song>();
    auto bank = std::make_shared<Bank>();
    bool have_song = false, have_bank = false;
    for (const PackEntry& e : scan_pack(pack.data(), pack.size())) {
        std::string error;
        if (e.name == track + ".SMD") {
            have_song = song->parse(pack.data() + e.offset, e.size, &error);
            if (!have_song) std::fprintf(stderr, "%s: %s\n", e.name.c_str(), error.c_str());
        }
        if (e.name == bank_name + ".SWD") {
            have_bank = bank->parse(pack.data() + e.offset, e.size, &error);
            if (!have_bank) std::fprintf(stderr, "%s: %s\n", e.name.c_str(), error.c_str());
        }
    }
    if (!have_song || !have_bank) {
        std::fprintf(stderr, "%s: no sequence or no bank in %s\n", track.c_str(), argv[1]);
        return 1;
    }
    std::printf("%s: %zu tracks, %zu samples, %zu programs\n", track.c_str(), song->tracks().size(), bank->sample_count(),
                bank->program_count());
    opt.keep_notes = argc > 8 && std::string(argv[8]) != "-";
    Player player(song, bank, opt);
    player.skip_to_first_note();
    const size_t frames = size_t(seconds * opt.rate);
    std::vector<float> mix(frames * 2);
    player.render(mix.data(), frames);
    float peak = 0;
    for (float v : mix) peak = std::max(peak, std::fabs(v));

    std::FILE* f = std::fopen(argv[4], "wb");
    if (!f) return 1;
    std::fwrite("RIFF", 1, 4, f);
    put32(f, uint32_t(36 + frames * 4));
    std::fwrite("WAVEfmt ", 1, 8, f);
    put32(f, 16);
    put16(f, 1);
    put16(f, 2);
    put32(f, uint32_t(opt.rate));
    put32(f, uint32_t(opt.rate) * 4);
    put16(f, 4);
    put16(f, 16);
    std::fwrite("data", 1, 4, f);
    put32(f, uint32_t(frames * 4));
    for (float v : mix) put16(f, uint16_t(int16_t(std::clamp(std::lround(v * 32767.f), -32768L, 32767L))));
    std::fclose(f);
    std::printf("%zu frames at %.0f Hz, peak %.3f\n", frames, opt.rate, peak);
    if (opt.keep_notes) {
        std::FILE* n = std::fopen(argv[8], "w");
        for (const NoteEvent& e : player.notes())
        {
            std::fprintf(n, "%llu\t%u\t%u\t%u\t%u\t%d\t%.3f\t%.5f\t%u\t", (unsigned long long)e.frame, e.track, e.key,
                         e.velocity, e.program, e.sample, e.hz, e.gain, e.pan);
            for (size_t k = 0; k < e.levels.size(); k++) std::fprintf(n, "%s%.4f", k ? "," : "", e.levels[k]);
            std::fprintf(n, "\n");
        }
        std::fclose(n);
    }
    return 0;
}
