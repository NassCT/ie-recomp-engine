// What a match won gives (native_gains.h): the DS's screen read, and its only button.
//
// The screen is overlay 59 of IE1, 64 of IE2. Its scene holds an object: one for the whole team, another one after a
// match of four. Both work the same way, at other places (Place): +8 the state, 6 to go on (the game then gives
// everything), a count of what is being shown, 8 once all of it is, and copies of the players that take their
// experience little by little; ours in the roster have it at the end. docs/features/NATIVE-SCREENS.md.
#include <ntr/native_gains.h>

#include <algorithm>
#include <optional>

#include <ntr/common.h>
#include <ntr/ie_mod_api.h>

#include "mod_hooks.h"
#include "native_game.h"

namespace ntr {

#ifdef NTR_NATIVE_SCREENS

using namespace native;

namespace {

constexpr uint32_t kClass = per_game(0x0216BDC0u, 0x0216EEA0u);
constexpr int kOverlay = kIe1 ? 59 : 64;
constexpr uint32_t kWireless = per_game(0x020CAC40u, 0x020CA380u) + 0x1A;
constexpr uint32_t kExperienceAt = per_game(0x0207D378u, 0x0207EA1Cu);  // (tables, entry, level): what this player needs in all for it
constexpr uint32_t kGoesOn = 6, kAllShown = 8, kMostLevel = 99;
constexpr uint32_t kSoundOk = 1;
constexpr uint16_t kA = 1, kB = 2;

// The object of each kind, its code and its places.
struct Place {
    uint32_t object, keys, all, set_state;  // its class; (object, pressed): once a frame; (object): everything at once; (object, state)
    uint32_t shows;                         // the first state where it is on the screen
    uint32_t step, times, now;              // what is being shown; the fair play's « times »; the six figures as they grow
    uint32_t items, players, size, left, copies;  // how many (u16) then their numbers; a line for each, its size, where it has what is still to add; pointers
    int most;
};
constexpr Place kPlaces[2] = {
    {per_game(0x0216C0F4u, 0x0216F1E4u), per_game(0x0216B568u, 0x0216E620u), per_game(0x0216B54Cu, 0x0216E5C4u), per_game(0x02169368u, 0x0216C33Cu),
     5, 0x30, 0x38, 0x3C, 0x6C, 0x78, 0x30, 0x20, 0x378, 16},
    {per_game(0x0216BF30u, 0x0216F010u), per_game(0x021678A4u, 0x0216A834u), per_game(0x021674B4u, 0x0216A434u), per_game(0x021675E4u, 0x0216A574u),
     4, 0x44, 0x4C, 0x50, 0x80, 0x8C, 0x34, 0x24, 0x160, 4},
};

const int kOwner = 0;  // the hooks' owner in the registry (the runtime)
bool g_ready = false, g_shown = false;
GainsView g_last;  // what it said before it closes: the players get their experience then

// The experience a level starts and ends at, asked of the game for who is on the screen.
struct Level {
    uint32_t uid = 0, level = 0, from = 0, to = 0;
} g_levels[16];

struct Screen {
    uint32_t object = 0;
    const Place* at = nullptr;
};

Screen screen() {
    if (!g_ready || !pages_on()) return {};
    const uint32_t manager = state().scenes(), scene = manager ? rd32(manager + 0x80u) : 0;
    if (!valid(scene) || rd32(scene) != kClass || overlay_at(kClass) != kOverlay || rd8(kWireless)) return {};
    const uint32_t object = rd32(scene + 8);
    if (!valid(object)) return {};
    for (const Place& p : kPlaces)
        if (rd32(object) == p.object) return {object, &p};
    return {};
}

int keys_before(IeHookCall* call, void*) {
    const Screen s = screen();
    if (!s.object || s.object != call->args[0]) return IE_HOOK_CONTINUE;
    const Game game{*reinterpret_cast<Cpu*>(call->cpu)};
    const uint32_t state = rd32(s.object + 8);
    const int area = take_page_area();
    if (state < s.at->shows || state >= kGoesOn) return IE_HOOK_SKIP;
    for (int i = 0; i < s.at->most; i++) {
        const uint32_t copy = rd32(s.object + s.at->copies + 4 * uint32_t(i)), uid = rd16(s.object + s.at->players + s.at->size * uint32_t(i));
        if (!uid || !valid(copy)) continue;
        const uint32_t level = rd8(copy + 0xAAu);
        if (g_levels[i].uid == uid && g_levels[i].level == level) continue;
        const uint32_t from = game(kExperienceAt, {tables(), copy, level});
        g_levels[i] = {uid, level, from, level < kMostLevel ? game(kExperienceAt, {tables(), copy, level + 1}) : from};
    }
    if ((call->args[1] & (kA | kB)) || area == kGainsGoOn) {
        sound(game, kSoundOk);
        if (rd32(s.object + s.at->step) != kAllShown) game(s.at->all, {s.object});
        else game(s.at->set_state, {s.object, kGoesOn});
    }
    return IE_HOOK_SKIP;
}

void read_players(const Screen& s, GainsView& v) {
    int unpacked = 0;
    for (int i = 0; i < s.at->most; i++) {
        const uint32_t line = s.object + s.at->players + s.at->size * uint32_t(i), uid = rd16(line);
        const uint32_t copy = rd32(s.object + s.at->copies + 4 * uint32_t(i)), entry = uid ? state().roster_entry(uid) : 0;
        const std::optional<game::Person> who = entry && valid(copy) ? state().person(entry) : std::nullopt;
        if (!who) continue;
        GainsPlayer p;
        p.who.uid = who->uid, p.who.element = who->element;
        p.who.name = letters_at(who->nickname_at, 16);
        unpacked += native_portrait(entry, PageTeam::Ours, p.who, unpacked < 3);
        p.from = rd8(entry + 0xAAu), p.level = rd8(copy + 0xAAu);
        p.fp = who->fp, p.fp_max = who->fp_max, p.tp = who->tp, p.tp_max = who->tp_max;
        const Level& level = g_levels[i];
        if (p.level >= int(kMostLevel)) {
            p.before = p.now = 1;
        } else if (level.uid == uid && int(level.level) == p.level && level.to > level.from) {
            const auto share = [&](uint32_t xp) { return xp <= level.from ? 0.0f : std::min(1.0f, float(xp - level.from) / float(level.to - level.from)); };
            p.now = share(rd32(copy + 0x60u));
            p.before = p.level > p.from ? 0.0f : share(who->xp);
        }
        for (uint32_t n = 0, all = std::min(rd32(line + 0x18), 4u); n < all; n++) {
            TeamTechnique t;
            if (read_technique(rd32(line + 8 + 4 * n), 0, t)) p.learned.push_back(std::move(t));
        }
        v.players.push_back(std::move(p));
    }
}

}  // namespace

void native_gains_install_hooks() {
    if (g_ready || modhooks::locked()) return;
    g_ready = true;
    for (const Place& p : kPlaces) {
        const std::string where = hook_place(kOverlay, p.keys);
        modhooks::Target target;
        std::string error;
        if (modhooks::resolve(where, target, error) && modhooks::add(&kOwner, target, IE_HOOK_PRE, keys_before, nullptr) >= 0) continue;
        g_ready = false;
        NTR_LOG("[gains] no hook on %s %s\n", where.c_str(), error.c_str());
    }
}

void native_gains_forget() {
    g_last = {};
    for (Level& level : g_levels) level = {};
}

bool native_gains_view(GainsView& v) {
    const Screen s = screen();
    if (!s.object) {
        if (g_shown) native_gains_forget(), drop_page_areas();  // a click made as it closed is not for the next page
        g_shown = false;
        return false;
    }
    g_shown = true;
    const uint32_t state = rd32(s.object + 8);
    if (state >= kGoesOn && !g_last.players.empty()) v = g_last;
    v.dark = state < s.at->shows ? 1 : 1 - gpu2d_light();
    if (v.dark >= 1 || !v.players.empty()) return true;
    read_match_score(v);
    int both = 0;  // of the experience
    int* const figures[6] = {&v.points, &v.fair_count, &v.fair, &both, &v.prestige, &v.friendship};
    for (uint32_t i = 0; i < 6; i++) *figures[i] = int(rd32(s.object + s.at->now + 4 * i));
    v.fair_times = int(rd32(s.object + s.at->times));
    v.counted = rd32(s.object + s.at->step) == kAllShown;
    for (uint32_t i = 0, all = std::min<uint32_t>(rd16(s.object + s.at->items), 3); i < all; i++)
        if (const uint32_t item = rd16(s.object + s.at->items + 2 + 2 * i)) v.items.push_back({item_name(item), item_at(item).kind});
    read_players(s, v);
    g_last = v;
    return true;
}

#else

void native_gains_install_hooks() {}
bool native_gains_view(GainsView&) { return false; }
void native_gains_forget() {}

#endif

}  // namespace ntr
