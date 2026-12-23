// The "Players" page: the places read from the game, the game's library called to put them back, and what the page shows
// (native_team.h). Its rules are team_rules.h, what it shares with the other pages native_game.h.
//
// Addresses: the French cartridges of IE2, found by reading overlay 34 (the list), overlay 86 (the player's sheet) and
// the character table's routines (overlay 15), then checked on the DS screens. docs/features/NATIVE-SCREENS.md.
#include <ntr/native_team.h>

#include <algorithm>
#include <array>
#include <iterator>
#include <optional>

#include "native_game.h"
#include "team_rules.h"

namespace ntr {

#ifdef NTR_NATIVE_SCREENS

using namespace native;

namespace {

constexpr uint32_t kPlayers = 0x71;                 // the scene
constexpr uint32_t kMark = kept_mark(kPlayers, 1);  // the version goes up when team::Page changes
constexpr uint32_t kRosterEntries = game::State::kRosterEntries;
constexpr uint32_t kLooks = 0x020C45B4u;  // a pointer: the pictures of who stands on the field

uint32_t roster() { return at(game::Symbol::roster); }
uint32_t characters() { return rd32(at(game::Symbol::character_manager)); }  // who stands where

// The story's and the matches' own uses of the screen (choose a player...) keep the cartridge's.
bool wanted() {
    const uint32_t a = asked();
    return !rd8(a + 0x70u) && !rd8(a + 0x71u) && !rd8(a + 0x74u) && !rd8(a + 0x7Au);
}

std::array<uint8_t, 16> sort_name(uint32_t uid, int kind) {
    std::array<uint8_t, 16> out{};
    if (const uint32_t e = state().roster_entry(uid))
        for (uint32_t i = 0; i < 16; i++) out[i] = rd8(e + (kind == 2 ? 0x20u : 0u) + i);
    return out;
}

void open_page(const Game& game, team::Page& p) {
    refresh_team(game);
    p = {};
    p.mark = kMark;
    uint16_t uids[team::kPlaces] = {};
    int count = 0, team_count = 0;
    for (uint32_t slot = 0; slot < kRosterEntries && count < team::kPlaces; slot++) {
        if (slot >= team::kTeamSize && slot < 0x20) continue;
        const uint32_t e = state().roster_place(slot);
        if (!e) continue;
        uint32_t uid = rd16(e + 0x42u);
        if (const uint32_t usual = game(0x0207071Cu, {tables(), uid})) {  // in another form: the usual one in this list
            game(0x02083FD4u, {tables(), uid, 0});
            uid = usual;
            if (p.forms < std::size(p.form)) p.form[p.forms++] = uint16_t(uid);
        }
        uids[count++] = uint16_t(uid);
        team_count += slot < team::kTeamSize;
    }
    for (uint32_t i = 0; i < 2; i++) wr32(kScratch + 4 * i, 0);
    const int walkers = int(game(0x02079B4Cu, {tables(), 0, kScratch, 4, 0}));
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
        who.spot = rd8(e + 0xB7u);
        who.walk = rd8(e + 0xBDu);
        who.captain = (rd16(e + 0xF0u) & 0x400u) != 0;
        who.walking = i < team::kTeamSize && std::find(walking, walking + p.walkers, who.uid) != walking + p.walkers;
        read_stats(game, e, who.stats);
    }
    if (rd8(asked() + 0x75u)) {  // back from one of the options' screens
        if (const int kind = rd8(asked() + 0x76u)) team::sort_by(p, std::min(kind, 10), sort_name);
        p.page = uint8_t(rd8(asked() + 0x77u) % team::kPages);
        p.cell = uint8_t(rd8(asked() + 0x78u) % team::kCells);
        p.first_option = uint8_t(rd8(asked() + 0x79u) % 5);
        wr8(asked() + 0x78u, 0);
    }
    wr8(asked() + 0x75u, 1);
    wr8(save_data() + 0x535u, p.sorted);
}

// Two players have changed places: who keeps the goal, for each of the two.
void swapped(const Game& game, const team::Page& p) {
    const team::Player* both[2] = {&p.at[team::place_of(p, p.carried_page, p.carried_cell)], &team::chosen(p)};
    for (const team::Player* who : both)
        if (const uint32_t e = who->uid ? entry_by_uid(game, who->uid) : 0)
            game(0x0207FBC8u, {tables(), e, who->spot == 1, 0, 3, 1, 1});
}

// A character no longer walks with the hero.
void walk_away(const Game& game, uint32_t uid, uint32_t character) {
    game(0x020889FCu, {characters(), character, 1});
    game(0x0208833Cu, {characters(), character});
    const uint32_t look = game(0x02089C54u, {rd32(kLooks), uid, 0});
    game(0x02089FD0u, {rd32(kLooks), look, 1});
    game(0x0208A1D4u, {rd32(kLooks), 1});
}

// A character walks with the hero from now on: put on the field, where the hero is, and their pictures loaded.
void walk_along(const Game& game, uint32_t uid) {
    const uint32_t e = entry_by_uid(game, uid);
    uint32_t outfit = e ? rd16(e + 0x6Eu) : 0;
    const bool known = game(0x0207BB90u, {tables(), uid, kScratch}) != 0;  // the player's line in the cartridge's list
    if (!known && !e) return;
    const uint32_t usual = rd16(kScratch + 0x50u);
    if (known && (!e || usual == 0x193)) outfit = usual;
    const uint32_t all = characters(), looks = rd32(kLooks);
    const uint32_t at = game(0x020881A4u, {all, uid, 0, outfit, 0x32});
    game(0x02088954u, {all, at, 0xFFFFFFFFu});
    game(0x020875E4u, {game(0x02088394u, {all, at}), 1});
    const uint32_t trail = game(0x02087A04u, {game(0x02088CE4u, {all}), at});
    game(0x02088CECu, {kScratch, all, trail});
    const uint32_t x = rd32(kScratch), y = rd32(kScratch + 4), facing = rd32(kScratch + 8);
    game(0x020886B0u, {kScratch + 0x10u, all, at, x, 0, y, 0, 1, 1});
    game(0x02088620u, {all, at, facing & 0xFFFFu});
    const uint32_t body = game(0x020883ECu, {all, at});
    game(0x0208A09Cu, {looks, uid, outfit, 0, 0x32});
    game(0x02089CF0u, {looks, body, uid, 0, outfit, 0, 0x32});
    game(0x0208A1D4u, {looks, 1});
}

void exclude(const Game& game, team::Page& p) {
    const uint32_t uid = team::chosen(p).uid;
    const uint32_t character = game(0x02088578u, {characters(), uid, 0});
    if (const uint32_t e = entry_by_uid(game, uid))  // their techniques stay known to the club
        for (uint32_t i = 0; i < 6; i++) game(0x0207180Cu, {tables(), game(0x0208221Cu, {e, i})});
    if (team::chosen(p).walking) {
        game(0x0207D68Cu, {tables(), 0, uid});
        walk_away(game, uid, character);
    }
    game(0x0207D740u, {tables(), 0, uid});
    game(0x0207D5F8u, {tables(), 0, uid, 1});
    for (team::Player& who : p.at)
        if (who.uid == uid) who.uid = who.spot = who.walk = 0;
    wr16(save_data() + 0x92u, uint16_t(uid));
}

uint32_t slot_of(uint32_t uid, uint32_t first, uint32_t end) {
    for (uint32_t slot = first; slot < end; slot++)
        if (const uint32_t e = state().roster_place(slot); e && rd16(e + 0x42u) == uid) return slot;
    return end;
}

// The places of the page become the game's: the roster's order, the match's team, the four who walk.
void commit(const Game& game, const team::Page& p) {
    const uint32_t hero = game(0x020883A4u, {characters(), 0});
    const uint32_t stands = game(0x020874CCu, {hero}), facing = rd16(hero + 0x6Au);
    const uint32_t x = rd32(stands), y = rd32(stands + 4), z = rd32(stands + 8);
    wr8(save_data() + 0x535u, p.sorted);
    for (int i = 0; i < p.walkers; i++) {
        const uint32_t uid = p.start[i];
        if (!uid) continue;
        game(0x0207D404u, {tables(), 0, uid});
        walk_away(game, uid, game(0x02088578u, {characters(), uid, 0}));
    }
    for (int i = team::kTeamSize - 1; i >= 0; i--) {
        if (!p.start[i]) continue;
        game(0x0207D510u, {tables(), 0, p.start[i], 1});
        if (const uint32_t e = entry_by_uid(game, p.start[i])) wr8(e + 0xB7u, 0);
    }
    uint32_t placed = 0;
    for (int i = 0; i < team::kTeamSize; i++) {
        if (!p.at[i].uid) continue;
        uint32_t slot = slot_of(p.at[i].uid, 0, team::kTeamSize);
        if (slot == team::kTeamSize) slot = slot_of(p.at[i].uid, 0x20, kRosterEntries);
        if (slot < kRosterEntries) game(0x02035BCCu, {roster(), slot, placed++});
    }
    for (int i = team::kTeamSize; i < team::kPlaces; i++) {
        if (!p.at[i].uid) continue;
        const uint32_t slot = slot_of(p.at[i].uid, 0x20, kRosterEntries);
        if (slot < kRosterEntries) game(0x02035BCCu, {roster(), uint32_t(i - team::kTeamSize) + 0x20u, slot});
    }
    for (; placed < team::kTeamSize; placed++) game(0x02035B4Cu, {roster(), placed});

    const uint32_t side = game(0x02132D2Cu, {});
    int members = 0;
    for (int i = 0; i < team::kTeamSize; i++) {
        const team::Player& who = p.at[i];
        if (!who.uid) continue;
        members++;
        const uint32_t spot = who.spot ? who.spot : game(0x0206F008u, {tables(), side, 1, 1});
        game(0x0207C870u, {tables(), side, who.uid, spot, spot == 1});
    }
    int walkers = int(game(0x02077AD8u, {tables()}));
    if (walkers <= 0 || walkers >= 5) walkers = 4;
    walkers = std::min(walkers, members);
    for (int i = 0, n = 0; n < walkers; i++) {
        const team::Player& who = p.at[i];
        if (!who.uid) continue;
        const uint32_t walk = who.walk ? who.walk : game(0x0206EF94u, {tables(), side, 2});
        game(0x0207CD64u, {tables(), 0, who.uid, uint32_t(++n), 0, 0, walk});
        if (const uint32_t e = entry_by_uid(game, who.uid)) wr8(e + 0xBDu, uint8_t(walk));
        walk_along(game, who.uid);
    }
    game(0x02084C0Cu, {tables(), 0, 2});

    for (int i = 0; i < p.forms; i++) game(0x02083FD4u, {tables(), p.form[i], 0});
    game(0x02087488u, {hero, x, y, z});
    game(0x02087558u, {hero, facing});
    if (rd8(asked() + 0x6Au)) {
        const uint32_t team = game(0x0206B704u, {tables(), 0});
        const uint32_t list = game(0x02084D28u, {tables(), 0});
        if (game(0x02081CC0u, {list, 1}) && rd16(team + 0x2Eu) > 1) game(0x0207DDB8u, {tables(), entry_by_uid(game, 1)});
    }
    refresh_team(game);
}

// The page closes: what the next screen finds, the places, then the scene itself.
void close_page(const Game& game, team::Page& p) {
    const team::Leave to = team::Leave(p.leave);
    const bool away = to >= team::Leave::Equipment;
    uint32_t uid = away ? team::chosen(p).uid : 0;
    for (int i = 0; i < p.forms && uid; i++)
        if (p.form[i] == uid) {
            uid = game(0x02070760u, {tables(), uid});
            break;
        }
    if (!away) wr8(asked() + 0x75u, 0);
    wr16(asked() + 0x6Cu, uint16_t(uid));
    wr8(asked() + 0x76u, away ? p.sorted : 0);
    wr8(asked() + 0x77u, away ? p.page : 0);
    wr8(asked() + 0x78u, away ? p.cell : 0);
    wr8(asked() + 0x79u, away ? p.option : 0);
    if (to == team::Leave::Excluded) game(0x020FEE68u, {});
    wr32(asked() + 0xC4u, to == team::Leave::Excluded ? 0x83u : rd8(asked() + 0x6Au) ? 0x8Du : 0u);
    commit(game, p);
    p.mark = 0;
    store_kept(p);
    // The screens of the options, in their order from the third line.
    constexpr uint32_t kOthers[3] = {0x5D, 0x5C, 0x5B};
    leave_page(game, kPlayers, away ? kOthers[uint32_t(to) - uint32_t(team::Leave::Equipment)] : 0);
}

void step(const Game& game, team::Page& p, const PageInput& in) {
    p.frames = int16_t(std::min(p.frames + 1, 100));
    if (p.leaving) {
        if (--p.leaving == 0) close_page(game, p);
        return;
    }
    if (p.moved && --p.moved == 0) p.mode = uint8_t(TeamMode::List);
    if (p.moved || p.frames < kFadeFrames) return;
    team::Result r = in.area >= 0 ? team::click(p, in.area, sort_name) : team::press(p, in.pressed, in.repeated, sort_name);
    if (r.swapped) swapped(game, p);
    if (TeamMode(p.mode) == TeamMode::Options) wr8(asked() + 0x79u, 0);
    wr8(save_data() + 0x535u, p.sorted);
    if (r.leave != team::Leave::No && r.leave != team::Leave::Menu && rd8(asked() + 0x69u)) r = {team::Sound::No};
    sound(game, uint32_t(r.sound));
    if (r.leave == team::Leave::No) return;
    if (r.leave == team::Leave::Excluded) exclude(game, p);
    p.leave = uint8_t(r.leave);
    p.leaving = kFadeFrames;
    fade_out(game);
}

void frame(const Game& game, const PageInput& in) {
    team::Page p = load_kept<team::Page>();
    if (p.mark != kMark) open_page(game, p);
    step(game, p, in);
    store_kept(p);
    if (p.mark == kMark) ask_levels(game, state().roster_entry(team::chosen(p).uid));
}

void off(const Game& game) {
    if (const team::Page p = load_kept<team::Page>(); p.mark == kMark) commit(game, p);
}

}  // namespace

const Page native::kTeamPage = {kPlayers, wanted, frame, off};

bool native_team_view(TeamView& v) {
    if (!page_shown(kPlayers)) return false;
    v = {};
    v.dark = 1;
    const team::Page p = load_kept<team::Page>();
    if (p.mark != kMark) return true;  // opening, or closed: the game's next screen comes from black too
    v.ready = true;
    v.dark = darkness(p.frames, p.leaving);
    v.mode = TeamMode(p.mode);
    v.page = p.page;
    v.cell = p.cell;
    if (v.mode == TeamMode::Carry || v.mode == TeamMode::Swapping) v.carried_cell = p.carried_cell, v.carried_page = p.carried_page;
    v.option = p.option, v.sort = p.sort_line, v.stat = p.stat_line;
    v.yes = p.yes != 0;
    v.sorted = p.sorted != 0;
    v.can_exclude = team::can_exclude(p);
    v.can_move = team::can_carry(p);
    for (int i = 0; i < team::kCells; i++) {
        const team::Player& who = p.at[team::place_of(p, p.page, i)];
        TeamPlayer& out = v.cells[i];
        const std::optional<game::Person> person = who.uid ? state().person(state().roster_entry(who.uid)) : std::nullopt;
        if (!person) continue;
        out.uid = who.uid;
        out.name = letters_at(person->nickname_at, 16);
        out.position = person->position;
        out.level = who.stats[0];
        out.captain = who.captain != 0;
        out.walking = who.walking != 0;
        out.key = (who.flags & team::kStory) != 0;
        native_portrait(person->entry, PageTeam::Ours, out);
    }
    if (const team::Player& who = team::chosen(p); who.uid) {
        for (int i = 0; i < 7; i++) v.stats[i] = who.stats[i + 1];
        read_sheet(state().roster_entry(who.uid), v);
    }
    return true;
}

#else

bool native_team_view(TeamView&) { return false; }

#endif

}  // namespace ntr
