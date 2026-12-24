// The team menu's "Players" screen as one page of the window (roadmap 4.9, docs/features/NATIVE-SCREENS.md): the
// players, their portraits, stats and techniques, drawn at the window's resolution (ui::team_page).
//
// The game's own screen (overlays 34 and 86) does not run: when the game asks for that scene the page opens in its
// place. It is a page of our own, made for a window and a mouse: the team above, the reserve under it, sorted, filtered
// and searched as the player likes, and a player changes place by being dragged there. What may be done to the team is
// the game's (runtime/src/team_rules.h), and closing the page writes the places back with the game's own library.
#pragma once

#include <cstdint>
#include <memory>
#include <string>
#include <vector>

#include <ntr/native_page.h>

namespace ntr {

constexpr int kTeamPlaces = 128, kTeamPlayers = 16;     // places: the team's, then the reserve's
constexpr int kTeamColumns = 8, kTeamRows = 3;          // the grid, and the rows of the reserve shown at once
constexpr int kTeamShown = kTeamColumns * kTeamRows;
constexpr int kTeamSearchMost = 12;                     // letters

// How the reserve is sorted: its usual order, then the lines of the panel. The stats follow kTeamByStat in the sheet's
// order.
enum TeamSort : uint8_t { kTeamUsual, kTeamByName, kTeamByLevel, kTeamByPosition, kTeamByElement, kTeamByFp, kTeamByTp, kTeamByStat, kTeamSorts = kTeamByStat + 7 };

// The panel that sorts and filters: the sorts, the four positions, the four elements, then everything shown again.
enum TeamArrange { kTeamArrangePosition = kTeamSorts, kTeamArrangeElement = kTeamArrangePosition + 4, kTeamArrangeAll = kTeamArrangeElement + 4, kTeamArranges };

// The page's areas.
enum TeamArea {
    kTeamPrevious = kPagePrevious, kTeamNext = kPageNext,  // the wheel: a row of the reserve
    kTeamYes = 0x1A, kTeamNo = 0x1B,
    kTeamBack = 0x34, kTeamOk = 0x36,
    kTeamOption = 0x40,         // + line of the player's menu
    kTeamArrangeOpen = 0x4F,
    kTeamArrangeItem = 0x50,    // + TeamSort or TeamArrange
    kTeamSearch = 0x70, kTeamSearchEnd, kTeamSearchClear, kTeamErase,
    kTeamCarry = 0x78, kTeamLetGo,
    kTeamScroll = 0x100,        // + the first row shown
    kTeamPick = 0x1000,         // + place: chosen, or where the carried player goes
    kTeamMenu = 0x1100,         // + place: its menu
    kTeamDrag = 0x1200,         // + place: the mouse takes it, goes over another one, lets it go there
    kTeamOver = 0x1300,
    kTeamDrop = 0x1400,
    kTeamType = 0x10000,        // + a letter typed in the search (Unicode)
};

// What the page is doing.
enum class TeamMode { List, Options, Arrange, Typing, Confirm, Carry, CannotMove, TooFew };

using TeamPicture = std::shared_ptr<const std::vector<uint32_t>>;  // kTeamPictureSize squared, RGBA bytes
constexpr int kTeamPictureSize = 64 * 6;

struct TeamPlayer {
    int uid = 0;  // 0: an empty place
    std::string name;
    int position = 0;  // 1 goalkeeper, 2 defender, 3 midfielder, 4 forward
    int level = 0;
    bool captain = false, walking = false;  // on the field with the hero
    bool key = false;                       // needed by the story: cannot be excluded
    bool locked = false;                    // cannot be moved for now
    bool refuses = false;                   // while another one is carried: cannot go here
    int element = 0;                        // 1 wind, 2 wood, 3 fire, 4 earth
    int value = 0;                          // what the reserve is sorted by, when it is a number
    uint32_t picture_id = 0;                // changes with the picture
    TeamPicture picture;
};

struct TeamTechnique {
    std::string name;
    int kind = 0;  // 1 dribble, 2 block, 3 shot, 4 save, 5 skill
    int cost = 0, level = 0;  // level 0: one that does not grow
    bool blocks = false;      // the game's "B": it can stop a shot on its way
};

struct TeamView {
    bool ready = false;  // false: the screen is opening, only the ground is drawn
    float dark = 0;      // opening or closing, 1: black
    TeamMode mode = TeamMode::List;
    int place = 0, carried = -1;  // -1: nobody is carried
    bool dragged = false;         // by the mouse
    int option = 0, line = 0;     // of the player's menu, of the panel
    int sort = 0, position = 0, element_shown = 0;  // the filters: 0 all
    bool reversed = false, yes = false, can_move = false, can_exclude = false;
    std::string search;
    int swapped[2] = {-1, -1};  // two places that have just changed players
    float fresh = 0;            // how lately, 1 to 0
    TeamPlayer team[kTeamPlayers];
    int reserve = 0, found = 0, scroll = 0, rows = 0;  // players of the reserve, those the filters keep, in rows
    TeamPlayer shown[kTeamShown];                      // from the row `scroll`
    int shown_place[kTeamShown] = {};
    TeamPlayer chosen;
    bool compared = false;  // with the carried player: `other` holds their stats
    int other[7] = {};
    std::string carried_name;
    // The chosen player.
    std::string full_name, profile, boots, accessories[2];
    int element = 0;  // 1 wind, 2 wood, 3 fire, 4 earth
    bool girl = false;
    int number = 0, fp = 0, fp_max = 0, tp = 0, tp_max = 0, stats[7] = {};
    uint32_t experience = 0;
    std::vector<TeamTechnique> techniques;
    int unknown = 0;  // techniques still to learn
};

// The page to draw now; false: it is not open. native_page.h turns it on and gives it the clicks.
bool native_team_view(TeamView& out);

}  // namespace ntr
