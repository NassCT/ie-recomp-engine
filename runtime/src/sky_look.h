// The player's choice of hour and weather, and what it looks like (sky.h draws it).
#pragma once

#include <algorithm>
#include <string>
#include <string_view>

#include "sky.h"

namespace ntr {

struct SkyChoice {
    enum class Hour { Game, Clock, Evening, Night } hour = Hour::Game;  // Clock: the PC's
    enum class Weather { Game, Snow, Rain } weather = Weather::Game;
    bool ground = false;  // the techniques mark the pitch (ground_marks.h)
    bool on() const { return hour != Hour::Game || weather != Weather::Game || ground; }
    bool operator==(const SkyChoice&) const = default;
};

// For the log.
inline std::string sky_name(const SkyChoice& c) {
    static constexpr const char* kHours[] = {"game", "clock", "evening", "night"};
    static constexpr const char* kWeathers[] = {"game", "snow", "rain"};
    return std::string("hour ") + kHours[int(c.hour)] + ", weather " + kWeathers[int(c.weather)] + (c.ground ? ", marks on the pitch" : "");
}

// "night+snow": words in any order; one that is not known counts for nothing.
inline SkyChoice sky_choice_of(std::string_view text) {
    SkyChoice c;
    const auto has = [&](std::string_view word) { return text.find(word) != std::string_view::npos; };
    if (has("clock")) c.hour = SkyChoice::Hour::Clock;
    if (has("evening")) c.hour = SkyChoice::Hour::Evening;
    if (has("night")) c.hour = SkyChoice::Hour::Night;
    if (has("snow")) c.weather = SkyChoice::Weather::Snow;
    if (has("ground")) c.ground = true;
    if (has("rain")) c.weather = SkyChoice::Weather::Rain;
    return c;
}

// `minutes` of the day, for Hour::Clock. The evening comes from 17:30 on, the night from 20:00 to 6:00, the dawn is an evening.
inline sky::Look sky_look_at(const SkyChoice& c, int minutes) {
    sky::Look look;
    if (c.hour == SkyChoice::Hour::Evening) look.dusk = 1;
    if (c.hour == SkyChoice::Hour::Night) look.night = 1;
    if (c.hour == SkyChoice::Hour::Clock) {
        const auto between = [&](int from, int to) { return std::clamp(float(minutes - from) / float(to - from), 0.0f, 1.0f); };
        const float falls = between(19 * 60, 20 * 60), rises = between(6 * 60, 7 * 60);
        look.night = minutes >= 12 * 60 ? falls : 1 - rises;
        look.dusk = minutes >= 12 * 60 ? between(17 * 60 + 30, 18 * 60 + 30) : 1 - between(7 * 60, 8 * 60);
        look.dusk = std::max(0.0f, look.dusk - look.night);
    }
    if (c.weather == SkyChoice::Weather::Snow) look.snow = 1;
    if (c.weather == SkyChoice::Weather::Rain) look.rain = 1;
    return look;
}

// For the frames to come, on the scene of the towns and matches. `place`: another number in another place.
// `ready`: it may come at any moment, the places of the polygons are kept.
void gpu3d_set_sky(const sky::Look& look, bool match, uint32_t place, bool ready = false);
bool gpu3d_sky_on();  // the place shown has it
void sky_set(const SkyChoice& choice);
void sky_frame(bool replay = false);  // once per frame: chooses the look from the place the game is in
bool sky_has_ground();  // the techniques can mark the pitch of this game

}  // namespace ntr
