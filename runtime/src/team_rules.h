// The rules of the team's "Players" screen, of our own (native_team.cpp): the places of the players, who may change
// place with whom, the sorted views and what the buttons do. No memory of the game here, so that they are tested
// alone (tools/tests/cpp/team_rules_test.cpp).
//
// They give what the cartridge's screen gives, its oddities included: a move or a sort done here and there leaves the
// same team (tools/bot/team_compare.py plays both and compares the game's memory).
#pragma once

#include <algorithm>
#include <array>
#include <cstdint>
#include <cstring>
#include <type_traits>
#include <utility>

#include <ntr/native_team.h>

namespace ntr::team {

constexpr int kColumns = 2, kRows = 8, kCells = kColumns * kRows, kPages = 7, kPlaces = 128;
constexpr int kTeamSize = 16, kElevenAndSubs = 12;  // under 12 players, one of the match's team cannot leave the club

// What a player's own flags forbid (the roster's, as the game keeps them).
constexpr uint16_t kNoPick = 0x20, kNoTeam = 0x80, kNoTeam2 = 0x100, kNoMoveReserve = 0x40, kNoMoveTeam = 0x400, kStory = 0x1000;

// A player at a place of the page. A free place has uid 0.
struct Player {
    uint16_t uid = 0, flags = 0;
    uint8_t spot = 0;      // the place in the match's formation, 1 the goalkeeper's; 0 in the reserve
    uint8_t walk = 0;      // the same in the formation of the four who walk with the hero
    uint8_t walking = 0;   // one of the four
    uint8_t captain = 0;
    int16_t stats[8] = {};  // the level, then the seven stats: what the sorts look at
};

// Where the page goes when it closes; the other screens in the options' order, by the game's own numbers there.
enum class Leave : uint8_t { No, Menu, Excluded, Equipment, Techniques, Items };

// The page. It is kept in the game's memory while it is open (native_team.cpp): plain numbers, no pointer.
struct Page {
    uint32_t mark = 0;
    uint8_t mode = 0, page = 0, cell = 0, option = 0, sort_line = 0, stat_line = 0, yes = 0;
    uint8_t sorted = 0;       // 0 the usual order, 1 by name, 2 by nickname, 3 to 10 by stats[sorted - 3]
    uint8_t shown_other = 0;  // `order` is not the usual one
    uint8_t carried_page = 0, carried_cell = 0;
    uint8_t walkers = 0;
    uint8_t leave = 0;     // where it goes when it closes
    uint8_t forms = 0;     // players shown in their usual form while the page is open
    uint8_t first_option = 0;  // the line the options open on: the last one after one of their screens
    uint8_t unused[3] = {};
    int16_t count = 0;     // players of the team and the reserve
    int16_t gaps = 0;      // free places at the end of the team
    int16_t frames = 0;    // since it opened, up to 100
    int16_t leaving = 0;   // frames left before it closes
    int16_t moved = 0;     // frames left to show two players changing places
    uint16_t form[36] = {};
    uint16_t start[kPlaces] = {};  // who was where when it opened
    Player at[kPlaces];            // the usual order
    uint8_t order[kPlaces] = {};   // the place shown at each cell
};

static_assert(std::has_unique_object_representations_v<Page>);  // no hole: it goes to the game's memory as it is

inline int place_of(const Page& p, int page, int cell) { return p.order[(page * kCells + cell) & (kPlaces - 1)]; }
inline const Player& chosen(const Page& p) { return p.at[place_of(p, p.page, p.cell)]; }

// The players in their places: the four who walk first, the rest of the team, then the reserve from the second page.
// `uids`: the team (`team` of them), then the reserve, `count` in all; `walkers`: up to four.
inline void lay_out(Page& p, const uint16_t* uids, int team, int count, const uint16_t* walkers, int walker_count) {
    std::array<uint16_t, kPlaces + kCells> list{};
    count = std::clamp(count, 0, kPlaces);
    walker_count = std::clamp(walker_count, 0, 4);
    int n = 0;
    for (int i = 0; i < walker_count; i++) list[size_t(n++)] = walkers[i];
    for (int i = 0; i < kTeamSize; i++) {
        const uint16_t uid = i < count ? uids[i] : uint16_t(0);
        if (std::find(walkers, walkers + walker_count, uid) == walkers + walker_count) list[size_t(n++)] = uid;
    }
    for (int i = kTeamSize; i < count; i++) list[size_t(i)] = uids[i];
    p.count = int16_t(count);
    p.walkers = uint8_t(walker_count);
    p.gaps = 0;
    if (team < kTeamSize) {  // the reserve starts on a page of its own
        p.gaps = int16_t(kTeamSize - team);
        std::copy_backward(list.begin() + team, list.begin() + kPlaces - p.gaps, list.begin() + kPlaces);
        std::fill(list.begin() + team, list.begin() + kTeamSize, uint16_t(0));
    }
    for (int i = 0; i < kPlaces; i++) {
        p.start[i] = list[size_t(i)];
        p.at[i] = {};
        p.at[i].uid = list[size_t(i)];
        p.order[i] = uint8_t(i);
    }
}

inline bool can_carry(const Page& p) {
    const Player& who = chosen(p);
    if (p.sorted || !who.uid || (who.flags & kNoPick)) return false;
    return !(who.flags & (p.page == 0 ? kNoMoveTeam : kNoMoveReserve));
}

inline bool can_put(const Page& p) {
    const Player &to = chosen(p), &from = p.at[place_of(p, p.carried_page, p.carried_cell)];
    if (!to.uid && (p.carried_page == 0 || p.page != 0)) return false;  // a free place: only the team's, from the reserve
    if (p.page == 0) {
        if (to.flags & kNoMoveTeam) return false;
        if (p.carried_page != 0 && (to.flags & (kNoPick | kNoTeam | kNoTeam2))) return false;
    } else {
        if (to.flags & kNoMoveReserve) return false;
        if (p.carried_page == 0 && (from.flags & (kNoPick | kNoMoveReserve | kNoTeam | kNoTeam2))) return false;
    }
    return !(to.flags & kNoPick) && !(p.carried_page == p.page && p.carried_cell == p.cell);
}

// Two places change players. The spot in the formation goes with the player between two of the match's team, and stays
// with the place when the other one has none; the same for the four who walk.
inline void swap(Player& a, Player& b) {
    std::swap(a, b);
    // (a and b have changed: what belongs to the place goes back)
    if (a.walking != b.walking) {
        std::swap(a.walking, b.walking);
        std::swap(a.walk, b.walk);
        const Player& reserve = a.walking ? a : b;  // the player who comes to walk
        if (!reserve.spot) std::swap(a.spot, b.spot);
    } else if (!a.walking && !a.spot != !b.spot) {
        std::swap(a.spot, b.spot);
    }
}

// Sorted views. `names(uid, which)`: 16 bytes of the name (which 1) or the nickname (which 2), in the game's letters.
inline uint8_t upper(uint8_t c) {  // the half-width letters: a to z, then the accented ones
    static constexpr uint8_t kTo[] = {0xD0, 0xD1, 0xD2, 0xD3, 0xD4, 0xD5, 0xD6, 0xD7, 0xD8, 0xD9, 0xDA, 0xDB, 0xDC, 0xA6, 0xDD,
                                      0xA7, 0xA8, 0xA9, 0xAA, 0xAB, 0xAC, 0xAD, 0xAE, 0xAF, 0xA1, 0xA2, 0xA3, 0xA4, 0xDE};
    if (c >= 'a' && c <= 'z') return uint8_t(c - 32);
    return c >= 0xB1 && c < 0xB1 + sizeof kTo ? kTo[c - 0xB1] : c;
}

using SortKey = std::array<uint8_t, 12>;

template <class Names>
SortKey sort_key(const Player& who, int kind, Names&& names) {
    SortKey key{};
    if (kind >= 3) {  // the highest first
        const uint16_t v = uint16_t(0x7FFF - who.stats[std::min(kind - 3, 7)]);
        key[0] = uint8_t(v >> 8), key[1] = uint8_t(v);
        return key;
    }
    if (!who.uid) return key;
    const std::array<uint8_t, 16> name = names(who.uid, kind);
    if (kind == 1) {  // its first four letters
        std::copy_n(name.begin(), 4, key.begin());
        return key;
    }
    for (size_t i = 0; i < name.size(); i++) {
        const uint8_t c = name[i];
        const bool pair = (c >= 0x81 && c <= 0x9F) || (c >= 0xE0 && c <= 0xFC);
        if (i < key.size()) key[i] = pair ? c : upper(c);
        if (pair && ++i < key.size()) key[i] = name[i];
    }
    return key;
}

template <class Names>
void sort_by(Page& p, int kind, Names&& names) {
    if (!p.shown_other && p.gaps) {  // no hole left between the players
        int n = 0;
        for (int want = 1; want >= 0; want--)
            for (int i = 0; i < kPlaces; i++)
                if ((p.at[i].uid != 0) == (want == 1)) p.order[n++] = uint8_t(i);
    }
    p.shown_other = 1;
    std::array<SortKey, kPlaces> keys;
    for (int i = 0; i < kPlaces; i++) keys[size_t(i)] = sort_key(p.at[i], kind, names);
    std::stable_sort(p.order, p.order + p.count, [&](uint8_t a, uint8_t b) { return keys[a] < keys[b]; });
    p.sorted = uint8_t(kind);
    p.mode = uint8_t(TeamMode::List);
}

inline void usual_order(Page& p) {
    for (int i = 0; i < kPlaces; i++) p.order[i] = uint8_t(i);
    p.sorted = p.shown_other = 0;
    p.mode = uint8_t(TeamMode::List);
}

inline bool can_exclude(const Page& p) { return chosen(p).uid && !(chosen(p).flags & kStory); }

inline int team_size(const Page& p) {
    return int(std::count_if(p.at, p.at + kCells, [](const Player& who) { return who.uid != 0; }));
}

// --- The buttons -------------------------------------------------------------------------------------------------

enum Key : uint16_t { kA = 1, kB = 2, kRight = 0x10, kLeft = 0x20, kUp = 0x40, kDown = 0x80, kR = 0x100, kL = 0x200, kY = 0x800 };

// The game's sounds, by its numbers.
enum class Sound : uint8_t { None = 0, Ok = 1, Back = 4, Move = 8, No = 9 };

struct Result {
    Sound sound = Sound::None;
    Leave leave = Leave::No;
    bool swapped = false;  // the carried place and the chosen one
};

template <class Names>
Result confirm(Page& p, Names&& names) {
    Result r{Sound::Ok};
    const Result no{Sound::No};
    switch (TeamMode(p.mode)) {
        case TeamMode::List:
            if (p.sorted) return no;
            if (!can_carry(p)) {
                const Player& who = chosen(p);
                if (who.uid && p.page == 0 && (who.flags & kNoMoveTeam)) p.mode = uint8_t(TeamMode::CannotMove);
                return no;
            }
            p.carried_page = p.page, p.carried_cell = p.cell;
            p.mode = uint8_t(TeamMode::Carry);
            return r;
        case TeamMode::Carry:
            if (!can_put(p)) {
                const Player& to = chosen(p);
                if (to.uid && p.page == 0 && (to.flags & kNoMoveTeam)) p.mode = uint8_t(TeamMode::CannotMove);
                return no;
            }
            swap(p.at[place_of(p, p.carried_page, p.carried_cell)], p.at[place_of(p, p.page, p.cell)]);
            p.mode = uint8_t(TeamMode::Swapping);
            p.moved = 12;
            r.swapped = true;
            return r;
        case TeamMode::Options:
            switch (p.option) {
                case 0:
                    p.mode = uint8_t(TeamMode::Sort);
                    p.sort_line = 0;
                    return r;
                case 1:
                    if (!can_exclude(p)) return no;
                    p.mode = uint8_t(team_size(p) < kElevenAndSubs && chosen(p).spot ? TeamMode::TooFew : TeamMode::Confirm);
                    p.yes = 0;
                    return r;
                case 2: r.leave = Leave::Equipment; return r;
                case 3: r.leave = Leave::Techniques; return r;
                default: r.leave = Leave::Items; return r;
            }
        case TeamMode::Sort:
            if (p.sort_line < 3) sort_by(p, p.sort_line + 1, names);
            else p.mode = uint8_t(TeamMode::SortStat), p.stat_line = 0;
            return r;
        case TeamMode::SortStat: sort_by(p, p.stat_line + 4, names); return r;
        case TeamMode::Confirm:
            if (p.yes) r.leave = Leave::Excluded;
            else r.sound = Sound::Back;
            p.mode = uint8_t(TeamMode::List);
            return r;
        case TeamMode::CannotMove: p.mode = uint8_t(TeamMode::List); return r;
        case TeamMode::TooFew: p.mode = uint8_t(TeamMode::Options); return r;
        default: return {};
    }
}

inline Result back(Page& p) {
    Result r{Sound::Back};
    switch (TeamMode(p.mode)) {
        case TeamMode::List:
            if (p.sorted) usual_order(p);
            else r.leave = Leave::Menu;
            return r;
        case TeamMode::Options: case TeamMode::Carry: case TeamMode::Confirm: p.mode = uint8_t(TeamMode::List); return r;
        case TeamMode::Sort: p.mode = uint8_t(TeamMode::Options); return r;
        case TeamMode::SortStat: p.mode = uint8_t(TeamMode::Sort); return r;
        default: return {};
    }
}

inline bool browsing(const Page& p) { return TeamMode(p.mode) == TeamMode::List || TeamMode(p.mode) == TeamMode::Carry; }

inline Result turn(Page& p, int by) {
    if (!browsing(p)) return {};
    p.page = uint8_t((p.page + kPages + by) % kPages);
    return {Sound::Ok};
}

inline Result options(Page& p) {
    if (TeamMode(p.mode) == TeamMode::Carry) return {Sound::No};
    if (TeamMode(p.mode) != TeamMode::List) return {};
    p.mode = uint8_t(TeamMode::Options);
    p.option = std::exchange(p.first_option, uint8_t(0));  // each list opens on its first line, and keeps it meanwhile
    return {Sound::Ok};
}

inline Result sideways(Page& p, int by) {  // -1 left, 1 right
    if (TeamMode(p.mode) == TeamMode::Confirm) {
        p.yes = by < 0;
        return {};
    }
    if (!browsing(p)) return {};
    const int cell = p.cell + by * kRows;
    if (cell < 0 || cell >= kCells) turn(p, by);
    p.cell = uint8_t((cell + kCells) % kCells);
    return {Sound::Move};
}

inline Result up_down(Page& p, int by) {
    auto step = [&](uint8_t& line, int count) {
        line = uint8_t((line + count + by) % count);
        return Result{Sound::Move};
    };
    switch (TeamMode(p.mode)) {
        case TeamMode::List: case TeamMode::Carry:
            if (by < 0 ? p.cell == 0 : p.cell == kCells - 1) turn(p, by);
            return step(p.cell, kCells);
        case TeamMode::Options: return step(p.option, 5);
        case TeamMode::Sort: return step(p.sort_line, 4);
        case TeamMode::SortStat: return step(p.stat_line, 7);
        default: return {};
    }
}

// The buttons just pressed, and the arrows that repeat; one of them counts, in the game's order.
template <class Names>
Result press(Page& p, uint16_t pressed, uint16_t repeated, Names&& names) {
    repeated |= pressed;
    if (pressed & kA) return confirm(p, names);
    if (pressed & kY) return options(p);
    if (pressed & kB) return back(p);
    if (pressed & kL) return turn(p, -1);
    if (pressed & kR) return turn(p, 1);
    if (pressed & kLeft) return sideways(p, -1);
    if (pressed & kRight) return sideways(p, 1);
    if (repeated & (kUp | kDown)) return up_down(p, repeated & kDown ? 1 : -1);
    return {};
}

// A click on one of the page's areas (TeamArea).
template <class Names>
Result click(Page& p, int area, Names&& names) {
    const TeamMode mode = TeamMode(p.mode);
    auto line = [&](int first, int count, uint8_t& at) {
        if (area < first || area >= first + count) return false;
        at = uint8_t(area - first);
        return true;
    };
    if (browsing(p)) {
        if (line(kTeamCell, kCells, p.cell)) return confirm(p, names);
        if (line(kTeamPage, kPages, p.page)) return {Sound::Ok};
        if (area == kTeamPrevious || area == kTeamNext) return turn(p, area == kTeamNext ? 1 : -1);
        if (area == kTeamOptions) return options(p);
        if (area == kTeamBack || area == kTeamListBack || area == kTeamListBack + 1) return back(p);
        return {};
    }
    const bool list_back = area == kTeamListBack || area == kTeamListBack + 1 || area == kTeamBack;
    switch (mode) {
        case TeamMode::Options:
            if (line(kTeamOption, 5, p.option)) return confirm(p, names);
            return list_back ? back(p) : Result{};
        case TeamMode::Sort:
            if (line(kTeamSort, 4, p.sort_line)) return confirm(p, names);
            return list_back ? back(p) : Result{};
        case TeamMode::SortStat:
            if (line(kTeamStat, 7, p.stat_line)) return confirm(p, names);
            return list_back ? back(p) : Result{};
        case TeamMode::Confirm:
            if (area != kTeamYes && area != kTeamNo) return list_back ? back(p) : Result{};
            p.yes = area == kTeamYes;
            return confirm(p, names);
        case TeamMode::CannotMove: case TeamMode::TooFew: return area == kTeamOk ? confirm(p, names) : Result{};
        default: return {};
    }
}

}  // namespace ntr::team
