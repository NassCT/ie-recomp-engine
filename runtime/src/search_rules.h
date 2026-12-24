// The rules of the pages where the search for new players is set, of our own (native_search.cpp): where the cursor goes,
// what the buttons and the mouse do. No memory of the game here, so that they are tested alone
// (tools/tests/cpp/search_rules_test.cpp).
#pragma once

#include <algorithm>
#include <cstdint>
#include <type_traits>

#include <ntr/native_search.h>

#include "team_rules.h"

namespace ntr::search {

using enum ntr::team::Key;

constexpr int kHurried = 12;           // before and after a question: a second click is not for what is under it

// The cells of the conditions: four across on the left (the name and the relations, then a line for each kind), then the
// places, two across, on the right.
constexpr int kAcross = kSearchChoices, kName = 0, kRelations = 1, kKinds = kAcross, kPlaces = kAcross * (1 + kSearchKinds), kPlacesAcross = 2;
constexpr int kLines = kPlaces / kAcross;
constexpr int kTeams = 24;             // the most the list of teams has
inline int teams_across(int count) { return count > 15 ? 6 : count > 12 ? 5 : 4; }

enum class End { No, Leave, Search, Name, Relations };

// The page, kept in the game's memory while it is open: plain numbers, no pointer.
struct Page {
    uint32_t mark = 0;
    uint8_t transfer = 0, relations = 0;
    uint8_t cell = 0, count = 0;       // the cursor; how many places, or teams
    uint8_t asking = 0, yes = 0, quiet = 0, end = 0;
    uint8_t chosen[kSearchKinds] = {};
    uint8_t place = 0;                 // the club asked for, 0: none
    uint8_t refused = 0;               // the team under the cursor (SearchView::refused)
    uint8_t level = 0;
    int16_t frames = 0, leaving = 0;
    uint8_t unused[2] = {};
    uint8_t places[kSearchPlaces] = {};  // the numbers of the clubs, or of the teams
    uint8_t open[kSearchPlaces] = {};    // the teams met
    uint8_t name[28] = {};             // as the game writes it
};
static_assert(std::has_unique_object_representations_v<Page> && sizeof(Page) % 4 == 0);

struct Result {
    int sound = 0;                     // the game's number
    End end = End::No;                 // the page closes
    bool check = false;                // the team under the cursor is chosen: may it be?
};
enum : int { kSoundOk = 1, kSoundBack = 4, kSoundSearch = 6, kSoundMove = 8, kSoundNo = 9 };

inline bool any(const Page& p) { return p.name[0] || p.place || std::any_of(p.chosen, p.chosen + kSearchKinds, [](int c) { return c != 0; }); }
inline int cells(const Page& p) { return p.transfer ? p.count : kPlaces + p.count; }
inline bool is_cell(const Page& p, int cell) {
    if (cell < 0 || cell >= cells(p)) return false;
    return p.transfer || cell >= kKinds || cell == kName || (cell == kRelations && p.relations);
}

inline void keep_in_range(Page& p) {
    p.count = std::min(p.count, uint8_t(p.transfer ? kTeams : kSearchPlaces));
    if (!is_cell(p, p.cell)) p.cell = 0;
    for (uint8_t& c : p.chosen) c = std::min(c, uint8_t(kSearchChoices));
    p.quiet = std::min<uint8_t>(p.quiet, kHurried);
    p.end = std::min(p.end, uint8_t(End::Relations));
    p.name[sizeof p.name - 1] = 0;
    if (!p.transfer || !p.count) p.asking = 0;
}

// The cell on that side, the same one when there is none.
inline int beside(const Page& p, int across, int down) {
    const int from = p.cell;
    if (p.transfer) {
        const int wide = teams_across(p.count), x = from % wide + across, to = from + across + down * wide;
        if (x < 0 || x >= wide || to < 0) return from;
        if (to < p.count) return to;
        return down && from / wide < (p.count - 1) / wide ? p.count - 1 : from;  // the last line is short
    }
    const int lines = (p.count + kPlacesAcross - 1) / kPlacesAcross;
    if (from < kPlaces) {
        const int line = from / kAcross, x = from % kAcross, first_line = p.relations ? kRelations : kName;
        if (across) {
            if (across < 0) return x ? from - 1 : from;
            if (line ? x + 1 < kAcross : x < first_line) return from + 1;
            return p.count ? std::min(kPlaces + kPlacesAcross * (line * lines / kLines), kPlaces + p.count - 1) : from;  // at the same height
        }
        if (line == 0) return down > 0 ? kKinds + (from == kRelations ? kAcross / 2 : 0) : from;
        if (line == 1 && down < 0) return x >= kAcross / 2 ? first_line : kName;
        return line + down < kLines ? from + down * kAcross : from;
    }
    const int at = from - kPlaces, x = at % kPlacesAcross + across, line = at / kPlacesAcross + down;
    if (x < 0) {
        const int left = std::min(line * kLines / std::max(lines, 1), kLines - 1);
        return left ? left * kAcross + kAcross - 1 : p.relations ? kRelations : kName;
    }
    if (x >= kPlacesAcross || line < 0 || line >= lines) return from;
    const int to = line * kPlacesAcross + x;
    return to < p.count ? kPlaces + to : down ? kPlaces + p.count - 1 : from;
}

// The cell under the cursor is chosen: what was already asked for is not any more.
inline Result choose(Page& p) {
    if (p.transfer) return p.count && p.open[p.cell] ? Result{.check = true} : Result{kSoundNo};
    if (p.cell == kName) return {kSoundOk, End::Name};
    if (p.cell == kRelations) return {kSoundOk, End::Relations};
    uint8_t& of = p.cell < kPlaces ? p.chosen[p.cell / kAcross - 1] : p.place;
    const uint8_t what = p.cell < kPlaces ? uint8_t(p.cell % kAcross + 1) : p.places[p.cell - kPlaces];
    const bool same = of == what;
    of = same ? 0 : what;
    return {same ? kSoundBack : kSoundOk};
}

// The game says of the team chosen whether it can be: the question, or why not.
inline Result checked(Page& p, int refused) {
    p.refused = uint8_t(refused);
    if (refused) return {kSoundNo};
    p.asking = p.yes = 1;
    p.quiet = kHurried;
    return {kSoundOk};
}

inline Result clear(Page& p) {
    if (p.transfer || !any(p)) return {};
    std::fill(std::begin(p.chosen), std::end(p.chosen), uint8_t(0));
    std::fill(std::begin(p.name), std::end(p.name), uint8_t(0));
    p.place = 0;
    return {kSoundBack};
}

inline Result back(Page& p) {
    if (!p.asking) return {kSoundBack, End::Leave};
    p.asking = 0;
    p.quiet = kHurried;
    return {kSoundBack};
}

inline Result move(Page& p, int to) {
    if (to == p.cell || !is_cell(p, to)) return {};
    p.cell = uint8_t(to), p.refused = 0;
    return {kSoundMove};
}

inline Result press(Page& p, uint16_t pressed, uint16_t repeated) {
    const uint16_t keys = pressed | repeated;
    if (pressed & kB) return back(p);
    if (p.asking) {
        if (pressed & kA) return p.yes ? Result{kSoundSearch, End::Search} : back(p);
        const int across = keys & kRight ? 1 : keys & kLeft ? -1 : 0;
        if (!across || bool(p.yes) == (across < 0)) return {};
        p.yes = across < 0;
        return {kSoundMove};
    }
    if (pressed & kA) return choose(p);
    if (pressed & kY && !p.transfer) return {kSoundSearch, End::Search};
    if (pressed & kX) return clear(p);
    const int across = keys & kRight ? 1 : keys & kLeft ? -1 : 0, down = keys & kDown ? 1 : keys & kUp ? -1 : 0;
    return across || down ? move(p, beside(p, down ? 0 : across, down)) : Result{};
}

// The mouse on one of the page's areas (SearchArea).
inline Result click(Page& p, int area) {
    if (p.quiet) return {};
    if (area == kSearchBack) return back(p);
    if (area == kSearchYes || area == kSearchNo) {
        if (!p.asking) return {};
        p.yes = area == kSearchYes;
        return press(p, kA, 0);
    }
    if (p.asking) return {};
    if (area == kSearchOk) return p.transfer ? choose(p) : Result{kSoundSearch, End::Search};
    if (area == kSearchClear) return clear(p);
    if (area == kSearchName && !p.transfer) area = kSearchCell + kName;
    if (!is_cell(p, area - kSearchCell)) return {};
    move(p, area - kSearchCell);
    return choose(p);
}

}  // namespace ntr::search
