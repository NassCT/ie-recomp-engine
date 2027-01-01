// The field's menu and the bag that opens it (docs/features/FIELD-MENU.md): read from the game, for a drawing of ours.
//
// The game still runs its own menu: its lists, the cursor, the sounds, what the story has not given yet, the screen a
// line opens and the list it comes back to. Only its drawing is left out, the bag's with it. A click on any line, even
// of a list that is not open, is played on the game's.
#pragma once

#include <cstdint>
#include <string>
#include <vector>

#include <ntr/native_team.h>

namespace ntr {

// What a line is, whatever the game calls it: for its picture.
enum class FieldMenuItem : uint8_t {
    Players, Techniques, Inventory, Formation, Infos, System, Save,  // the main list
    Items, Equipment, Kits,                                          // of the inventory, the kits of the infos in IE1
    Match, Duel, Multiplayer,                                        // the formations; IE2 has three for the multiplayer
    Blog, Index, TechniqueIndex, Recruitment, Transfer, Records, Status, Results, Tournament,  // of the infos
    Help, Settings, Cancel,
};

struct FieldMenuLine {
    FieldMenuItem item{};
    std::string label;                 // the cartridge's word for it
    bool available = true;             // false: grey, the game refuses it
    std::vector<FieldMenuLine> lines;  // the list it opens; none: a screen of the game
};

// The team of the wireless games, "Perf. Multi.": shown in the menu while its line has the cursor.
struct FieldMenuTeam {
    bool shown = false;
    std::string name, title;
    int level = 0, wins = 0;
    TeamPlayer crest;    // its picture alone
    bool crested = false;  // it has one: the story's team may not
    bool opens = false;  // the line still opens the DS screen, which says the same
};

struct FieldMenuView {
    // The bag, while the game shows it: where its 32 x 32 picture, that a touch opens the menu on, is on the bottom screen,
    // in DS pixels of the 4:3 part.
    bool bag = false;
    float bag_x = 0, bag_y = 0;
    // The menu.
    bool open = false;
    std::vector<FieldMenuLine> lines;  // the main list, each with its own
    std::vector<int> cursor;           // the line chosen in each open list, the main one's first
    std::string points[2];             // the words for the two below: « Motivation », « Amitié »
    uint32_t motivation = 0, friendship = 0;
    std::string objective;  // of the story, as below the map
    FieldMenuTeam team;
    PageTheme theme = PageTheme::None;
    TeamPlayer walkers[4];  // the first four of the team's list, who walk with the hero: field_menu_walkers
    int fp[4][2] = {}, tp[4][2] = {};  // what each has left, and the most
    float light = 1;  // the screen's own fade, over both: 0 when the game's picture is all black or white
};

// With the native mods' hooks, before the game runs.
void field_menu_install_hooks();
// Once a frame of the game: whether the window draws ours; off, the DS's are back in the picture. `jumped`: a savestate
// was just loaded. `whole`: with this window's settings ours is the one a player sees, a replay aside: with the new
// screens on, the lines whose screen the window shows itself (Results, Settings) then open nothing in the game.
// `bag`: the bag too is ours.
void field_menu_frame(bool on, bool whole, bool jumped, bool bag = true);
bool field_menu_settings_asked();  // the line of the settings was chosen: the pause menu has them
// What the game has now; false: neither the bag nor the menu, or a layout that is not known (another game or language).
bool field_menu_view(FieldMenuView& out);
void field_menu_walkers(FieldMenuView& out);  // only for a drawing that shows them: their faces take time
// Whoever draws them, ours or the DS's: the bag that opens the menu, and the menu itself.
bool field_menu_open();
// The top screen shows what belongs to the DS's menu, and the themes never do: black, until our menu or the field is there.
bool field_menu_hides_top();
// What the cartridge calls its points: 0 the motivation, 1 the friendship.
std::string points_word(int which);
// Of its three teams to place, as its menu calls them: the challenge's, then the wireless ones.
std::string challenge_word();
std::string multiplayer_word(int which);

// A click on a line: the lines that lead to it, the main list's first. An empty path: back.
constexpr int kFieldMenuArea = 0x200000, kFieldMenuAreas = 0x1000;  // past those of the other pages, letters included (native_team.h)
int field_menu_area(const std::vector<int>& path);
void field_menu_press(int area);  // for the game's next frame
int field_menu_clicked();         // the click since the last call, -1 for none: recorded with the frame's inputs

}  // namespace ntr
