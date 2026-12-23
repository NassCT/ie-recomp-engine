// For online_session_test.cpp and versus_online_test.cpp: the online session's controller without a socket. The rest of the header is the real one.
#pragma once

#define OnlineSessionController RealOnlineSessionController
#include_next <ntr/ie1_online_hooks.h>
#undef OnlineSessionController

namespace ntr::online {

struct FakeMatch {
    RealtimeMatchState now;
    bool has_active_match() const { return now.active; }
    bool is_participant() const { return now.is_participant(); }
    const RealtimeMatchState& state() const { return now; }
};

class OnlineSessionController {
public:
    FakeMatch match;
    bool over = false;
    std::vector<std::vector<uint8_t>> relays;  // from the other player
    int results = 0;

    const FakeMatch& match_client() const { return match; }
    bool connection_over() const { return over; }
    bool is_welcomed() const { return now == OnlineState::Connected; }
    bool dev_tools() const { return false; }
    std::vector<std::vector<uint8_t>> take_relays() { return std::exchange(relays, {}); }
    bool send_relay(const std::vector<uint8_t>&) { return true; }
    bool leave_room() { return true; }
    bool submit_match_result(uint8_t, uint8_t, bool, std::optional<std::pair<uint8_t, uint8_t>> = {}) { return results++, true; }
    std::optional<ServerMatchChallenged> pending_match_challenge() const { return {}; }
    bool respond_match_challenge(const std::string&, bool) { return true; }
    bool challenge_player(const std::string&) { return true; }

    OnlineState now = OnlineState::Connected;
    std::string character = "c1";
    std::vector<std::string> from_server, to_server;

    OnlineState state() const { return now; }
    const std::string& local_character_id() const { return character; }
    std::vector<std::string> take_state_messages() { return std::exchange(from_server, {}); }
    bool send_state(std::string text) {
        to_server.push_back(std::move(text));
        return true;
    }
};

}  // namespace ntr::online
