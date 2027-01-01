// When the hour and the weather of sky.h are drawn, and which ones, and what the techniques leave on the pitch
// (docs/graphics/SKY.md). The game's memory is only read.
#include <algorithm>
#include <array>
#include <cstdlib>
#include <ctime>
#include <string>
#include <utility>

#include "game.h"
#include "game_address.h"
#include "native_game.h"
#include "runtime.h"
#include "sky_look.h"
#include "sky_place.h"
#include "sky_places.h"

namespace ntr {

namespace {

SkyChoice g_choice;

// The place the picture shows. At a door the game names the next one, then fades the picture of this one to black.
sky::ShownPlace g_place;

sky::PlaceName place_named() {
    sky::PlaceName place{};
#ifdef NTR_PLACE_MAP
    for (uint32_t k = 0; k < 7; k++) place[k] = char(rd8(NTR_PLACE_MAP + k));
#endif
    return place;
}

// Outside: the letter of the place's name ("mr01b04"). i: a room; b: the open air; d: a labyrinth.
bool place_is_outside() { return g_place.name()[0] == 'm' && g_place.name()[4] == 'b'; }

#if defined(NTR_PLACE_MAP) && defined(NTR_EUROPEAN)
const sky::PlaceName& place_name() { return g_place.name(); }
#endif

// What the game itself shows there.
OwnSky own_sky() {
#if defined(NTR_PLACE_MAP) && defined(NTR_EUROPEAN)
    return own_sky_of(place_name().data(), !native::kIe1, native::kIe1 ? 0 : rd32(native::per_game(0, 0x020DBED0u)));
#else
    return {};
#endif
}

uint32_t place_number() {
    uint32_t n = 2;
#ifdef NTR_PLACE_MAP
    for (uint32_t k = 0; k < 7; k++) n = n * 31 + uint8_t(g_place.name()[k]);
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

// What is heard of the weather that is shown: nothing without a picture of it (at the DS's size), nor in a film.
// `own_snow`: how hard the game's own snow falls there, which has no sound in the game.
void hear(const sky::Look& look, float own_snow = 0) {
    bool heard = gpu3d_scale_wanted() > 1;
#ifdef NTR_PRESENCE_MOVIE_AREA
    if (overlay_at(NTR_PRESENCE_MOVIE_AREA) == NTR_PRESENCE_MOVIE_OVERLAY) heard = false;
#endif
    if (!heard) return sound_weather(0, 0, 0);
    sound_weather(look.rain, look.storm, std::max({look.snow * (1 + look.blizzard * 0.5f), look.leaves * 0.6f, own_snow * 1.5f}));
    // The thunder comes after its lightning, later and lower from further away. A weak storm, or one lightning in three, has none.
    static bool lit = false;
    const float time = gpu3d_sky_time(), since = look.storm > 0.5f ? sky::since_lightning(time) : -1;
    const bool was = std::exchange(lit, since >= 0 && since < 60);
    if (!lit || was) return;
    const uint32_t which = uint32_t(time / 420);
    const float away = sky::chance(which + 7201u) * 1.5f;
    if (away < 1) sound_thunder(0.25f + away * 2.2f, 1 - away);
}

}  // namespace

void sky_set(const SkyChoice& choice) { g_choice = choice; }

bool sky_has_ground() {
#ifdef NTR_GROUND
    return true;
#else
    return false;
#endif
}

#ifdef NTR_PRESENCE_AREA
static uint32_t last_place = 0;  // 0: a place without a sky; coming out of it, the weather is there at once
#endif

// The place the picture of a savestate shows. The 3D is drawn before the next sky_frame, by the load itself in a rewind.
void sky_state(StateIo& io) {
    g_place.state(io);
#ifdef NTR_PRESENCE_AREA
    if (!io.loading() || !io.ok()) return;
    const int screen = overlay_at(NTR_PRESENCE_AREA);
    const uint32_t place = screen == 1 ? 1 : screen == 0 && place_is_outside() ? place_number() : 0;
    if (place != last_place) sky_frame(true);
#endif
}

void sky_frame(bool replay) {
#ifdef NTR_PRESENCE_AREA
    static sky::Look last;
    const uint32_t before = std::exchange(last_place, 0);
    const int screen = overlay_at(NTR_PRESENCE_AREA);  // 0: the towns, 1: a match (NTR_PRESENCE_SCREENS)
    g_place.frame(screen, place_named(), gpu2d_light());
    const bool match = screen == 1;
    if (!match && !(screen == 0 && place_is_outside())) return hear({}), gpu3d_set_sky({}, false, 0);
    last_place = match ? 1 : place_number();
    if (last_place != before) last = {};
    if (!g_choice.on() && !last.any()) return hear({}), gpu3d_set_sky({}, false, 0);
    static const char* const at = std::getenv("NTR_SKY_AT");  // seconds since 1970, for tests: goes on with the frames
    static uint32_t tested = 0;
    const std::time_t now = at ? std::time_t(std::atoll(at) + tested++ / 60) : std::time(nullptr);
    int minutes = 0, month = 1;
    if (const std::tm* local = std::localtime(&now)) minutes = local->tm_hour * 60 + local->tm_min, month = local->tm_mon + 1;
    if (g_choice.hour == SkyChoice::Hour::Cycle) minutes = int(now % 1440);
    sky::Look look = sky_look_at(g_choice, minutes, month, int64_t(now));
    if (!match) look = fit_look(look, own_sky(), g_choice.weather == SkyChoice::Weather::Changing);
    if (match) look.fog *= 1 - look.blizzard * 0.55f;  // the techniques and the ball are to be seen
    // Another hour, light or weather, in the same place: it comes little by little.
    if (last_place == before) ease_look(look, last);
    last = look;
#if defined(NTR_PLACE_MAP) && defined(NTR_EUROPEAN)
    if (!match) look.lamps = sky::lamps_of(place_name().data(), !native::kIe1);
#endif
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
    hear(look, !match && g_choice.weather != SkyChoice::Weather::Game ? own_sky().snow : 0);
#endif
}

}  // namespace ntr
