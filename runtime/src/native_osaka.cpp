// The pages of the training centre (native_osaka.h). The scenes of the cartridge go on under them (overlay 30 of IE1, 35 of
// IE2, the same code): the choice answers the script with the section, the result has given the stats when it opens. The
// pages press their buttons. docs/features/NATIVE-SCREENS.md.
#include <ntr/native_osaka.h>

#include <algorithm>
#include <cstdint>

#include "native_game.h"
#include "team_rules.h"

namespace ntr {

#ifdef NTR_NATIVE_SCREENS

using namespace native;

namespace {

constexpr uint32_t kChoice = per_game(0x0216A260u, 0x0216D100u), kResult = per_game(0x0216A38Cu, 0x0216D22Cu);  // their functions

// Both: where the scene is (5: it takes the buttons, 6: it is done and waits for the script, 7: it goes dark), something over it.
constexpr uint32_t kState = 0x10, kOver = 0x14, kReady = 5, kGoesDark = 7;
// The choice: its lines {u16 section, u8 open, u8}, how many, the cursor.
constexpr uint32_t kLines = 0x94, kCount = 0xAC, kCursor = 0xB0;
// The result: the section, whether it has a second stat to show, the team (u16), how many, then for each of the two stats
// 16 values before and 16 gains.
constexpr uint32_t kSection = 0x1C, kSecond = 0x24, kTeam = 0x28, kPlayers = 0x48, kBefore = 0x4C, kGains = 0xCC, kMost = 16;
constexpr uint32_t kMoveCursor = per_game(0x02136484u, 0x021379E0u), kShowCursor = per_game(0x02166F0Cu, 0x02169DC0u);  // (cursor, line), then (scene, cursor, 8)
constexpr uint32_t kSoundMove = 8;
constexpr int kAcross = 3;

struct State {  // of the pages: nothing of the game
    OsakaView view;
    uint32_t table = 0;
    int frames = 0, leaving = 0;
} g;

uint32_t scene() {
    const uint32_t object = scene_object_of(0);
    if (!valid(object)) return 0;
    const uint32_t table = rd32(object);
    return table == kChoice || table == kResult ? object : 0;
}

void read_choice(uint32_t object) {
    OsakaView& v = g.view;
    v.sections.clear();
    for (uint32_t i = 0, all = std::min<uint32_t>(rd32(object + kCount), kOsakaSections); i < all; i++) {
        const uint32_t line = object + kLines + 4 * i;
        if (rd16(line) < kOsakaSections) v.sections.push_back({rd16(line), rd8(line + 2) != 0});
    }
    v.chosen = std::clamp(int(rd32(object + kCursor)), 0, std::max(0, int(v.sections.size()) - 1));
    v.ready = !v.sections.empty();
}

// Once: nothing of it moves.
void read_result(uint32_t object) {
    OsakaView& v = g.view;
    v.done = true;
    v.section = int(std::min<uint32_t>(rd32(object + kSection), kOsakaSections - 1));
    for (uint32_t i = 0, all = std::min(rd32(object + kPlayers), kMost); i < all; i++) {
        const uint32_t uid = rd16(object + kTeam + 2 * i), entry = uid ? state().roster_entry(uid) : 0;
        const auto who = entry ? state().person(entry) : std::nullopt;
        if (!who) continue;
        OsakaView::Player p;
        p.who.uid = who->uid, p.who.element = who->element, p.who.level = rd8(entry + 0xAAu);
        p.who.name = letters_at(who->nickname_at, 16);
        for (uint32_t k = 0; k < 2; k++) {
            const uint32_t at = 4 * (i + kMost * k);
            p.before[k] = int(rd32(object + kBefore + at)), p.gain[k] = int(rd32(object + kGains + at));
        }
        v.players.push_back(std::move(p));
    }
    v.ready = true;
}

uint16_t choice_frame(const Game& game, uint32_t object, const PageInput& in) {
    using enum team::Key;
    read_choice(object);
    OsakaView& v = g.view;
    const int all = int(v.sections.size());
    if (in.pressed & kB || in.area == kOsakaBack) return kB;
    int to = v.chosen;
    if (in.repeated & kLeft) to--;
    if (in.repeated & kRight) to++;
    if (in.repeated & kUp) to -= kAcross;
    if (in.repeated & kDown) to += kAcross;
    if (in.area >= kOsakaSection && in.area < kOsakaSection + all) to = in.area - kOsakaSection;
    if (to != v.chosen && to >= 0 && to < all) {
        game(kMoveCursor, {object + kCursor, uint32_t(to)});  // the DS screen under the page follows
        game(kShowCursor, {object, object + kCursor, 8});
        v.chosen = to;
        sound(game, kSoundMove);
        return 0;
    }
    return in.pressed & kA || in.area == kOsakaGo ? uint16_t(kA) : uint16_t(0);  // a closed one: the game's refusal
}

}  // namespace

bool native_osaka_open() { return over_on() && scene(); }

void native::osaka_forget() { g = {}; }

uint16_t native::osaka_frame(const Game& game, PageInput in) {
    using enum team::Key;
    const uint32_t object = scene();
    if (!object) return 0;
    if (const uint32_t table = rd32(object); table != g.table) g = {}, g.table = table;
    const uint32_t now = rd32(object + kState);
    if (now >= kGoesDark) {
        g.leaving = g.leaving ? std::max(g.leaving - 1, 1) : kFadeFrames;
        return 0;
    }
    if (now < kReady) return 0;
    const bool result = g.table == kResult;
    if (!g.view.ready) result ? read_result(object) : read_choice(object);
    g.frames = std::min(g.frames + 1, int(kFadeFrames));
    int unpacked = 0;
    for (OsakaView::Player& p : g.view.players)
        if (!p.who.picture) unpacked += native_portrait(state().roster_entry(uint32_t(p.who.uid)), PageTeam::Ours, p.who, unpacked < 3);
    if (now != kReady || rd32(object + kOver)) return 0;
    if (!result) return choice_frame(game, object, in);
    if (!(in.pressed & (kA | kB)) && in.area != kOsakaGo) return 0;
    wr8(object + kSecond, 0);  // both are on the page
    return kA;
}

bool native_osaka_view(OsakaView& v) {
    if (!native_osaka_open()) {
        if (g.table) osaka_forget();
        return false;
    }
    v = g.view;
    v.theme = theme_on();
    v.ie1 = kIe1;
    v.dark = !v.ready ? 1.0f : darkness(g.frames, g.leaving);
    return true;
}

#else

bool native_osaka_view(OsakaView&) { return false; }
bool native_osaka_open() { return false; }

#endif

}  // namespace ntr
