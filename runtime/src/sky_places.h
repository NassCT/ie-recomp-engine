// The weather and the hour some places already have in the game itself, and what the weathers of sky_look.h become there
// (docs/graphics/SKY.md). The places are the maps' names; IE1 and IE2 share them.
#pragma once

#include <cstdint>
#include <string_view>

#include "sky_look.h"

namespace ntr {

struct OwnSky {
    float snow = 0;     // it snows there in the game: 1 the blizzard, less a few flakes
    bool dusk = false, night = false;  // painted at that hour
    bool cold = false, south = false;  // the snow country; the islands where it never snows
};

// The snow of the North Peak (IE2): a picture of flakes laid over the view by the maps' scripts, until this point of the story.
constexpr uint32_t kSnowUntil = 30800;

// `story`: IE2's progress of the story; 0 in IE1.
constexpr OwnSky own_sky_of(std::string_view place, bool ie2, uint32_t story) {
    OwnSky own;
    // The tower, the deer park, the school's yard at dusk; the streets of Hokkaido at night.
    for (const std::string_view dusk : {"mr02b91", "mr02b92"}) own.dusk |= place == dusk;
    if (!ie2) {
        own.dusk |= place == "mr01b91";
        return own;
    }
    own.dusk |= place == "mr09b06", own.night = place == "mr10b03" || place == "mr10b04";
    own.cold = place.starts_with("mr10"), own.south = place.starts_with("mr15");
    if (story >= kSnowUntil) return own;
    for (const std::string_view peak : {"mr10b05", "mr10b06", "mr10b07"})
        if (place == peak) own.snow = 1;
    if (place == "mr10b08") own.snow = 0.35f;
    return own;
}

// What the player chose, in a place that has something of its own: the game's is never covered by ours.
inline sky::Look fit_look(sky::Look look, const OwnSky& own, bool changing) {
    if (own.snow > 0) return {};
    if (own.dusk || own.night) look.night = look.dusk = look.dawn = 0;
    if (own.night) look.sun = 0;
    look.own_dusk = own.dusk, look.own_night = own.night;
    if (changing && own.cold) look.snow = std::max(look.snow, look.rain), look.rain = look.storm = look.petals = look.leaves = 0;
    if (changing && own.south) look.rain = std::max(look.rain, look.snow), look.fog *= 1 - look.blizzard, look.snow = look.blizzard = 0;
    return look;
}

}  // namespace ntr
