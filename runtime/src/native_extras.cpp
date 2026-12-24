// The page of the title's Multiplayer menu (native_extras.h). Under it go on the scenes of the cartridge: that menu (0x0E,
// overlay 3), the download (0x14, overlay 14), IE2's link with its other version (0x1B, overlay 3) and the screen that saves
// (overlay 46 of IE1, 51 of IE2). closed_services.cpp answers in the place of the service; the page presses the buttons of
// the whole way, up to the save. docs/features/NATIVE-SCREENS.md.
#include <ntr/native_extras.h>

#include <algorithm>
#include <cstdint>
#include <optional>

#include "closed_services.h"
#include "game.h"
#include "native_game.h"
#include "runtime.h"
#include "team_rules.h"

namespace ntr {

#ifdef NTR_NATIVE_SCREENS

using namespace native;

namespace {

// The scenes, by their functions: the menu, the download, the screen that saves after each, the link.
constexpr uint32_t kMenu = per_game(0x0211E8F8u, 0x021225F4u), kDownload = per_game(0x02124A60u, 0x02124DE0u),
                   kSaves = per_game(0x0216B318u, 0x0216E288u), kLinkSaves = kIe1 ? 0 : moved(0x0216E494u), kLink = kIe1 ? 0 : moved(0x02123040u);

// All of them: where the scene is (4: it takes the buttons), what it shows. The menu: its line, how many of them.
constexpr uint32_t kState = 8, kShows = 0xC, kLine = 0x34, kLines = 0x38, kReady = 4;
constexpr uint32_t kMainMenu = 1, kRefusal = 2;                           // of the menu: its lines, two messages; 4: the lines of the download
constexpr uint32_t kDownloadLine = 3, kLinkLine = 5, kServiceLine = 0;    // and where the two are
constexpr uint32_t kSaved = 4, kFailed = 8;                               // of the screen that saves; its state when it cannot
constexpr uint32_t kNobody = 4, kCut = 5;                                 // of the link: its two failures
constexpr uint32_t kLinkMade = kIe1 ? 0 : moved(0x020D3B60u) + 0x619;     // 1: the two can be linked, 2: they are, and Chaos waits
constexpr uint32_t kTeamShirt = 0x17C + 0x30;                             // from the tables
constexpr uint32_t kSoundMove = 8, kSoundRefused = 4;
constexpr int kMostWait = 900;  // frames on one screen: past it, that screen has something to say

enum class Job : uint8_t { None, Gifts, Link };

struct State {  // of the page: nothing of the game
    ExtrasView view;
    int units[kExtraPlayers] = {};
    int frames = 0, leaving = 0, waited = 0;
    uint32_t seen = 0;  // the scene and what it shows, for `waited`
    Job job = Job::None;
    bool left = false;  // to the DS screens, until the menu is back
} g;

struct Here {
    uint32_t object = 0, table = 0;
};
Here here() {
    const uint32_t object = scene_object_of(0);
    if (!valid(object)) return {};
    const uint32_t table = rd32(object);
    for (const uint32_t known : {kMenu, kDownload, kSaves, kLinkSaves, kLink})
        if (known && table == known) return {object, table};
    return {};
}

void read_lists() {
    ExtrasView& v = g.view;
    v.item_count = v.player_count = 0;
    for (const int gift : {1, 2, 3, 4, 5, 6, 7, 8, 101, 102, 103, 104})
        for (uint32_t id = 1; id < 0x400; id++) {
            const uint32_t at = state().item_name_at(id);
            if (!at || rd8(at + 0x29u) != gift) continue;
            v.items[v.item_count++] = {item_at(id).kind, item_name(id)};
            break;
        }
    constexpr size_t kPlayerLine = 0x38;
    constexpr int kGift = 8;
    for (size_t i = 0; v.player_count < kExtraPlayers; i++) {
        const std::optional<Line> l = cartridge_line("/data_iz/logic/" NTR_LANGUAGE "/usearch.dat", kPlayerLine, i);
        if (!l) break;
        const int unit = l->u8(0x31) & kGift ? unit_of(l->u16(0x2A)) : 0;
        if (unit && std::find(g.units, g.units + v.player_count, unit) == g.units + v.player_count) g.units[v.player_count++] = unit;
    }
}

// What the save has: the game's copy of it, read once more after each change.
void read_save(uint32_t menu) {
    ExtrasView& v = g.view;
    v.have[0] = !gifts_missing();
    if (!kIe1) v.has_link = rd32(menu + kLines) > kLinkLine, v.have[1] = v.has_link && rd8(kLinkMade) >= 2;
}

void to_the_ds() { g.job = Job::None, g.left = true, g.view.saving = false; }

uint16_t menu_frame(const Game& game, uint32_t object, const PageInput& in) {
    using enum team::Key;
    ExtrasView& v = g.view;
    const uint16_t press = g.waited % 4 == 1 ? uint16_t(kA) : uint16_t(0);
    const uint32_t shows = rd32(object + kShows);
    if (shows == kRefusal || shows == kRefusal + 1) return press;  // from the DS menu: it takes nothing else
    if (shows != kMainMenu) {  // the two lines of the download
        if (g.job != Job::Gifts || !gifts_missing()) return press ? uint16_t(kB) : uint16_t(0);
        wr32(object + kLine, kServiceLine);
        return press;
    }
    read_save(object);
    if (g.job != Job::None && v.have[g.job == Job::Link]) g.job = Job::None;
    v.saving = g.job != Job::None;
    if (v.saving) {
        wr32(object + kLine, g.job == Job::Link ? kLinkLine : kDownloadLine);
        return press;
    }
    const int lines = v.has_link ? 2 : 1;
    v.line = std::min(v.line, lines - 1);
    if (in.pressed & kB || in.area == kExtrasBack) {
        title_returns();
        return kB;
    }
    if (in.repeated & (kUp | kDown) && lines > 1) {
        v.line = 1 - v.line;
        sound(game, kSoundMove);
        return 0;
    }
    const int clicked = in.area - kExtrasLine;
    if (clicked >= 0 && clicked < lines) v.line = clicked;
    if (!(in.pressed & kA) && in.area != kExtrasAdd) return 0;
    if (v.have[v.line]) {
        sound(game, kSoundRefused);
        return 0;
    }
    g.job = v.line ? Job::Link : Job::Gifts;
    v.saving = true, g.waited = 0;
    return 0;
}

}  // namespace

bool native_extras_open() {
    if (!pages_on() || host_online_session()) return false;
    const Here at = here();
    if (at.table == kMenu) {
        if (g.left && rd32(at.object + kState) == kReady && rd32(at.object + kShows) == kMainMenu) g.left = false;
        return !g.left;
    }
    if (g.job == Job::None) return false;
    return at.object || !scene_object_of(0);  // or on its way from one to the other
}

void native::extras_forget() { g = {}; }

uint16_t native::extras_frame(const Game& game, PageInput in) {
    const Here at = here();
    if (!at.object) return 0;
    const uint32_t now = rd32(at.object + kState), shows = rd32(at.object + kShows);
    if (at.table == kMenu && !g.view.ready && now == kReady) {
        read_lists();
        g.view.ready = g.view.item_count > 0;
        if (!g.view.ready) g.left = true;
    }
    if (!g.view.ready) return 0;
    if (at.table == kMenu && now > kReady && shows == kMainMenu && g.job == Job::None) g.leaving = g.leaving ? std::max(g.leaving - 1, 1) : kFadeFrames;
    else g.frames = std::min(g.frames + 1, int(kFadeFrames));
    for (int i = 0; i < g.view.player_count; i++) {  // a portrait a frame
        if (g.view.players[i].uid) continue;
        unit_player(*cartridge_unit(g.units[i]), rd16(tables() + kTeamShirt), g.view.players[i], true);
        break;
    }
    const uint32_t seen = at.object ^ shows << 24;
    g.waited = seen == g.seen ? g.waited + 1 : 0, g.seen = seen;
    const bool saves = at.table == kSaves || at.table == kLinkSaves, link = at.table == kLink;
    if (g.job != Job::None && (g.waited > kMostWait || (saves && now == kFailed) || (link && (shows == kNobody || shows == kCut)))) {
        to_the_ds();
        return 0;
    }
    if (now != kReady) return 0;
    if (at.table == kMenu) return menu_frame(game, at.object, in);
    if (saves && shows != kSaved) return 0;
    return g.waited % 4 == 1 ? uint16_t(team::Key::kA) : uint16_t(0);
}

bool native_extras_view(ExtrasView& v) {
    if (!native_extras_open()) {
        if (g.view.ready && !g.left) extras_forget();
        return false;
    }
    v = g.view;
    v.dark = !v.ready ? 1.0f : darkness(g.frames, g.leaving);
    return true;
}

#else

bool native_extras_view(ExtrasView&) { return false; }
bool native_extras_open() { return false; }

#endif

}  // namespace ntr
