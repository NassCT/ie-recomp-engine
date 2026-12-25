// When the graphics card stops drawing the 3D by itself (host_native3d.cpp): it takes too long, or
// the game did not survive the last starts with it. Header-only, without SDL: tested alone.
#pragma once

#include <cstdint>
#include <sstream>
#include <string>

namespace ntr::native3d {

// Judges the measured frames (about one a second or two). One slow frame means nothing: a town
// that loads, another program. kSlowProbes in a row do.
class SlowWatch {
public:
    static constexpr uint64_t kTooSlowNs = 14'000'000;  // the game would not stay at 60 frames/s
    static constexpr int kSlowProbes = 5;

    enum class Advice {
        Nothing,
        LessSmoothing,  // supersampling first: the picture keeps its size
        Compare,        // still too slow without it: is the processor any faster?
    };

    // `size`: pixels of the 3D frame, supersampling included.
    Advice probe(uint64_t ns, int samples, uint64_t size) {
        if (ns <= kTooSlowNs || size == kept_size_) {
            slow_ = 0;
            return Advice::Nothing;
        }
        if (++slow_ < kSlowProbes) return Advice::Nothing;
        slow_ = 0;
        return samples > 1 ? Advice::LessSmoothing : Advice::Compare;
    }
    // After Compare. The card works while the processor goes on with the game, and its time has the
    // 2D in it, which the processor would have to enlarge as well: close to each other, it is the better one.
    bool card_stays(double processor_ms, uint64_t card_ns, uint64_t size) {
        if (processor_ms * 1.25e6 < double(card_ns)) return false;
        kept_size_ = size;
        return true;
    }
    void reset() { slow_ = 0, kept_size_ = 0; }

private:
    int slow_ = 0;
    uint64_t kept_size_ = 0;  // not judged again at this size: the processor is no faster there
};

// The starts with the graphics card that did not get as far as a few seconds of play, kept in a
// small file: "<engine version> <count>". A driver that takes the game down would otherwise do it
// at every start, before the player can reach the setting.
struct StartRecord {
    static constexpr int kMostFailed = 2;
    // Drawn by the card, or shown (a long opening without 3D): the start went well.
    static constexpr uint64_t kGoodDrawn = 300, kGoodShown = 1200;

    static int failed(const std::string& text, const std::string& version) {
        std::istringstream in(text);
        std::string v;
        int n = 0;
        return in >> v >> n && v == version && n > 0 ? n : 0;  // another engine gets its chance
    }
    static std::string write(const std::string& version, int n) { return version + " " + std::to_string(n) + "\n"; }
};

}  // namespace ntr::native3d
