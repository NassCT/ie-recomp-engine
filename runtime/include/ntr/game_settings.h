// The cartridge's own two settings ("Paramètres": what the sound goes to, what holding B does), in the pause menu
// (docs/features/PAUSE-TABS.md). They are in its save data: a save of the game keeps them, as after its own screen.
#pragma once

namespace ntr {

struct GameSettings {
    bool known = false;       // this cartridge's are, and a save or a new game is loaded
    bool headphones = false;  // else the DS's speakers
    bool b_walks = false;     // else B runs
};
GameSettings game_settings();

// A change, for the game's next frame. It goes with the frame's inputs like a click (native_page_press), so that a
// replay plays the same.
void game_settings_press(const GameSettings& wanted);

}  // namespace ntr
