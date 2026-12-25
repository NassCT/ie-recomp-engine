// A match between two players inside the running online game (docs/online/VERSUS.md).
//
// The match is the cartridge's own wireless match. versus.cpp takes the player from the free
// overworld to the game's wireless lobby with their own team, and back to the exact same moment:
//  - the world is kept in memory (a moment of savestate.cpp) after a save;
//  - the machine goes back to the game as it was once started (fresh_state), the save's state goes
//    in as for the online start, and the multiplayer mode is opened instead of the story mode;
//  - when the match or the lobby ends, the kept world is put back. The save made by the match, its
//    team lists, its records: nothing of it is left.
// The other console is reached through the wireless link (wm_link.h), opened by the caller.
#pragma once

#include <cstdint>
#include <functional>
#include <string>

#include <ntr/online_bridge.h>

namespace ntr {

struct Cpu;

enum class VersusRole : uint8_t { Host, Join };  // who creates the wireless room

struct VersusResult {
    bool played = false;   // the match reached its end: the goals are final
    bool gave_up = false;  // it did not, and by this side's choice (or it never began)
    int mine = 0, theirs = 0;
    bool shootout = false;  // equal goals, then these
    int my_kicks = 0, their_kicks = 0;
};

// This cartridge and the other player's can meet: the same game, in any of the mapped languages.
bool versus_supported(online::Cartridge other);
// Eleven players in the story team, the least a match takes (the first chapters have fewer).
bool versus_team_complete();
// Asks for the match at the next calm moment of the overworld. False when one is already on or
// when this cartridge has no lobby mapped.
bool versus_request(VersusRole role);
// The world comes back now, before the end of the match; not when it has just ended (the player is
// on its last screens). `by_choice`: this side gives it up.
void versus_leave(const char* why, bool by_choice = true);
// From versus_request until the world is back. While away(), the overworld is not there.
bool versus_on();
// The match waits for the end of a dialogue or a menu.
bool versus_waits_for_player();
bool versus_away();
// From the world to the pitch: behind the loading card.
bool versus_opens();
bool versus_in_lobby();  // the consoles look for each other
bool versus_in_match();
bool versus_finished();  // the final whistle has gone
VersusResult versus_score(bool gave_up);  // as it stands
// The match waits for a player's answer (docs/online/VERSUS.md): the seconds left before it is given for them.
struct VersusClock {
    bool mine = false;  // for this side's answer, else the other's
    int seconds = 0;
};
bool versus_clock(VersusClock& out);  // false: nothing to show
uint16_t versus_keys();               // the DS buttons to press for this side, its time is up
// The end of the last versus, once.
bool versus_take_result(VersusResult& out);

// Once a frame, on the game's thread; `save` asks for a save.
struct VersusWorld {
    bool calm = false;        // the free overworld, nothing under way
    bool saved_game = false;  // the game goes on (a dialogue, a menu...), and its last save can be played
    uint32_t saves = 0;       // made in this session
};
void versus_frame(const VersusWorld& world, const std::function<void()>& save);

// --- for online_start.cpp ---
void versus_install_hooks();
bool versus_opening();         // the started game is back for the lobby, not for the world
void versus_open_lobby(Cpu& c);  // the save's state is in place: the player's team, then the mode
// The game asks for another mode or resets the console: true when the versus takes it (it is over).
bool versus_takes_exit(uint32_t asked_mode);

// Host side (host.cpp): the loading card of the way there is over.
void host_versus_arrived();
// The world is back at its moment (or not: it must be opened from the last save).
void host_versus_world_back(bool ok);

}  // namespace ntr
