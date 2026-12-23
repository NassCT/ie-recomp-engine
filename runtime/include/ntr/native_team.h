// The team menu's "Players" screen as one page of the window (roadmap 4.9, docs/features/NATIVE-SCREENS.md): the
// players, their portraits, stats and techniques, drawn at the window's resolution (ui::team_page).
//
// The game's own screen (overlays 34 and 86) does not run: when the game asks for that scene the page opens in its
// place, follows its own rules (runtime/src/team_rules.h: moving, sorting, excluding) and, on closing, writes the
// places back with the game's own library of the roster and the team.
#pragma once

#include <cstdint>
#include <memory>
#include <string>
#include <vector>

#include <ntr/native_page.h>

namespace ntr {

// The page's areas, by the numbers of the game's own touch areas.
enum TeamArea {
    kTeamPrevious = kPagePrevious, kTeamNext = kPageNext, kTeamOptions = 0x0D,
    kTeamPage = 3,         // + page
    kTeamOption = 0x0E,    // + line of the options
    kTeamListBack = 0x14,  // "back" of the options, then of the sort menus
    kTeamSort = 0x16, kTeamYes = 0x1A, kTeamNo = 0x1B, kTeamStat = 0x1C,
    kTeamCell = 0x23,      // + cell
    kTeamBack = 0x34, kTeamOk = 0x36,
};

// What the page is doing.
enum class TeamMode { List, Options, Sort, SortStat, Confirm, Carry, CannotMove, Swapping, TooFew };

using TeamPicture = std::shared_ptr<const std::vector<uint32_t>>;  // kTeamPictureSize squared, RGBA bytes
constexpr int kTeamPictureSize = 64 * 6;

struct TeamPlayer {
    int uid = 0;  // 0: an empty place
    std::string name;
    int position = 0;  // 1 goalkeeper, 2 defender, 3 midfielder, 4 forward
    int level = 0;
    bool captain = false, walking = false;  // on the field with the hero
    bool key = false;                       // needed by the story: cannot be excluded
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
    int page = 0, pages = 7, cell = 0;
    int carried_page = -1, carried_cell = -1;
    int option = 0, sort = 0, stat = 0;
    bool yes = false, sorted = false, can_move = false, can_exclude = false;
    TeamPlayer cells[16];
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
