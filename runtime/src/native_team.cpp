// The "Players" page: the places read from the game, the game's library called to put them back, and what the page shows
// (native_team.h). Its rules are team_rules.h, what it shares with the other pages native_game.h.
//
// What each game's screen does was read in its overlays, 34 (the list) and 86 (the sheet) of IE2, 29 and 79 of IE1, and
// in the character table's routines (overlay 15), then checked on the DS screens. docs/features/NATIVE-SCREENS.md.
#include <ntr/native_team.h>

#include <ntr/field_menu.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <optional>
#include <sstream>

#include "formations.h"
#include "native_game.h"
#include "team_rules.h"

namespace ntr {

#ifdef NTR_NATIVE_SCREENS

using namespace native;

namespace {

constexpr uint32_t kScenes[] = {0x71, 0x72, 0x73};  // by TeamKind
constexpr uint32_t scene_of(TeamKind kind) { return kScenes[size_t(kind)]; }
constexpr uint32_t mark_of(TeamKind kind) { return kept_mark(scene_of(kind), 5); }  // the version goes up when team::Page changes
constexpr uint32_t kRosterEntries = game::State::kRosterEntries;
constexpr uint32_t kLooks = per_game(0x020C4C28u, 0x020C45B4u);  // a pointer: the pictures of who stands on the field

constexpr uint32_t kDsSort = per_game(0x531, 0x535);     // from save_data: the DS screen's sort
constexpr uint32_t kExcluded = per_game(0x90, 0x92);     // who has just left the club
constexpr uint32_t kLineup = 0x34C;                      // from the tables: the uids of the team's members, one after the other

constexpr uint32_t kTeamInfo = 0x17C;                    // from the tables: the team of the story's matches (team_info)
constexpr uint32_t kMulti = 2;                           // the multiplayer team, among the lists of members

uint32_t roster() { return at(game::Symbol::roster); }
uint32_t characters() { return rd32(at(game::Symbol::character_manager)); }  // who stands where

bool story_asks() { return !kIe1 && rd8(asked() + 0x7Au); }

// The matches' own uses of the screen keep the cartridge's. IE2's story opens it before its matches (+0x7A), to choose the
// team and nothing else.
bool wanted() {
    const uint32_t a = asked();
    return kIe1 || (!rd8(a + 0x70u) && !rd8(a + 0x71u));
}
bool always() { return true; }
void forget_nothing() {}
uint32_t chosen_multi() { return rd8(save_data() + 0x128Cu); }  // IE2: which of its three multiplayer teams
bool in_lobby() { return scene_base() == 0xF || scene_base() == 0x1F; }  // the menus of the wireless matches

// What the sorts, the filters and the search look at (team_rules.h).
team::Info info(uint32_t uid) {
    const std::optional<game::Person> who = state().person(state().roster_entry(uid));
    if (!who) return {};
    return {who->position, who->element, who->fp_max, who->tp_max, team::plain(letters_at(who->nickname_at, 16)),
            team::plain(letters_at(who->name_at, 32))};
}

// How the reserve was shown when one of the menu's screens was opened: found again on coming back from it.
struct {
    uint8_t sort = 0, reversed = 0, position = 0, element = 0, scroll = 0;
    uint16_t search[kTeamSearchMost] = {};
    uint16_t uid = 0;  // the player it was opened for
} g_shown;

// The line-ups the player keeps, in a file beside the save: one a line, "number formation uid...", 16 of these.
struct {
    std::string path;
    team::Lineup kept[3];
    int formation[3] = {};
    int version = 0;  // goes up when one changes
    bool readable = true;
} g_lineups;

std::string lineups_path() {
    const std::string save = card_save_path();
    return save.empty() ? std::string() : save + ".lineups.txt";
}

void read_lineups() {
    g_lineups.path = lineups_path();
    g_lineups.readable = true;
    g_lineups.version++;
    for (int i = 0; i < 3; i++) g_lineups.kept[i] = {}, g_lineups.formation[i] = 0;
    if (g_lineups.path.empty()) return;
    std::ifstream file(fs_path(g_lineups.path));
    std::error_code error;
    g_lineups.readable = file || !std::filesystem::exists(fs_path(g_lineups.path), error);
    for (std::string line; std::getline(file, line);) {
        std::istringstream in(line);
        int which = 0, number = 0;
        if (!(in >> which >> number) || which < 1 || which > 3) continue;
        team::Lineup read{};
        for (uint16_t& uid : read)
            if (!(in >> uid)) uid = 0;
        g_lineups.kept[which - 1] = read, g_lineups.formation[which - 1] = number;
    }
}

bool write_lineups() {
    if (g_lineups.path.empty() || !g_lineups.readable) return false;  // never over a file that could not be read
    std::ostringstream out;
    for (int i = 0; i < 3; i++) {
        if (team::empty(g_lineups.kept[i])) continue;
        out << i + 1 << ' ' << g_lineups.formation[i];
        for (const uint16_t uid : g_lineups.kept[i]) out << ' ' << uid;
        out << '\n';
    }
    const std::filesystem::path path = fs_path(g_lineups.path), fresh = fs_path(g_lineups.path + ".new");
    std::ofstream file(fresh, std::ios::binary | std::ios::trunc);
    file << out.str();
    file.close();
    std::error_code error;
    if (file) std::filesystem::rename(fresh, path, error);
    return file && !error;
}

void forget() { g_shown = {}; }

team::Page kept() {
    team::Page p = load_kept<team::Page>();
    team::keep_in_range(p);  // the memory may come from a savestate
    return p;
}

void open_page(const Game& game, team::Page& p, TeamKind kind) {
    const bool multi = kind == TeamKind::Multi;
    refresh_team(game);
    if (multi && !kIe1) game(code::kUseSavedTeam, {tables(), chosen_multi()});  // put back when the page closes
    read_lineups();
    p = {};
    p.mark = mark_of(kind);
    p.kind = uint8_t(kind);
    p.fixed = kIe1 && kind == TeamKind::Players;
    p.shut = rd8(asked() + 0x69u) || story_asks();
    uint16_t uids[team::kPlaces] = {};
    int count = 0, team_count = 0;
    for (uint32_t slot = 0; slot < kRosterEntries && count < team::kPlaces; slot++) {
        if (slot >= team::kTeamSize && slot < 0x20) continue;
        const uint32_t e = state().roster_place(slot);
        if (!e || (multi && !(rd16(e + 0xF0u) & 1u))) continue;
        uint32_t uid = rd16(e + 0x42u);
        if (const uint32_t usual = game(code::kUsualForm, {tables(), uid})) {  // in another form: the usual one in this list
            game(code::kChangeForm, {tables(), uid, 0});
            uid = usual;
            if (p.forms < std::size(p.form)) p.form[p.forms++] = uint16_t(uid);
        }
        uids[count++] = uint16_t(uid);
        team_count += slot < team::kTeamSize;
    }
    uint8_t spots[team::kTeamSize] = {};
    if (multi) {  // its players first, whatever their place in the roster
        uint16_t* const end = uids + count;
        team_count = 0;
        for (uint32_t spot = 1; spot <= uint32_t(team::kTeamSize); spot++) {
            const uint32_t uid = game(code::kMemberAt, {tables(), kMulti, spot});
            uint16_t* const at = uid ? std::find(uids + team_count, end, uint16_t(uid)) : end;
            if (at == end) continue;
            std::rotate(uids + team_count, at, at + 1);
            spots[team_count++] = uint8_t(spot);
        }
    }
    for (uint32_t i = 0; i < 2; i++) wr32(kScratch + 4 * i, 0);
    const int walkers = multi ? 0 : int(game(code::kWalkers, {tables(), 0, kScratch, 4, 0}));
    uint16_t walking[4] = {};
    for (uint32_t i = 0; i < 4; i++) walking[i] = rd16(kScratch + 2 * i);
    team::lay_out(p, uids, team_count, count, walking, walkers);
    for (int i = 0; i < team::kPlaces; i++) {
        team::Player& who = p.at[i];
        const uint32_t e = who.uid ? entry_by_uid(game, who.uid) : 0;
        if (!e) {
            who = {};
            continue;
        }
        who.flags = rd16(e + 0xBAu);
        who.spot = !multi ? rd8(e + 0xB7u) : i < team_count ? spots[i] : uint8_t(0);
        who.walk = multi ? uint8_t(0) : rd8(e + 0xBDu);
        who.captain = (rd16(e + 0xF0u) & 0x400u) != 0;
        who.walking = i < team::kTeamSize && std::find(walking, walking + p.walkers, who.uid) != walking + p.walkers;
        read_stats(game, e, who.stats);
    }
    if (kind == TeamKind::Players && rd8(asked() + 0x75u)) {  // back from one of the menu's screens, or from the cartridge's own
        const uint32_t place = rd8(asked() + 0x77u) * 16u + rd8(asked() + 0x78u);
        if (place < uint32_t(team::kPlaces)) p.place = uint8_t(place);
        for (int i = 0; i < team::kPlaces && g_shown.uid; i++)  // the reserve has closed up since, if someone left it
            if (p.at[i].uid == g_shown.uid) p.place = uint8_t(i);
        p.sort = g_shown.sort, p.reversed = g_shown.reversed, p.position = g_shown.position, p.element = g_shown.element;
        p.scroll = g_shown.scroll;
        std::copy(std::begin(g_shown.search), std::end(g_shown.search), p.search);
        wr8(asked() + 0x78u, 0);
    }
    if (kind == TeamKind::Players) g_shown = {};
    p.formation = uint8_t(rd16(tables() + kTeamInfo + (multi ? 0x3Eu : 0x22u)));
    if (multi && !p.formation) p.formation = 1;  // a new team, until "Formation" gives it one: the first
    if (const std::optional<team::Formation> f = formation(p.formation)) {
        const auto spots = team::lay_pitch(*f, team::kArrowBox);
        for (size_t i = 0; i < spots.size(); i++) p.role[i] = spots[i].role, p.spot_x[i] = int16_t(spots[i].x), p.spot_y[i] = int16_t(spots[i].y);
    }
    team::arrange(p, info);
    if (!team::in_team(p.place) && !team::chosen(p).uid) p.place = 0;
    team::show_place(p);
    if (kind != TeamKind::Players) return;
    wr8(asked() + 0x75u, 1);
    wr8(save_data() + kDsSort, 0);  // the cartridge's own sort: none, its screen opens on the usual order
}

uint16_t keeper(const team::Page& p) {
    const auto* const who = std::find_if(p.at, p.at + team::kTeamSize, [](const team::Player& at) { return at.uid && at.spot == 1; });
    return who == p.at + team::kTeamSize ? uint16_t(0) : who->uid;
}

// Two players have changed places: who keeps the goal, for each of the two.
void swapped(const Game& game, const team::Page& before, const team::Page& p) {
    if (kIe1 && keeper(before) == keeper(p)) return;
    for (const uint8_t place : p.swapped)
        if (const uint32_t e = p.at[place].uid ? entry_by_uid(game, p.at[place].uid) : 0)
            game(code::kKeepsGoal, {tables(), e, p.at[place].spot == 1, 0, 3, 1, 1});
}

// Many have: the same for each one who comes to a spot, or leaves the team.
void swapped_all(const Game& game, const team::Page& before, const team::Page& p) {
    if (kIe1 && keeper(before) == keeper(p)) return;
    for (int i = 0; i < team::kPlaces; i++) {
        const team::Player &now = p.at[i], &was = before.at[i];
        if (!now.uid || (now.uid == was.uid && now.spot == was.spot)) continue;
        if (const uint32_t e = entry_by_uid(game, now.uid)) game(code::kKeepsGoal, {tables(), e, now.spot == 1, 0, 3, 1, 1});
    }
}

// A character no longer walks with the hero.
void walk_away(const Game& game, uint32_t uid, uint32_t character) {
    game(code::kStopCharacter, {characters(), character, 1});
    game(code::kRemoveCharacter, {characters(), character});
    const uint32_t look = game(code::kLookOf, {rd32(kLooks), uid, 0});
    game(code::kDropLook, {rd32(kLooks), look, 1});
    game(code::kLooksDone, {rd32(kLooks), 1});
}

// A character walks with the hero from now on: put on the field, where the hero is, and their pictures loaded.
void walk_along(const Game& game, uint32_t uid) {
    const uint32_t e = entry_by_uid(game, uid);
    uint32_t outfit = e ? rd16(e + 0x6Eu) : 0;
    const bool known = (!kIe1 || !e) && game(code::kUnitRead, {tables(), uid, kScratch}) != 0;  // the player's line in the cartridge's list
    if (!known && !e) return;
    const uint32_t usual = rd16(kScratch + 0x50u);
    if (known && (!e || usual == 0x193)) outfit = usual;
    const uint32_t all = characters(), looks = rd32(kLooks);
    const uint32_t at = game(code::kSpawn, {all, uid, 0, outfit, 0x32});
    game(code::kFollow, {all, at, 0xFFFFFFFFu});
    game(code::kShowCharacter, {game(code::kCharacterAt, {all, at}), 1});
    const uint32_t trail = game(code::kTrailPlace, {game(code::kTrail, {all}), at});
    game(code::kTrailPosition, {kScratch, all, trail});
    const uint32_t x = rd32(kScratch), y = rd32(kScratch + 4), facing = rd32(kScratch + 8);
    game(code::kPutCharacter, {kScratch + 0x10u, all, at, x, 0, y, 0, 1, 1});
    game(code::kTurnCharacter, {all, at, facing & 0xFFFFu});
    const uint32_t body = game(code::kBody, {all, at});
    game(code::kLoadLook, {looks, uid, outfit, 0, 0x32});
    game(code::kWearLook, {looks, body, uid, 0, outfit, 0, 0x32});
    game(code::kLooksDone, {looks, 1});
}

void exclude(const Game& game, team::Page& p) {
    const uint32_t uid = team::chosen(p).uid;
    const uint32_t character = game(code::kCharacterOf, {characters(), uid, 0});
    if (const uint32_t e = kIe1 ? 0 : entry_by_uid(game, uid))  // their techniques stay known to the club
        for (uint32_t i = 0; i < 6; i++) game(code::kKnownTechnique, {tables(), game(code::kTechniqueId, {e, i})});
    if (team::chosen(p).walking) {
        game(code::kForgetWalker, {tables(), 0, uid});
        walk_away(game, uid, character);
    }
    game(code::kForgetMember, {tables(), 0, uid});
    game(code::kLeaveClub, {tables(), 0, uid, 1});
    for (team::Player& who : p.at)
        if (who.uid == uid) who.uid = who.spot = who.walk = 0;
    wr16(save_data() + kExcluded, uint16_t(uid));
}

uint32_t slot_of(uint32_t uid, uint32_t first, uint32_t end) {
    for (uint32_t slot = first; slot < end; slot++)
        if (const uint32_t e = state().roster_place(slot); e && rd16(e + 0x42u) == uid) return slot;
    return end;
}

// The multiplayer team: only its own list of members.
void commit_multi(const Game& game, const team::Page& p) {
    team::Page out = p;
    team::settle(out);
    bool changed = false;
    for (uint32_t spot = uint32_t(team::kTeamSize); spot >= 1; spot--) {
        const uint32_t uid = game(code::kMemberAt, {tables(), kMulti, spot});
        const auto* const now = std::find_if(out.at, out.at + team::kTeamSize, [&](const team::Player& who) { return who.uid && who.spot == spot; });
        changed = changed || uid != (now == out.at + team::kTeamSize ? 0u : now->uid);
        if (uid) game(code::kRemoveMember, {tables(), kMulti, uid, 1});
    }
    if (changed) wr8(asked() + 0xC8u, 1);
    for (uint32_t spot = 1; spot <= uint32_t(team::kTeamSize); spot++)
        for (int i = 0; i < team::kTeamSize; i++)
            if (out.at[i].uid && out.at[i].spot == spot) game(code::kAddMember, {tables(), kMulti, out.at[i].uid, spot, 0});
    game(code::kPlacesDone, {tables(), 0, 3});
    for (int i = 0; i < p.forms; i++) game(code::kChangeForm, {tables(), p.form[i], 0});
    if (!kIe1) game(code::kStoreSavedTeam, {tables(), chosen_multi()});
}

// The places of the page become the game's: the roster's order, the match's team, the four who walk.
void commit(const Game& game, const team::Page& p) {
    if (team::kind_of(p) == TeamKind::Multi) return commit_multi(game, p);
    const bool fixed = p.fixed != 0;  // the same sixteen in another order: IE1's "Players"
    const uint32_t hero = game(code::kEntity, {characters(), 0});
    const uint32_t stands = game(code::kEntityPosition, {hero}), facing = rd16(hero + 0x6Au);
    const uint32_t x = rd32(stands), y = rd32(stands + 4), z = rd32(stands + 8);
    wr8(save_data() + kDsSort, 0);
    for (int i = 0; i < p.walkers; i++) {
        const uint32_t uid = p.start[i];
        if (!uid) continue;
        game(code::kRemoveWalker, {tables(), 0, uid});
        walk_away(game, uid, game(code::kCharacterOf, {characters(), uid, 0}));
    }
    const int before = int(std::count_if(p.start, p.start + team::kTeamSize, [](uint16_t uid) { return uid != 0; }));
    // From the last spot, as many as there were players: the cartridge's screen leaves the first spots, which it never changes.
    // The page may have, and a spot still taken would go to the next free one.
    const bool moved = std::any_of(p.at, p.at + team::kTeamSize, [&](const team::Player& who) {
        const uint32_t e = fixed && who.uid ? entry_by_uid(game, who.uid) : 0;
        return e && who.spot != rd8(e + 0xB7u);
    });
    for (int i = 0; fixed && i < (moved ? team::kTeamSize : before); i++)
        if (const uint32_t uid = rd16(tables() + kLineup + 2 * uint32_t(team::kTeamSize - 1 - i))) game(code::kRemoveMember, {tables(), 0, uid, 1});
    for (int i = team::kTeamSize - 1; !fixed && i >= 0; i--) {
        if (!p.start[i]) continue;
        game(code::kRemoveMember, {tables(), 0, p.start[i], 1});
        if (const uint32_t e = entry_by_uid(game, p.start[i])) wr8(e + 0xB7u, 0);
    }
    uint32_t placed = 0;
    for (int i = 0; i < team::kTeamSize; i++) {
        if (!p.at[i].uid) continue;
        uint32_t slot = slot_of(p.at[i].uid, 0, team::kTeamSize);
        if (slot == team::kTeamSize) slot = slot_of(p.at[i].uid, 0x20, kRosterEntries);
        if (slot < kRosterEntries) game(code::kMovePlace, {roster(), slot, placed++});
    }
    for (int i = team::kTeamSize; !fixed && i < team::kPlaces; i++) {
        if (!p.at[i].uid) continue;
        const uint32_t slot = slot_of(p.at[i].uid, 0x20, kRosterEntries);
        if (slot < kRosterEntries) game(code::kMovePlace, {roster(), uint32_t(i - team::kTeamSize) + 0x20u, slot});
    }
    for (; !fixed && placed < team::kTeamSize; placed++) game(code::kClearPlace, {roster(), placed});

    const uint32_t side = game(code::kSide, {});
    int members = 0;
    for (int i = 0; i < team::kTeamSize; i++) {
        const team::Player& who = p.at[i];
        if (!who.uid) continue;
        members++;
        const uint32_t spot = who.spot ? who.spot : game(code::kFreeSpot, {tables(), side, 1, 1});
        game(code::kAddMember, {tables(), fixed ? 0 : side, who.uid, spot, !fixed && spot == 1});
    }
    int walkers = int(game(code::kWalkersMost, {tables()}));
    if (walkers <= 0 || walkers >= 5) walkers = 4;
    if (team::kind_of(p) == TeamKind::Solo) walkers = p.walkers;  // as many as before
    walkers = std::min(walkers, members);
    for (int i = 0, n = 0; n < walkers; i++) {
        const team::Player& who = p.at[i];
        if (!who.uid) continue;
        const uint32_t walk = who.walk ? who.walk : game(code::kFreeWalk, {tables(), side, 2});
        game(code::kAddWalker, {tables(), 0, who.uid, uint32_t(++n), 0, 0, walk});
        if (const uint32_t e = entry_by_uid(game, who.uid)) wr8(e + 0xBDu, uint8_t(walk));
        walk_along(game, who.uid);
    }
    if (team::kind_of(p) == TeamKind::Solo) game(code::kPlacesDone, {tables(), 0, 1});
    game(code::kPlacesDone, {tables(), 0, 2});

    for (int i = 0; i < p.forms; i++) game(code::kChangeForm, {tables(), p.form[i], 0});
    game(code::kSetEntityPosition, {hero, x, y, z});
    game(code::kSetEntityFacing, {hero, facing});
    if (kIe1) return;
    if (rd8(asked() + 0x6Au) && team::kind_of(p) == TeamKind::Players) {
        const uint32_t team = game(code::kGetTeam, {tables(), 0});
        const uint32_t list = game(code::kMemberList, {tables(), 0});
        if (game(code::kHasMember, {list, 1}) && rd16(team + 0x2Eu) != 1) game(code::kLeadBack, {tables(), entry_by_uid(game, 1)});
    }
    refresh_team(game);
}

// The page closes: what the next screen finds, the places, then the scene itself.
void close_page(const Game& game, team::Page& p) {
    if (const TeamKind kind = team::kind_of(p); kind != TeamKind::Players) {
        commit(game, p);
        p.mark = 0;
        store_kept(p);
        return leave_page(game, scene_of(kind), kind == TeamKind::Multi && in_lobby() ? 0x5Au : 0u);
    }
    const team::Leave to = team::Leave(p.leave);
    const bool back = !kIe1 && to == team::Leave::Menu && rd8(asked() + 0x74u);  // to "Formation", which opened it (IE2)
    const bool away = to >= team::Leave::Equipment || back;
    uint32_t uid = away ? team::chosen(p).uid : 0;
    for (int i = 0; i < p.forms && uid; i++)
        if (p.form[i] == uid) {
            uid = game(code::kOtherForm, {tables(), uid});
            break;
        }
    if (!away) wr8(asked() + 0x75u, 0);
    wr16(asked() + 0x6Cu, uint16_t(uid));
    // The cartridge's own words: the sort, the page of 16, the place in it, the line of its menu.
    wr8(asked() + 0x76u, 0);
    wr8(asked() + 0x77u, away ? p.place / 16 : 0);
    wr8(asked() + 0x78u, away ? p.place % 16 : 0);
    wr8(asked() + 0x79u, away && !back ? uint8_t(uint32_t(to) - uint32_t(team::Leave::Equipment) + 2) : 0);
    if (away) {
        g_shown = {p.sort, p.reversed, p.position, p.element, p.scroll, {}, team::chosen(p).uid};
        std::copy(std::begin(p.search), std::end(p.search), g_shown.search);
    }
    if (to == team::Leave::Excluded) game(code::kLeftField, {});
    wr32(asked() + 0xC4u, to == team::Leave::Excluded ? 0x83u : kIe1 || (rd8(asked() + 0x6Au) && !story_asks()) ? 0x8Du : 0u);
    commit(game, p);
    p.mark = 0;
    store_kept(p);
    // The screens of the player's menu, in its order.
    constexpr uint32_t kOthers[3] = {0x5D, 0x5C, 0x5B};
    leave_page(game, scene_of(TeamKind::Players), back ? 0x5Au : away ? kOthers[uint32_t(to) - uint32_t(team::Leave::Equipment)] : 0);
}

void step(const Game& game, team::Page& p, const PageInput& in) {
    p.frames = int16_t(std::min(p.frames + 1, 100));
    if (p.leaving) {
        if (--p.leaving == 0) close_page(game, p);
        return;
    }
    if (p.moved) --p.moved;
    if (p.frames < kFadeFrames) return;
    const team::Page was = p;
    team::Result r = in.area >= 0 ? team::click(p, in.area, info) : team::press(p, in.pressed, in.repeated, info);
    const bool players = team::kind_of(p) == TeamKind::Players;  // the other two screens leave the goal's own techniques alone
    if (r.swapped && players) swapped(game, was, p);
    if (r.copy) {
        team::Lineup story[3] = {};
        for (uint32_t slot = 0; slot < uint32_t(team::kTeamSize); slot++)
            if (const uint32_t e = state().roster_place(slot))
                if (const uint32_t spot = rd8(e + 0xB7u); spot >= 1 && spot <= uint32_t(team::kTeamSize)) story[0][spot - 1] = rd16(e + 0x42u);
        r.sound = team::empty(story[0]) ? team::Sound::No : team::use_lineup(p, kTeamKept, story, info).sound;
    }
    if (r.keep >= 0) {
        g_lineups.kept[r.keep] = team::lineup_of(p), g_lineups.formation[r.keep] = p.formation, g_lineups.version++;
        if (!write_lineups()) r.sound = team::Sound::No;
    }
    if (r.use >= 0) {
        const team::Page before = p;
        if (r.use >= kTeamKept && r.use < kTeamUndo && team::empty(g_lineups.kept[r.use - kTeamKept])) {
            r.sound = team::Sound::No;  // nothing kept there yet: X keeps the team
        } else {
            r.sound = team::use_lineup(p, r.use, g_lineups.kept, info).sound;
            if (players) swapped_all(game, before, p);
        }
    }
    sound(game, uint32_t(r.sound));
    if (r.leave == team::Leave::No) return;
    if (r.leave == team::Leave::Excluded) exclude(game, p);
    p.leave = uint8_t(r.leave);
    p.leaving = kFadeFrames;
    fade_out(game);
}

template <TeamKind kind>
void frame(const Game& game, const PageInput& in) {
    team::Page p = kept();
    if (p.mark != mark_of(kind)) open_page(game, p, kind);
    else if (g_lineups.path != lineups_path()) read_lineups();  // the page came with a savestate
    step(game, p, in);
    store_kept(p);
    if (p.mark == mark_of(kind)) ask_levels(game, state().roster_entry(team::chosen(p).uid));
}

template <TeamKind kind>
void off(const Game& game) {
    if (const team::Page p = kept(); p.mark == mark_of(kind)) commit(game, p);
}

}  // namespace

const Page native::kTeamPage = {scene_of(TeamKind::Players), wanted, frame<TeamKind::Players>, forget, off<TeamKind::Players>};
const Page native::kSoloTeamPage = {scene_of(TeamKind::Solo), always, frame<TeamKind::Solo>, forget_nothing, off<TeamKind::Solo>};
const Page native::kMultiTeamPage = {scene_of(TeamKind::Multi), always, frame<TeamKind::Multi>, forget_nothing, off<TeamKind::Multi>};

// The page with the panel's line-up in place: worked out once, not for every picture.
int try_on(team::Page& p) {
    static struct {
        team::Page from, to;
        int line = -1, version = 0, missing = 0;
    } last;
    if (last.line != p.line || last.version != g_lineups.version || std::memcmp(last.from.at, p.at, sizeof p.at) || std::memcmp(last.from.undo, p.undo, sizeof p.undo) ||
        std::memcmp(last.from.role, p.role, sizeof p.role)) {
        last.from = last.to = p, last.line = p.line, last.version = g_lineups.version;
        last.missing = team::try_lineup(last.to, p.line, g_lineups.kept, info);
    }
    std::copy(std::begin(last.to.at), std::end(last.to.at), p.at);
    return last.missing;
}

bool native_team_view(TeamView& v) {
    TeamKind kind = TeamKind::Players;
    while (!page_shown(scene_of(kind))) {
        if (kind == TeamKind::Multi) return false;
        kind = TeamKind(int(kind) + 1);
    }
    v = {};
    v.kind = kind;
    v.dark = 1;
    team::Page p = kept();
    if (p.mark != mark_of(kind)) return true;  // opening, or closed: the game's next screen comes from black too
    v.ready = true;
    v.dark = darkness(p.frames, p.leaving);
    v.mode = TeamMode(p.mode);
    v.place = p.place;
    if (team::carrying(p)) v.carried = p.carried;
    v.dragged = v.carried >= 0 && p.dragged;
    v.option = p.option, v.line = p.line;
    v.yes = p.yes != 0;
    v.sort = p.sort, v.position = p.position, v.element_shown = p.element, v.reversed = p.reversed != 0;
    v.search = team::search_text(p);
    const team::Page real = p;
    if (v.mode == TeamMode::Lineups) {
        for (int i = 0; i < kTeamLineups; i++) v.lineups[i].on = i < kTeamKept;
        for (int i = 0; i < 3; i++) {
            v.lineups[kTeamKept + i].on = !team::empty(g_lineups.kept[i]);
            if (const std::optional<team::Formation> f = formation(g_lineups.formation[i])) v.lineups[kTeamKept + i].formation = f->name;
        }
        v.lineups[kTeamUndo].on = std::any_of(std::begin(p.undo), std::end(p.undo), [](uint16_t uid) { return uid != 0; });
        v.missing = try_on(p);
    }
    const team::Lineup lineup = team::lineup_of(real);
    v.can_screens = !p.shut;
    v.can_exclude = !p.shut && team::can_exclude(p);
    v.can_move = team::can_carry(p, p.place);
    v.can_walk = team::can_walk(p);
    for (int i = 0; i < p.walkers; i++) {
        v.can_replace[i] = team::can_replace(p, i);
        if (const std::optional<game::Person> who = p.at[i].uid ? state().person(state().roster_entry(p.at[i].uid)) : std::nullopt)
            v.walkers[i] = letters_at(who->nickname_at, 16);
    }
    const std::array<int8_t, team::kTeamSize> slots = team::slots(p);
    std::copy(slots.begin(), slots.end(), v.slot);
    v.formation = p.formation;
    v.team_name = kind == TeamKind::Multi ? (kIe1 ? std::string() : multiplayer_word(int(chosen_multi()))) : letters_at(tables() + kTeamInfo, 32);
    if (const std::optional<team::Formation> f = formation(p.formation)) {
        v.formation_name = f->name;
        std::copy(f->role.begin(), f->role.end(), v.role), std::copy(f->x.begin(), f->x.end(), v.across), std::copy(f->y.begin(), f->y.end(), v.back);
    }
    // What the team wins or loses when the carried player goes there.
    const int carried_slot = v.carried >= 0 ? team::position_of(p, v.carried) : -1;
    auto role_at = [&](int slot) { return slot >= 0 && slot < kTeamEleven ? int(p.role[slot]) : 0; };
    std::array<int8_t, team::kPlaces> position;  // of who is there, looked for once
    position.fill(-1);
    auto rated = [&](int place, int role) {
        int8_t& known = position[size_t(place)];
        if (known < 0) {
            const std::optional<game::Person> who = p.at[place].uid ? state().person(state().roster_entry(p.at[place].uid)) : std::nullopt;
            known = who ? int8_t(who->position) : int8_t(0);
        }
        return p.at[place].uid ? team::fitness(p.at[place], known, role, kTeamBalanced) : 0.0f;
    };
    auto gain = [&](int place, TeamPlayer& out) {
        if (v.carried < 0 || place == v.carried || out.refuses || !out.uid) return;
        const int there = role_at(team::position_of(p, place)), here = role_at(carried_slot);
        if (!there && !here) return;
        out.rated = true;
        out.gain = int(std::lround(rated(v.carried, there) - rated(place, there) + rated(place, here) - rated(v.carried, here)));
    };
    auto strengths = [&](int (&out)[3], int from, int to) {
        const std::array<int8_t, team::kTeamSize> slots = team::slots(p);
        float sum[3] = {};
        int count[3] = {};
        for (int i = 0; i < kTeamEleven; i++) {
            int place = slots[size_t(i)];
            if (from >= 0) place = place == from ? to : place == to ? from : place;
            if (place < 0 || !p.at[place].uid || !p.role[i]) continue;
            const int line = std::max(0, p.role[i] - 2);  // the goalkeeper defends
            sum[line] += rated(place, p.role[i]), count[line]++;
        }
        for (int i = 0; i < 3; i++) out[i] = count[i] ? int(std::lround(sum[i] / float(count[i]))) : 0;
    };
    strengths(v.strength, -1, -1);
    const bool over = v.carried >= 0 && team::can_swap(p, v.carried, p.place);
    strengths(v.strength_after, over ? v.carried : -1, over ? p.place : -1);
    if (v.mode == TeamMode::Lineups) {  // p is the team tried on: before it, the real one
        std::copy(std::begin(real.at), std::end(real.at), p.at), position.fill(-1);
        strengths(v.strength, -1, -1);
        try_on(p), position.fill(-1);
    }
    if (p.moved) v.swapped[0] = p.swapped[0], v.swapped[1] = p.swapped[1], v.fresh = float(p.moved) / team::kSwapFrames;
    for (int i = team::kTeamSize; i < team::kPlaces; i++) v.reserve += p.at[i].uid != 0;
    v.found = p.shown, v.scroll = p.scroll, v.rows = team::rows(p);

    int unpacked = 0;  // faces drawn for the first time: a few in each picture, so that scrolling never waits
    auto show = [&](int place, TeamPlayer& out) {
        const team::Player& who = p.at[place];
        const std::optional<game::Person> person = who.uid ? state().person(state().roster_entry(who.uid)) : std::nullopt;
        if (!person) return;
        out.uid = who.uid;
        out.name = letters_at(person->nickname_at, 16);
        out.position = person->position;
        out.element = person->element;
        out.level = who.stats[0];
        out.captain = who.captain != 0;
        out.walking = who.walking != 0;
        out.key = (who.flags & team::kStory) != 0;
        out.locked = !team::can_leave(p, place) && (team::in_team(place) || !p.fixed);
        out.refuses = v.carried >= 0 && place != v.carried && !team::can_swap(p, v.carried, place);
        gain(place, out);
        if (!team::in_team(place) && p.sort >= kTeamByFp)
            out.value = p.sort == kTeamByFp ? person->fp_max : p.sort == kTeamByTp ? person->tp_max : who.stats[1 + p.sort - kTeamByStat];
        unpacked += native_portrait(person->entry, PageTeam::Ours, out, unpacked < 3);
    };
    show(p.place, v.chosen);
    for (int i = 0; i < kTeamPlayers; i++) {
        show(i, v.team[i]);
        if (!v.team[i].uid) v.team[i].refuses = v.carried >= 0 && !team::can_swap(p, v.carried, i);
    }
    for (int i = 0; i < kTeamPlayers && v.mode == TeamMode::Lineups; i++)
        if (const int place = slots[size_t(i)]; place >= 0 && v.team[place].uid) v.team[place].arriving = i < kTeamEleven ? lineup[size_t(i)] != p.at[place].uid : std::find(lineup.begin() + kTeamEleven, lineup.end(), p.at[place].uid) == lineup.end();
    for (int i = 0; i < kTeamShown; i++) {
        const int at = p.scroll * kTeamColumns + i;
        if (at >= p.shown) break;
        v.shown_place[i] = p.order[at];
        show(p.order[at], v.shown[i]);
    }
    if (v.carried >= 0)
        if (const std::optional<game::Person> who = state().person(state().roster_entry(p.at[p.carried].uid)))
            v.carried_name = letters_at(who->nickname_at, 16);
    if (const team::Player& who = team::chosen(p); who.uid) {
        for (int i = 0; i < 7; i++) v.stats[i] = who.stats[i + 1];
        read_sheet(state().roster_entry(who.uid), v);
        if (v.carried >= 0 && v.carried != p.place) {
            const team::Player& other = p.at[v.carried];
            v.compared = true;
            for (int i = 0; i < 7; i++) v.other[i] = other.stats[i + 1];
            show(v.carried, v.carried_player);
            TeamView sheet;
            read_sheet(state().roster_entry(other.uid), sheet);
            v.other_fp = sheet.fp_max, v.other_tp = sheet.tp_max;
            v.other_techniques = std::move(sheet.techniques);
        }
    }
    return true;
}

#else

bool native_team_view(TeamView&) { return false; }

#endif

}  // namespace ntr
