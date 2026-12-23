// runtime/src/versus_online.cpp with the two games and the server played by the test: a match that waits for the
// other player ends when the connection is lost for good.
#include <cstdio>
#include <memory>
#include <string>

#include <ntr/ie1_online_hooks.h>
#include <ntr/wm_relay.h>

#include "../../../runtime/src/versus.h"
#include "../../../runtime/src/versus_online.h"
#include "../../../runtime/src/wm_link.h"

namespace {

int g_bad = 0;
#define CHECK(x)                                                    \
    do {                                                            \
        if (!(x)) {                                                 \
            std::printf("line %d: %s\n", __LINE__, #x);             \
            g_bad++;                                                \
        }                                                           \
    } while (0)

bool g_playing = false, g_ready = false;  // versus.cpp's: the pitch, then the world is back
uint64_t g_ms = 1;                       // the PC's clock, sixty frames a second

}  // namespace

namespace ntr {

void log_printf(const char*, ...) {}
void wm_link_set(std::unique_ptr<WmLink>) {}
bool versus_request(VersusRole) { return g_playing = true; }
bool versus_in_match() { return g_playing; }
bool versus_finished() { return false; }
void versus_leave(const char*, bool) {
    g_ready = g_playing;
    g_playing = false;
}
bool versus_take_result(VersusResult&) { return std::exchange(g_ready, false); }
VersusResult versus_score(bool) { return {}; }
bool versus_opens() { return false; }  // the kick-off is past
bool versus_in_lobby() { return false; }
namespace online {
uint64_t steady_clock_ms() noexcept { return g_ms += 16; }
}  // namespace online

}  // namespace ntr

using namespace ntr;

int main() {
    online::OnlineSessionController link;
    link.match.now.active = true;
    link.match.now.match_id = "m1";
    link.match.now.local_role = online::MatchLocalRole::Home;
    versus_online_frame(link);
    CHECK(g_playing);

    online::WmRelay other("m1");
    const auto frame = [&](bool speaks) {
        if (const auto packet = other.tick(true); speaks && !packet.empty()) link.relays.push_back(packet);
        versus_online_frame(link);
    };
    other.send({1, 2, 3});
    for (int k = 0; k < 100; k++) frame(true);
    CHECK(!versus_online_waits());

    // Our connection drops: the match waits, as long as it can come back.
    link.now = online::OnlineState::Disconnected;
    for (int k = 0; k < 10000; k++) frame(false);
    CHECK(versus_online_waits() && g_playing);

    // It does not: the last try has failed, or another PC has taken the session.
    link.over = true;
    frame(false);
    CHECK(!versus_online_waits() && !g_playing);
    frame(false);
    VersusEnd end;
    CHECK(versus_online_take_end(end) && link.results == 1);

    if (g_bad == 0) std::printf("ok\n");
    return g_bad != 0;
}
