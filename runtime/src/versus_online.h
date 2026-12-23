// The match between two players over the server (docs/online/VERSUS.md): when the server opens a
// match session (a challenge accepted, the queue), both games go to the cartridge's match
// (versus.h) with the wireless link carried by the server's relay, then report the result.
//
// The interface (host.cpp) starts one with OnlineSessionController::challenge_player and
// respond_match_challenge, and shows how it ended (versus_online_take_end).
#pragma once

#include <cstdint>
#include <string>

#include "versus.h"

namespace ntr {

namespace online { class OnlineSessionController; }

// How the last match went, once the player is back in the world.
struct VersusEnd {
    std::string opponent_id, opponent_name;
    VersusResult result;
    bool opponent_left = false;
};
bool versus_online_take_end(VersusEnd& out);

// Once a frame, after the session's own tick.
void versus_online_frame(online::OnlineSessionController& link);

// The other player's console is silent (a lost connection, on one side or the other): the game
// must wait, or its own time-out ends the match. The caller keeps calling versus_online_frame.
bool versus_online_waits();

// The player quits the game: the match is given up now, the server hears it.
void versus_online_quit(online::OnlineSessionController& link);

}  // namespace ntr
