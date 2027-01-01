// The page of the friendly matches (native_friendly.h). Like the shirts' page it does not take the place of the cartridge's
// scenes: the tree (overlay 32 of IE1, 37 of IE2), then who plays (34, 39). It reads their objects, answers their two
// questions that only ask again, and gives them the buttons.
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

namespace {

// The tables of functions of the scenes: the small screen's, there from the first to the last, and the two of the large one.
constexpr uint32_t kTop = per_game(0x021716E0u, 0x02174E00u), kTree = per_game(0x0216B560u, 0x0216E6C4u), kChoice = per_game(0x02168044u, 0x0216BAE8u);
constexpr uint32_t kTap = per_game(0x02169C60u, 0x0216CE18u);     // (tree, spot): as the stylus on it
constexpr uint32_t kScroll = per_game(0x02169D48u, 0x0216CF00u);  // (tree, screen, 0): the arrows only work on the screen shown
constexpr uint32_t kRoute = per_game(0x020C4B98u, 0x020C456Cu), kProgress = per_game(0x020CB644u, 0x020CAD8Cu);
constexpr uint32_t kProgressSize = 0x54, kKnown = 0x44, kOpen = 0x4C;  // a word for each number, then two sets of 64 bits by spot
constexpr uint32_t kRoutes = kIe1 ? 2 : 5;
constexpr uint32_t kGameCode = 0x027FFE0Cu;  // BEE. is Firestorm, BEB. Blizzard

constexpr uint32_t kReady = 5;  // of a scene's state: it takes the buttons
// The tree: its state, what it asks (1 leave? 2 play? 3 a prize), the answer (0 yes), the spot, the screen shown, what it closes for (1: the field),
// whether the tune of a prize still plays.
constexpr uint32_t kTreeState = 0x60, kTreeMode = 0x64, kTreeAnswer = kIe1 ? 0x278 : 0x274, kTreeSpot = kIe1 ? 0x3E7 : 0x3E3,
                   kTreeScreen = kIe1 ? 0x3E8 : 0x3E4, kTreeEnd = kIe1 ? 0x15B4 : 0x131C, kTune = kIe1 ? 0x15BC : 0x1324;
// Who plays: its state, what it says (1 start? 2 it cannot, 3 save? 4, IE2: together, with which team?), the answer, the way,
// what it closes for (1: the tree), why it cannot, the team of 4 (3: none).
constexpr uint32_t kChoiceState = 0x08, kChoiceMode = 0x0C, kAnswer = kIe1 ? 0x110 : 0x134, kChoiceEnd = kIe1 ? 0x1C8 : 0x1EC, kWay = kIe1 ? 0x1CC : 0x1F0,
                   kWhy = kIe1 ? 0x1D8 : 0x1FC, kWithTeam = 0x200;
constexpr uint32_t kTopSpot = 0x0E;
constexpr uint16_t kFirstPrize = 0x1000, kSecondPrize = 0x800;  // of a chest's word: taken
constexpr uint32_t kSoundMove = 8;
constexpr int kTeams = kIe1 ? 1 : 3, kTogether = kTeams + 1, kWays = kTogether + 1;  // of the multiplayer; the ways: ours, these, two consoles

// A line of the route's file; the tree has a copy of it.
constexpr size_t kSpotLine = kIe1 ? 92 : 72, kSpots = 33, kSecondItem = kIe1 ? 0x2E : 0x24, kLinks = kIe1 ? 0x52 : 0x3E, kAsks = kIe1 ? 0x5B : 0x47;
#define NTR_ROUTE "/data_iz/logic/" NTR_LANGUAGE "/PracticeGame"
constexpr const char* kRouteFile[2][5] = {
    {NTR_ROUTE "0F.dat", NTR_ROUTE "1F.dat", NTR_ROUTE "2F.dat", NTR_ROUTE "3F.dat", NTR_ROUTE "4F.dat"},
    {NTR_ROUTE "0B.dat", NTR_ROUTE "1B.dat", NTR_ROUTE "2B.dat", NTR_ROUTE "3B.dat", NTR_ROUTE "4B.dat"},
};
constexpr const char* kFirstGame[2] = {NTR_ROUTE "0.dat", NTR_ROUTE "1.dat"};
const char* route_file() {
    const uint32_t route = rd8(kRoute);
    return kIe1 ? kFirstGame[route & 1] : kRouteFile[rd8(kGameCode + 2) == 'B'][route];
}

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
    const std::optional<Line> l = spot < kSpots ? cartridge_line(route_file(), kSpotLine, spot) : std::nullopt;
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
    if (const int spot = std::exchange(g_spot, -1); spot >= 0 && spot != rd8(scene + kTreeSpot)) choose(game, scene, uint32_t(spot));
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
    return pressed;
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
    if (mode == 4) {
        const uint32_t with = std::min(rd32(scene + kWithTeam), uint32_t(kTeams - 1));
        if (rd32(scene + kWithTeam) != with) wr32(scene + kWithTeam, with);
        const int clicked = area - kFriendlyWay - 1;
        if (clicked >= 0 && clicked < kTeams) {
            wr32(scene + kWithTeam, uint32_t(clicked));
            return kA;
        }
        if (area == kFriendlyBack || (area >= 0 && area != kFriendlyWay + kTogether)) return kB;
        const uint32_t to = pressed & kLeft && with ? with - 1 : pressed & kRight && with + 1 < uint32_t(kTeams) ? with + 1 : with;
        if (to != with) {
            wr32(scene + kWithTeam, to);
            sound(game, kSoundMove);
        }
        return pressed & (kA | kB);
    }
    if (pressed || area >= 0) g_way = -1;
    if (g_way >= 0) {  // until the scene takes it: it does not while it opens
        wr32(scene + kWay, uint32_t(g_way));
        return kA;
    }
    if (area == kFriendlyBack || pressed & kB) {
        g_spot = rd8(top() + kTopSpot);  // IE2's tree opens on its start again
        return kB;
    }
    if (area >= kFriendlyWay && area < kFriendlyWay + kWays) {
        wr32(scene + kWay, uint32_t(area - kFriendlyWay));
        return kA;
    }
    if (area >= kFriendlySpot && area - kFriendlySpot != rd8(top() + kTopSpot)) {
        g_spot = area - kFriendlySpot;
        return kB;
    }
    const uint32_t way = rd32(scene + kWay);
    uint32_t next = way;
    if (kIe1) {  // one large button over two small ones
        if (pressed & kUp) next = 0;
        else if (pressed & kDown) next = way ? way : 1;
        else if (pressed & kLeft) next = way == 2 ? 1 : way;
        else if (pressed & kRight) next = way == 1 ? 2 : way;
    } else if (way == 0 || way == uint32_t(kTogether)) {  // ours and together, over the three teams
        if (pressed & kDown) next = way ? uint32_t(kTeams) : 1;
        else if (pressed & (kLeft | kRight)) next = pressed & kLeft ? 0 : uint32_t(kTogether);
    } else {
        if (pressed & kUp) next = way == uint32_t(kTeams) ? uint32_t(kTogether) : 0;
        else if (pressed & kLeft) next = std::max(way - 1, 1u);
        else if (pressed & kRight) next = std::min(way + 1, uint32_t(kTeams));
    }
    if (next != way) {
        wr32(scene + kWay, next);
        sound(game, kSoundMove);
    }
    return pressed & kA;
}

}  // namespace

bool native_friendly_open() { return over_on() && top(); }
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
    v.theme = theme_on();
    v.dark = 1;
    if (!g_frames) return true;
    const uint32_t first = tree(), second = choice();
    v.ready = true;
    v.dark = darkness(g_frames, g_leaving);
    v.spot = std::min(int(first ? rd8(first + kTreeSpot) : rd8(top() + kTopSpot)), int(kSpots) - 1);
    v.summit = kIe1 && rd8(kRoute) == 1;
    v.teams = kTeams;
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
            const int to = int16_t(l->u16(kLinks + 2 * n));
            s.links[n] = to >= 0 && spot_line(uint32_t(to)) ? to : -1;
        }
        if (s.kind == FriendlyKind::Match) {
            const std::vector<uint8_t> team = native_packed("/data_iz/logic/" NTR_LANGUAGE "/team", who);
            if (team.size() >= 32) s.name = Line{team.data()}.text(0, 32);
            s.wins = word >> 5, s.rank = std::min(word >> 2 & 7, 3);
            if (s.known) crest(who, s.crest, false);
        } else if (s.kind == FriendlyKind::Chest) {
            if (word & kFirstPrize) s.prizes[0] = item_name(who);
            if (word & kSecondPrize) s.prizes[1] = item_name(uint32_t(l->u16(kSecondItem)));
        }
    }
    const std::optional<Line> here = spot_line(uint32_t(v.spot));
    if (!here) return true;
    if (const std::optional<Line> asks = cartridge_line("/data_iz/logic/" NTR_LANGUAGE "/ClearCondition.dat", 81, size_t(here->u8(kAsks)))) {
        v.condition = asks->text(1, 80);
        std::replace(v.condition.begin(), v.condition.end(), '\n', ' ');
    }
    if (first && rd32(first + kTreeState) >= kReady && rd32(first + kTreeMode) == 3) {
        v.word = FriendlyWord::Prize, v.wait = rd8(first + kTune);
        v.prize = item_name(uint32_t(here->u16(word_of(*here) & kFirstPrize ? kSecondItem : size_t(10))));
    }
    if (second) {
        v.way = std::clamp(int(rd32(second + kWay)), 0, kWays - 1);
        const uint32_t mode = rd32(second + kChoiceState) >= kReady ? rd32(second + kChoiceMode) : 0;
        constexpr FriendlyWord kWhys[4] = {FriendlyWord::Condition, FriendlyWord::MultiEmpty, FriendlyWord::MultiCrest, FriendlyWord::TooFew};
        if (mode == 2) v.word = kWhys[rd8(second + kWhy) & 3];
        if (mode == 4) v.with = true, v.way = 1 + std::min(int(rd32(second + kWithTeam)), kTeams - 1);
        if (mode == 3) v.word = FriendlyWord::Save, v.yes = rd32(second + kAnswer) == 0;
    }
    return true;
}

#else

bool native_friendly_view(FriendlyView&) { return false; }
bool native_friendly_open() { return false; }

#endif

}  // namespace ntr
