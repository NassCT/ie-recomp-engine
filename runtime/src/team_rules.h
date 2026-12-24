// The rules of the team's "Players" screen, of our own (native_team.cpp): the places of the players, who may change
// place with whom, how the reserve is sorted and filtered, and what the buttons and the mouse do. No memory of the game
// here, so that they are tested alone (tools/tests/cpp/team_rules_test.cpp).
//
// Who may go where, and what a swap moves, is what the cartridge's screen does, its oddities included: the same swaps
// leave the same team (tools/bot/team_compare.py does them on both and compares the game's memory). The rest is ours.
#pragma once

#include <algorithm>
#include <array>
#include <cstdint>
#include <iterator>
#include <string>
#include <type_traits>
#include <utility>

#include <ntr/native_team.h>

namespace ntr::team {

constexpr int kPlaces = kTeamPlaces, kTeamSize = kTeamPlayers, kReserve = kPlaces - kTeamSize;
constexpr int kElevenAndSubs = 12;  // under 12 players, one of the match's team cannot leave the club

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
    uint8_t mode = 0;
    uint8_t under = 0;     // the mode the panel and the search go back to
    uint8_t place = 0;     // the chosen one
    uint8_t carried = 0;   // while carrying
    uint8_t dragged = 0;   // by the mouse
    uint8_t option = 0, line = 0, yes = 0;
    uint8_t sort = 0, reversed = 0, position = 0, element = 0;  // of the reserve (TeamSort; 0: no filter)
    uint8_t scroll = 0;    // the first row of the reserve shown
    uint8_t shown = 0;     // players in `order`
    uint8_t walkers = 0;
    uint8_t leave = 0;     // where it goes when it closes
    uint8_t forms = 0;     // players shown in their usual form while the page is open
    uint8_t swapped[2] = {};
    uint8_t unused = 0;
    int16_t count = 0;     // players of the team and the reserve
    int16_t gaps = 0;      // free places at the end of the team
    int16_t frames = 0;    // since it opened, up to 100
    int16_t leaving = 0;   // frames left before it closes
    int16_t moved = 0;     // frames left to show two players who have changed places
    int16_t unused2 = 0;
    uint16_t form[36] = {};
    uint16_t search[kTeamSearchMost] = {};
    uint16_t start[kPlaces] = {};  // who was where when it opened
    Player at[kPlaces];
    uint8_t order[kReserve] = {};  // the places of the reserve as they are shown
};

static_assert(std::has_unique_object_representations_v<Page>);  // no hole: it goes to the game's memory as it is

inline const Player& chosen(const Page& p) { return p.at[p.place % kPlaces]; }

// The players in their places: the four who walk first, the rest of the team, then the reserve from the 17th place.
// `uids`: the team (`team` of them), then the reserve, `count` in all; `walkers`: up to four.
inline void lay_out(Page& p, const uint16_t* uids, int team, int count, const uint16_t* walkers, int walker_count) {
    std::array<uint16_t, kPlaces + kTeamSize> list{};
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
    if (team < kTeamSize) {  // the reserve starts after the 16 places
        p.gaps = int16_t(kTeamSize - team);
        std::copy_backward(list.begin() + team, list.begin() + kPlaces - p.gaps, list.begin() + kPlaces);
        std::fill(list.begin() + team, list.begin() + kTeamSize, uint16_t(0));
    }
    for (int i = 0; i < kPlaces; i++) {
        p.start[i] = list[size_t(i)];
        p.at[i] = {};
        p.at[i].uid = list[size_t(i)];
    }
}

inline bool in_team(int place) { return place < kTeamSize; }

inline bool can_carry(const Page& p, int place) {
    const Player& who = p.at[place];
    if (!who.uid || (who.flags & kNoPick)) return false;
    return !(who.flags & (in_team(place) ? kNoMoveTeam : kNoMoveReserve));
}

inline bool can_swap(const Page& p, int from_place, int to_place) {
    const Player &to = p.at[to_place], &from = p.at[from_place];
    const bool from_team = in_team(from_place);
    if (!to.uid && (from_team || !in_team(to_place))) return false;  // a free place: only the team's, from the reserve
    if (in_team(to_place)) {
        if (to.flags & kNoMoveTeam) return false;
        if (!from_team && (to.flags & (kNoPick | kNoTeam | kNoTeam2))) return false;
    } else {
        if (to.flags & kNoMoveReserve) return false;
        if (from_team && (from.flags & (kNoPick | kNoMoveReserve | kNoTeam | kNoTeam2))) return false;
    }
    return !(to.flags & kNoPick) && from_place != to_place;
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

// --- The reserve as it is shown ----------------------------------------------------------------------------------

// What the sorts and the filters look at beside the stats. The names are ready to compare: see plain().
struct Info {
    uint8_t position = 0, element = 0;
    int fp = 0, tp = 0;
    std::string name, whole;  // the nickname, the full name
};

// A letter without its accent, in lower case; 0 for what a search does not look at (spaces, dots).
inline char32_t plain(char32_t c) {
    static constexpr char kLatin[] = "aaaaaaaceeeeiiiidnooooo*ouuuuypsaaaaaaaceeeeiiiidnooooo/ouuuuypy";  // from U+00C0
    if (c >= 0xC0 && c <= 0xFF) c = char32_t(kLatin[c - 0xC0]);
    if (c >= 'A' && c <= 'Z') return c + 32;
    return c <= ' ' || c == '.' || c == '-' || c == '\'' || c == '*' || c == '/' ? 0 : c;
}

inline void put(std::string& out, char32_t c) {
    if (c < 0x80) out += char(c);
    else if (c < 0x800) out += {char(0xC0 | c >> 6), char(0x80 | (c & 0x3F))};
    else out += {char(0xE0 | c >> 12), char(0x80 | (c >> 6 & 0x3F)), char(0x80 | (c & 0x3F))};
}

inline std::string plain(const std::string& text) {  // UTF-8
    std::string out;
    for (size_t i = 0; i < text.size();) {
        const uint8_t b = uint8_t(text[i]);
        const int more = b >= 0xE0 ? 2 : b >= 0xC0 ? 1 : 0;
        char32_t c = more == 2 ? b & 0x0F : more == 1 ? b & 0x1F : b;
        for (int k = 1; k <= more && i + size_t(k) < text.size(); k++) c = c << 6 | (uint8_t(text[i + size_t(k)]) & 0x3F);
        i += size_t(more) + 1;
        if (c == U'\u0153' || c == U'\u0152') out += "oe";
        else if (const char32_t kept = plain(c)) put(out, kept);
    }
    return out;
}

inline std::string search_text(const Page& p) {
    std::string out;
    for (const uint16_t c : p.search)
        if (c) put(out, c);
    return out;
}

inline int sort_value(const Player& who, const Info& info, int sort) {
    switch (sort) {
        case kTeamByLevel: return who.stats[0];
        case kTeamByPosition: return info.position;
        case kTeamByElement: return info.element;
        case kTeamByFp: return info.fp;
        case kTeamByTp: return info.tp;
        default: return sort >= kTeamByStat && sort < kTeamSorts ? who.stats[1 + sort - kTeamByStat] : 0;
    }
}

inline int rows(const Page& p) { return (p.shown + kTeamColumns - 1) / kTeamColumns; }
inline int last_scroll(const Page& p) { return std::max(0, rows(p) - kTeamRows); }

// Where a place is on the page: the team's 16, then the reserve as it is shown; -1 when the filters hide it.
inline int position_of(const Page& p, int place) {
    if (in_team(place)) return place;
    const uint8_t* const at = std::find(p.order, p.order + p.shown, uint8_t(place));
    return at == p.order + p.shown ? -1 : kTeamSize + int(at - p.order);
}

inline void show_place(Page& p) {  // the row of the chosen place is one of those shown
    p.scroll = uint8_t(std::min<int>(p.scroll, last_scroll(p)));
    const int at = position_of(p, p.place) - kTeamSize;
    if (at < 0) return;
    const int row = at / kTeamColumns;
    p.scroll = uint8_t(std::clamp<int>(p.scroll, std::max(0, row - kTeamRows + 1), row));
}

// The reserve, filtered and sorted. `info(uid)`: an Info. Numbers go from the highest, names and kinds from the first;
// equal ones keep the usual order.
template <class Look>
void arrange(Page& p, Look&& info) {
    struct Line {
        uint8_t place;
        int value;
        std::string name;
    };
    std::array<Line, kReserve> list;
    const std::string wanted = plain(search_text(p));
    int n = 0;
    for (int place = kTeamSize; place < kPlaces; place++) {
        const Player& who = p.at[place];
        if (!who.uid) continue;
        Info about = info(who.uid);
        if (p.position && about.position != p.position) continue;
        if (p.element && about.element != p.element) continue;
        if (!wanted.empty() && about.name.find(wanted) == std::string::npos && about.whole.find(wanted) == std::string::npos) continue;
        const bool kinds = p.sort == kTeamByPosition || p.sort == kTeamByElement;
        const int value = sort_value(who, about, p.sort);
        list[size_t(n++)] = {uint8_t(place), kinds ? value : -value, p.sort == kTeamByName ? std::move(about.name) : std::string()};
    }
    std::stable_sort(list.begin(), list.begin() + n, [&](const Line& a, const Line& b) {
        const Line &x = p.reversed ? b : a, &y = p.reversed ? a : b;
        return x.value != y.value ? x.value < y.value : x.name < y.name;
    });
    for (int i = 0; i < kReserve; i++) p.order[i] = i < n ? list[size_t(i)].place : uint8_t(0);
    p.shown = uint8_t(n);
    p.scroll = uint8_t(std::min<int>(p.scroll, last_scroll(p)));
}

inline bool can_exclude(const Page& p) { return chosen(p).uid && !(chosen(p).flags & kStory); }

inline int team_size(const Page& p) {
    return int(std::count_if(p.at, p.at + kTeamSize, [](const Player& who) { return who.uid != 0; }));
}

// --- The buttons and the mouse -----------------------------------------------------------------------------------

enum Key : uint16_t { kA = 1, kB = 2, kRight = 0x10, kLeft = 0x20, kUp = 0x40, kDown = 0x80, kR = 0x100, kL = 0x200, kX = 0x400, kY = 0x800 };

// The game's sounds, by its numbers.
enum class Sound : uint8_t { None = 0, Ok = 1, Back = 4, Move = 8, No = 9 };

struct Result {
    Sound sound = Sound::None;
    Leave leave = Leave::No;
    bool swapped = false;  // the places p.swapped
};

constexpr int kOptions = 4;  // the player's menu: equipment, techniques, items, exclude
constexpr int kSwapFrames = 20;

inline TeamMode mode_of(const Page& p) { return TeamMode(p.mode); }
inline void set(Page& p, TeamMode mode) { p.mode = uint8_t(mode); }
inline bool browsing(const Page& p) { return mode_of(p) == TeamMode::List || mode_of(p) == TeamMode::Carry; }

inline bool carrying(const Page& p) {  // the panel or the search may be open over it
    const TeamMode mode = mode_of(p);
    return mode == TeamMode::Carry || ((mode == TeamMode::Arrange || mode == TeamMode::Typing) && TeamMode(p.under) == TeamMode::Carry);
}

inline Result refused(Page& p, int place) {  // the game says why only for the team
    const Player& who = p.at[place];
    if (who.uid && in_team(place) && (who.flags & kNoMoveTeam)) {
        p.place = uint8_t(place);
        set(p, TeamMode::CannotMove);
    }
    return {Sound::No};
}

inline Result carry(Page& p, bool dragged) {
    if (!can_carry(p, p.place)) return refused(p, p.place);
    p.carried = p.place;
    p.dragged = dragged;
    set(p, TeamMode::Carry);
    return {Sound::Ok};
}

inline Result let_go(Page& p) {
    p.place = p.carried;
    set(p, TeamMode::List);
    show_place(p);
    return {Sound::Back};
}

template <class Look>
Result put_down(Page& p, Look&& info) {
    if (!can_swap(p, p.carried, p.place)) return refused(p, p.place);
    swap(p.at[p.carried], p.at[p.place]);
    p.swapped[0] = p.carried, p.swapped[1] = p.place;
    p.moved = kSwapFrames;
    set(p, TeamMode::List);
    arrange(p, info);  // who comes to the reserve takes their place in the sort
    if (position_of(p, p.place) >= 0) show_place(p);
    return {Sound::Ok, Leave::No, true};
}

inline Result options(Page& p) {
    if (mode_of(p) != TeamMode::List || !chosen(p).uid) return {Sound::No};
    p.option = 0;
    set(p, TeamMode::Options);
    return {Sound::Ok};
}

inline Result open_over(Page& p, TeamMode mode) {  // the panel or the search, over the list or a player carried
    if (!browsing(p)) return {};
    p.under = p.mode;
    p.dragged = 0;
    set(p, mode);
    return {Sound::Ok};
}

inline void keep_target(Page& p) {  // never put down on a place that does not show
    if (carrying(p) && position_of(p, p.place) < 0) p.place = p.carried;
}

template <class Look>
Result choose_arrange(Page& p, int item, Look&& info) {
    auto toggle = [&](uint8_t& filter, int value) { filter = uint8_t(filter == value ? 0 : value); };
    if (item < kTeamSorts) {
        p.reversed = item && item == p.sort ? !p.reversed : 0;
        p.sort = uint8_t(item);
    } else if (item < kTeamArrangeElement) {
        toggle(p.position, item - kTeamArrangePosition + 1);
    } else if (item < kTeamArrangeAll) {
        toggle(p.element, item - kTeamArrangeElement + 1);
    } else {
        p.position = p.element = p.sort = p.reversed = 0;
        std::fill(std::begin(p.search), std::end(p.search), uint16_t(0));
    }
    p.scroll = 0;
    arrange(p, info);
    keep_target(p);
    return {Sound::Ok};
}

template <class Look>
Result type(Page& p, int letter, Look&& info) {  // 0: the last one goes; -1: all of them
    uint16_t* const end = std::end(p.search);
    uint16_t* const free = std::find(p.search, end, uint16_t(0));
    if (letter < 0) std::fill(p.search, end, uint16_t(0));
    else if (letter == 0 && free != p.search) free[-1] = 0;
    else if (letter >= ' ' && letter <= 0xFFFF && free != end && (letter < 0xD800 || letter > 0xDFFF)) *free = uint16_t(letter);
    else return {};
    p.scroll = 0;
    arrange(p, info);
    keep_target(p);
    return {};
}

inline Result end_typing(Page& p) {  // to the first one found
    p.mode = p.under;
    if (p.search[0] && p.shown) p.place = p.order[0], p.scroll = 0;
    return {Sound::Ok};
}

template <class Look>
Result confirm(Page& p, Look&& info) {
    Result r{Sound::Ok};
    switch (mode_of(p)) {
        case TeamMode::List: return carry(p, false);
        case TeamMode::Carry: return put_down(p, info);
        case TeamMode::Options:
            switch (p.option) {
                case 0: r.leave = Leave::Equipment; return r;
                case 1: r.leave = Leave::Techniques; return r;
                case 2: r.leave = Leave::Items; return r;
                default:
                    if (!can_exclude(p)) return {Sound::No};
                    set(p, team_size(p) < kElevenAndSubs && chosen(p).spot ? TeamMode::TooFew : TeamMode::Confirm);
                    p.yes = 0;
                    return r;
            }
        case TeamMode::Arrange: return choose_arrange(p, p.line, info);
        case TeamMode::Typing: return end_typing(p);
        case TeamMode::Confirm:
            if (p.yes) r.leave = Leave::Excluded;
            else r.sound = Sound::Back;
            set(p, TeamMode::List);
            return r;
        case TeamMode::CannotMove: set(p, TeamMode::List); return r;
        case TeamMode::TooFew: set(p, TeamMode::Options); return r;
    }
    return {};
}

inline Result back(Page& p) {
    Result r{Sound::Back};
    switch (mode_of(p)) {
        case TeamMode::List: r.leave = Leave::Menu; return r;
        case TeamMode::Carry: return let_go(p);
        case TeamMode::Options: case TeamMode::Confirm: case TeamMode::CannotMove: set(p, TeamMode::List); return r;
        case TeamMode::TooFew: set(p, TeamMode::Options); return r;
        case TeamMode::Arrange: case TeamMode::Typing: p.mode = p.under; return r;
    }
    return {};
}

// The chosen place moves on the grid: two rows for the team, then the reserve's.
inline void go_to(Page& p, int at) {
    at = std::clamp(at, 0, kTeamSize + p.shown - 1);
    p.place = uint8_t(at < kTeamSize ? at : p.order[at - kTeamSize]);
    show_place(p);
}

inline Result by_rows(Page& p, int by) {
    const int at = position_of(p, p.place), all = kTeamSize / kTeamColumns + rows(p), first = kTeamSize / kTeamColumns;
    if (at < 0) {  // hidden by a filter: from the first one shown
        go_to(p, kTeamSize);
        return {Sound::Move};
    }
    int row = at / kTeamColumns + by;
    if (by == 1 && row == first && rows(p)) row += p.scroll;  // into the reserve: the first row shown
    row = (row + all) % all;
    go_to(p, row * kTeamColumns + at % kTeamColumns);
    return {Sound::Move};
}

inline Result by_ones(Page& p, int by) {
    const int at = position_of(p, p.place), all = kTeamSize + p.shown;
    go_to(p, at < 0 ? kTeamSize : (at + by + all) % all);
    return {Sound::Move};
}

inline Result turn(Page& p, int by) {  // L and R: the rows before or after; the team is before the first ones
    if (!browsing(p)) return {};
    const int at = position_of(p, p.place), column = at < 0 ? 0 : at % kTeamColumns;
    if (at < 0 || in_team(at)) {
        if (!p.shown) return {Sound::No};
        go_to(p, by > 0 ? kTeamSize + p.scroll * kTeamColumns + column : kTeamSize + (rows(p) - 1) * kTeamColumns + column);
    } else if (by < 0 && at < kTeamSize + kTeamColumns) {
        go_to(p, column);
    } else {
        p.scroll = uint8_t(std::clamp(p.scroll + by * kTeamRows, 0, last_scroll(p)));
        go_to(p, std::max(kTeamSize + column, at + by * kTeamShown));
    }
    return {Sound::Ok};
}

inline Result scroll_to(Page& p, int row) {
    if (browsing(p) || mode_of(p) == TeamMode::Typing) p.scroll = uint8_t(std::clamp(row, 0, last_scroll(p)));
    return {};
}

// Every number that is used as a place or a line, in its range.
inline void keep_in_range(Page& p) {
    for (uint8_t* place : {&p.place, &p.carried, &p.swapped[0], &p.swapped[1]}) *place %= kPlaces;
    for (uint8_t& place : p.order) place %= kPlaces;
    auto most = [](uint8_t& n, int max) { n = uint8_t(std::min<int>(n, max)); };
    most(p.mode, int(TeamMode::TooFew));
    if (TeamMode(p.under) != TeamMode::Carry) p.under = uint8_t(TeamMode::List);
    most(p.option, kOptions - 1), most(p.line, kTeamArranges - 1), most(p.sort, kTeamSorts - 1);
    most(p.position, 4), most(p.element, 4);
    most(p.shown, kReserve), most(p.walkers, 4), most(p.forms, int(std::size(p.form)));
    most(p.scroll, last_scroll(p));
}

// The panel's lines: where each starts, then the end.
constexpr int kPanel[] = {0, 4, 8, 12, kTeamArrangePosition, kTeamArrangeElement, kTeamArrangeAll, kTeamArranges};
static_assert(kTeamArrangePosition > 12 && kTeamArrangePosition <= 16);

inline Result panel_move(Page& p, int across, int down) {
    constexpr int count = int(std::size(kPanel)) - 1;
    int line = 0;
    while (p.line >= kPanel[line + 1]) line++;
    const int column = p.line - kPanel[line];
    line = (line + down + count) % count;
    const int wide = kPanel[line + 1] - kPanel[line];
    p.line = uint8_t(kPanel[line] + (across ? (column + across + wide) % wide : std::min(column, wide - 1)));
    return {Sound::Move};
}

inline Result arrow(Page& p, int across, int down) {
    switch (mode_of(p)) {
        case TeamMode::List: case TeamMode::Carry: return across ? by_ones(p, across) : by_rows(p, down);
        case TeamMode::Options:
            if (!down) return {};
            p.option = uint8_t((p.option + kOptions + down) % kOptions);
            return {Sound::Move};
        case TeamMode::Arrange: return panel_move(p, across, down);
        case TeamMode::Confirm:
            if (across) p.yes = across < 0;
            return {};
        default: return {};
    }
}

// The buttons just pressed, and the arrows that repeat; one of them counts.
template <class Look>
Result press(Page& p, uint16_t pressed, uint16_t repeated, Look&& info) {
    repeated |= pressed;
    if (pressed & kA) return confirm(p, info);
    if (pressed & kB) return back(p);
    if (pressed & kY) return browsing(p) ? options(p) : Result{};
    if (pressed & kX) return mode_of(p) == TeamMode::Arrange ? back(p) : open_over(p, TeamMode::Arrange);
    if (pressed & kL) return turn(p, -1);
    if (pressed & kR) return turn(p, 1);
    if (repeated & kLeft) return arrow(p, -1, 0);
    if (repeated & kRight) return arrow(p, 1, 0);
    if (repeated & (kUp | kDown)) return arrow(p, 0, repeated & kDown ? 1 : -1);
    return {};
}

// The mouse on one of the page's areas (TeamArea), and the letters typed in the search.
template <class Look>
Result click(Page& p, int area, Look&& info) {
    if (area >= kTeamType) return mode_of(p) == TeamMode::Typing ? type(p, area - kTeamType, info) : Result{};
    if (area >= kTeamPick) {
        const int what = area & ~0xFF, place = area & 0xFF;
        if (mode_of(p) == TeamMode::Typing) p.mode = p.under;
        if (place >= kPlaces || !browsing(p)) return {};
        if (!in_team(place) && !p.at[place].uid) return {};
        const bool held = mode_of(p) == TeamMode::Carry;
        switch (what) {
            case kTeamPick:
                p.place = uint8_t(place);
                return held ? put_down(p, info) : Result{Sound::Move};
            case kTeamMenu:
                if (held) return let_go(p);
                p.place = uint8_t(place);
                return options(p);
            case kTeamDrag:
                if (held) return {};
                p.place = uint8_t(place);
                return carry(p, true);
            case kTeamOver:
                if (held) p.place = uint8_t(place);
                return {};
            case kTeamDrop:
                if (!held) return {};
                p.place = uint8_t(place);
                if (const Result r = put_down(p, info); r.swapped || mode_of(p) != TeamMode::Carry) return r;
                let_go(p);
                return {Sound::No};
            default: return {};
        }
    }
    if (area >= kTeamScroll) return scroll_to(p, area - kTeamScroll);
    if (area == kTeamPrevious || area == kTeamNext) return scroll_to(p, p.scroll + (area == kTeamNext ? 1 : -1));
    if (mode_of(p) == TeamMode::Typing) {
        if (area == kTeamErase) return type(p, 0, info);
        if (area == kTeamSearchClear) return type(p, -1, info);
        if (area == kTeamSearchEnd) return end_typing(p);
        if (area == kTeamSearch) return {};
        p.mode = p.under;  // the mouse went elsewhere
    }
    if (area >= kTeamArrangeItem && area < kTeamArrangeItem + int(kTeamArranges)) {
        if (!browsing(p) && mode_of(p) != TeamMode::Arrange) return {};
        if (mode_of(p) == TeamMode::Arrange) p.line = uint8_t(area - kTeamArrangeItem);
        return choose_arrange(p, area - kTeamArrangeItem, info);
    }
    if (area >= kTeamOption && area < kTeamOption + kOptions) {
        if (mode_of(p) != TeamMode::Options) return {};
        p.option = uint8_t(area - kTeamOption);
        return confirm(p, info);
    }
    switch (area) {
        case kTeamArrangeOpen: return open_over(p, TeamMode::Arrange);
        case kTeamSearch: return open_over(p, TeamMode::Typing);
        case kTeamSearchClear: return browsing(p) ? type(p, -1, info) : Result{};
        case kTeamCarry: return mode_of(p) == TeamMode::List ? carry(p, false) : Result{};
        case kTeamLetGo: return mode_of(p) == TeamMode::Carry ? let_go(p) : Result{};
        case kTeamBack: return back(p);
        case kTeamYes: case kTeamNo:
            if (mode_of(p) != TeamMode::Confirm) return {};
            p.yes = area == kTeamYes;
            return confirm(p, info);
        case kTeamOk: return mode_of(p) == TeamMode::CannotMove || mode_of(p) == TeamMode::TooFew ? confirm(p, info) : Result{};
        default: return {};
    }
}

}  // namespace ntr::team
