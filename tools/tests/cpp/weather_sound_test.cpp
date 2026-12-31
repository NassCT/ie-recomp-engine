// The sound of the weather (runtime/src/weather_sound.h). Run by tools/tests/test_sky.py.
#include <cstdio>
#include <cstdlib>
#include <vector>

#include "weather_sound.h"

using namespace ntr;

namespace {

int g_failed = 0;
void check(bool ok, const char* what) {
    if (!ok) std::printf("FAILED: %s\n", what), g_failed++;
}

constexpr double kRate = 32728.5;

std::vector<int16_t> play(WeatherSound& w, double seconds, int16_t under = 0) {
    std::vector<int16_t> out(size_t(seconds * kRate) * 2, under);
    for (size_t at = 0; at < out.size(); at += 1092) w.mix(out.data() + at, std::min<size_t>(1092, out.size() - at) / 2);  // a frame at a time
    return out;
}

double loud(const std::vector<int16_t>& s, double from = 0, double to = 1e9) {
    double sum = 0, n = 0;
    for (size_t i = size_t(from * kRate) * 2; i < std::min(s.size(), size_t(std::min(to * kRate, 1e9)) * 2); i++) sum += double(s[i]) * s[i], n++;
    return n > 0 ? std::sqrt(sum / n) : 0;
}

}  // namespace

int main() {
    WeatherSound none(kRate);
    check(none.silent() && play(none, 0.1, 1234) == std::vector<int16_t>(size_t(0.1 * kRate) * 2, 1234), "no weather leaves the game's sound as it is");

    WeatherSound w(kRate);
    w.set(1, 0, 0);
    const auto rain = play(w, 4);
    check(loud(rain, 0, 0.02) < 0.1 * loud(rain, 1), "the rain comes without a click");
    check(loud(rain, 1) > 300 && loud(rain, 1) < 2500, "the rain is heard, and stays under the game");
    w.set(1, 1, 0);
    check(loud(play(w, 6), 1) > 1.3 * loud(rain, 1), "a storm is louder than the rain");
    w.set(0, 0, 0);
    play(w, 1);
    check(w.silent(), "it goes away with the weather");
    w.set(0, 1, 0);
    check(w.silent(), "a storm without rain is none");

    w.set(0, 0, 1);
    const double snow = loud(play(w, 6), 1);
    check(snow > 100 && snow < loud(rain, 1), "the wind of the snow is softer than the rain");
    w.set(0, 0, 1.5f);
    check(loud(play(w, 6), 1) > 1.3 * snow, "a blizzard blows harder");
    w.set(0, 0, 0);
    play(w, 1);

    w.set(1, 1, 0);
    const double storm = loud(play(w, 3), 1);
    w.strike(1, 1);
    const auto clap = play(w, 9);
    check(loud(clap, 0, 0.99) < 1.3 * storm && loud(clap, 1, 2) > 1.6 * storm, "the thunder comes when it is due");
    check(loud(clap, 7.5) < 1.3 * storm, "and ends");
    w.strike(0, 0);
    check(loud(play(w, 8), 0, 2) < loud(clap, 1, 3), "from far away it is weaker");
    w.strike(0.1f, 1), w.strike(2, 1);
    play(w, 0.5);
    w.set(0, 0, 0);  // a door
    check(loud(play(w, 4), 0.7) == 0 && w.silent(), "indoors the thunder stops too, and the one still to come");

    w.set(1, 1, 0);
    w.strike(0, 1);
    bool wraps = false;
    for (int16_t s : play(w, 3, 32000)) wraps |= s < 0;
    check(!wraps, "over a loud game it stops at the top");
    std::printf(g_failed ? "%d failed\n" : "ok\n", g_failed);
    return g_failed ? EXIT_FAILURE : EXIT_SUCCESS;
}
