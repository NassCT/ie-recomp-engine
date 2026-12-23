// The online state protocol in the running game (online_session.cpp): what the host and the online
// start share. Nothing here does anything while the server does not announce `state`.
#pragma once

#include <cstdint>
#include <functional>
#include <string>

#include <ntr/online_state.h>

namespace ntr::online {
class OnlineSessionController;
}

namespace ntr {

// What the host knows of this frame.
struct OnlineSessionFrame {
    bool world = false;     // the player plays (no loading card)
    bool calm = false;      // the free overworld
    bool in_match = false;  // a match against the game
    bool versus = false;    // a match between players
};

void online_session_begin();  // once, before the game starts
void online_session_frame(online::OnlineSessionController& link, const OnlineSessionFrame& frame);

// The server holds the game: the game's saves stay in memory, the launcher is not told.
bool online_session_on();
bool online_session_playing();  // ... and the game in memory is the session's
bool online_session_server_empty();  // the server holds nothing of this character yet
bool online_session_settled();  // everything is at the server
bool online_session_wants_full();
void online_session_ask_full();
void online_session_full_started();        // the game's save routine has just taken its picture
void online_session_full_done(bool quit);  // it is whole: card_save_data()
void online_session_full_dropped();
void online_session_moment();  // the exact moment, now (quit, connection lost)
bool online_session_moment_done();
online::StateLink::Notice online_session_notice();

// « Your session is still open »: the answer is awaited.
bool online_session_asks();
void online_session_answer(bool yes);

// The online start, on the game's thread: what the world is opened from. `wait` lets a frame go.
// It does not come back when the player's exact moment is loaded.
enum class OnlineSessionStart : uint8_t { Local, New, Loaded };
OnlineSessionStart online_session_start(const std::function<void()>& wait);
void online_session_started(OnlineSessionStart how);  // the game's variables are in place

}  // namespace ntr
