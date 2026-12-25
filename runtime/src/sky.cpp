// When the hour and the weather of sky.h are drawn, and which ones (docs/graphics/SKY.md).
#include <algorithm>
#include <ctime>
#include <string>

#include "game.h"
#include "runtime.h"
#include "sky_look.h"

namespace ntr {

namespace {

SkyChoice g_choice;

// Outside: the letter of the place's name ("mr01b04"). i: a room; b: the open air; d: a labyrinth.
bool place_is_outside() {
#ifdef NTR_PLACE_MAP
    return rd8(NTR_PLACE_MAP) == 'm' && rd8(NTR_PLACE_MAP + 4) == 'b';
#else
    return false;
#endif
}

uint32_t place_number() {
    uint32_t n = 2;
#ifdef NTR_PLACE_MAP
    for (uint32_t k = 0; k < 7; k++) n = n * 31 + rd8(NTR_PLACE_MAP + k);
#endif
    return n;
}

}  // namespace

void sky_set(const SkyChoice& choice) { g_choice = choice; }

void sky_frame() {
#ifdef NTR_PRESENCE_AREA
    if (!g_choice.on()) return gpu3d_set_sky({}, false, 0);
    const int screen = overlay_at(NTR_PRESENCE_AREA);  // 0: the towns, 1: a match (NTR_PRESENCE_SCREENS)
    const bool match = screen == 1;
    if (!match && !(screen == 0 && place_is_outside())) return gpu3d_set_sky({}, false, 0);
    int minutes = 0;
    if (g_choice.hour == SkyChoice::Hour::Clock) {
        const std::time_t now = std::time(nullptr);
        if (const std::tm* local = std::localtime(&now)) minutes = local->tm_hour * 60 + local->tm_min;
    }
    gpu3d_set_sky(sky_look_at(g_choice, minutes), match, match ? 1 : place_number());
#endif
}

}  // namespace ntr
