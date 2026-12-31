"""Lightweight fault-injection for exact online invitation reply paths (no network or game data).

The full bridge mock suite also exercises a saturated transport. This small standalone
harness compiles the production method bodies against controllable queue/UI doubles,
so the local failure, original TTL and card behaviour can be tested without building SDL.
"""
import os
import shutil
import subprocess
import tempfile
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]


def method(source: str, signature: str) -> str:
    start = source.index(signature)
    opening = source.index("{", start)
    depth = 1
    end = opening + 1
    while depth:
        depth += (source[end] == "{") - (source[end] == "}")
        end += 1
    return source[start:end]


DOUBLES = r'''
#include <cassert>
#include <cstdint>
#include <iostream>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>
namespace online {
struct PendingMatchChallenge { std::string challenge_id, from_character_id, from_name; int from_cartridge = 1; };
enum class MatchLocalRole { Home, Away };
struct RealtimeMatchState { MatchLocalRole local_role = MatchLocalRole::Home; std::string away_name, home_name; };
enum class SocialAction { Accept, Decline };
struct SocialRequest { std::string id, name; };
struct SocialAsk { SocialAction action; std::string id, c, name, e, f, g; };
uint64_t clock_ms = 1000;
uint64_t steady_clock_ms() { return clock_ms; }
constexpr int kMaxChatNameChars = 24;
std::string sanitize_chat_text(const std::string& str, int) { return str; }
}
struct FakeMatch {
    std::optional<online::PendingMatchChallenge> current;
    int dismissals = 0;
    void dismiss_challenge(const std::string& id) {
        if (current && current->challenge_id == id) { current.reset(); ++dismissals; }
    }
    bool has_active_match() const { return false; }
    bool is_participant() const { return false; }
    online::RealtimeMatchState state() const { return {}; }
};
enum class OnlineState { Dormant, Connecting, Authenticating, Queued, Connected, Disconnected };
struct ClientMatchChallengeRespond { std::string id; bool accept; std::optional<std::string> reason; };
bool is_valid_utf8(const std::string&) { return true; }
struct FakeImpl { std::unique_ptr<FakeMatch> match_client = std::make_unique<FakeMatch>(); };
struct OnlineBridge {
    std::unique_ptr<FakeImpl> impl_ = std::make_unique<FakeImpl>();
    OnlineState connection = OnlineState::Connected;
    bool admit = true;
    int attempts = 0;
    std::vector<ClientMatchChallengeRespond> sent;
    OnlineState state() const { return connection; }
    bool send(ClientMatchChallengeRespond reply) {
        ++attempts;
        if (!admit) return false;
        sent.push_back(std::move(reply));
        return true;
    }
    bool send_match_challenge_respond(std::string, bool, std::optional<std::string>);
};
struct OnlineSessionController {
    bool active_ = true, pvp = true;
    OnlineBridge bridge_;
    FakeMatch match_client_;
    std::string local = "local-z";
    bool respond_match_challenge(std::string, bool, std::optional<std::string> = std::nullopt);
    auto pending_match_challenge() const { return match_client_.current; }
    bool player_match() const { return pvp; }
    void forget_match_challenge(const std::string& id) { match_client_.dismiss_challenge(id); }
    std::string local_character_id() const { return local; }
    std::optional<std::string> take_challenge_refusal() { return std::nullopt; }
    const FakeMatch& match_client() const { return match_client_; }
    void respond_party_invite(const std::string&, bool) {}
};
struct SocialState { std::vector<online::SocialRequest> incoming; };
struct Social { SocialState state() { return {}; } void ask(online::SocialAsk) {} };
struct OnlineUi {
    enum class CardPage { Main, Duel } card_page = CardPage::Main;
    bool card = false, duel_started = false;
    std::string card_id, ask_id, duel_card_challenge, duel_auto_id, duel_to_id, toast;
    uint64_t duel_auto_ms = 0, duel_to_ms = 0;
    online::PendingMatchChallenge duel;
    std::map<std::string, uint64_t> asks_shown;
    Social social;
};
OnlineUi g_onl;
OnlineSessionController g_online;
constexpr uint64_t kDuelMs = 30000;
bool team = true, blocked = false;
#define L(text) text
bool online_rules() { return true; }
bool versus_supported(int cartridge) { return cartridge == 1; }
bool versus_team_complete() { return team; }
bool online_blocked(const std::string&) { return blocked; }
bool versus_waits_for_player() { return false; }
struct VersusEnd {};
bool versus_online_take_end(VersusEnd&) { return false; }
void online_duel_end(VersusEnd) {}
void online_duel_refused(const std::string&) { assert(false); }
void online_close_card() { g_onl.card = false; }
void online_close_panel() {}
void online_toast(std::string text, int) { g_onl.toast = std::move(text); }
std::string online_text1(const char* label, const std::string&) { return label; }
void seed(const std::string& id, const std::string& from = "away-a") {
    const online::PendingMatchChallenge c{id, from, "Fixture", 1};
    g_online.match_client_.current = c;
    g_online.bridge_.impl_->match_client->current = c;
}
void reset() { g_onl = {}; g_online = {}; online::clock_ms = 1000; team = true; blocked = false; }
'''

CASES = r'''
void open_fixture_card() {
    g_onl.card = true;
    g_onl.card_page = OnlineUi::CardPage::Duel;
    g_onl.card_id = g_onl.duel.from_character_id;
    g_onl.duel_card_challenge = g_onl.duel.challenge_id;
    g_onl.ask_id = g_onl.duel.challenge_id;
}
int main() {
    // Queue backpressure and disconnect: the same invitation, local card and
    // first-seen time survive. A later successful admission consumes both pending copies.
    reset(); seed("first"); online_duel_tick(); open_fixture_card();
    g_online.bridge_.admit = false;
    assert(!online_answer("first", false, true));
    assert(g_onl.card && g_onl.duel.challenge_id == "first" && g_onl.ask_id == "first");
    assert(g_onl.asks_shown.at("first") == 1000 && !g_onl.toast.empty());
    assert(g_online.pending_match_challenge()->challenge_id == "first");
    assert(g_online.bridge_.impl_->match_client->current->challenge_id == "first");
    online::clock_ms = 2000; online_duel_tick();
    assert(g_onl.card && g_onl.asks_shown.at("first") == 1000);
    g_online.bridge_.connection = OnlineState::Disconnected;
    g_online.bridge_.admit = true;
    assert(!online_answer("first", false, true));
    assert(g_online.bridge_.sent.empty() && g_online.pending_match_challenge().has_value());
    g_online.bridge_.connection = OnlineState::Connected;
    assert(online_answer("first", false, true));
    assert(g_online.bridge_.sent.size() == 1 && g_online.bridge_.sent[0].id == "first" && g_online.bridge_.sent[0].accept);
    assert(!g_online.pending_match_challenge() && !g_online.bridge_.impl_->match_client->current);
    assert(g_onl.duel.challenge_id.empty() && g_onl.ask_id.empty() && g_onl.asks_shown.at("first") == 0);
    // Declining has exactly the same local behaviour.
    reset(); seed("decline"); online_duel_tick(); g_online.bridge_.admit = false;
    assert(!online_answer("decline", false, false));
    assert(g_online.pending_match_challenge()->challenge_id == "decline");
    g_online.bridge_.admit = true;
    assert(online_answer("decline", false, false));
    assert(g_online.bridge_.sent.size() == 1 && !g_online.bridge_.sent[0].accept);
    // Automatic refusal under a full queue is throttled and never extends the original TTL.
    reset(); seed("expiry"); team = false; g_online.bridge_.admit = false;
    online_duel_tick(); assert(g_online.bridge_.attempts == 1);
    online::clock_ms = 1499; online_duel_tick(); assert(g_online.bridge_.attempts == 1);
    online::clock_ms = 1500; online_duel_tick(); assert(g_online.bridge_.attempts == 2);
    assert(g_onl.asks_shown.at("expiry") == 1000 && g_online.pending_match_challenge());
    online::clock_ms = 31000; online_duel_tick();
    assert(g_online.bridge_.attempts == 2 && !g_online.pending_match_challenge());
    // A crossed challenge may be answered manually after failed automatic admission.
    reset(); seed("crossed"); g_onl.duel_to_id = "away-a"; g_online.bridge_.admit = false;
    online_duel_tick(); assert(g_onl.duel.challenge_id == "crossed");
    g_online.bridge_.admit = true; assert(online_answer("crossed", false, true));
    assert(g_online.bridge_.sent.size() == 1 && g_online.bridge_.sent[0].id == "crossed");
    // A new invitation from the same player is not the card the user had open.
    reset(); seed("old"); online_duel_tick(); open_fixture_card();
    seed("new"); online::clock_ms = 2000; online_duel_tick();
    assert(!g_onl.card && g_onl.duel.challenge_id == "new" && g_online.bridge_.sent.empty());
    std::cout << "five invitation retry scenarios passed\n";
}
'''


class OnlineInvitationRetry(unittest.TestCase):
    def test_exact_methods_with_local_queue_doubles(self):
        compiler = os.environ.get("CXX") or shutil.which("c++") or shutil.which("clang++")
        if not compiler:
            self.skipTest("C++ compiler unavailable")
        bridge = (ROOT / "runtime/src/online_bridge.cpp").read_text()
        session = (ROOT / "runtime/src/ie1_online_hooks.cpp").read_text()
        host = (ROOT / "runtime/src/host.cpp").read_text()
        pieces = [method(bridge, "bool OnlineBridge::send_match_challenge_respond("),
                  method(session, "bool OnlineSessionController::respond_match_challenge("),
                  method(host, "bool online_answer("), method(host, "void online_duel_tick() {")]
        # The card action must not close on a failed local reply, and must guard its exact ID.
        card = method(host, "void online_card_do(int action) {")
        self.assertIn("g_onl.duel.challenge_id != g_onl.duel_card_challenge", card)
        self.assertIn("if (!online_answer(std::string(g_onl.duel_card_challenge), false, action == kCardDuelYes)) return;", card)
        with tempfile.TemporaryDirectory() as tmp:
            source = Path(tmp) / "fixture.cpp"
            binary = Path(tmp) / "fixture"
            source.write_text(DOUBLES + "\n".join(pieces) + CASES)
            result = subprocess.run([compiler, "-std=c++20", "-Wall", "-Wextra", "-Werror", str(source), "-o", str(binary)],
                                    text=True, capture_output=True, timeout=30)
            self.assertEqual(result.returncode, 0, result.stderr)
            result = subprocess.run([str(binary)], text=True, capture_output=True, timeout=10)
            self.assertEqual(result.returncode, 0, result.stderr)
            self.assertIn("five invitation retry scenarios passed", result.stdout)


if __name__ == "__main__":
    unittest.main()
