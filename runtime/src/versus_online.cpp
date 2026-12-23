// See versus_online.h.
#include "versus_online.h"

#include <cstdlib>
#include <memory>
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
};
Match g_m;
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
    g_m = Match{match.match_id, std::make_shared<WmRelay>(match.match_id), false};
    wm_link_set(std::make_unique<RelayLink>(g_m.relay, host ? 0 : 1));
}

// The match is over for this side: the server and the other player hear it.
void close(online::OnlineSessionController& link, const VersusResult& result) {
    for (int i = 0; i < kGoodbyes; i++) link.send_relay(g_m.relay->goodbye());  // before the session closes
    if (!g_m.reported) {
        g_m.reported = true;
        link.submit_match_result(uint8_t(result.mine), uint8_t(result.theirs), result.gave_up);
        link.leave_room();
    }
    wm_link_set(nullptr);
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
    const std::vector<uint8_t> packet = g_m.relay->tick(link.is_welcomed() && link.state() == online::OnlineState::Connected);
    if (!packet.empty()) link.send_relay(packet);
    if (g_m.relay->closed()) versus_leave("the other player has left", false);
    else if (g_m.relay->lost()) versus_leave("the link is too far behind", false);
    else if (!client.has_active_match()) versus_leave("the server has closed the match", false);
}

bool versus_online_waits() {
    return g_m.relay && g_m.relay->heard() && !g_m.relay->closed() && versus_in_match() && !versus_finished() &&
           g_m.relay->silence() > kSilentFrames;
}

void versus_online_quit(online::OnlineSessionController& link) {
    if (g_m.relay) close(link, versus_score(true));
}

}  // namespace ntr
