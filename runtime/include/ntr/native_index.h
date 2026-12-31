// The game's players index ("Infos" of the field's menu) as one page of the window (native_page.h): the players of the
// club by letter, the rival teams, and on IE2 the places where players are found. What the page shows and the areas the
// mouse can click; the rules are index_rules.h, the game's side native_index.cpp, the drawing runtime/ui/index_page.h.
#pragma once

#include <string>
#include <vector>

#include <ntr/native_page.h>
#include <ntr/native_team.h>

namespace ntr {

enum IndexTab { kIndexClub, kIndexRivals, kIndexPlaces };  // the last one on IE2 only
constexpr int kIndexTabs = 3;
enum class IndexMode { Grid, Groups, Typing };  // the cursor in the grid or in the column of letters and teams; the search

constexpr int kIndexRows = 4, kIndexMostColumns = 11, kIndexShown = kIndexRows * kIndexMostColumns;
constexpr int index_columns(int tab) { return tab == kIndexClub ? kIndexMostColumns : 8; }  // names take more room than letters
constexpr int kIndexGroupsShown = 13, kIndexSearchMost = 12;

enum IndexArea : int {
    kIndexBack = 1, kIndexNew,
    kIndexTab = 0x10,     // + the tab
    kIndexGroup = 0x100,  // + the group
    kIndexCell = 0x200,   // + the place in the grid shown
};  // the search: kTeamSearch and the areas after it, as in "Players"

struct IndexCell {
    enum class Known { No, Met, Whole } known = Known::No;  // met: their name and face; whole: everything
    bool fresh = false;  // the game's "new"
    TeamPlayer who;
};

struct IndexGroup {
    std::string name;
    bool on = true;  // something of it can be shown
    bool fresh = false;
};

struct IndexView {
    bool ready = false;
    float dark = 0;
    PageTheme theme = PageTheme::None;
    IndexMode mode = IndexMode::Grid;
    bool tabs[kIndexTabs] = {};
    int tab = 0;
    bool only_new = false;
    std::string search;
    int seen = 0, all = 0;  // players of the tab
    std::vector<IndexGroup> groups;
    int group = 0, group_scroll = 0;
    int count = 0, line = 0, scroll = 0;  // in the list; its first row shown
    IndexCell shown[kIndexShown];
    IndexCell chosen;
    std::string full_name, school, about;  // empty: not known yet
    int year = 0;  // 1 to 3, 0: not at school
};

bool native_index_view(IndexView& out);

}  // namespace ntr
