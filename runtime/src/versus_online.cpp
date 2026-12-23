// See versus_online.h.
#include "versus_online.h"

#include <cstdlib>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include <ntr/ie1_online_hooks.h>
#include <ntr/wm_relay.h>

#include "runtime.h"
#include "versus.h"
#include "wm_link.h"

namespace ntr {

namespace {

using online::WmRelay;

constexpr uint32_t kSilentFrames = 90;   // the relay says something every second at least
constexpr int kGoodbyes = 3;             // a relay can be dropped

struct Match {
    std::string id;
    std::shared_ptr<WmRelay> relay;
    bool reported = false;
    VersusEnd end;
};
Match g_m;
VersusEnd g_end;
bool g_end_ready = false;
std::string g_done;  // the match last left: its session may still be open while the other plays on

class RelayLink final : public WmLink {
public:
    RelayLink(std::shared_ptr<WmRelay> relay, uint8_t side) : relay_(std::move(relay)), side_(side) {}
    void send(const std::vector<uint8_t>& message) override { relay_->send(message); }
    bool receive(std::vector<uint8_t>& message) override { return relay_->receive(message); }
    uint8_t side() const override { return side_; }

private:
    std::shared_ptr<WmRelay> relay_;
    uint8_t side_;
};

void open(online::OnlineSessionController& link, const online::RealtimeMatchState& match) {
    const bool host = match.local_role == online::MatchLocalRole::Home;
    if (!versus_request(host ? VersusRole::Host : VersusRole::Join)) {
        NTR_LOG("[versus] this game cannot play the match\n");
        link.submit_match_result(0, 0, true);
        link.leave_room();
        g_done = match.match_id;
        return;
    }
    g_m = Match{match.match_id, std::make_shared<WmRelay>(match.match_id), false, {}};
    g_m.end.opponent_id = host ? match.away_character_id : match.home_character_id;
    g_m.end.opponent_name = host ? match.away_name : match.home_name;
    wm_link_set(std::make_unique<RelayLink>(g_m.relay, host ? 0 : 1));
}

// The match is over for this side: the server and the other player hear it.
void close(online::OnlineSessionController& link, const VersusResult& result) {
    for (int i = 0; i < kGoodbyes; i++) link.send_relay(g_m.relay->goodbye());  // before the session closes
    if (!g_m.reported) {
        g_m.reported = true;
        std::optional<std::pair<uint8_t, uint8_t>> shootout;
        if (result.played && result.shootout) shootout.emplace(uint8_t(result.my_kicks), uint8_t(result.their_kicks));
        link.submit_match_result(uint8_t(result.mine), uint8_t(result.theirs), result.gave_up, shootout);
        link.leave_room();
    }
    wm_link_set(nullptr);
    g_m.end.result = result;
    g_end = std::move(g_m.end);
    g_end_ready = true;
    g_done = std::exchange(g_m, Match{}).id;
}

// Tests, on a server with ONLINE_DEV_TOOLS only: NTR_VERSUS=challenge:<character id> challenges that
// player until the match opens, NTR_VERSUS=accept takes any challenge. One match a session.
void test_challenge(online::OnlineSessionController& link) {
    static const std::string test = std::getenv("NTR_VERSUS") ? std::getenv("NTR_VERSUS") : "";
    constexpr std::string_view kChallenge = "challenge:";
    if (test.empty() || !g_done.empty() || !link.dev_tools() || !link.is_welcomed()) return;
    if (const auto asked = link.pending_match_challenge(); asked && test == "accept") {
        NTR_LOG("[versus] test: the challenge is taken\n");
        link.respond_match_challenge(asked->challenge_id, true);
    }
    static uint32_t frames = 0;
    if (test.starts_with(kChallenge) && frames++ % 900 == 300) link.challenge_player(test.substr(kChallenge.size()));
}

}  // namespace

void versus_online_frame(online::OnlineSessionController& link) {
    const std::vector<std::vector<uint8_t>> packets = link.take_relays();
    const auto& client = link.match_client();
    if (!g_m.relay) {
        if (!client.has_active_match()) test_challenge(link);
        if (!client.has_active_match() || !client.is_participant()) return;
        const online::RealtimeMatchState match = client.state();
        if (match.match_id != g_done && !match.match_id.empty()) open(link, match);
        if (!g_m.relay) return;
    }
    for (const auto& packet : packets) g_m.relay->on_packet(packet.data(), packet.size());
    if (VersusResult result; versus_take_result(result)) return close(link, result);
    // Behind the loading card the game runs faster than the clock; the packets less so: the server counts them (7200 a minute),
    // and the relay's delays are in frames.
    static uint64_t last = 0;
    const uint64_t now = online::steady_clock_ms();
    if (versus_opens() && now - last < 9) return;
    last = now;
    const std::vector<uint8_t> packet = g_m.relay->tick(link.is_welcomed() && link.state() == online::OnlineState::Connected);
    if (!packet.empty()) link.send_relay(packet);
    if (g_m.relay->closed()) g_m.end.opponent_left = true, versus_leave("the other player has left", false);
    else if (g_m.relay->lost()) versus_leave("the link is too far behind", false);
    else if (!client.has_active_match()) versus_leave("the server has closed the match", false);
    // The server cannot say it any more, and the match would wait for ever (host.cpp, wait_for_other_console).
    else if (link.connection_over()) versus_leave("the connection is lost for good", false);
}

bool versus_online_take_end(VersusEnd& out) {
    if (!std::exchange(g_end_ready, false)) return false;
    out = std::move(g_end);
    return true;
}

bool versus_online_waits() {
    return g_m.relay && g_m.relay->heard() && !g_m.relay->closed() && (versus_in_match() || versus_in_lobby()) && !versus_finished() &&
           g_m.relay->silence() > kSilentFrames;
}

void versus_online_quit(online::OnlineSessionController& link) {
    if (g_m.relay) close(link, versus_score(true));
}

}  // namespace ntr
