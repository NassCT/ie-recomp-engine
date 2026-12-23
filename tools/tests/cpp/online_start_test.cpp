// The opening of the world online (runtime/src/online_start.cpp) with a match between two players called off
// around it. No game: its routines and the rest of the runtime are stand-ins.
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

#include <ntr/guest.h>
#include <ntr/online_start.h>
#include <ntr/runtime.h>

#include "../game/save_file.h"
#include "mod_hooks.h"
#include "online_session.h"
#include "online_start.h"
#include "runtime.h"
#include "versus.h"

namespace {

constexpr uint32_t kMainInit = 0x02000100, kSwitchMode = 0x02000200, kWaitVblank = 0x02000300, kAlloc = 0x02000400;
struct WorldBack {};  // the player's own moment replaces the game: nothing after the wait runs

std::vector<uint8_t> g_ram(0x400000), g_card(0x10000);
IeHookFn g_main_init = nullptr;
bool g_kept = false, g_opening = false, g_away = false, g_called_off = false;
int g_waits_after = 0, g_starts = 0, g_lobbies = 0;

}  // namespace

namespace ntr {

uint8_t* g_read_pages[1u << 20];
uint8_t* g_write_pages[1u << 20];
uint32_t slow_read32(uint32_t) { return 0; }
uint16_t slow_read16(uint32_t) { return 0; }
uint8_t slow_read8(uint32_t) { return 0; }
void slow_write32(uint32_t, uint32_t) {}
void slow_write16(uint32_t, uint16_t) {}
void slow_write8(uint32_t, uint8_t) {}
void log_printf(const char*, ...) {}

void call_address(Cpu& c, uint32_t fn) {
    if (fn == kAlloc) c.r[0] = 0x02100000;
    else if (fn != kWaitVblank) c.r[0] = 0;
    else if (!g_kept) g_kept = true, g_opening = g_opening && !g_called_off;  // the other player leaves in this very frame
    else if (++g_waits_after == 3) throw WorldBack{};
}

FreshState fresh_state() { return g_kept ? FreshState::Kept : FreshState::None; }
void fresh_state_request_keep() {}
bool versus_on() { return g_away; }
bool versus_away() { return g_away; }
bool versus_opening() { return g_opening; }
bool versus_takes_exit(uint32_t) { return false; }
void versus_open_lobby(Cpu&) { g_lobbies++; }
void versus_leave(const char*, bool) {}
void versus_install_hooks() {}
const std::vector<uint8_t>& card_save_data() { return g_card; }
bool card_save_lost() { return false; }
std::string host_online_name() { return "Test"; }
bool host_online_name_expected() { return false; }
bool host_online_menu_save() { return false; }
void host_online_refuse_save() { std::abort(); }
void host_request_reset(uint32_t) {}
bool host_online_start(online::Cartridge&) { return true; }
OnlineSessionStart online_session_start(const std::function<void()>&) { return g_starts++, OnlineSessionStart::Local; }
void online_session_started(OnlineSessionStart) {}

namespace online {
OnlineStartAddresses online_start_addresses(Cartridge) noexcept {
    OnlineStartAddresses at;
    at.main_init_fn = kMainInit, at.switch_mode_fn = kSwitchMode, at.wait_vblank_fn = kWaitVblank, at.alloc_buffer_fn = kAlloc;
    at.menu_item_fn = 0x02000500;
    at.app_addr = 0x02200000, at.manager_addr = 0x02201000, at.save_data_addr = 0x02202000;
    return at;
}
std::vector<uint8_t> online_player_name(std::string_view name) { return {name.begin(), name.end()}; }
}  // namespace online

namespace game {
bool image_blank(const Image&) { return false; }
bool image_usable(const Image&) { return true; }
Health image_health(const Image&) { return Health::Good; }
}  // namespace game

namespace modhooks {
bool resolve(const std::string& text, Target& out, std::string&) {
    out.address = uint32_t(std::stoul(text.substr(text.find("0x")), nullptr, 16));
    return true;
}
int add(const void*, const Target& target, int, IeHookFn fn, void*) {
    if (target.address == kMainInit) g_main_init = fn;
    return 0;
}
void remove_owner(const void*) {}
bool locked() { return false; }
void call_original(IeHookCall*) {}
}  // namespace modhooks

}  // namespace ntr

// Starts the application as the kept game does. True when the world (or the lobby) was opened.
static bool start(bool opening, bool away, bool called_off) {
    g_kept = false, g_opening = opening, g_away = away, g_called_off = called_off;
    g_waits_after = g_starts = g_lobbies = 0;
    ntr::Cpu cpu{};
    cpu.r[13] = 0x02300000;
    IeHookCall call{};
    call.cpu = reinterpret_cast<IeCpu*>(&cpu);
    try {
        g_main_init(&call, nullptr);
    } catch (const WorldBack&) {
        return false;
    }
    return true;
}

int main() {
    for (uint32_t page = 0; page < g_ram.size() >> 12; page++) {
        ntr::g_read_pages[(0x02000000u >> 12) + page] = ntr::g_write_pages[(0x02000000u >> 12) + page] = g_ram.data() + (page << 12);
    }
    ntr::online_start_install_hooks();
    int bad = 0;
    const auto expect = [&](bool ok, const char* what) {
        if (!ok) std::printf("FAIL: %s\n", what), bad++;
    };
    expect(start(false, false, false) && g_starts == 1 && g_lobbies == 0, "without a match, the world opens on the session");
    expect(start(true, true, false) && g_starts == 0 && g_lobbies == 1, "for a match, the lobby opens");
    // The session would start again here, with the player's own world about to come back over it: it would then never
    // send anything to the server.
    expect(!start(true, true, true) && g_starts == 0 && g_lobbies == 0, "a match called off in between waits for the player's own world");
    if (!bad) std::printf("ok\n");
    return bad;
}
