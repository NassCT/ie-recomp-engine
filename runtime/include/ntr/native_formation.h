// The menu's "Formation" screen as one page of the window (roadmap 4.9, docs/features/NATIVE-SCREENS.md): the team in
// its places on the pitch and on the bench, and the formations the club owns, each with its own small pitch.
//
// The game's own screen (overlay 42 of IE1, 47 of IE2) does not run. What a swap or a formation does is the game's
// (runtime/src/native_formation.cpp).
#pragma once

#include <cstdint>
#include <string>

#include <ntr/native_page.h>
#include <ntr/native_team.h>
#include <ntr/team_pitch.h>

namespace ntr {

constexpr int kFormPlaces = 16, kFormEleven = 11;     // the goalkeeper's first, then the bench
constexpr int kFormColumns = 5, kFormRows = 2, kFormShown = kFormColumns * kFormRows;  // the formations, shown at once
constexpr int kFormOptions = 6;                       // formations, key player, equipment, techniques, items, players (IE2)

// The page's areas.
enum FormationArea {
    kFormPrevious = kPagePrevious, kFormNext = kPageNext,
    kFormBack = 0x34, kFormLetGo = 0x35, kFormOk = 0x36, kFormOptionsOpen = 0x37, kFormShapes = 0x38,
    kFormChange = 0x39,   // the chosen player's other form
    kFormOption = 0x40,   // + line of the menu
    kFormPick = 0x100,    // + place
    kFormDrag = 0x120,    // + place: the mouse takes the player who is there
    kFormOver = 0x140,    // + place: over this one
    kFormDrop = 0x160,    // + place
    kFormMenu = 0x180,    // + place: the menu of who is there
    kFormSet = 0x200,     // + line of the formations
    kFormLook = 0x300,    // + line: the mouse is over it, the pitch shows it
};

enum class FormMode { Team, Carry, Shapes, Options };

// A place on a formation's small pitch, from our goal (x 0) to the attack (x 1), and across (y 0 to 1).
struct FormSpot {
    float x = 0, y = 0;
};

struct FormShape {
    int item = 0;  // 0: no line
    std::string name;
    FormSpot at[kFormEleven];
};

struct FormationView {
    bool ready = false;
    std::string team;                    // the challenge's or a wireless one, as the menu calls it; empty: the match's
    int pitch = kFormEleven;             // places on the pitch: four in a challenge, without a bench
    bool nobody = false;                 // this team is still to be made
    float dark = 0;
    PageTheme theme = PageTheme::None;   // the look, as TeamView's
    FormMode mode = FormMode::Team;
    TeamPlayer players[kFormPlaces];     // uid 0: nobody
    int fp[kFormPlaces] = {}, fp_max[kFormPlaces] = {};
    bool refuses[kFormPlaces] = {};      // the carried player cannot go there
    bool locked[kFormPlaces] = {};       // the story keeps this one where they are
    int key = -1;                        // the place of the key player
    int place = 0, carried = -1;
    bool dragged = false;
    team::Formation now, next;           // the team's, and the one looked at
    bool changes = false;                // the two differ
    int strength[3] = {}, strength_after[3] = {};  // of the defense, the midfield, the attack: our own reckoning
    std::string name, about;             // of the formation shown
    FormShape shown[kFormShown];
    int count = 0, scroll = 0, line = 0, current = -1;  // lines: the one looked at, the team's
    int option = 0, options = kFormOptions;
    bool can_screens = true;             // the inventory's screens open from here: not for a wireless team
    bool bag_open = true;                // Items too: not during a match
    bool can_players = false;            // the "Players" screen opens from here
    bool other_form = false;             // the chosen player has one
    float moved = 0;                     // two have just changed places, 1 to 0
    int swapped[2] = {-1, -1};
    bool refused = false;                // the game does not let this team leave the page
};

// The page to draw now; false: it is not open.
bool native_formation_view(FormationView& out);

}  // namespace ntr
