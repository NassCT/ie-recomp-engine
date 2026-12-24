// The page of IE1's friendly matches (native_friendly.h). Like the shirts' page it does not take the place of the cartridge's
// scenes: the tree (overlay 32), then who plays (overlay 34). It reads their objects, answers their two questions that
// only ask again, and gives them the buttons. IE2 has no such screen.
// What it shares with the other pages is native_game.h, docs/features/NATIVE-SCREENS.md.
#include <ntr/native_friendly.h>

#include <algorithm>
#include <iterator>
#include <utility>

#include "native_game.h"
#include "team_rules.h"

namespace ntr {

#ifdef NTR_NATIVE_SCREENS

using namespace native;

#if NTR_BP_GAME == 1

namespace {

// The tables of functions of the scenes: the small screen's, there from the first to the last, and the two of the large one.
constexpr uint32_t kTop = moved(0x021716E0u), kTree = moved(0x0216B560u), kChoice = moved(0x02168044u);
constexpr uint32_t kTap = moved(0x02169C60u);     // (tree, spot): as the stylus on it
constexpr uint32_t kScroll = moved(0x02169D48u);  // (tree, screen, 0): the arrows only work on the screen shown
constexpr uint32_t kRoute = moved(0x020C4B98u), kProgress = moved(0x020CB644u);
constexpr uint32_t kProgressSize = 0x54, kKnown = 0x44, kOpen = 0x4C;  // a word for each number, then two sets of 64 bits by spot
constexpr uint32_t kRoutes = 2;

constexpr uint32_t kReady = 5;  // of a scene's state: it takes the buttons
// The tree: its state, what it asks (1 leave? 2 play? 3 a prize), the answer (0 yes), the spot, the screen shown, what it closes for (1: the field).
constexpr uint32_t kTreeState = 0x60, kTreeMode = 0x64, kTreeAnswer = 0x278, kTreeSpot = 0x3E7, kTreeScreen = 0x3E8, kTreeEnd = 0x15B4;
// Who plays: its state, what it says (1 start? 2 it cannot, 3 save?), the answer, the way, what it closes for (1: the tree), why it cannot.
constexpr uint32_t kChoiceState = 0x08, kChoiceMode = 0x0C, kAnswer = 0x110, kChoiceEnd = 0x1C8, kWay = 0x1CC, kWhy = 0x1D8;
constexpr uint32_t kTopSpot = 0x0E;
constexpr uint16_t kFirstPrize = 0x1000, kSecondPrize = 0x800;  // of a chest's word: taken
constexpr uint16_t kShoulders = 0x300;
constexpr uint32_t kSoundMove = 8;
constexpr int kWays = int(FriendlyWay::kCount);

// A line of PracticeGame<route>.dat; the tree has a copy of it.
constexpr size_t kSpotLine = 92, kSpots = 33;
constexpr const char* kRouteFile[kRoutes] = {"/data_iz/logic/" NTR_LANGUAGE "/PracticeGame0.dat", "/data_iz/logic/" NTR_LANGUAGE "/PracticeGame1.dat"};

int g_frames = 0, g_leaving = 0;  // of the picture only
int g_way = -1, g_spot = -1;      // clicked, for when the scene that takes it is there

uint32_t object(uint32_t screen, uint32_t table) {
    const uint32_t o = scene_object_of(screen);
    return valid(o) && rd32(o) == table ? o : 0;
}
uint32_t top() { return rd8(kRoute) < kRoutes ? object(1, kTop) : 0; }
uint32_t tree() { return object(0, kTree); }
uint32_t choice() { return object(0, kChoice); }

std::optional<Line> spot_line(uint32_t spot) {
    const std::optional<Line> l = spot < kSpots ? cartridge_line(kRouteFile[rd8(kRoute)], kSpotLine, spot) : std::nullopt;
    return l && l->u8(0) <= 2 && l->u8(1) < 2 ? l : std::nullopt;
}
uint32_t progress() { return kProgress + kProgressSize * rd8(kRoute); }
bool in_set(uint32_t set, uint32_t spot) { return rd32(progress() + set + spot / 32 * 4) >> (spot % 32) & 1; }
uint16_t word_of(const Line& l) { return rd16(progress() + 2u * uint32_t(std::min(l.u8(2), 33))); }

void choose(const Game& game, uint32_t scene, uint32_t spot) {
    const std::optional<Line> l = spot_line(spot);
    if (!l) return;
    game(kTap, {scene, spot});
    if (rd8(scene + kTreeSpot) == spot && rd32(scene + kTreeScreen) != uint32_t(l->u8(1))) game(kScroll, {scene, uint32_t(l->u8(1)), 0});
}

// The tree opens on its start, where there is nothing to do: on the first team not beaten yet instead.
void leave_start(const Game& game, uint32_t scene) {
    const std::optional<Line> here = spot_line(rd8(scene + kTreeSpot));
    if (!here || here->u8(0) != 0 || rd32(scene + kTreeMode)) return;
    std::optional<uint32_t> to;
    for (uint32_t i = 0; i < kSpots; i++) {
        const std::optional<Line> l = spot_line(i);
        if (!l || l->u8(0) != 1 || !in_set(kKnown, i) || !in_set(kOpen, i)) continue;
        if (word_of(*l) >> 5 == 0) return choose(game, scene, i);
        if (!to) to = i;
    }
    if (to) choose(game, scene, *to);
}

uint16_t tree_keys(const Game& game, uint32_t scene, uint16_t pressed, int area) {
    using enum team::Key;
    const uint32_t mode = rd32(scene + kTreeMode);
    if (mode == 1 || mode == 2) {
        wr32(scene + kTreeAnswer, 0);
        return kA;
    }
    if (mode == 3) return area == kFriendlyOk || pressed & (kA | kB) ? kA : 0;
    if (const int spot = std::exchange(g_spot, -1); spot >= 0) choose(game, scene, uint32_t(spot));
    if (pressed || area >= 0) g_way = -1;
    if (area == kFriendlyBack) return kB;
    if (area >= kFriendlyWay && area < kFriendlyWay + kWays) {
        g_way = area - kFriendlyWay;
        return kA;
    }
    if (area >= kFriendlySpot) {
        if (area - kFriendlySpot == rd8(scene + kTreeSpot)) return kA;
        choose(game, scene, uint32_t(area - kFriendlySpot));
        return 0;
    }
    return pressed & ~kShoulders;  // they turn the DS screen's two halves
}

uint16_t choice_keys(const Game& game, uint32_t scene, uint16_t pressed, int area) {
    using enum team::Key;
    const uint32_t mode = rd32(scene + kChoiceMode);
    if (mode) g_way = -1;
    if (mode == 1) {
        wr32(scene + kAnswer, 0);
        return kA;
    }
    if (mode == 2) return area == kFriendlyOk || pressed & (kA | kB) ? kA : 0;
    if (mode == 3) {
        if (area == kFriendlyYes) wr32(scene + kAnswer, 0);
        return area == kFriendlyYes ? uint16_t(kA) : area == kFriendlyNo ? uint16_t(kB) : pressed;
    }
    if (pressed || area >= 0) g_way = -1;
    if (g_way >= 0) {  // until the scene takes it: it does not while it opens
        wr32(scene + kWay, uint32_t(g_way));
        return kA;
    }
    if (area == kFriendlyBack) return kB;
    if (area >= kFriendlyWay && area < kFriendlyWay + kWays) {
        wr32(scene + kWay, uint32_t(area - kFriendlyWay));
        return kA;
    }
    if (area >= kFriendlySpot && area - kFriendlySpot != rd8(top() + kTopSpot)) {
        g_spot = area - kFriendlySpot;
        return kB;
    }
    // One large button over two small ones.
    const uint32_t way = rd32(scene + kWay);
    uint32_t next = way;
    if (pressed & kUp) next = 0;
    else if (pressed & kDown) next = way ? way : 1;
    else if (pressed & kLeft) next = way == 2 ? 1 : way;
    else if (pressed & kRight) next = way == 1 ? 2 : way;
    if (next != way) {
        wr32(scene + kWay, next);
        sound(game, kSoundMove);
    }
    return pressed & (kA | kB);
}

}  // namespace

bool native_friendly_open() { return pages_on() && top(); }
void native::friendly_forget() { g_frames = g_leaving = 0, g_way = g_spot = -1; }

uint16_t native::friendly_frame(const Game& game, uint16_t pressed, int area) {
    const uint32_t first = tree(), second = choice();
    const uint32_t now = first ? rd32(first + kTreeState) : second ? rd32(second + kChoiceState) : 0;
    if (now < kReady) return pressed;
    if (now > kReady) {  // to the field or the match, or from one scene to the other
        const bool ends = first ? rd32(first + kTreeEnd) == 1 : rd32(second + kChoiceEnd) != 1;
        if (ends) g_leaving = g_leaving ? std::max(g_leaving - 1, 1) : kFadeFrames;
        return pressed;
    }
    g_leaving = 0;
    g_frames = std::min(g_frames + 1, int(kFadeFrames));
    if (first && g_frames == 1) leave_start(game, first);
    return first ? tree_keys(game, first, pressed, area) : choice_keys(game, second, pressed, area);
}

bool native_friendly_view(FriendlyView& v) {
    if (!native_friendly_open()) {
        friendly_forget();  // the next time starts from the dark
        return false;
    }
    v = {};
    v.dark = 1;
    if (!g_frames) return true;
    const uint32_t first = tree(), second = choice();
    v.ready = true;
    v.dark = darkness(g_frames, g_leaving);
    v.spot = std::min(int(first ? rd8(first + kTreeSpot) : rd8(top() + kTopSpot)), int(kSpots) - 1);
    v.summit = rd8(kRoute) == 1;
    v.spots.resize(kSpots);
    for (uint32_t i = 0; i < kSpots; i++) {
        const std::optional<Line> l = spot_line(i);
        if (!l) continue;
        FriendlySpot& s = v.spots[i];
        const uint16_t word = word_of(*l);
        const uint32_t who = uint32_t(l->u16(10));
        s.kind = l->u8(0) == 0 ? FriendlyKind::Start : l->u8(0) == 1 ? FriendlyKind::Match : FriendlyKind::Chest;
        s.x = l->u16(4) + 256 * l->u8(1), s.y = l->u16(6);
        s.known = in_set(kKnown, i), s.open = s.known && in_set(kOpen, i);
        for (size_t n = 0; n < std::size(s.links); n++) {
            const int to = int16_t(l->u16(0x52 + 2 * n));
            s.links[n] = to >= 0 && spot_line(uint32_t(to)) ? to : -1;
        }
        if (s.kind == FriendlyKind::Match) {
            const std::vector<uint8_t> team = native_packed("/data_iz/logic/" NTR_LANGUAGE "/team", who);
            if (team.size() >= 32) s.name = Line{team.data()}.text(0, 32);
            s.wins = word >> 5, s.rank = std::min(word >> 2 & 7, 3);
            if (s.known) crest(who, s.crest, false);
        } else if (s.kind == FriendlyKind::Chest) {
            if (word & kFirstPrize) s.prizes[0] = item_name(who);
            if (word & kSecondPrize) s.prizes[1] = item_name(uint32_t(l->u16(46)));
        }
    }
    const std::optional<Line> here = spot_line(uint32_t(v.spot));
    if (!here) return true;
    if (const std::optional<Line> asks = cartridge_line("/data_iz/logic/" NTR_LANGUAGE "/ClearCondition.dat", 81, size_t(here->u8(0x5B)))) {
        v.condition = asks->text(1, 80);
        std::replace(v.condition.begin(), v.condition.end(), '\n', ' ');
    }
    if (first && rd32(first + kTreeState) >= kReady && rd32(first + kTreeMode) == 3) {
        v.word = FriendlyWord::Prize;
        v.prize = item_name(uint32_t(here->u16(word_of(*here) & kFirstPrize ? 46 : 10)));
    }
    if (second) {
        v.way = std::clamp(int(rd32(second + kWay)), 0, kWays - 1);
        const uint32_t mode = rd32(second + kChoiceState) >= kReady ? rd32(second + kChoiceMode) : 0;
        constexpr FriendlyWord kWhys[4] = {FriendlyWord::Condition, FriendlyWord::MultiEmpty, FriendlyWord::MultiCrest, FriendlyWord::TooFew};
        if (mode == 2) v.word = kWhys[rd8(second + kWhy) & 3];
        if (mode == 3) v.word = FriendlyWord::Save, v.yes = rd32(second + kAnswer) == 0;
    }
    return true;
}

#else

void native::friendly_forget() {}
uint16_t native::friendly_frame(const Game&, uint16_t pressed, int) { return pressed; }

#endif

#endif

#if !defined(NTR_NATIVE_SCREENS) || NTR_BP_GAME != 1

bool native_friendly_view(FriendlyView&) { return false; }
bool native_friendly_open() { return false; }

#endif

}  // namespace ntr
