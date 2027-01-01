// What is asked of the search for new players, as two pages of the window (roadmap 4.9, docs/features/NATIVE-SCREENS.md):
// the conditions of the recruiting, a name included, all on one page; the team to look into for the transfers. Who is
// found comes next (native_scout.h).
//
// The game's own screens (overlays 36 and 20 of IE1, 41 and 20 of IE2) do not run. Which clubs and teams can be asked
// for, and the search itself, are the game's (runtime/src/native_search.cpp).
#pragma once

#include <string>
#include <vector>

#include <ntr/native_team.h>

namespace ntr {

// The page's areas.
enum SearchArea {
    kSearchYes = 0x1A, kSearchNo = 0x1B,
    kSearchBack = 0x34, kSearchOk = 0x36,
    kSearchName = 0x38,
    kSearchClear = 0x39,
    kSearchCell = 0x100,         // + a cell of the conditions (search_rules.h), or a team's place in the list
};

// The kinds of conditions that have four choices each, in the page's order.
enum class SearchKind { Position, Element, Quality };
constexpr int kSearchKinds = 3, kSearchChoices = 4, kSearchPlaces = 32;

struct SearchTeam {
    bool open = false;                 // met: who was in it may be looked for
    std::string name;
    TeamPlayer crest;                  // its picture alone
};

struct SearchView {
    bool ready = false;
    float dark = 0;
    PageTheme theme = PageTheme::None;  // the look, as TeamView's
    bool ending = false;               // something is chosen: who looks for them has a last word, over the page
    bool transfer = false;             // else the recruiting
    int cell = 0;                      // where the cursor is
    int level = 0;                     // our team's: the game finds nobody above it
    // The recruiting.
    std::string name;                  // empty: anybody's
    bool relations = false;            // IE1: another way to look for them
    int chosen[kSearchKinds] = {};     // from 1, 0: whatever it is
    bool by_club = false;              // the places are clubs of our school, else towns
    std::vector<std::string> places;
    int place = -1;                    // the one asked for
    bool any = false;                  // something is asked
    // The transfers.
    std::vector<SearchTeam> teams;
    int across = 1;                    // how many of them on a line, for the arrows
    bool asking = false, yes = false;
    int refused = 0;                   // the team chosen: 1 enough of them are with us, 2 nobody is left
};

// The page to draw now; false: it is not open.
bool native_search_view(SearchView& out);

}  // namespace ntr
