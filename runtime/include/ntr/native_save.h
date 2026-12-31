// "Sauvegarde" of the field's menu as one page of the window (native_page.h): the game being played beside the one in the
// save, and one button that writes the first over the second. The game's side is native_save.cpp, its rules
// runtime/src/save_rules.h, the drawing runtime/ui/save_page.h.
#pragma once

#include <ntr/native_page.h>
#include <ntr/native_team.h>

namespace ntr {

constexpr int kSaveFaces = 4;

enum SaveArea : int { kSaveBack = 1, kSaveDo };

enum class SaveStep : int16_t {
    Ready,
    Asking,   // what is in the save is further than this game, or another player's: a second yes
    Writing,
    Saved,
    Failed,
};

struct SaveCard {
    std::string player, team;
    int chapter = 0, hours = 0, minutes = 0, level = 0, members = 0;
    TeamPlayer faces[kSaveFaces];
};

struct SaveView {
    bool ready = false;
    float dark = 0;
    PageTheme theme = PageTheme::None;  // the look, as TeamView's
    SaveStep step = SaveStep::Ready;
    bool any = false;      // there is a save
    bool damaged = false;  // there is one, that the game cannot read
    bool other = false;    // it is of another player's game
    int since = -1;        // minutes played since it, less than 0: it is further
    SaveCard now, last;
};

bool native_save_view(SaveView& out);

}  // namespace ntr
