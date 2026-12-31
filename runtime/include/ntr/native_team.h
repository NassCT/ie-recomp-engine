// The team menu's "Players" screen as one page of the window (roadmap 4.9, docs/features/NATIVE-SCREENS.md): the
// players, their portraits, stats and techniques, drawn at the window's resolution (ui::team_page).
//
// The game's own screen (overlays 34 and 86, 29 and 79 on IE1) does not run: when the game asks for that scene the page opens in its
// place. It is a page of our own, made for a window and a mouse: the team's sixteen in the game's
// order, the first four apart, who walk with the hero and play the challenges; beside them the reserve, sorted, filtered
// and searched as the player likes; and a player changes place by being dragged there. The pitch is the "Formation"
// page's. What may be done to the team is the game's, that of its "Players" screen (runtime/src/team_rules.h), and
// closing the page writes the places back with the game's own library.
#pragma once

#include <cstdint>
#include <memory>
#include <string>
#include <vector>

#include <ntr/native_page.h>

namespace ntr {

constexpr int kTeamPlaces = 128, kTeamPlayers = 16;     // places: the team's, then the reserve's
constexpr int kTeamEleven = 11, kTeamBench = kTeamPlayers - kTeamEleven;
constexpr int kTeamAcross = 4;                          // the team's list: so many a row
constexpr int kTeamColumns = 2, kTeamRows = 9;          // the reserve's grid, and its rows shown at once
constexpr int kTeamShown = kTeamColumns * kTeamRows;
// How a look lays the two lists out: the team `across` a row, or read downwards in columns; the reserve's columns, and
// its rows shown at once.
struct TeamLayout {
    int across = kTeamAcross;
    bool down = false;
    int columns = kTeamColumns, rows = kTeamRows;
};
constexpr TeamLayout kTeamLayouts[5] = {{}, {2, true, 1, 8}, {4, false, 1, 4}, {4, false, 1, 4}, {4, false, 1, 4}};  // by PageTheme
constexpr int kTeamSearchMost = 12;                     // letters

// How the reserve is sorted: its usual order, then the lines of the panel. The stats follow kTeamByStat in the sheet's
// order.
enum TeamSort : uint8_t { kTeamUsual, kTeamByName, kTeamByLevel, kTeamByPosition, kTeamByElement, kTeamByFp, kTeamByTp, kTeamByStat, kTeamSorts = kTeamByStat + 7 };

// The panel that sorts and filters: the sorts, the four positions, the four elements, then everything shown again.
enum TeamArrange { kTeamArrangePosition = kTeamSorts, kTeamArrangeElement = kTeamArrangePosition + 4, kTeamArrangeAll = kTeamArrangeElement + 4, kTeamArranges };

// The panel of line-ups: the best team by our reckoning, the ones the player keeps, the team as it was before.
enum TeamLineups { kTeamBalanced, kTeamAttacking, kTeamDefending, kTeamKept, kTeamUndo = kTeamKept + 3, kTeamLineups };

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
    kTeamLineupsOpen = 0x7A,
    kTeamCopy = 0x7B,           // the multiplayer team becomes the story's
    kTeamLineup = 0x80,         // + line of the panel of line-ups (TeamLineups): done
    kTeamLineupSave = 0x90,     // + 0 to 2: the team is kept there
    kTeamLineupOver = 0xA0,     // + line: the mouse is on it, the list shows it
    kTeamScroll = 0x100,        // + the first row shown
    kTeamPick = 0x1000,         // + place: chosen, or where the carried player goes
    kTeamMenu = 0x1100,         // + place: its menu
    kTeamDrag = 0x1200,         // + place: the mouse takes it, goes over another one, lets it go there
    kTeamOver = 0x1300,
    kTeamDrop = 0x1400,
    kTeamType = 0x10000,        // + a letter typed in the search (Unicode)
};

// What the page is doing.
enum class TeamMode { List, Options, Arrange, Typing, Confirm, Carry, CannotMove, TooFew, Lineups };

// Which of the game's screens it is: "Players", or one of the two where the story lets the player choose the team.
enum class TeamKind : uint8_t { Players, Solo, Multi };

// The lines of the player's menu.
enum TeamOptions { kTeamEquipment, kTeamTechniques, kTeamItems, kTeamExclude, kTeamOptions };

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
    bool bench = false;                     // of the team, but does not start the match
    bool arriving = false;                  // a line-up is tried on: comes from the reserve, or was not at this spot
    int gain = 0;                           // while another one is carried: what the team wins or loses there
    bool rated = false;                     // `gain` is known
    int value = 0;                          // what the reserve is sorted by, when it is a number
    uint32_t picture_id = 0;                // changes with the picture
    TeamPicture picture;
};

struct TeamTechnique {
    std::string name;
    int kind = 0;  // 1 dribble, 2 block, 3 shot, 4 save, 5 skill
    int element = 0;
    int cost = 0, level = 0;  // level 0: one that does not grow
    char sign = '\0';        // cartridge marker L (long), C (chain), B (block)
};

struct TeamView {
    bool ready = false;  // false: the screen is opening, only the ground is drawn
    float dark = 0;      // opening or closing, 1: black
    TeamMode mode = TeamMode::List;
    TeamKind kind = TeamKind::Players;
    PageTheme theme = PageTheme::None;
    int place = 0, carried = -1;  // -1: nobody is carried
    bool dragged = false;         // by the mouse
    bool team_only = false;       // the reserve stays where it is: IE1's "Players"
    int option = 0, line = 0;     // of the player's menu, of the panel
    int sort = 0, position = 0, element_shown = 0;  // the filters: 0 all
    bool reversed = false, yes = false, can_move = false, can_exclude = false, can_screens = true;
    std::string search;
    int swapped[2] = {-1, -1};  // two places that have just changed players
    float fresh = 0;            // how lately, 1 to 0
    TeamPlayer team[kTeamPlayers];
    std::string team_name;
    int strength[3] = {}, strength_after[3] = {};  // of the defense, the midfield, the attack: our own reckoning
    struct Lineup {
        bool on = false;  // can be used
        std::string formation;  // it was kept with
    } lineups[kTeamLineups];
    int missing = 0;  // of the line-up tried on: who is no longer there, or cannot move
    TeamLayout layout;
    int reserve = 0, found = 0, scroll = 0, rows = 0;  // players of the reserve, those the filters keep, in rows
    TeamPlayer shown[kTeamShown];                      // from the row `scroll`
    int shown_place[kTeamShown] = {};
    TeamPlayer chosen;
    bool compared = false;  // with the carried player: `other` holds their stats
    int other[7] = {};
    std::string carried_name;
    TeamPlayer carried_player;
    int other_fp = 0, other_tp = 0;
    std::vector<TeamTechnique> other_techniques;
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
