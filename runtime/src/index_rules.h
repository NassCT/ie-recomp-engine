// The rules of the players index (native_index.cpp): who is listed, where the cursor goes, what the buttons and the mouse
// do. No memory of the game here, so that they are tested alone (tools/tests/cpp/index_rules_test.cpp).
//
// Who can be listed, what is known of them and when "new" goes away is what the cartridge's screen does; the rest is ours.
#pragma once

#include <algorithm>
#include <cstdint>
#include <iterator>
#include <string>
#include <type_traits>
#include <vector>

#include <ntr/native_index.h>

#include "team_rules.h"

namespace ntr::index {

using enum ntr::team::Key;

constexpr int kMostPlayers = 1920, kMostHidden = 256;

// A player of the cartridge's index, in its order.
struct Entry {
    uint16_t uid = 0, unit = 0;                // unit: their line of unitbase.dat
    int16_t group[kIndexTabs] = {-1, -1, -1};  // in each tab, -1: not listed there
    int16_t hidden = -1;                       // its number among those listed only once met or won
    std::string name, whole;                   // as a search reads them: the nickname, the full name
};

struct Book {
    std::vector<Entry> players;
    int groups[kIndexTabs] = {};
    int hidden = 0;
};

// What the game has now, by player.
struct Facts {
    std::vector<uint8_t> known, fresh;  // known: 0 no, 1 met, 2 everything
    std::vector<uint8_t> open[kIndexTabs];  // the groups that can be shown
};

enum class Leave : uint8_t { No, Back };

// The page, kept in the game's memory while it is open: plain numbers, no pointer.
struct Page {
    uint32_t mark = 0;
    uint8_t mode = 0, tab = 0, only_new = 0, leave = 0;
    int16_t group = 0, line = 0, scroll = 0, group_scroll = 0;  // scroll: in rows
    int16_t frames = 0, leaving = 0;
    uint16_t search[kIndexSearchMost] = {};
    uint32_t hidden[kMostHidden / 32] = {};      // those the game lists now
    uint32_t was_new[kMostPlayers / 32] = {};    // when "new only" was chosen: nobody goes away under the cursor
};
static_assert(std::has_unique_object_representations_v<Page>);

struct Result {
    int sound = 0;  // the game's number
    Leave leave = Leave::No;
};
enum : int { kSoundOk = 1, kSoundBack = 4, kSoundMove = 8, kSoundNo = 9 };

inline IndexMode mode_of(const Page& p) { return IndexMode(p.mode); }
inline void set(Page& p, IndexMode mode) { p.mode = uint8_t(mode); }
inline bool bit(const uint32_t* bits, int i) { return bits[i / 32] >> (i % 32) & 1; }
inline bool filtered(const Page& p) { return p.only_new || p.search[0]; }

inline std::string search_text(const Page& p) {
    std::string out;
    for (const uint16_t c : p.search)
        if (c) team::put(out, c);
    return out;
}

inline bool listed(const Page& p, const Facts& f, const Entry& who, int tab) {
    const int group = who.group[tab];
    return group >= 0 && f.open[tab][size_t(group)] && (who.hidden < 0 || bit(p.hidden, who.hidden));
}

// The players shown, by their number in the book. The club is one long list, its letters are where they start in it; the
// teams and the places are shown one at a time, unless a search or "new only" looks in all of them.
inline std::vector<int16_t> list(const Page& p, const Book& book, const Facts& f) {
    std::vector<int16_t> out;
    const std::string wanted = team::plain(search_text(p));
    for (size_t i = 0; i < book.players.size(); i++) {
        const Entry& who = book.players[i];
        if (!listed(p, f, who, p.tab)) continue;
        if (!filtered(p) && p.tab != kIndexClub && who.group[p.tab] != p.group) continue;
        if (p.only_new && !(f.known[i] && bit(p.was_new, int(i)))) continue;
        if (!wanted.empty() && !(f.known[i] && (who.name.find(wanted) != std::string::npos || (f.known[i] == 2 && who.whole.find(wanted) != std::string::npos)))) continue;
        out.push_back(int16_t(i));
    }
    std::stable_sort(out.begin(), out.end(), [&](int16_t a, int16_t b) { return book.players[size_t(a)].group[p.tab] < book.players[size_t(b)].group[p.tab]; });
    return out;
}

inline void count(const Page& p, const Book& book, const Facts& f, int& seen, int& all) {
    seen = all = 0;
    for (size_t i = 0; i < book.players.size(); i++) {
        const Entry& who = book.players[i];
        if (who.group[p.tab] < 0 || (who.hidden >= 0 && !bit(p.hidden, who.hidden))) continue;
        all++, seen += f.known[i] != 0;
    }
}

inline int chosen(const Page& p, const std::vector<int16_t>& shown) {
    return p.line >= 0 && size_t(p.line) < shown.size() ? shown[size_t(p.line)] : -1;
}

// The cursor in the list and in the part of it that is seen.
inline void keep_in_range(Page& p, const Book& book, const std::vector<int16_t>& shown) {
    const int columns = index_columns(p.tab), all = int(shown.size()), rows = (all + columns - 1) / columns;
    p.line = int16_t(std::clamp<int>(p.line, 0, std::max(all - 1, 0)));
    const int row = p.line / columns;
    p.scroll = int16_t(std::clamp<int>(p.scroll, std::max(row - kIndexRows + 1, 0), row));
    p.scroll = int16_t(std::clamp<int>(p.scroll, 0, std::max(rows - kIndexRows, 0)));
    if (const int who = chosen(p, shown); who >= 0) p.group = book.players[size_t(who)].group[p.tab];
    p.group = int16_t(std::clamp<int>(p.group, 0, std::max(book.groups[p.tab] - 1, 0)));
    // One more on each side: a click on the last one seen shows the next.
    p.group_scroll = int16_t(std::clamp<int>(p.group_scroll, std::max(p.group - kIndexGroupsShown + 2, 0), std::max(p.group - 1, 0)));
    p.group_scroll = int16_t(std::clamp<int>(p.group_scroll, 0, std::max(book.groups[p.tab] - kIndexGroupsShown, 0)));
}

inline bool tab_open(const Facts& f, int tab) { return std::any_of(f.open[tab].begin(), f.open[tab].end(), [](uint8_t on) { return on != 0; }); }

// Everything read from a savestate, against what the game has now.
inline void keep_in_range(Page& p, const Book& book, const Facts& f) {
    if (p.mode > uint8_t(IndexMode::Typing)) p.mode = 0;
    if (p.tab >= kIndexTabs || !tab_open(f, p.tab)) p.tab = 0;
    p.group = int16_t(std::clamp<int>(p.group, 0, std::max(book.groups[p.tab] - 1, 0)));
    keep_in_range(p, book, list(p, book, f));
}

// To the first player of a group, its row first.
inline Result to_group(Page& p, const Book& book, const Facts& f, int group) {
    if (group < 0 || group >= book.groups[p.tab] || !f.open[p.tab][size_t(group)]) return {kSoundNo};
    p.group = int16_t(group);
    if (!filtered(p) && p.tab != kIndexClub) {
        p.line = p.scroll = 0;
        return {kSoundMove};
    }
    const std::vector<int16_t> shown = list(p, book, f);
    for (size_t i = 0; i < shown.size(); i++) {
        if (book.players[size_t(shown[i])].group[p.tab] != group) continue;
        p.line = int16_t(i), p.scroll = int16_t(p.line / index_columns(p.tab));
        return {kSoundMove};
    }
    return {kSoundNo};
}

// The page as it opens: on the first player known.
inline void to_first_known(Page& p, const Book& book, const Facts& f) {
    const std::vector<int16_t> shown = list(p, book, f);
    const auto at = std::find_if(shown.begin(), shown.end(), [&](int16_t who) { return f.known[size_t(who)] != 0; });
    if (at != shown.end()) p.line = int16_t(at - shown.begin()), p.scroll = int16_t(p.line / index_columns(p.tab));
}

// The group after (before) the one of the cursor that has someone to show.
inline Result next_group(Page& p, const Book& book, const Facts& f, int by) {
    for (int to = p.group + by; to >= 0 && to < book.groups[p.tab]; to += by) {
        if (!f.open[p.tab][size_t(to)]) continue;
        const Page before = p;
        const Result r = to_group(p, book, f, to);
        if (r.sound != kSoundNo) return r;
        p = before;
    }
    return {};
}

inline Result open_tab(Page& p, const Facts& f, int tab) {
    if (tab == p.tab) return {};
    if (tab < 0 || tab >= kIndexTabs || !tab_open(f, tab)) return {kSoundNo};
    p.tab = uint8_t(tab);
    p.line = p.scroll = 0, p.group_scroll = 0;
    p.group = int16_t(std::find_if(f.open[tab].begin(), f.open[tab].end(), [](uint8_t on) { return on != 0; }) - f.open[tab].begin());
    set(p, IndexMode::Grid);
    return {kSoundMove};
}

inline Result only_new(Page& p, const Book& book, const Facts& f) {
    p.only_new = !p.only_new;
    std::fill(std::begin(p.was_new), std::end(p.was_new), 0u);
    if (p.only_new) {
        for (size_t i = 0; i < f.fresh.size() && i < kMostPlayers; i++)
            if (f.fresh[i]) p.was_new[i / 32] |= 1u << (i % 32);
        if (list(p, book, f).empty()) {  // nobody new in this tab
            p.only_new = 0;
            return {kSoundNo};
        }
    }
    p.line = p.scroll = 0;
    set(p, IndexMode::Grid);
    return {kSoundOk};
}

inline Result type(Page& p, int letter) {  // 0: the last one goes; -1: all of them
    uint16_t* const end = std::end(p.search);
    uint16_t* const free = std::find(p.search, end, uint16_t(0));
    if (letter < 0) std::fill(p.search, end, uint16_t(0));
    else if (letter == 0 && free != p.search) free[-1] = 0;
    else if (letter >= ' ' && letter <= 0xFFFF && free != end && (letter < 0xD800 || letter > 0xDFFF)) *free = uint16_t(letter);
    else return {};
    p.line = p.scroll = 0;
    return {};
}

inline Result back(Page& p) {
    if (mode_of(p) == IndexMode::Typing) {
        set(p, IndexMode::Grid);
        return {kSoundOk};
    }
    if (filtered(p)) {  // what was looked for first
        type(p, -1);
        p.only_new = 0;
        set(p, IndexMode::Grid);
        return {kSoundBack};
    }
    return {kSoundBack, Leave::Back};
}

inline Result arrow(Page& p, const Book& book, const Facts& f, int across, int down) {
    if (mode_of(p) == IndexMode::Typing) return {};
    if (mode_of(p) == IndexMode::Groups) {
        if (down) return next_group(p, book, f, down);
        if (across < 0) return {};
        set(p, IndexMode::Grid);
        return {kSoundMove};
    }
    const int columns = index_columns(p.tab), all = int(list(p, book, f).size()), column = p.line % columns;
    if (across < 0 && !column) {
        set(p, IndexMode::Groups);
        return {kSoundMove};
    }
    if (across) {
        if (p.line + across >= all || column + across >= columns) return {};
        p.line = int16_t(p.line + across);
        return {kSoundMove};
    }
    const int to = p.line + down * columns, last = all - 1;
    if (to >= 0 && to <= last) p.line = int16_t(to);
    else if (down > 0 && p.line / columns < last / columns) p.line = int16_t(last);  // the last row is shorter
    else if (!filtered(p) && p.tab != kIndexClub) {  // the team after, or before
        const Result r = next_group(p, book, f, down);
        if (r.sound != kSoundMove) return {};
        const int there = int(list(p, book, f).size());
        p.line = int16_t(std::min(down > 0 ? column : (std::max(there - 1, 0) / columns) * columns + column, std::max(there - 1, 0)));
        return r;
    } else return {};
    return {kSoundMove};
}

inline Result press(Page& p, const Book& book, const Facts& f, uint16_t pressed, uint16_t repeated) {
    if (pressed & kB) return back(p);
    if (mode_of(p) == IndexMode::Typing) return pressed & kA ? back(p) : Result{};
    if (pressed & kA) {
        if (mode_of(p) != IndexMode::Groups) return {};
        set(p, IndexMode::Grid);
        return {kSoundOk};
    }
    if (pressed & kX) {
        set(p, IndexMode::Typing);
        return {kSoundOk};
    }
    if (pressed & kY) return only_new(p, book, f);
    if (pressed & (kL | kR)) {
        const int by = pressed & kR ? 1 : kIndexTabs - 1;
        for (int tab = (p.tab + by) % kIndexTabs; tab != p.tab; tab = (tab + by) % kIndexTabs)
            if (tab_open(f, tab)) return open_tab(p, f, tab);
        return {kSoundNo};
    }
    const uint16_t keys = pressed | repeated;
    if (keys & (kUp | kDown)) return arrow(p, book, f, 0, keys & kDown ? 1 : -1);
    if (keys & (kLeft | kRight)) return arrow(p, book, f, keys & kRight ? 1 : -1, 0);
    return {};
}

// The mouse on one of the page's areas (IndexArea), and the letters typed in the search.
inline Result click(Page& p, const Book& book, const Facts& f, int area) {
    const bool typing = mode_of(p) == IndexMode::Typing;
    if (area >= kTeamType) return typing ? type(p, area - kTeamType) : Result{};
    if (area >= kIndexCell && area < kIndexCell + kIndexShown) {
        const int to = p.scroll * index_columns(p.tab) + area - kIndexCell;
        if (to >= int(list(p, book, f).size())) return {};
        p.line = int16_t(to);
        set(p, IndexMode::Grid);
        return {kSoundMove};
    }
    if (area >= kIndexGroup && area < kIndexCell) {
        if (typing) set(p, IndexMode::Grid);
        const Page before = p;
        const Result r = to_group(p, book, f, area - kIndexGroup);
        if (r.sound == kSoundNo) p = before;
        return r;
    }
    if (area >= kIndexTab && area < kIndexTab + kIndexTabs) return open_tab(p, f, area - kIndexTab);
    switch (area) {
        case kIndexBack: return back(p);
        case kIndexNew: return only_new(p, book, f);
        case kTeamSearch:
            if (typing) return {};
            set(p, IndexMode::Typing);
            return {kSoundOk};
        case kTeamSearchClear: return type(p, -1);
        case kTeamErase: return typing ? type(p, 0) : Result{};
        case kTeamSearchEnd: return typing ? back(p) : Result{};
        case kPagePrevious: case kPageNext: {  // the wheel
            if (typing) set(p, IndexMode::Grid);
            if (mode_of(p) == IndexMode::Groups) set(p, IndexMode::Grid);
            return arrow(p, book, f, 0, area == kPageNext ? 1 : -1);
        }
        default: return {};
    }
}

}  // namespace ntr::index
