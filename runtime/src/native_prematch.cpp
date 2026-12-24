// The teams before a match (native_prematch.h): what the DS's screen knows, read, and its two ways out, taken.
//
// The screen is overlay 64 of IE1, 69 of IE2. Its object: +8 the state (1 to 3 it loads, 4 it shows, 8 the match begins,
// 9 the Formation screen opens), +0xC the page (0 the crests, 1 ours, 2 the rivals), +0x18 a page that turns. The page of
// the crests waits for A: it stays under ours. docs/features/NATIVE-SCREENS.md.
#include <ntr/native_prematch.h>

#include <algorithm>
#include <cstdio>
#include <optional>
#include <unordered_map>

#include <ntr/common.h>
#include <ntr/ie_mod_api.h>

#include "formations.h"
#include "mod_hooks.h"
#include "native_game.h"
#include "prematch_rules.h"

namespace ntr {

#ifdef NTR_NATIVE_SCREENS

using namespace native;

std::string presence_team_name(int team);  // discord.cpp

namespace {

constexpr uint32_t kClass = per_game(0x02169354u, 0x0216C2D4u);
constexpr int kOverlay = kIe1 ? 64 : 69;
constexpr uint32_t kKeys = per_game(0x02167194u, 0x0216A118u);      // (object, pressed): once a frame
constexpr uint32_t kSetState = per_game(0x02166500u, 0x02169480u);  // (object, state)
constexpr uint32_t kShows = 4, kBegins = 8, kOpensFormation = 9;
constexpr uint32_t kBusy = per_game(0x020C4FA0u, 0x020C49A0u) + 4;   // the story's box has the screen
constexpr uint32_t kWireless = per_game(0x020CAC40u, 0x020CA380u) + 0x1A;
constexpr uint32_t kTeams = 0x17C, kTeamSize = 0x40, kCrest = 0x20, kShape = 0x22;  // of the tables: each team's line
constexpr uint32_t kPlaces = 0x81F0, kPlaceCount = 0x84;  // of the roster
constexpr uint32_t kSoundOk = 1, kLevel = 0x25;  // of the library's stats
constexpr uint16_t kA = 1, kX = 0x400, kRight = 0x10, kLeft = 0x20, kUp = 0x40, kDown = 0x80;

const int kOwner = 0;  // the hook's owner in the registry (the runtime)
bool g_ready = false;
int g_duel = -1;  // the one looked at, -1: the first shown
bool g_shown = false;

// The levels, asked of the game's library once for each player: the roster's own byte is not what the sheets show.
std::unordered_map<uint32_t, int> g_levels;  // by entry and who is there
uint32_t level_key(uint32_t entry) { return entry << 16 | rd16(entry + 0x42u); }

uint32_t object() {
    if (!g_ready || !pages_on()) return 0;
    const uint32_t manager = state().scenes(), p = manager ? rd32(manager + 0x80u) : 0;
    if (!valid(p) || rd32(p) != kClass || overlay_at(kClass) != kOverlay) return 0;
    return rd8(kWireless) || rd32(kBusy) ? 0 : p;
}

struct Teams {
    uint32_t entry[2][team::kEleven] = {};
    team::Formation shape[2];
    std::vector<PrematchDuel> duels;
};

Teams teams() {
    Teams out;
    int element[2][team::kEleven] = {};
    const uint32_t places = at(game::Symbol::roster) + kPlaces;
    for (uint32_t i = 0; i < kPlaceCount; i++) {
        const uint32_t e = rd32(places + 4 * i);
        const std::optional<game::Person> who = valid(e) ? state().person(e) : std::nullopt;
        // The reserve has no spot; the bench has those after the eleven.
        if (!who || who->spot < 1 || who->spot > team::kEleven) continue;
        const int side = who->ours ? 0 : 1, spot = who->spot - 1;
        if (out.entry[side][spot]) continue;
        out.entry[side][spot] = e;
        element[side][spot] = who->element;
    }
    for (uint32_t side = 0; side < 2; side++) out.shape[side] = pitch_shape(rd16(tables() + kTeams + side * kTeamSize + kShape));
    out.duels = prematch::duels(out.shape, element);
    return out;
}

int keys_before(IeHookCall* call, void*) {
    const uint32_t o = call->args[0];
    if (!o || o != object()) return IE_HOOK_CONTINUE;
    const Game game{*reinterpret_cast<Cpu*>(call->cpu)};
    const uint16_t pressed = uint16_t(call->args[1]);
    const int area = take_page_area();
    if (rd32(o + 8) != kShows || rd32(o + 0x18u)) return IE_HOOK_SKIP;
    for (const auto& side : teams().entry)
        for (const uint32_t e : side)
            if (e && !g_levels.contains(level_key(e))) g_levels[level_key(e)] = int(game(code::kStat, {tables(), e, kLevel, 0}));
    const uint32_t page = rd32(o + 0xCu);
    if ((pressed & kA) || area == kPrematchPlay) {
        sound(game, kSoundOk);
        game(kSetState, {o, kBegins});
    } else if ((pressed & kX) || area == kPrematchShape) {
        sound(game, kSoundOk);
        wr32(o + 0xCu, 1);  // of our team, as with "Infos" on its page
        game(kSetState, {o, kOpensFormation});
        wr32(o + 0xCu, page);
    } else if (area >= kPrematchDuel && area < kPrematchDuel + team::kEleven) {
        g_duel = area - kPrematchDuel;
    } else if (pressed & (kRight | kLeft | kUp | kDown)) {
        const std::vector<PrematchDuel> all = teams().duels;
        const int n = int(all.size()), now = g_duel >= 0 && g_duel < n ? g_duel : prematch::first_shown(all);
        if (n) g_duel = (now + (pressed & (kRight | kDown) ? 1 : n - 1)) % n;
    }
    return IE_HOOK_SKIP;
}

}  // namespace

void native_prematch_install_hooks() {
    if (g_ready || modhooks::locked()) return;
    const std::string where = hook_place(kOverlay, kKeys);
    modhooks::Target target;
    std::string error;
    g_ready = modhooks::resolve(where, target, error) && modhooks::add(&kOwner, target, IE_HOOK_PRE, keys_before, nullptr) >= 0;
    if (!g_ready) NTR_LOG("[prematch] no hook on %s %s\n", where.c_str(), error.c_str());
}

bool native_prematch_open() { return object() != 0; }

void native_prematch_forget() {
    g_duel = -1;
    g_levels.clear();
}

bool native_prematch_view(PrematchView& v) {
    const uint32_t o = object();
    if (!o) {
        if (g_shown) native_prematch_forget(), drop_page_areas();  // a click made as it closed is not for the next page
        g_shown = false;
        return false;
    }
    g_shown = true;
    v.dark = 1 - gpu2d_light();
    if (rd32(o + 8) < kShows) {
        v.dark = 1;
        return true;
    }
    const Teams all = teams();
    int unpacked = 0;
    for (int side = 0; side < 2; side++) {
        v.team[side] = presence_team_name(side);
        crest(rd16(tables() + kTeams + uint32_t(side) * kTeamSize + kCrest), v.crest[side]);
        v.shape[side] = all.shape[side];
        for (size_t i = 0; i < v.player[side].size(); i++) {
            const uint32_t e = all.entry[side][i];
            const std::optional<game::Person> who = e ? state().person(e) : std::nullopt;
            if (!who) continue;
            TeamPlayer& p = v.player[side][i];
            p.uid = who->uid;
            p.name = letters_at(who->nickname_at, 16);
            p.position = who->position, p.element = who->element, p.captain = who->captain;
            const auto level = g_levels.find(level_key(e));
            p.level = level == g_levels.end() ? 0 : level->second;
            unpacked += native_portrait(e, side ? PageTeam::Rivals : PageTeam::Ours, p, unpacked < 3);
        }
    }
    v.duels = all.duels;
    v.duel = g_duel >= 0 && g_duel < int(v.duels.size()) ? g_duel : prematch::first_shown(v.duels);
    return true;
}

#else

void native_prematch_install_hooks() {}
bool native_prematch_view(PrematchView&) { return false; }
bool native_prematch_open() { return false; }
void native_prematch_forget() {}

#endif

}  // namespace ntr
