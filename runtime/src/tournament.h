// The offline tournament, engine side (docs/features/TOURNAMENT.md). Behind a test switch: NTR_TOURNAMENT=1.
//
// Three matches of the cartridge in a row, with the player's team, without their save knowing: before each match the
// exact moment of the world is kept in memory, and put back after it. Meanwhile the save file is not written.
#pragma once

#include <cstdint>

#include <ntr/guest.h>

namespace ntr {

enum class TournamentNews : uint8_t { None, Round, Won, Champion, Lost, Stopped, NotStarted };

struct TournamentScore {
    int round = 0;  // 1 to 3
    int mine = 0, theirs = 0;
    bool shootout = false;
    int my_kicks = 0, their_kicks = 0;
};

struct TournamentWorld {
    bool calm = false;       // the player walks about, nothing is open
    bool in_match = false;   // the game's mode is the match, no other one is asked for
    bool asked = false;      // the player's combination has just been held
};

void tournament_install();
bool tournament_ready();        // the switch is on and this cartridge is known
bool tournament_on();           // between the first match and the news of the last one
bool tournament_away();         // the world is kept: no quick save, and nothing goes to the save file
bool tournament_moving();       // on the way to a match or back: no rewind
bool tournament_takes_reset();  // the game resets the console in a match: the kept world comes instead

void tournament_frame(const TournamentWorld& world);  // once a frame
void tournament_guest_frame(Cpu& c);                  // between two frames of the game's main loop
TournamentNews tournament_take_news(TournamentScore& score);

}  // namespace ntr
