// The player's choice of hour and weather, and what it looks like (sky.h draws it).
#pragma once

#include <algorithm>
#include <array>
#include <cstdint>
#include <string>
#include <string_view>

#include "sky.h"

namespace ntr {

class StateIo;

struct SkyChoice {
    enum class Hour { Game, Clock, Cycle, Evening, Night, Dawn } hour = Hour::Game;  // Clock: the PC's; Cycle: a day in 24 minutes
    enum class Weather { Game, Changing, Snow, Rain, Storm, Fog, Petals, Blizzard, Leaves, Clouds } weather = Weather::Game;
    bool seasons = false;  // Changing: only what the month has
    bool trials = false;   // Changing: the blizzard, leaves and clouds too (always asked), and none as strong as the last one
    bool ground = false;  // the techniques mark the pitch (ground_marks.h)
    bool sun = false;     // lighting = full
    bool on() const { return hour != Hour::Game || weather != Weather::Game || ground || sun; }
    bool operator==(const SkyChoice&) const = default;
};

// For the log.
inline std::string sky_name(const SkyChoice& c) {
    static constexpr const char* kHours[] = {"game", "clock", "cycle", "evening", "night", "dawn"};
    static constexpr const char* kWeathers[] = {"game", "changing", "snow", "rain", "storm", "fog", "petals", "blizzard", "leaves", "clouds"};
    return std::string("hour ") + kHours[int(c.hour)] + ", weather " + kWeathers[int(c.weather)] + (c.seasons ? " by the season" : "") + (c.ground ? ", marks on the pitch" : "") + (c.sun ? ", sunlight" : "");
}

// "night+snow": words in any order; one that is not known counts for nothing.
inline SkyChoice sky_choice_of(std::string_view text) {
    SkyChoice c;
    const auto has = [&](std::string_view word) { return text.find(word) != std::string_view::npos; };
    if (has("clock")) c.hour = SkyChoice::Hour::Clock;
    if (has("cycle")) c.hour = SkyChoice::Hour::Cycle;
    if (has("evening")) c.hour = SkyChoice::Hour::Evening;
    if (has("night")) c.hour = SkyChoice::Hour::Night;
    if (has("dawn")) c.hour = SkyChoice::Hour::Dawn;
    if (has("changing")) c.weather = SkyChoice::Weather::Changing;
    if (has("snow")) c.weather = SkyChoice::Weather::Snow;
    if (has("ground")) c.ground = true;
    if (has("rain")) c.weather = SkyChoice::Weather::Rain;
    if (has("storm")) c.weather = SkyChoice::Weather::Storm;
    if (has("fog")) c.weather = SkyChoice::Weather::Fog;
    if (has("petals")) c.weather = SkyChoice::Weather::Petals;
    if (has("blizzard")) c.weather = SkyChoice::Weather::Blizzard;
    if (has("leaves")) c.weather = SkyChoice::Weather::Leaves;
    if (has("clouds")) c.weather = SkyChoice::Weather::Clouds;
    if (has("trials")) c.trials = true;
    if (has("sun")) c.sun = true;
    if (has("season")) c.seasons = true;
    return c;
}

// The weather of one turn. By the season: drawn, the clear sky two times in five. Else each round of turns has all of them
// once, in an order drawn again each time, and never the same twice in a row. `trials`: the blizzard, leaves and clouds too.
inline SkyChoice::Weather weather_of(int64_t turn, int month, bool seasons, bool trials = false) {
    using Weather = SkyChoice::Weather;
    if (seasons) {
        const float drawn = sky::chance(uint32_t(turn) * 31u + 5u);
        const bool winter = month == 12 || month <= 2, spring = month >= 3 && month <= 5, autumn = month >= 9 && month <= 11;
        if (trials && drawn < 0.16f) return Weather::Clouds;
        if (trials && winter && drawn >= 0.82f && drawn < 0.9f) return Weather::Blizzard;
        if (trials && autumn && drawn >= 0.75f) return Weather::Leaves;
        return drawn < 0.4f ? Weather::Game : drawn < 0.52f ? Weather::Fog : drawn < 0.75f ? (winter ? Weather::Snow : Weather::Rain)
             : winter ? (drawn < 0.9f ? Weather::Snow : Weather::Rain) : spring ? Weather::Petals : Weather::Storm;
    }
    constexpr std::array<Weather, 9> kEvery = {Weather::Game, Weather::Petals, Weather::Snow, Weather::Rain, Weather::Storm, Weather::Fog, Weather::Blizzard, Weather::Leaves, Weather::Clouds};
    const int count = trials ? 9 : 6;
    const auto order = [&](int64_t round) {
        std::array<Weather, 9> all = kEvery;
        for (int k = count - 1; k > 0; k--) std::swap(all[size_t(k)], all[size_t(std::min(k, int(sky::chance(uint32_t(round) * 97u + uint32_t(k)) * float(k + 1))))]);
        return all;
    };
    const int64_t round = turn / count;
    auto now = order(round);
    if (now[0] == order(round - 1)[size_t(count - 1)]) std::swap(now[0], now[1]);  // [1], not the last: the next round looks at that one
    return now[size_t(turn % count)];
}

inline void add_weather(sky::Look& look, SkyChoice::Weather w, float much = 1) {
    using Weather = SkyChoice::Weather;
    if (w == Weather::Snow || w == Weather::Blizzard) look.snow = much;
    if (w == Weather::Blizzard) look.snow = look.blizzard = 1, look.fog = 0.62f;
    if (w == Weather::Rain || w == Weather::Storm) look.rain = much;
    if (w == Weather::Storm) look.storm = 1;
    if (w == Weather::Fog) look.fog = much;
    if (w == Weather::Petals) look.petals = 1;
    if (w == Weather::Leaves) look.leaves = 1;
    if (w == Weather::Clouds) look.clouds = 1;
}

// A weather that changes: each ten minutes has one; the next comes in their last ten seconds (ease_look).
inline void changing_weather(sky::Look& look, int month, int64_t seconds, const SkyChoice& c) {
    constexpr int64_t kTurn = 600, kOver = 10;
    const int64_t turn = (seconds + kOver) / kTurn;
    add_weather(look, weather_of(turn, month, c.seasons, c.trials), c.trials ? 0.55f + 0.45f * sky::chance(uint32_t(turn) * 13u + 3u) : 1);
}

// `minutes` of the day, for Hour::Clock and Hour::Cycle; `month` and `seconds` since any day, for the weather that changes. The evening comes from 17:30 on, the night from 20:00 to 6:00, the dawn has its own light.
inline sky::Look sky_look_at(const SkyChoice& c, int minutes, int month = 1, int64_t seconds = 0) {
    sky::Look look;
    if (c.hour == SkyChoice::Hour::Evening) look.dusk = 1;
    if (c.hour == SkyChoice::Hour::Night) look.night = 1;
    if (c.hour == SkyChoice::Hour::Clock || c.hour == SkyChoice::Hour::Cycle) {
        const auto between = [&](int from, int to) { return std::clamp(float(minutes - from) / float(to - from), 0.0f, 1.0f); };
        const float falls = between(19 * 60, 20 * 60), rises = between(6 * 60, 7 * 60);
        look.night = minutes >= 12 * 60 ? falls : 1 - rises;
        look.dusk = minutes >= 12 * 60 ? between(17 * 60 + 30, 18 * 60 + 30) : 1 - between(7 * 60, 8 * 60);
        look.dusk = std::max(0.0f, look.dusk - look.night);
        look.dawn = c.trials && minutes < 12 * 60 && look.dusk > 0 ? 1 : 0;
    }
    if (c.hour == SkyChoice::Hour::Dawn) look.dusk = look.dawn = 1;
    if (c.weather == SkyChoice::Weather::Changing) changing_weather(look, month, seconds, c);
    else add_weather(look, c.weather);
    if (c.sun) look.sun = 1;
    return look;
}

// `look` with the hour, the light and the weather of `last`, a frame closer to its own: whole in ten seconds. What falls
// comes and stops in six, a few drops or flakes first; the ground gets wet or white after it, dries or melts after it too.
inline void ease_look(sky::Look& look, const sky::Look& last) {
    using sky::Look;
    constexpr float kStep = 1.0f / (10 * 60), kFalls = 1.0f / (6 * 60);
    const auto ease = [&](float Look::*part, float step) { look.*part = std::clamp(look.*part, last.*part - step, last.*part + step); };
    for (float Look::*part : {&Look::night, &Look::dusk, &Look::dawn, &Look::sun, &Look::fog, &Look::petals, &Look::leaves, &Look::clouds, &Look::storm, &Look::blizzard}) ease(part, kStep);
    for (float Look::*part : {&Look::snow, &Look::rain}) ease(part, kFalls);
    look.white = std::clamp(look.snow, last.lying() - kStep, last.lying() + kStep);
    look.wet = std::clamp(look.rain, last.wetness() - kStep, last.wetness() + kStep);
}

// For the frames to come, on the scene of the towns and matches. `place`: another number in another place.
// `ready`: it may come at any moment, the places of the polygons are kept.
void gpu3d_set_sky(const sky::Look& look, bool match, uint32_t place, bool ready = false);
bool gpu3d_sky_on();  // the place shown has it
bool gpu3d_sky_by_processor();  // and the processor paints it, not the graphics card
void gpu3d_set_sky_ease(float ease);  // sky.h `ease`
float gpu3d_sky_time();  // of the picture being drawn, as sky::Sky counts it
void sky_set(const SkyChoice& choice);
void sky_frame(bool replay = false);  // once per frame: chooses the look from the place the game is in
void sky_state(StateIo& io);          // the place shown, in the savestates
bool sky_has_ground();  // the techniques can mark the pitch of this game

}  // namespace ntr
