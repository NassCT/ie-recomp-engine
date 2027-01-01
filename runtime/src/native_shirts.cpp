// The shirts' page (native_shirts.h). Unlike the other pages it does not take the place of the cartridge's scene: only the
// scene can draw the player in 3D. The page reads its object, hides its sprites (field_menu.cpp) and gives it the buttons.
// What it shares with the other pages is native_game.h, docs/features/NATIVE-SCREENS.md.
#include <ntr/native_shirts.h>

#include <algorithm>

#include "native_game.h"
#include "team_rules.h"

namespace ntr {

#ifdef NTR_NATIVE_SCREENS

using namespace native;

namespace {

constexpr uint32_t kObject = per_game(0x0216EA80u, 0x02171A60u);  // the table of functions of the large screen's scene
constexpr uint32_t kSelect = per_game(0x02169118u, 0x0216C08Cu);  // (scene, list, line, 4: the row of the list as well, 1: the scroll bar)
constexpr uint32_t kTryOn = per_game(0x02166334u, 0x021692A4u);   // (scene, player, look): the player in 3D

// The scene: where it is (5: it takes the buttons), its mode (1 the list, others a question of the wireless games).
constexpr uint32_t kState = 0x0C, kMode = 0x10, kReady = 5;
constexpr uint32_t kList = 0xA4;  // the line, how many, how many shown, the first one shown
constexpr uint32_t kPlayer = 0x15C, kItems = 0x160, kCount = 0x164, kStoryShirt = 0x172, kKeeper = 0x175;
constexpr uint32_t kMostShirts = 256;
constexpr uint32_t kShirtOfFriendlies = 0x3A;  // from the team
constexpr uint32_t kSoundMove = 8;

int g_frames = 0, g_leaving = 0;  // of the picture only
int g_worn = -1;                  // the look worn as the screen opened
bool g_drawn = false;             // the page is in the window: not in a replay, nor without a window

bool wanted_here() { return pages_on() || theme_on() != PageTheme::None; }

uint32_t scene_object() {
    if (!field_menu_asks() || in_match()) return 0;
    const uint32_t object = scene_object_of(0);
    return valid(object) && rd32(object) == kObject && rd32(object + kMode) <= 1 ? object : 0;
}

uint32_t count(uint32_t object) { return std::min(rd32(object + kCount), kMostShirts); }
int item(uint32_t object, uint32_t line) { return rd16(rd32(object + kItems) + 4 * line); }

}  // namespace

void native_shirts_drawn(bool on) { g_drawn = on; }
bool native_shirts_open() { return g_drawn && wanted_here() && scene_object(); }
bool native::shirts_here() { return wanted_here() && scene_object(); }
void native::shirts_forget() { g_frames = g_leaving = 0, g_worn = -1; }

uint16_t native::shirts_frame(const Game& game, uint16_t pressed, int area) {
    const uint32_t object = scene_object(), now = rd32(object + kState);
    if (now < kReady) shirts_forget();
    if (now > kReady) g_leaving = g_leaving ? std::max(g_leaving - 1, 1) : kFadeFrames;
    if (now != kReady) return pressed;
    g_leaving = 0;
    if (g_worn < 0) {  // none chosen yet: the story's, then the team's own, as the scene does
        const uint32_t team = game(code::kGetTeam, {tables(), 0});
        const uint16_t looks[] = {rd16(team + kShirtOfFriendlies), rd16(object + kStoryShirt), rd16(team + 0x26u)};
        for (const uint16_t look : looks)
            if (g_worn <= 0) g_worn = look;
    }
    g_frames = std::min(g_frames + 1, int(kFadeFrames));
    switch (area) {
        case -1: break;
        case kShirtsBack: return pressed | team::kB;
        case kShirtsWear: return pressed | team::kA;
        case kShirtsKeeper: return pressed | team::kX;
        case kShirtsPlayerBefore: return pressed | team::kLeft;
        case kShirtsPlayerNext: return pressed | team::kRight;
        case kPagePrevious: return pressed | team::kUp;
        case kPageNext: return pressed | team::kDown;
        default: {
            const uint32_t line = uint32_t(area - kShirtsLine);
            if (area < kShirtsLine || line >= count(object) || line == rd32(object + kList)) break;
            sound(game, kSoundMove);
            game(kSelect, {object, object + kList, line, 4, 1});
            game(kTryOn, {object, rd16(object + kPlayer), item_at(uint32_t(item(object, line))).which});
        }
    }
    return pressed;
}

bool native_shirts_view(ShirtsView& v) {
    if (!wanted_here() || !scene_object()) return false;
    v = {};
    v.theme = theme_on();
    v.dark = 1;
    const uint32_t object = scene_object(), now = rd32(object + kState);
    if (now < kReady || !valid(rd32(object + kItems))) return true;
    v.ready = true;
    v.dark = darkness(g_frames, g_leaving);
    for (uint32_t i = 0; i < count(object); i++) {
        const int shirt = item(object, i);
        v.lines.push_back({item_name(uint32_t(shirt)), item_at(uint32_t(shirt)).which == g_worn});
    }
    v.line = std::clamp(int(rd32(object + kList)), 0, std::max(int(v.lines.size()) - 1, 0));
    if (!v.lines.empty()) v.about = item_words(uint32_t(item(object, uint32_t(v.line))));
    if (const std::optional<Line> who = cartridge_unit(unit_of(rd16(object + kPlayer)))) v.player = who->text(0x20, 16);
    v.keeper = rd8(object + kKeeper);
    return true;
}

#else

bool native_shirts_view(ShirtsView&) { return false; }
bool native_shirts_open() { return false; }
void native_shirts_drawn(bool) {}

#endif

}  // namespace ntr
