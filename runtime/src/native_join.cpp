// The page of the new member (native_join.h). Like the friendly matches' it does not take the place of the cartridge's scene
// (overlay 45 of IE1, 50 of IE2): it reads its object, puts its cursor on the place chosen and gives it the buttons.
// What it shares with the other pages is native_game.h, docs/features/NATIVE-SCREENS.md.
#include <ntr/native_join.h>

#include <algorithm>
#include <utility>

#include "game_text.h"
#include "native_game.h"
#include "team_rules.h"

namespace ntr {

#ifdef NTR_NATIVE_SCREENS

using namespace native;

namespace {

constexpr uint32_t kObject = per_game(0x0216AB40u, 0x0216DD00u);  // the scene's table of functions

// The scene, the same in both games: where it is (6: it takes the buttons), what it shows (0 the list, 1 replace this
// member? 2 refuse the new one? 3 its first words), the list.
constexpr uint32_t kState = 0x0C, kMode = 0x10, kList = 0x40, kReady = 6;
constexpr uint32_t kEntrySize = 0x3C, kUid = 0x24, kFlags = 0x34;
constexpr uint32_t kMembers = 0x3E20, kNew = 0x3E24, kMustJoin = 0x3E2C, kPage = 0x3E94, kSheet = 0x3E8C;
constexpr uint32_t kLine = 0x3F58, kReplace = 0x3F7C, kRefuse = 0x3FA0;  // of the page; the two answers, 1: yes
constexpr uint32_t kOnNew = 0x3FDC, kTurning = 0x3FE0;
constexpr uint32_t kMoves = 0x3F74, kMovesSize = 0x24, kPressed = 0x3FC4, kPressedSize = 8, kParts = 3;  // the arrows and the button at work
constexpr uint32_t kMost = 100, kOnPage = 8;
constexpr uint32_t kStays = 0x14A0;  // of the flags: this member cannot be replaced
constexpr uint32_t kReplaceWords = 0xA6, kRefuseWords = 0xA7;  // in the game's table
constexpr uint32_t kSoundMove = 8;
constexpr int kShown = kJoinColumns * kJoinRows;

int g_frames = 0, g_leaving = 0, g_row = 0;  // of the picture only
int g_click = -1;                            // for when the scene can take it
TeamView g_sheet;                            // the new member's, worked out once by the game
uint16_t g_sheet_of = 0, g_compared = 0;
bool g_agreed = false;  // what was given to the scene ends it: the page stays as it was, the club is already another
JoinView g_last;

uint32_t scene_object() {
    const uint32_t object = scene_object_of(0);
    return valid(object) && rd32(object) == kObject ? object : 0;
}
uint32_t entry_at(uint32_t object, int member) { return object + kList + kEntrySize * uint32_t(member); }
uint16_t uid_at(uint32_t object, int member) { return rd16(entry_at(object, member) + kUid); }
int members(uint32_t object) { return int(std::min(rd32(object + kMembers), kMost)); }
bool room(uint32_t object) { return members(object) < int(kMost); }

// The places of the page: the free one first, then the members in the cartridge's order.
int places(uint32_t object) { return members(object) + room(object); }
int place_of(uint32_t object) {
    const int at = int(rd32(object + kPage) * kOnPage + rd32(object + kLine)), all = members(object);
    if (room(object)) return at >= 0 && at < all ? at + 1 : 0;
    return std::clamp(at, 0, all - 1);
}
void put_cursor(uint32_t object, int place) {
    const int at = !room(object) ? place : place ? place - 1 : members(object);
    wr32(object + kPage, uint32_t(at) / kOnPage), wr32(object + kLine, uint32_t(at) % kOnPage), wr32(object + kOnNew, 0);
}

bool busy(uint32_t object) {
    bool out = rd32(object + kTurning) || rd32(object + kSheet);
    for (uint32_t i = 0; i < kParts; i++) out = out || rd32(object + kMoves + kMovesSize * i) || rd32(object + kPressed + kPressedSize * i);
    return out;
}

// The sheet of the new member and the stats of the one under the cursor.
void read_players(const Game& game, uint32_t object) {
    const uint16_t who = uint16_t(rd32(object + kNew));
    const int place = place_of(object);
    const uint16_t other = room(object) && !place ? 0 : uid_at(object, place - room(object));
    int16_t stats[8];
    if (who != g_sheet_of) {
        g_sheet = {}, g_sheet_of = who, g_compared = 0;
        if (const uint32_t entry = entry_by_uid(game, who)) {
            ask_levels(game, 0);  // the place of another one shown before: their techniques are not theirs
            ask_levels(game, entry);
            read_stats(game, entry, stats);
            read_sheet(entry, g_sheet);
            g_sheet.chosen.level = stats[0];
            std::copy(stats + 1, stats + 8, g_sheet.stats);
            g_sheet.ready = true;
            ask_levels(game, 0);
        }
    }
    if (other == g_compared) return;
    g_compared = other;
    const uint32_t entry = other ? entry_by_uid(game, other) : 0;
    g_sheet.compared = entry != 0;
    if (!entry) return;
    read_stats(game, entry, stats);
    std::copy(stats + 1, stats + 8, g_sheet.other);
}

void choose(const Game& game, uint32_t object, int place) {
    place = std::clamp(place, 0, std::max(places(object) - 1, 0));
    if (place == place_of(object)) return;
    put_cursor(object, place);
    sound(game, kSoundMove);
}

uint16_t list_keys(const Game& game, uint32_t object, const PageInput& in, int area) {
    using enum team::Key;
    const int place = place_of(object);
    const uint16_t ok = kA;
    switch (area) {
        case -1: break;
        case kJoinBack: return kB;
        case kJoinOk: put_cursor(object, place); return ok;
        case kPagePrevious: choose(game, object, place - kJoinColumns); return 0;
        case kPageNext: choose(game, object, place + kJoinColumns); return 0;
        default:
            if (area < kJoinPlace || area - kJoinPlace >= places(object)) return 0;
            if (area - kJoinPlace == place) return ok;
            choose(game, object, area - kJoinPlace);
            return 0;
    }
    if (in.pressed & kA) {
        put_cursor(object, place);
        return ok;
    }
    if (in.pressed & kB) return kB;
    const uint16_t moves = in.repeated;
    if (moves & kLeft) choose(game, object, place - 1);
    else if (moves & kRight) choose(game, object, place + 1);
    else if (moves & kUp && place >= kJoinColumns) choose(game, object, place - kJoinColumns);
    else if (moves & kDown && place / kJoinColumns < (places(object) - 1) / kJoinColumns) choose(game, object, place + kJoinColumns);
    else if (moves & kL) choose(game, object, place - kShown);
    else if (moves & kR) choose(game, object, place + kShown);
    return 0;
}

uint16_t question_keys(const Game& game, uint32_t answer, const PageInput& in, int area) {
    using enum team::Key;
    if (area == kJoinYes || area == kJoinNo || area == kJoinBack || in.pressed & kB) {
        wr32(answer, area == kJoinYes);
        return kA;
    }
    if (in.pressed & kA) return kA;
    if (!(in.repeated & (kLeft | kRight))) return 0;
    const uint32_t yes = in.repeated & kLeft ? 1 : 0;
    if (rd32(answer) != yes) sound(game, kSoundMove);
    wr32(answer, yes);
    return 0;
}

std::string game_words(uint32_t number) {
    const uint32_t words = rd32(NTR_MENU_WORDS), text = valid(words) ? rd32(words + 4 * number) : 0;
    return valid(text) ? letters_at(text, 128) : std::string();
}

}  // namespace

bool native_join_open() { return over_on() && scene_object(); }
void native::join_forget() { g_frames = g_leaving = g_row = 0, g_click = -1, g_sheet = {}, g_sheet_of = g_compared = 0, g_agreed = false, g_last = {}; }

uint16_t native::join_frame(const Game& game, PageInput in) {
    const uint32_t object = scene_object(), now = rd32(object + kState);
    if (in.area >= 0) g_click = in.area;
    if (now < kReady) return 0;
    if (now > kReady) {
        g_leaving = g_leaving ? std::max(g_leaving - 1, 1) : kFadeFrames;
        return 0;
    }
    g_leaving = 0;
    if (!g_frames) put_cursor(object, place_of(object));
    if (rd32(object + kMode) == 3) return busy(object) ? 0 : uint16_t(team::kA);  // its first words: the page says them
    g_frames = std::min(g_frames + 1, int(kFadeFrames));
    if (busy(object)) return 0;
    g_agreed = false;
    read_players(game, object);
    const int area = std::exchange(g_click, -1);
    const uint32_t mode = rd32(object + kMode), answer = object + (mode == 1 ? kReplace : kRefuse);
    if (mode > 2) return in.pressed;
    const uint16_t keys = mode ? question_keys(game, answer, in, area) : list_keys(game, object, in, area);
    g_agreed = keys & team::kA && (mode ? rd32(answer) != 0 : room(object) && !place_of(object));
    return keys;
}

bool native_join_view(JoinView& v) {
    if (!native_join_open()) {
        join_forget();  // the next time starts from the dark
        return false;
    }
    if (g_agreed && g_last.ready) {
        v = g_last;
        v.theme = theme_on();
        v.question.clear();
        v.dark = darkness(g_frames, g_leaving);
        return true;
    }
    v = {};
    v.theme = theme_on();
    v.dark = 1;
    const uint32_t object = scene_object();
    if (!g_frames) return true;
    v.ready = true;
    v.dark = darkness(g_frames, g_leaving);
    v.members = members(object), v.most = int(kMost), v.room = room(object);
    v.can_refuse = !rd8(object + kMustJoin);
    v.place = place_of(object);
    const int rows = (places(object) + kJoinColumns - 1) / kJoinColumns, row = v.place / kJoinColumns;
    v.first_row = g_row = std::clamp(std::clamp(g_row, row - kJoinRows + 1, row), 0, std::max(rows - kJoinRows, 0));

    int unpacked = 0;  // faces drawn for the first time: a few in each picture
    if (v.room) v.places.emplace_back();
    for (int i = 0; i < v.members; i++) {
        TeamPlayer& p = v.places.emplace_back();
        const int place = i + v.room;
        const uint32_t entry = state().roster_entry(uid_at(object, i));
        const std::optional<game::Person> who = state().person(entry);
        if (!who) continue;
        p.uid = uid_at(object, i);
        p.name = letters_at(who->nickname_at, 16);
        p.position = who->position, p.element = who->element;
        p.level = int(rd32(entry_at(object, i) + 0x20));
        p.locked = (rd32(entry_at(object, i) + kFlags) & kStays) != 0;
        if (place == v.place) v.playing = rd8(entry + 0xB8u) >= 1 && rd8(entry + 0xB8u) <= 16;
        if (place / kJoinColumns >= v.first_row && place / kJoinColumns < v.first_row + kJoinRows)
            unpacked += native_portrait(entry, PageTeam::Ours, p, unpacked < 3);
    }
    if (g_sheet.ready) {
        v.sheet = g_sheet, v.known = true;
        if (const std::optional<Line> unit = cartridge_unit(unit_of(g_sheet_of & 0xFFF))) {
            const int level = v.sheet.chosen.level;
            unit_player(*unit, state().shirt(0).line, v.sheet.chosen);
            v.sheet.chosen.level = level;
        }
        if (v.sheet.compared && v.place < int(v.places.size())) v.sheet.carried_name = v.places[size_t(v.place)].name;
    }
    const uint32_t mode = rd32(object + kState) == kReady ? rd32(object + kMode) : 0;
    if (mode == 1 || mode == 2) {
        v.question = game_words(mode == 1 ? kReplaceWords : kRefuseWords);
        const std::string& who = mode == 2 ? v.sheet.chosen.name : v.places[size_t(v.place)].name;
        if (const size_t hole = v.question.find("%s"); hole != std::string::npos) v.question.replace(hole, 2, who);
        v.yes = rd32(object + (mode == 1 ? kReplace : kRefuse)) != 0;
    }
    g_last = v;
    return true;
}

#else

bool native_join_view(JoinView&) { return false; }
bool native_join_open() { return false; }

#endif

}  // namespace ntr
