// Playing with the buttons (roadmap 4.8, IE1 and IE2, European cartridges): on a DS, a few screens
// and the whole of a match only answer the stylus. This module, always on, turns the DS buttons
// (so the player's keyboard and gamepad, through the Controls bindings) into the game's actions on
// those screens. The stylus (mouse, touch) keeps working at the same time: while it is down, the
// module does nothing. docs/features/BUTTON-PLAY.md.
//
// Where the game's own action is understood, the module calls it; elsewhere it gives the game the
// touch a player would make (listed in the doc):
//  - match, open play: the player we control runs where the stick or the D-pad points, through the
//    game's own order (the action the game gives the player drawn by the stylus, written every
//    frame, so the run follows the stick at 360 degrees); without the ball, X picks another
//    player, A sends him at the ball (the same order);
//  - match, touches: A passes (a touch on the teammate in that direction), B shoots (a touch on
//    the goal), L / X / R pick a duel's or a shot choice's command, A goes on after a line of text
//    over the field, after a goal ("Retour au match", Y: "Revoir"), on the teams ("Suite"), the
//    placement ("Début", "Continuer"; X and Y move our player nearest to the ball) and the
//    statistics; outside a match: the name keyboard (A types the key under the cursor), Select
//    opens the bag on the field, A on "Sortez votre stylet !".
//
// Recorded inputs (NTR_INPUT, the bot's pipe) are DS inputs, as recorded: the module leaves them
// alone unless NTR_BUTTON_PLAY=1 (the tests of this module).
#pragma once

#include <cstdint>

namespace ntr {

// Before the native mods' hooks (mods_apply): the field menu's touch handler (where the bag icon is).
void button_play_install_hooks();

// Once a frame, before the native mods' input callbacks. `buttons`: the DS buttons held; the
// stick (-1..1, y down) of the gamepad, 0 when none is pushed (the D-pad then gives the
// direction); `pen`: the player's own stylus is down. May change the buttons the game sees and
// put the stylus down; true when it changed something.
bool button_play_input(uint16_t& buttons, bool& touching, int& x, int& y, float stick_x, float stick_y);

// What the buttons do on the screen shown now, for the on-screen hints: up to `max` pairs of a DS
// button ("A", "B", "X", "Y", "L", "R", "SELECT") and an English text (L() translates it).
struct ButtonHint {
    const char* button;
    const char* text;
};
int button_play_hints(ButtonHint* out, int max);

// The player the buttons move in a match (bottom-screen pixel of his feet), false outside play.
bool button_play_marker(int& x, int& y);

// Dialogue text speed ([game] text_speed): 0 as in the game, 1 fast (three letters a frame), 2
// instant (a page at once). The game still writes every letter; a pause written in the text stays.
void text_speed_set(int speed);
int text_speed_from_text(const char* text);

}  // namespace ntr
