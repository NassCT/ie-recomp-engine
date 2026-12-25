// Playing with the buttons (roadmap 4.8, IE1 and IE2, Japanese IE1 included): on a DS, a few screens
// and the whole of a match only answer the stylus. This module, always on, turns the DS buttons
// (so the player's keyboard and gamepad, through the Controls bindings) into the game's actions on
// those screens. The stylus (mouse, touch) keeps working at the same time: while it is down, the
// module does nothing. docs/features/BUTTON-PLAY.md.
//
// The module calls the game's own routines or gives it the buttons it reads; it never makes a touch:
//  - match, open play: the player we control runs where the stick or the D-pad points, through the
//    game's own order (the action the game gives the player drawn by the stylus, written every
//    frame, so the run follows the stick at 360 degrees); without the ball, X picks another
//    player, A sends him at the ball (the same order); A passes and B shoots through the game's
//    kick routine; Select asks for the time-out; Y held gives the D-pad to the view; L and R stay
//    the game's (held, they start its burning phase);
//  - match, choices (duel, shot, defence, techniques, after a goal, placement, time-out): a cursor
//    on the game's buttons, moved by the D-pad; A presses the one under it, B goes back, X opens
//    the techniques, Y replays a goal, all through the screen's own routine for the end of a touch;
//  - penalties, in the match and the shoot-out, shooter and keeper: the cursor on the goal's cells,
//    lit by the game itself, A takes the cell;
//  - placement: X and Y put our player nearest to the ball next to it or away from it, R held moves
//    any of them, through the routine that moves the player held by the stylus;
//  - the game's own buttons, which nothing on its screens tells: the name keyboard and the teams with A,
//    the statistics with B (A does it too), the bag with X (Select does it too);
//  - "Sortez votre stylet !": A is given to the story's script as the end of a touch.
//
// Recorded inputs (NTR_INPUT, the bot's pipe) are DS inputs, as recorded: the module leaves them
// alone unless NTR_BUTTON_PLAY=1 (the tests of this module).
#pragma once

#include <cstdint>

namespace ntr {

// Before the native mods' hooks (mods_apply): the field menu's touch handler (where the bag icon is).
void button_play_install_hooks();

// An action of the game asked for by the buttons (button_play.cpp runs it inside the play screen's
// update). A goal replay keeps them with the inputs and asks for them again.
struct ButtonAct {
    enum Kind : uint8_t { None, Run, Kick, Press, Aim, Cell, Move, Path };
    Kind kind = None;
    int32_t v[5] = {};
};
ButtonAct button_play_act();             // asked for this frame
void button_play_replay(ButtonAct act);  // once a frame of a goal replay, instead of button_play_input

// Once a frame, before the native mods' input callbacks. `buttons`: the DS buttons held; the
// stick (-1..1, y down) of the gamepad, 0 when none is pushed (the D-pad then gives the
// direction); `pen`: the player's own stylus is down. May change the buttons the game sees (never the
// stylus: nothing is played by a simulated touch); true when it did.
bool button_play_input(uint16_t& buttons, bool pen, float stick_x, float stick_y);
// Turned off while playing: nothing started with the buttons goes on.
void button_play_stop();

// What the buttons do on the screen shown now, for the on-screen hints: up to `max` pairs of a DS
// button ("A", "B", "X", "Y", "L", "R", "SELECT") and an English text (L() translates it).
struct ButtonHint {
    const char* button;
    const char* text;
};
int button_play_hints(ButtonHint* out, int max);

// The player the buttons move in a match (bottom-screen pixel of his feet), false outside play.
bool button_play_marker(int& x, int& y);
// The teammate a pass would go to now (the same), false when none is shown.
bool button_play_target(int& x, int& y);
// Which way a match is played ([game] button_style): the second one, or the first (docs/features/BUTTON-PLAY.md).
void button_play_second_way(bool on);
// The command under the cursor in a duel, a shot, a confirmation (bottom-screen pixels), false when none.
bool button_play_cursor(int& x, int& y, int& w, int& h);
// The commands to choose from in a match stopped for that (a duel, a shot, a defence, after a goal, the
// placement, a time-out), as one rectangle (x1 and y1 past the end); false in open play, whose icons stay out of the corners.
bool button_play_commands(int& x0, int& y0, int& x1, int& y1);

// The port's own display of the match (ntr/native_match.h) shows the commands of a choice all at once: their touch
// areas, in two columns, every frame it does (0: the game's own buttons). The direction and A then choose there, the
// focus is the one under the cursor, and a click takes one the same way.
void button_play_show(const int* areas, int n);
int button_play_focus();
// It also shows what comes after a command (OK, back and the power of a shot): that power, 1 to 4, 0 for a command
// that has none, every frame; -1 when it does not. Left and right then change it, A is OK, B goes back.
void button_play_confirm(int power);
void button_play_take(int area);
bool button_play_taking();  // a command is on its way: the game turns to its page, whose areas come later
int button_play_match_areas(int* out, int max);  // the ids of the touch areas laid out now
// The time-out's button of open play (0), the shot's (1), and at the placement and the time-out the one that goes on
// (2) and the menu's (3): left, top, right, bottom on the bottom screen; false: not there.
bool button_play_field_button(int which, int out[4]);
int button_play_placed();  // our player the buttons move at the placement (his slot), -1: none

// A match between two consoles (docs/online/VERSUS.md, « Nobody waits for ever »): what it waits for now.
enum class MatchWait : uint8_t {
    None,                    // nothing: the play goes on, or a scene
    Place, PlaceReady,       // the placement: this player has not pressed « Début », or has and waits
    Timeout, TimeoutReady,   // « Temps mort »
    Pause, PauseReady,       // the statistics (half time, the end)
    Menu,                    // a screen opened from the placement or the time-out
    Order,                   // the shoot-out: the order of the shooters
    Kick, KickTheirs,        // a set piece: this side's kick, or the other's
    Choice, ChoiceMade,      // a duel, a shot, a penalty, after a goal
    Text,                    // the play is stopped with nothing to choose: a line to read, or a scene
};
MatchWait button_play_wait(MatchWait before);  // `before`: the last answer
bool button_play_other_ready(MatchWait wait);  // the other player has answered it
// The answer when the time is up, asked again with the next `tries` while the wait lasts; the DS buttons
// to press for it, 0 when the game's own routine is called.
uint16_t button_play_answer(MatchWait wait, int tries);
void button_play_wait_tick();  // once a frame of such a match

// Dialogue text speed ([game] text_speed): 0 as in the game, 1 fast (three letters a frame), 2
// instant (a page at once). The game still writes every letter; a pause written in the text stays.
void text_speed_set(int speed);
int text_speed_from_text(const char* text);

}  // namespace ntr
