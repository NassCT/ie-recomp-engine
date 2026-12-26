// When the hour and the weather of sky.h are drawn, and which ones, and what the techniques leave on the pitch
// (docs/graphics/SKY.md). The game's memory is only read.
#include <algorithm>
#include <cstdlib>
#include <ctime>
#include <string>
#include <utility>

#include "game.h"
#include "game_address.h"
#include "native_game.h"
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

// The scene of a technique is played by the event scripts, by its number (command.dat, 0x18).
#if defined(NTR_OBJ_EVENT_MANAGER) && defined(NTR_MATCH_COMMANDS) && defined(NTR_MATCH_PLAY_CLASS) && defined(NTR_EUROPEAN)
#define NTR_GROUND 1
constexpr uint32_t kEventNumber = NTR_OBJ_EVENT_MANAGER + native::per_game(0x1898u, 0x189Cu);
constexpr uint32_t kViewX = native::per_game(0x020C4D9Cu, 0x020C476Cu), kViewY = native::per_game(0x020C4D98u, 0x020C4770u);  // as native_match.cpp
constexpr float kDot = 1.75f;  // pixels of the field for a unit of sky.h
ground::Ground g_ground;

bool in_ram(uint32_t a) { return a >= 0x02000000u && a < 0x02400000u - 0x100u && !(a & 3); }

// The power of the technique that has this scene.
int power_of(uint32_t scene) {
    const uint32_t table = rd32(NTR_MATCH_STATE + NTR_MATCH_COMMANDS);
    if (!in_ram(table) || !in_ram(table + 512 * 0x1Cu)) return 0;
    for (uint32_t k = 0; k < 512; k++)
        if (rd32(table + k * 0x1Cu + 0x18u) == scene) return rd8(table + k * 0x1Cu + 6u);
    return 0;
}

ground::Moment moment() {
    static uint32_t asked = 0;
    static int power = 0;
    ground::Moment m;
    const uint32_t number = rd32(kEventNumber);
    if (number != asked) power = ground::is_technique(number) ? power_of(number) : 0;
    asked = m.scene = number, m.power = power;
#ifdef NTR_MATCH_PLAY_MANAGER_PTR
    uint32_t manager = rd32(NTR_MATCH_PLAY_MANAGER_PTR);
#ifdef NTR_MATCH_PLAY_MANAGER
    if (!in_ram(manager)) manager = NTR_MATCH_PLAY_MANAGER;  // as match_ai.cpp
#endif
#else
    const uint32_t manager = NTR_MATCH_PLAY_MANAGER;
#endif
    const uint32_t object = in_ram(manager) ? rd32(manager + 0x80u) : 0;
    m.play = in_ram(object) && rd32(object) == NTR_MATCH_PLAY_CLASS;
    m.x = float(int32_t(rd32(NTR_MATCH_BALL))) / 4096, m.y = float(int32_t(rd32(NTR_MATCH_BALL + 4))) / 4096;
    m.held = int32_t(rd32(NTR_MATCH_BALL + NTR_MATCH_BALL_HOLDER)) >= 0;
    m.clock = rd32(NTR_MATCH_CLOCK);
    return m;
}
#endif

}  // namespace

void sky_set(const SkyChoice& choice) { g_choice = choice; }

bool sky_has_ground() {
#ifdef NTR_GROUND
    return true;
#else
    return false;
#endif
}

void sky_frame(bool replay) {
#ifdef NTR_PRESENCE_AREA
    static uint32_t last_place = 0;  // 0: a place without a sky; coming out of it, the weather is there at once
    static sky::Look last;
    const uint32_t before = std::exchange(last_place, 0);
    const int screen = overlay_at(NTR_PRESENCE_AREA);  // 0: the towns, 1: a match (NTR_PRESENCE_SCREENS)
    const bool match = screen == 1;
    if (!match && !(screen == 0 && place_is_outside())) return gpu3d_set_sky({}, false, 0);
    last_place = match ? 1 : place_number();
    if (last_place != before) last = {};
    if (!g_choice.on() && !last.any()) return gpu3d_set_sky({}, false, 0);
    static const char* const at = std::getenv("NTR_SKY_AT");  // seconds since 1970, for tests
    const std::time_t now = at ? std::time_t(std::atoll(at)) : std::time(nullptr);
    int minutes = 0, month = 1;
    if (const std::tm* local = std::localtime(&now)) minutes = local->tm_hour * 60 + local->tm_min, month = local->tm_mon + 1;
    if (g_choice.hour == SkyChoice::Hour::Cycle) minutes = int(now % 1440);
    sky::Look look = sky_look_at(g_choice, minutes, month, int64_t(now));
    // Another hour, light or weather, in the same place: it comes little by little.
    if (last_place == before) ease_look(look, last);
    last = look;
    bool ready = false;
#ifdef NTR_GROUND
    if (match && g_choice.ground && !replay) {  // a replay is of before the marks
        const ground::Moment now = moment();
        g_ground.frame(now);
        ready = true;
        look.marks = ground::is_technique(now.scene) ? g_ground.scene() : now.play ? g_ground.field(kDot) : ground::Marks{};
        look.view_x = (float(int32_t(rd32(kViewX))) + 128) / kDot, look.view_z = (float(int32_t(rd32(kViewY))) + 96) / kDot;
    } else if (!replay) {
        g_ground.clear();
    }
#endif
    gpu3d_set_sky(look, match, last_place, ready);
#endif
}

}  // namespace ntr
