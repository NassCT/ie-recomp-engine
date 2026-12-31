// Unit and live loopback integration tests for runtime/src/ie1_online_hooks.cpp.
// Compiled and run by tools/tests/test_ie1_online_hooks.py.
//
// Usage:
//   ie1_online_hooks_test                        -> runs full offline unit test suite
//   ie1_online_hooks_test --live <url> <ticket>  -> runs live loopback WS session test
#include <ntr/common.h>
#include <ntr/ie1_online_hooks.h>
#include <ntr/online_start.h>
#include <ntr/ie1_sprite_sheet.h>

#include <atomic>
#include <cctype>
#include <chrono>
#include <cmath>
#include <cstdarg>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <iterator>
#include <limits>
#include <map>
#include <memory>
#include <mutex>
#include <new>
#include <string>
#include <thread>
#include <vector>

#ifndef _WIN32
#include <arpa/inet.h>
#include <netinet/in.h>
#include <sys/socket.h>
#include <unistd.h>
#endif

namespace {

std::atomic<bool> g_count_allocs{false};
std::atomic<size_t> g_alloc_count{0};

std::mutex g_log_mu;
std::vector<std::string> g_captured_logs;

int g_failures = 0;

void expect(bool ok, const char* what) {
    if (!ok) {
        std::printf("FAIL: %s\n", what);
        ++g_failures;
    }
}

bool near_f(float a, float b, float eps = 1e-3f) {
    return std::fabs(a - b) <= eps;
}

std::string to_lower_ascii(std::string_view s) {
    std::string out;
    out.reserve(s.size());
    for (char c : s) out.push_back(static_cast<char>(std::tolower(static_cast<unsigned char>(c))));
    return out;
}

void set_env_var(const char* name, const char* value) {
#ifdef _WIN32
    _putenv_s(name, value ? value : "");
#else
    if (value) {
        setenv(name, value, 1);
    } else {
        unsetenv(name);
    }
#endif
}

void write_u8(std::vector<uint8_t>& ram, uint32_t addr, uint8_t v) {
    ram[addr - ntr::online::kArm9MainRamBase] = v;
}

void write_u16(std::vector<uint8_t>& ram, uint32_t addr, uint16_t v) {
    const size_t off = addr - ntr::online::kArm9MainRamBase;
    ram[off] = static_cast<uint8_t>(v & 0xFFu);
    ram[off + 1] = static_cast<uint8_t>((v >> 8) & 0xFFu);
}

void write_u32(std::vector<uint8_t>& ram, uint32_t addr, uint32_t v) {
    const size_t off = addr - ntr::online::kArm9MainRamBase;
    ram[off] = static_cast<uint8_t>(v & 0xFFu);
    ram[off + 1] = static_cast<uint8_t>((v >> 8) & 0xFFu);
    ram[off + 2] = static_cast<uint8_t>((v >> 16) & 0xFFu);
    ram[off + 3] = static_cast<uint8_t>((v >> 24) & 0xFFu);
}

void write_i32(std::vector<uint8_t>& ram, uint32_t addr, int32_t v) {
    write_u32(ram, addr, static_cast<uint32_t>(v));
}

void write_cstr(std::vector<uint8_t>& ram, uint32_t addr, const char* s) {
    const size_t off = addr - ntr::online::kArm9MainRamBase;
    const size_t len = std::strlen(s);
    std::memcpy(ram.data() + off, s, len + 1);
}

}  // namespace

#if defined(__SANITIZE_ADDRESS__)
#define NTR_TEST_ASAN 1
#elif defined(__has_feature)
#if __has_feature(address_sanitizer)
#define NTR_TEST_ASAN 1
#endif
#endif

#ifndef NTR_TEST_ASAN
#if defined(__GNUC__) && !defined(__clang__)
#if defined(__has_cpp_attribute) && __has_cpp_attribute(gnu::noipa)
#define NTR_TEST_NOINLINE [[gnu::noinline, gnu::noipa]]
#else
#define NTR_TEST_NOINLINE [[gnu::noinline]]
#endif
#else
#define NTR_TEST_NOINLINE
#endif

NTR_TEST_NOINLINE void* operator new(std::size_t size) {
    if (g_count_allocs.load(std::memory_order_relaxed)) {
        g_alloc_count.fetch_add(1, std::memory_order_relaxed);
    }
    void* p = std::malloc(size == 0 ? 1 : size);
    if (!p) throw std::bad_alloc();
    return p;
}

NTR_TEST_NOINLINE void operator delete(void* p) noexcept {
    std::free(p);
}

NTR_TEST_NOINLINE void operator delete(void* p, std::size_t) noexcept {
    std::free(p);
}
#endif

namespace ntr {

void log_printf(const char* fmt, ...) {
    char buf[1024];
    va_list args;
    va_start(args, fmt);
    std::vsnprintf(buf, sizeof(buf), fmt, args);
    va_end(args);
    std::lock_guard<std::mutex> lk(g_log_mu);
    g_captured_logs.emplace_back(buf);
}

}  // namespace ntr

namespace {

using namespace ntr::online;

class MockWssTransport final : public OnlineTransport {
public:
    explicit MockWssTransport(std::vector<ServerMessage> initial_msgs)
        : initial_msgs_(std::move(initial_msgs)) {}

    bool connect(const ParsedServerUrl&, uint32_t) override {
        connected_.store(true, std::memory_order_release);
        return true;
    }

    void close() override {
        connected_.store(false, std::memory_order_release);
    }

    bool is_connected() const override {
        return connected_.load(std::memory_order_acquire);
    }

    TransportIoResult read_nonblocking(uint8_t* buf, size_t cap, size_t& out_bytes) override {
        out_bytes = 0;
        if (!is_connected()) return TransportIoResult::Closed;
        std::lock_guard<std::mutex> lk(mu_);
        if (s2c_off_ >= s2c_.size()) return TransportIoResult::WouldBlock;
        const size_t n = std::min(cap, s2c_.size() - s2c_off_);
        std::memcpy(buf, s2c_.data() + s2c_off_, n);
        s2c_off_ += n;
        out_bytes = n;
        return TransportIoResult::Ok;
    }

    TransportIoResult write_nonblocking(const uint8_t* buf, size_t len, size_t& out_bytes) override {
        out_bytes = 0;
        if (!is_connected()) return TransportIoResult::Disconnected;
        std::lock_guard<std::mutex> lk(mu_);
        out_bytes = len;
        if (!handshake_done_) {
            c2s_hdr_.append(reinterpret_cast<const char*>(buf), len);
            if (c2s_hdr_.find("\r\n\r\n") != std::string::npos) {
                const std::string key_prefix = "Sec-WebSocket-Key: ";
                const size_t kpos = c2s_hdr_.find(key_prefix);
                const size_t kend = c2s_hdr_.find("\r\n", kpos);
                const std::string key =
                    c2s_hdr_.substr(kpos + key_prefix.size(), kend - (kpos + key_prefix.size()));
                const std::string accept = ws_compute_accept_key(key);
                const std::string resp =
                    "HTTP/1.1 101 Switching Protocols\r\n"
                    "Upgrade: websocket\r\n"
                    "Connection: Upgrade\r\n"
                    "Sec-WebSocket-Accept: " + accept + "\r\n\r\n";
                s2c_.insert(s2c_.end(), resp.begin(), resp.end());

                for (const ServerMessage& msg : initial_msgs_) {
                    std::string json;
                    if (encode_server_message(msg, json)) {
                        ws_encode_frame(WsOpcode::Text,
                                        reinterpret_cast<const uint8_t*>(json.data()),
                                        json.size(),
                                        false,
                                        nullptr,
                                        s2c_);
                    }
                }
                handshake_done_ = true;
            }
        }
        return TransportIoResult::Ok;
    }

    bool poll_ready(uint32_t timeout_ms, bool) override {
        {
            std::lock_guard<std::mutex> lk(mu_);
            if (s2c_off_ < s2c_.size()) return true;
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(std::min<uint32_t>(timeout_ms, 5)));
        return false;
    }

private:
    std::vector<ServerMessage> initial_msgs_;
    std::atomic<bool> connected_{false};
    std::mutex mu_;
    bool handshake_done_ = false;
    std::string c2s_hdr_;
    std::vector<uint8_t> s2c_;
    size_t s2c_off_ = 0;
};

void test_solo_dormancy_zero_allocs() {
    set_env_var("NTR_ONLINE_SERVER", nullptr);
    set_env_var("NTR_ONLINE_TICKET", nullptr);
    set_env_var("NTR_ONLINE_CHARACTER_ID", nullptr);
    set_env_var("NTR_ONLINE_CHANNEL_ID", nullptr);
    set_env_var("NTR_ONLINE_RECONNECT_MATCH_ID", nullptr);

    size_t logs_before = 0;
    {
        std::lock_guard<std::mutex> lk(g_log_mu);
        logs_before = g_captured_logs.size();
    }

    const uint8_t dummy_ram[64] = {};
    const Arm9RamView ram_view{dummy_ram, sizeof(dummy_ram), 0, -1};

    g_alloc_count.store(0, std::memory_order_relaxed);
    g_count_allocs.store(true, std::memory_order_release);

    {
        OnlineSessionController ctrl;
        expect(!ctrl.is_active(), "solo: default-constructed controller is inactive");
        expect(ctrl.state() == OnlineState::Dormant, "solo: default state is Dormant");
        expect(!ctrl.is_welcomed(), "solo: not welcomed");
        expect(!ctrl.start_from_env("YEEF"), "solo: start_from_env returns false for YEEF when unset");
        expect(!ctrl.start_from_env("BEEF"), "solo: start_from_env returns false for BEEF when unset");

        const OnlineTickReport r1 = ctrl.tick(ram_view, 1000);
        const OnlineTickReport r2 = ctrl.tick(2000);
        expect(r1.messages_processed == 0 && !r1.move_sent && r1.players_evicted == 0,
               "solo: tick(ram) is a strict no-op");
        expect(r2.messages_processed == 0 && !r2.move_sent, "solo: tick() is a strict no-op");

        const OnlineHudState hud = ctrl.hud_state(2000);
        expect(!hud.visible && hud.state == OnlineState::Dormant && !hud.in_match &&
                   hud.status_line.empty() && hud.notice_line.empty(),
               "solo: hud_state is invisible and empty");

        expect(!ctrl.send_ping(1), "solo: send_ping returns false");
        expect(!ctrl.switch_channel(1), "solo: switch_channel returns false");
        expect(!ctrl.join_matchmaking(MatchMode::Friendly), "solo: join_matchmaking returns false");
        expect(!ctrl.leave_matchmaking(), "solo: leave_matchmaking returns false");
        expect(!ctrl.challenge_player("c2"), "solo: challenge_player returns false");
        expect(!ctrl.respond_match_challenge("ch1", true), "solo: respond_match_challenge returns false");
        expect(!ctrl.send_match_frame(60, 0x01, 100, 100, MatchActionKind::Input,
                                      &ram_view, kArm9MainRamBase, 16),
               "solo: send_match_frame returns false");
        expect(!ctrl.send_match_goal(60, MatchSide::Home), "solo: send_match_goal returns false");
        expect(!ctrl.send_match_phase(60, MatchPhase::FirstHalf), "solo: send_match_phase returns false");
        expect(!ctrl.spectate_match("m1"), "solo: spectate_match returns false");
        expect(!ctrl.leave_spectate(), "solo: leave_spectate returns false");
        expect(!ctrl.reconnect_match("m1"), "solo: reconnect_match returns false");
        expect(!ctrl.submit_match_result(1, 0, false), "solo: submit_match_result returns false");
        const RealtimeMatchState ms = ctrl.match_state();
        expect(!ms.active && ms.local_role == MatchLocalRole::None, "solo: match_state inactive");
        expect(!ctrl.pending_match_challenge().has_value(), "solo: no pending match challenge");
        RelayedMatchFrame rel_frame;
        expect(!ctrl.poll_relayed_match_frame(rel_frame), "solo: poll_relayed_match_frame returns false");
        std::vector<RelayedMatchFrame> rel_batch;
        expect(ctrl.drain_relayed_match_frames(rel_batch) == 0, "solo: drain_relayed_match_frames returns 0");
        ctrl.stop();
    }

    // Partial env vars (server without ticket, ticket without server) must also remain dormant.
    set_env_var("NTR_ONLINE_SERVER", "ws://127.0.0.1:9000/v1/online/ws");
    set_env_var("NTR_ONLINE_TICKET", nullptr);
    {
        OnlineSessionController ctrl;
        expect(!ctrl.start_from_env("YEEF"), "solo: server without ticket stays dormant");
    }
    set_env_var("NTR_ONLINE_SERVER", nullptr);
    set_env_var("NTR_ONLINE_TICKET", "iet_partial_secret_ticket");
    {
        OnlineSessionController ctrl;
        expect(!ctrl.start_from_env("YEEF"), "solo: ticket without server stays dormant");
    }

    g_count_allocs.store(false, std::memory_order_release);
    set_env_var("NTR_ONLINE_SERVER", nullptr);
    set_env_var("NTR_ONLINE_TICKET", nullptr);

    const size_t allocs = g_alloc_count.load(std::memory_order_relaxed);
#ifndef NTR_TEST_ASAN
    expect(allocs == 0, "solo: zero heap allocations across full dormant lifecycle");
#else
    (void)allocs;
#endif

    size_t logs_after = 0;
    {
        std::lock_guard<std::mutex> lk(g_log_mu);
        logs_after = g_captured_logs.size();
    }
    expect(logs_after == logs_before, "solo: zero log lines emitted while dormant");
}

void test_cartridge_scope_enforcement() {
    Cartridge c = Cartridge::Ie1Fr;
    expect(is_ie1_online_cartridge("YEEF", c) && c == Cartridge::Ie1Fr, "scope: YEEF -> Ie1Fr");
    expect(is_ie1_online_cartridge("ie1", c) && c == Cartridge::Ie1Fr, "scope: ie1 -> Ie1Fr");
    expect(is_ie1_online_cartridge("YEEP", c) && c == Cartridge::Ie1En, "scope: YEEP -> Ie1En");
    expect(is_ie1_online_cartridge("ie1en", c) && c == Cartridge::Ie1En, "scope: ie1en -> Ie1En");
    expect(is_ie1_online_cartridge("YEEI", c) && c == Cartridge::Ie1It, "scope: YEEI -> Ie1It");
    expect(is_ie1_online_cartridge("ie1it", c) && c == Cartridge::Ie1It, "scope: ie1it -> Ie1It");
    expect(is_ie1_online_cartridge("YEES", c) && c == Cartridge::Ie1Es, "scope: YEES -> Ie1Es");
    expect(is_ie1_online_cartridge("ie1es", c) && c == Cartridge::Ie1Es, "scope: ie1es -> Ie1Es");

    const char* rejected[] = {
        "BEEF", "BEBF", "BEEP", "BEBP", "BEEI", "BEBI", "BEES", "BEBS",
        "ie2fr", "ie2en", "ie2it", "ie2es", "ie2",
        "YEEJ", "ie1jp", "", "yeef", "IE1", "YEEF ", "unknown",
    };
    for (const char* id : rejected) {
        c = Cartridge::Ie1Fr;
        expect(!is_ie1_online_cartridge(id, c), "scope: non-EU-IE1 cartridge rejected");
    }

    // Explicit start() and start_from_env() must refuse IE2 and YEEJ cleanly.
    OnlineSessionController ctrl;
    OnlineConfig cfg;
    cfg.server_url = "ws://127.0.0.1:9000/v1/online/ws";
    cfg.ticket = "iet_NEVER_LEAK_SCOPE_REJECTED_SECRET";
    expect(!ctrl.start("BEEF", cfg), "scope: start refuses IE2 Firestorm (BEEF)");
    expect(!ctrl.is_active() && ctrl.state() == OnlineState::Dormant, "scope: dormant after BEEF rejection");
    expect(!ctrl.start("YEEJ", cfg), "scope: start refuses Japanese IE1 (YEEJ)");
    expect(!ctrl.is_active() && ctrl.state() == OnlineState::Dormant, "scope: dormant after YEEJ rejection");

    set_env_var("NTR_ONLINE_SERVER", "ws://127.0.0.1:9000/v1/online/ws");
    set_env_var("NTR_ONLINE_TICKET", "iet_NEVER_LEAK_SCOPE_REJECTED_SECRET");
    expect(!ctrl.start_from_env("ie2fr"), "scope: start_from_env refuses ie2fr");
    expect(!ctrl.start_from_env("YEEJ"), "scope: start_from_env refuses YEEJ");
    set_env_var("NTR_ONLINE_SERVER", nullptr);
    set_env_var("NTR_ONLINE_TICKET", nullptr);
}

void test_version_aware_addresses_and_ram_reader() {
    const Ie1OverworldAddresses fr = ie1_overworld_addresses(Cartridge::Ie1Fr);
    const Ie1OverworldAddresses en = ie1_overworld_addresses(Cartridge::Ie1En);
    const Ie1OverworldAddresses it = ie1_overworld_addresses(Cartridge::Ie1It);
    const Ie1OverworldAddresses es = ie1_overworld_addresses(Cartridge::Ie1Es);

    // Verified overlay areas (runtime/src/game_ie1*.h)
    expect(fr.bss_shift == 0 && en.bss_shift == -0x560 && it.bss_shift == -0x200 && es.bss_shift == -0x120,
           "addrs: verified BSS shifts for YEEF/YEEP/YEEI/YEES");
    expect(fr.presence_overlay_area == 0x020FCD40u && fr.movie_overlay_area == 0x021747A0u,
           "addrs: YEEF overlay areas");
    expect(en.presence_overlay_area == 0x020FC7E0u && en.movie_overlay_area == 0x02174240u,
           "addrs: YEEP overlay areas (-0x560)");
    expect(it.presence_overlay_area == 0x020FCB40u && it.movie_overlay_area == 0x021745A0u,
           "addrs: YEEI overlay areas (-0x200)");
    expect(es.presence_overlay_area == 0x020FCC20u && es.movie_overlay_area == 0x02174680u,
           "addrs: YEES overlay areas (-0x120)");

    // Verified save-mirror BSS addresses (docs/modding/IE1-SAVE.md)
    expect(fr.save_ram_base == 0x020CACECu && fr.player_name_addr == 0x020CB0ECu &&
               fr.area_id_addr == 0x020CB118u && fr.chapter_addr == 0x020CB136u,
           "addrs: YEEF save-mirror BSS addresses");
    expect(en.save_ram_base == 0x020CA78Cu && en.player_name_addr == 0x020CAB8Cu &&
               en.area_id_addr == 0x020CABB8u && en.chapter_addr == 0x020CABD6u,
           "addrs: YEEP save-mirror BSS addresses");
    expect(it.save_ram_base == 0x020CAAECu && it.player_name_addr == 0x020CAEECu &&
               it.area_id_addr == 0x020CAF18u && it.chapter_addr == 0x020CAF36u,
           "addrs: YEEI save-mirror BSS addresses");
    expect(es.save_ram_base == 0x020CABCCu && es.player_name_addr == 0x020CAFCCu &&
               es.area_id_addr == 0x020CAFF8u && es.chapter_addr == 0x020CB016u,
           "addrs: YEES save-mirror BSS addresses");

    // Live-verified overworld BSS addresses & pointer roots (docs/online/IE1-HOOKS.md).
    expect(fr.place_map_str_addr == 0x020D4808u && fr.char_mgr_ptr_addr == 0x020C4C2Cu &&
               fr.event_running_addr == 0x020E093Cu && fr.event_state_addr == 0x020E0950u &&
               fr.scene_mgr_ptr_addr == 0x020C4B30u && fr.field_hud_scene_id == 0x83u,
           "addrs: YEEF live-verified overworld BSS addresses");
    expect(en.place_map_str_addr == 0x020D42A8u && en.char_mgr_ptr_addr == 0x020C46CCu &&
               en.event_running_addr == 0x020E03DCu && en.event_state_addr == 0x020E03F0u &&
               en.scene_mgr_ptr_addr == 0x020C45D0u && en.field_hud_scene_id == 0x83u,
           "addrs: YEEP live-verified overworld BSS addresses (-0x560)");
    expect(it.place_map_str_addr == 0x020D4608u && it.char_mgr_ptr_addr == 0x020C4A2Cu &&
               it.event_running_addr == 0x020E073Cu && it.event_state_addr == 0x020E0750u &&
               it.scene_mgr_ptr_addr == 0x020C4930u && it.field_hud_scene_id == 0x83u,
           "addrs: YEEI live-verified overworld BSS addresses (-0x200)");
    expect(es.place_map_str_addr == 0x020D46E8u && es.char_mgr_ptr_addr == 0x020C4B0Cu &&
               es.event_running_addr == 0x020E081Cu && es.event_state_addr == 0x020E0830u &&
               es.scene_mgr_ptr_addr == 0x020C4A10u && es.field_hud_scene_id == 0x83u,
           "addrs: YEES live-verified overworld BSS addresses (-0x120)");

    // Optional flat-address overrides remain 0 by default (live entity uses char_mgr_ptr_addr).
    for (const Ie1OverworldAddresses& a : {fr, en, it, es}) {
        expect(a.has_coord_addresses() && !a.has_direct_coord_addresses() &&
                   a.player_pos_x_addr == 0 && a.player_pos_y_addr == 0 && a.player_pos_z_addr == 0 &&
                   a.player_facing_addr == 0 && a.player_anim_addr == 0 && a.player_busy_addr == 0,
               "addrs: verified pointer chain active and flat overrides remain 0");
    }

    // Bounds-checked RAM helpers.
    std::vector<uint8_t> ram_buf(kArm9MainRamSize, 0);
    Arm9RamView view{ram_buf.data(), ram_buf.size(), 0, -1};

    write_u8(ram_buf, kArm9MainRamBase, 0xABu);
    write_u16(ram_buf, kArm9MainRamBase + 0x10u, 0xBEEFu);
    write_u32(ram_buf, kArm9MainRamBase + 0x20u, 0x12345678u);
    write_i32(ram_buf, kArm9MainRamBase + 0x24u, -29696);
    write_cstr(ram_buf, kArm9MainRamBase + 0x40u, "mr01b04");
    write_u8(ram_buf, kArm9MainRamBase + 0x60u, 0x01u);  // non-printable control char

    uint8_t u8 = 0;
    uint16_t u16 = 0;
    uint32_t u32 = 0;
    int32_t i32 = 0;
    std::string str;

    expect(ram_read_u8(view, kArm9MainRamBase, u8) && u8 == 0xABu, "ram: read_u8 valid");
    expect(ram_read_u16(view, kArm9MainRamBase + 0x10u, u16) && u16 == 0xBEEFu, "ram: read_u16 valid");
    expect(ram_read_u32(view, kArm9MainRamBase + 0x20u, u32) && u32 == 0x12345678u, "ram: read_u32 valid");
    expect(ram_read_i32(view, kArm9MainRamBase + 0x24u, i32) && i32 == -29696, "ram: read_i32 negative");
    expect(ram_read_ascii(view, kArm9MainRamBase + 0x40u, 16, str) && str == "mr01b04", "ram: read_ascii valid");
    expect(!ram_read_ascii(view, kArm9MainRamBase + 0x60u, 16, str) && str.empty(),
           "ram: read_ascii rejects non-printable control byte");
    expect(!ram_read_ascii(view, kArm9MainRamBase + 0x80u, 16, str) && str.empty(),
           "ram: read_ascii returns false on empty NUL string");

    // Out-of-bounds checks.
    expect(!ram_read_u8(view, kArm9MainRamBase - 1u, u8), "ram: reject addr below base");
    expect(!ram_read_u8(view, kArm9MainRamEnd, u8), "ram: reject addr at end");
    expect(!ram_read_u32(view, kArm9MainRamEnd - 2u, u32), "ram: reject u32 straddling end");
    expect(!ram_read_u32(view, 0xFFFFFFFFu, u32), "ram: reject overflow addr");
    Arm9RamView null_view{};
    expect(!ram_read_u8(null_view, kArm9MainRamBase, u8), "ram: reject null RAM view");

    // Cross-region map_code_to_id determinism.
    const uint32_t id_lower = map_code_to_id("mr01b04", 1);
    const uint32_t id_upper = map_code_to_id("  MR01B04 ", 9);
    const uint32_t id_club = map_code_to_id("mr01i11", 1);
    const uint32_t id_gate = map_code_to_id("mr01b51", 1);
    expect(id_lower >= 256u && id_lower <= kMaxMapId, "map_id: hashed map code in [256, kMaxMapId]");
    expect(id_lower == id_upper, "map_id: case- and whitespace-insensitive determinism");
    expect(id_lower != id_club && id_lower != id_gate && id_club != id_gate,
           "map_id: distinct maps produce distinct IDs");
    expect(map_code_to_id("", 7) == 7u, "map_id: empty map code falls back to area_id");
    expect(map_code_to_id("bad\x01code", 12) == 12u, "map_id: invalid chars fall back to area_id");
    expect(map_code_to_id("", 0) == 0u, "map_id: empty + area 0 returns 0");

    // resolve_ie1_player_entity() safety & slot lookup tests.
    {
        std::fill(ram_buf.begin(), ram_buf.end(), 0);
        const uint32_t ptr_addr = fr.char_mgr_ptr_addr;
        uint32_t resolved = 0;

        // Null pointer -> false.
        expect(!resolve_ie1_player_entity(view, ptr_addr, resolved), "resolve: null mgr ptr rejected");

        // Misaligned pointer -> false.
        write_u32(ram_buf, ptr_addr, 0x021838E2u);
        expect(!resolve_ie1_player_entity(view, ptr_addr, resolved), "resolve: misaligned mgr ptr rejected");

        // Out-of-bounds pointer -> false.
        write_u32(ram_buf, ptr_addr, 0x02400000u);
        expect(!resolve_ie1_player_entity(view, ptr_addr, resolved), "resolve: OOB mgr ptr rejected");

        // Near-end pointer cannot overflow uint32_t.
        write_u32(ram_buf, ptr_addr, kArm9MainRamEnd - 0x40u);
        write_i32(ram_buf, kArm9MainRamEnd - 0x40u + kIe1CharMgrPartyCountOffset, 1);
        write_u32(ram_buf, kArm9MainRamEnd - 0x40u + kIe1CharMgrPartyHandlesOffset, 0x100u);
        expect(!resolve_ie1_player_entity(view, ptr_addr, resolved), "resolve: truncated near-end mgr rejected");

        // Valid CharacterManager with leader in non-zero slot (slot 5) instead of slot 0.
        constexpr uint32_t kMgr = 0x021838E0u;
        write_u32(ram_buf, ptr_addr, kMgr);
        write_i32(ram_buf, kMgr + kIe1CharMgrPartyCountOffset, 0);
        write_u32(ram_buf, kMgr + kIe1CharMgrPartyHandlesOffset, 0x00000100u);
        expect(!resolve_ie1_player_entity(view, ptr_addr, resolved), "resolve: party_count 0 rejected");

        write_i32(ram_buf, kMgr + kIe1CharMgrPartyCountOffset, 2);
        write_u32(ram_buf, kMgr + kIe1CharMgrPartyHandlesOffset, 0u);
        expect(!resolve_ie1_player_entity(view, ptr_addr, resolved), "resolve: leader_handle 0 rejected");

        write_u32(ram_buf, kMgr + kIe1CharMgrPartyHandlesOffset, 0x00000100u);
        write_u32(ram_buf, kMgr + kIe1CharMgrEntitiesOffset + kIe1EntityHandleOffset, 0x0005DD00u);  // NPC in slot 0
        const uint32_t slot5 = kMgr + kIe1CharMgrEntitiesOffset + 5u * kIe1CharEntityStride;
        write_u32(ram_buf, slot5 + kIe1EntityHandleOffset, 0x00000100u);  // Player in slot 5
        expect(resolve_ie1_player_entity(view, ptr_addr, resolved) && resolved == slot5,
               "resolve: locates leader handle in non-zero entity slot");
    }

    // Test full verified overworld RAM reads across ALL 4 European cartridges (YEEF, YEEP, YEEI, YEES).
    for (Cartridge cart : {Cartridge::Ie1Fr, Cartridge::Ie1En, Cartridge::Ie1It, Cartridge::Ie1Es}) {
        std::fill(ram_buf.begin(), ram_buf.end(), 0);
        const Ie1OverworldAddresses a = ie1_overworld_addresses(cart);
        write_u8(ram_buf, a.area_id_addr, 37u);
        write_u8(ram_buf, a.chapter_addr, 1u);

        Ie1OverworldSnapshot snap;
        view.active_main_overlay = 0;
        view.active_movie_overlay = -1;

        // 1. Save-mirror fallback when heap pointers & map string are still zero.
        expect(read_ie1_overworld_from_ram(view, a, snap) && snap.in_overworld &&
                   !snap.has_coordinates && snap.map_id == 37u && snap.area_id == 37u &&
                   snap.chapter == 1u && !snap.busy,
               "ram_reader: save-mirror fallback works when heap pointers are zero");

        // 2. Populate realistic CharacterManager + FieldEntity + FieldPlace + SceneManager.
        constexpr uint32_t kCharMgr = 0x021838E0u;
        constexpr uint32_t kEntity0 = kCharMgr + kIe1CharMgrEntitiesOffset;
        constexpr uint32_t kSceneMgr = 0x02197960u;

        write_cstr(ram_buf, a.place_map_str_addr, "mr01b04");
        write_u32(ram_buf, a.char_mgr_ptr_addr, kCharMgr);
        write_i32(ram_buf, kCharMgr + kIe1CharMgrPartyCountOffset, 1);
        write_u32(ram_buf, kCharMgr + kIe1CharMgrPartyHandlesOffset, 0x100u);
        write_u32(ram_buf, kEntity0 + kIe1EntityHandleOffset, 0x100u);
        write_i32(ram_buf, kEntity0 + kIe1EntityPosXOffset, 0x00009000);   // 9.0
        write_i32(ram_buf, kEntity0 + kIe1EntityPosYOffset, 0x00000438);   // ~0.264
        write_i32(ram_buf, kEntity0 + kIe1EntityPosZOffset, -52904);       // ~-12.916
        write_u8(ram_buf, kEntity0 + kIe1EntityFacingOffset, 2u);          // East
        write_u16(ram_buf, kEntity0 + kIe1EntityYawOffset, 0x0000u);
        write_u32(ram_buf, kEntity0 + kIe1EntityAnimIdOffset, kIe1AnimIdMove);
        write_i32(ram_buf, kEntity0 + kIe1EntitySpeedOffset, 0x140);       // Walk

        write_u32(ram_buf, a.scene_mgr_ptr_addr, kSceneMgr);
        write_u32(ram_buf, kSceneMgr + kIe1SceneMgrDepth0Offset, 0u);
        write_u32(ram_buf, kSceneMgr + kIe1SceneMgrDepth1Offset, 0u);
        write_u32(ram_buf, kSceneMgr + kIe1SceneMgrSubSceneIdOffset, kIe1FieldHudSceneId);

        expect(read_ie1_overworld_from_ram(view, a, snap) && snap.in_overworld &&
                   snap.has_coordinates && snap.map_code == "mr01b04" && snap.map_id == id_lower &&
                   near_f(snap.x, 9.0f) && near_f(snap.y, 1080.0f / 4096.0f) &&
                   near_f(snap.z, -52904.0f / 4096.0f) && snap.dir == 2u && snap.yaw_raw == 0x0000u &&
                   snap.anim == 1u && !snap.busy,
               "ram_reader: verified pointer chain decodes walking state identically across EU cartridges");

        // Run animation (speed = 0x1E0 > 0x180) + diagonal facing (NW = 7, yaw = 0xA000).
        write_i32(ram_buf, kEntity0 + kIe1EntitySpeedOffset, 0x1E0);
        write_u8(ram_buf, kEntity0 + kIe1EntityFacingOffset, 7u);
        write_u16(ram_buf, kEntity0 + kIe1EntityYawOffset, 0xA000u);
        expect(read_ie1_overworld_from_ram(view, a, snap) && snap.anim == 2u &&
                   snap.dir == 7u && snap.yaw_raw == 0xA000u && !snap.busy,
               "ram_reader: run anim (2) and diagonal facing decoded");

        // Idle animation (anim_id = 0xC350) reports anim=0 even if residual speed is non-zero.
        write_u32(ram_buf, kEntity0 + kIe1EntityAnimIdOffset, kIe1AnimIdIdle);
        expect(read_ie1_overworld_from_ram(view, a, snap) && snap.anim == 0u,
               "ram_reader: idle anim_id overrides residual speed");

        // EventScriptManager running (cutscene / NPC dialogue) -> busy = true.
        write_u32(ram_buf, a.event_running_addr, 1u);
        write_u32(ram_buf, a.event_state_addr, 2u);
        expect(read_ie1_overworld_from_ram(view, a, snap) && snap.busy,
               "ram_reader: active EventScriptManager sets busy=true");
        write_u32(ram_buf, a.event_running_addr, 0u);
        write_u32(ram_buf, a.event_state_addr, 0u);
        expect(read_ie1_overworld_from_ram(view, a, snap) && !snap.busy,
               "ram_reader: cleared EventScriptManager restores busy=false");

        // Pause menu (sub_scene_id = 0x8D != 0x83) -> busy = true.
        write_u32(ram_buf, kSceneMgr + kIe1SceneMgrSubSceneIdOffset, 0x8Du);
        expect(read_ie1_overworld_from_ram(view, a, snap) && snap.busy,
               "ram_reader: pause menu subscene 0x8D sets busy=true");
        write_u32(ram_buf, kSceneMgr + kIe1SceneMgrSubSceneIdOffset, kIe1FieldHudSceneId);

        // Full-screen subscreen (Save: depth0 = 1) -> busy = true.
        write_u32(ram_buf, kSceneMgr + kIe1SceneMgrDepth0Offset, 1u);
        expect(read_ie1_overworld_from_ram(view, a, snap) && snap.busy,
               "ram_reader: pushed subscreen depth0=1 sets busy=true");
        write_u32(ram_buf, kSceneMgr + kIe1SceneMgrDepth0Offset, 0u);

        // Map string transition within same area_id (mr01b04 -> mr01i11) changes map_id.
        write_cstr(ram_buf, a.place_map_str_addr, "mr01i11");
        expect(read_ie1_overworld_from_ram(view, a, snap) && snap.map_code == "mr01i11" &&
                   snap.map_id == id_club && snap.area_id == 37u && !snap.busy,
               "ram_reader: map string distinguishes rooms inside same area_id");

        // Movie overlay overrides story overlay (cutscene active).
        view.active_movie_overlay = 88;
        expect(!read_ie1_overworld_from_ram(view, a, snap) && !snap.in_overworld,
               "ram_reader: movie overlay 88 suppresses overworld");

        // Title overlay suppresses overworld.
        view.active_movie_overlay = -1;
        view.active_main_overlay = 3;
        expect(!read_ie1_overworld_from_ram(view, a, snap) && !snap.in_overworld,
               "ram_reader: title overlay 3 suppresses overworld");

        // Area 0 without map string -> not in overworld.
        view.active_main_overlay = 0;
        write_u8(ram_buf, a.area_id_addr, 0u);
        write_u8(ram_buf, a.place_map_str_addr, 0u);
        expect(!read_ie1_overworld_from_ram(view, a, snap) && !snap.in_overworld,
               "ram_reader: area 0 without map string returns false");
    }

    // Test optional flat-address override path (fx32 20.12 scaling).
    std::fill(ram_buf.begin(), ram_buf.end(), 0);
    Ie1OverworldAddresses custom = ie1_overworld_addresses(Cartridge::Ie1Fr);
    custom.place_map_str_addr = kArm9MainRamBase + 0x1000u;
    custom.player_pos_x_addr = kArm9MainRamBase + 0x1020u;
    custom.player_pos_y_addr = kArm9MainRamBase + 0x1024u;
    custom.player_pos_z_addr = kArm9MainRamBase + 0x1028u;
    custom.player_facing_addr = kArm9MainRamBase + 0x102Cu;
    custom.player_anim_addr = kArm9MainRamBase + 0x102Du;
    custom.player_busy_addr = kArm9MainRamBase + 0x102Eu;

    write_u8(ram_buf, custom.area_id_addr, 2u);
    write_cstr(ram_buf, custom.place_map_str_addr, "mr01b04");
    write_i32(ram_buf, custom.player_pos_x_addr, 51200);   // 12.5
    write_i32(ram_buf, custom.player_pos_y_addr, 4096);    // 1.0
    write_i32(ram_buf, custom.player_pos_z_addr, -29696);  // -7.25
    write_u8(ram_buf, custom.player_facing_addr, 6u);
    write_u8(ram_buf, custom.player_anim_addr, 2u);
    write_u8(ram_buf, custom.player_busy_addr, 1u);

    view.active_main_overlay = 0;
    view.active_movie_overlay = -1;
    Ie1OverworldSnapshot snap;
    expect(read_ie1_overworld_from_ram(view, custom, snap), "ram_reader: custom coords read ok");
    expect(snap.in_overworld && snap.has_coordinates && snap.map_code == "mr01b04" &&
               snap.map_id == id_lower && near_f(snap.x, 12.5f) && near_f(snap.y, 1.0f) &&
               near_f(snap.z, -7.25f) && snap.dir == 6u && snap.anim == 2u && snap.busy,
           "ram_reader: fx32 coordinates, facing, anim, busy decoded accurately");

    // Out-of-bounds coordinate (> kMaxCoordAbs = 100000) degrades safely without crashing.
    custom.coord_scale = 1.0f;
    write_i32(ram_buf, custom.player_pos_x_addr, 500000);
    expect(read_ie1_overworld_from_ram(view, custom, snap) && snap.in_overworld && !snap.has_coordinates,
           "ram_reader: out-of-range coordinate safely ignored");
}

void test_move_throttle() {
    MoveThrottle throttle;

    Ie1OverworldSnapshot s;
    expect(!throttle.should_publish(s, 1000), "throttle: inactive snapshot rejected");

    s.in_overworld = true;
    s.map_id = 0;
    expect(!throttle.should_publish(s, 1000), "throttle: map_id 0 rejected");

    s.map_id = 1;
    s.x = std::numeric_limits<float>::quiet_NaN();
    expect(!throttle.should_publish(s, 1000), "throttle: NaN coordinate rejected");

    s.x = 10.0f;
    s.y = 0.0f;
    s.z = 5.0f;
    s.dir = 1;
    s.anim = 0;
    s.busy = false;
    expect(throttle.should_publish(s, 1000), "throttle: first valid snapshot publishes");
    throttle.mark_published(s, 1000);
    expect(throttle.has_published() && throttle.published_count() == 1, "throttle: state recorded");

    // Big move only 50 ms later -> suppressed by 10 Hz cap (min_interval_ms = 100).
    s.x = 15.0f;
    expect(!throttle.should_publish(s, 1050), "throttle: 10 Hz cap suppresses move at +50 ms");

    // Non-monotonic timestamp -> suppressed safely.
    expect(!throttle.should_publish(s, 900), "throttle: non-monotonic clock suppressed");

    // At +100 ms, jitter within deadband (0.03 <= 0.05) -> suppressed.
    s.x = 10.03f;
    expect(!throttle.should_publish(s, 1100), "throttle: deadband suppresses 0.03 jitter");

    // At +100 ms, move beyond deadband (0.06 > 0.05) -> publishes.
    s.x = 10.06f;
    expect(throttle.should_publish(s, 1100), "throttle: move beyond deadband publishes at +100 ms");
    throttle.mark_published(s, 1100);

    // Standing still at +200 ms -> suppressed.
    expect(!throttle.should_publish(s, 1200), "throttle: standing still suppressed");

    // Facing / anim / busy changes publish on next 10 Hz slot even with zero translation.
    s.dir = 3;
    expect(throttle.should_publish(s, 1200), "throttle: dir change publishes at +100 ms");
    throttle.mark_published(s, 1200);

    s.busy = true;
    expect(!throttle.should_publish(s, 1250), "throttle: busy change waits for 10 Hz slot");
    expect(throttle.should_publish(s, 1300), "throttle: busy change publishes at +100 ms");
    throttle.mark_published(s, 1300);

    // Map transition flushes IMMEDIATELY even 10 ms after last publish!
    s.map_id = 2;
    expect(throttle.should_publish(s, 1310), "throttle: map transition bypasses 10 Hz cap");
    throttle.mark_published(s, 1310);
    expect(throttle.last_map_id() == 2 && throttle.published_count() == 5,
           "throttle: map transition recorded");

    // Standing still: the same position goes out again after keepalive_ms, well inside the
    // other clients' stale timeout, then waits another keepalive_ms.
    static_assert(kMoveKeepAliveMs < kDefaultStalePlayerTimeoutMs, "keepalive inside the stale timeout");
    expect(!throttle.should_publish(s, 1310 + kMoveKeepAliveMs - 1), "throttle: still before keepalive");
    expect(throttle.should_publish(s, 1310 + kMoveKeepAliveMs), "throttle: keepalive resends a still player");
    throttle.mark_published(s, 1310 + kMoveKeepAliveMs);
    expect(!throttle.should_publish(s, 1310 + kMoveKeepAliveMs + 1000), "throttle: keepalive rearmed");

    MoveThrottleConfig no_keepalive;
    no_keepalive.keepalive_ms = 0;
    MoveThrottle quiet(no_keepalive);
    quiet.mark_published(s, 1000);
    expect(!quiet.should_publish(s, 1000 + 60000), "throttle: keepalive 0 never resends");

    // reset() (a new welcome): the next snapshot publishes at once even if nothing changed.
    throttle.reset();
    expect(throttle.should_publish(s, 1310 + kMoveKeepAliveMs + 1), "throttle: publishes at once after reset");
}

void test_hud_sanitization() {
    // ANSI CSI + OSC + control bytes + newlines + French/Italian accents.
    const std::string dirty =
        "  \x1b[31;1mÉquipe\x1b[0m\tRaimon\r\n"
        "\x1b]0;evil-title\x07"
        "café \xE2\x80\xAEœuvre\xE2\x80\x8B naïve — À bientôt!  ";
    const std::string clean = sanitize_hud_text(dirty, 72);
    expect(clean == "Equipe Raimon cafe oeuvre naive - A bientot!",
           "hud_sanitize: strips ANSI/Bidi/ZWJ, folds accents, collapses whitespace");

    // Every byte must be printable 7-bit ASCII (0x20..0x7E).
    for (char c : clean) {
        const unsigned char u = static_cast<unsigned char>(c);
        expect(u >= 0x20u && u <= 0x7Eu, "hud_sanitize: output strictly printable ASCII");
    }

    // Invalid UTF-8 bytes and C0/DEL controls skipped safely.
    const std::string bad_bytes("Hi\x00\x07\x7F\xFF\xFE world", 13);
    expect(sanitize_hud_text(bad_bytes, 32) == "Hi world",
           "hud_sanitize: skips NUL, DEL, and invalid UTF-8");

    // Truncation with ellipsis.
    const std::string long_msg(100, 'A');
    const std::string capped = sanitize_hud_text(long_msg, 20);
    expect(capped.size() == 20 && capped == "AAAAAAAAAAAAAAAAA...",
           "hud_sanitize: caps length with ellipsis");

    expect(sanitize_hud_text("abcdef", 3) == "abc", "hud_sanitize: small cap (<4) truncates cleanly");
    expect(sanitize_hud_text("abcdef", 0).empty(), "hud_sanitize: zero cap returns empty");

    // German low-9 quote, umlauts, eszett, and Spanish characters fold cleanly to ASCII.
    expect(sanitize_hud_text("\xE2\x80\x9E""Fu\xC3\x9F""ball \xC3\xA4\xC3\xB6\xC3\xBC \xC3\x9C""bung\xE2\x80\x9C", 64) ==
               "\"Fussball aou Ubung\"",
           "hud_sanitize: folds German quotes, umlauts, and eszett");
    expect(sanitize_hud_text("\xC2\xA1""Espa\xC3\xB1""a! \xC2\xBF""Listo?", 64) == "!Espana! ?Listo?",
           "hud_sanitize: folds Spanish punctuation and enye");
}

void test_session_controller_mock_wss_and_hud() {
    // 1. Queued state HUD + no premature moves while queued.
    {
        OnlineSessionController ctrl;
        OnlineConfig cfg;
        cfg.server_url = "wss://online.example.org/v1/online/ws";
        cfg.ticket = "iet_NEVER_LEAK_MOCK_SECRET_1";

        OnlineSessionOptions opts;
        opts.bridge_options.keepalive_interval_ms = 0;
        opts.bridge_options.transport_factory = [](const ParsedServerUrl&) {
            return std::make_unique<MockWssTransport>(std::vector<ServerMessage>{
                ServerQueued{3, 10, 200, 200, 45},
            });
        };
        opts.overworld_reader = [](Ie1OverworldSnapshot& out) {
            out.in_overworld = true;
            out.map_id = 1;
            out.x = 5.0f;
            return true;
        };

        expect(ctrl.start("ie1en", cfg, opts), "ctrl queued: start succeeds for ie1en");
        expect(ctrl.cartridge() == Cartridge::Ie1En && ctrl.addresses().bss_shift == -0x560,
               "ctrl queued: version-aware YEEP address table selected");

        bool saw_queued = false;
        const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(2);
        while (std::chrono::steady_clock::now() < deadline) {
            const OnlineTickReport rep = ctrl.tick(1000);
            expect(!rep.move_sent, "ctrl queued: never sends ClientMove before Welcome");
            const OnlineHudState hud = ctrl.hud_state(1000);
            if (hud.state == OnlineState::Queued && hud.queue_position == 3) {
                expect(hud.visible && hud.status_line == "Online: Queue 3/10 (~45s)",
                       "ctrl queued: HUD shows queue badge");
                saw_queued = true;
                break;
            }
            std::this_thread::sleep_for(std::chrono::milliseconds(5));
        }
        expect(saw_queued, "ctrl queued: observed Queued state");
        ctrl.stop();
        expect(!ctrl.is_active() && !ctrl.hud_state(1000).visible,
               "ctrl queued: Dormant and invisible after stop");
    }

    // 2. Connected state, under-16 chat guard, sanitized HUD notices, expiry, and interpolation.
    {
        OnlineSessionController ctrl;
        OnlineConfig cfg;
        cfg.server_url = "wss://online.example.org/v1/online/ws";
        cfg.ticket = "iet_NEVER_LEAK_MOCK_SECRET_2";

        OnlineSessionOptions opts;
        opts.notice_ttl_ms = 3000;
        opts.bridge_options.keepalive_interval_ms = 0;
        opts.bridge_options.transport_factory = [](const ParsedServerUrl&) {
            return std::make_unique<MockWssTransport>(std::vector<ServerMessage>{
                ServerWelcome{"char-u16", "Mark", Cartridge::Ie1It, 4, 2, 12, 200, true},
                ServerPresenceSnapshot{4, 2, {
                    PlayerPresence{"char-peer", "Axel", Cartridge::Ie1Fr, 4, 2, 0.0f, 0.0f, 0.0f, 1, 0, false},
                }},
            });
        };

        expect(ctrl.start("YEEI", cfg, opts), "ctrl u16: start succeeds for YEEI");

        const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(2);
        while (std::chrono::steady_clock::now() < deadline &&
               (!ctrl.is_welcomed() || ctrl.tracker().count() == 0)) {
            ctrl.tick(1000);
            std::this_thread::sleep_for(std::chrono::milliseconds(5));
        }
        expect(ctrl.is_welcomed(), "ctrl u16: welcomed");
        expect(ctrl.chat_restricted_by_age(), "ctrl u16: age restriction tracked");
        expect(ctrl.channel_id() == 2 && ctrl.map_id() == 4, "ctrl u16: channel and map synced");

        // Under-16 chat restriction defense-in-depth (Decision 0012).
        expect(!ctrl.send_chat(ChatChannelGlobal{}, "hi"), "ctrl u16: global chat blocked under 16");
        expect(!ctrl.send_chat(ChatChannelPrivate{"char-peer"}, "hi"),
               "ctrl u16: private chat blocked under 16");
        expect(ctrl.send_chat(ChatChannelLocal{4}, "hi"), "ctrl u16: local chat allowed");
        expect(ctrl.send_chat(ChatChannelLanguage{"it"}, "ciao"), "ctrl u16: language chat allowed");

        // Apply deterministic server messages to verify HUD notice + interpolation + expiry.
        ServerChatMessage chat;
        chat.id = "c1";
        chat.channel = ChatChannelLanguage{"fr"};
        chat.from_character_id = "char-peer";
        chat.from_name = "Éric";
        chat.text = "\x1b[32mAllons-y!\x1b[0m\nSuper!";
        ctrl.apply_server_message(chat, 2000);

        const OnlineHudState h1 = ctrl.hud_state(2500);
        expect(h1.visible && h1.status_line == "Online Ch 2 | 1 nearby",
               "ctrl u16: status badge shows channel and nearby count");
        expect(h1.notice_line == "[FR] Eric: Allons-y! Super!",
               "ctrl u16: chat toast sanitized cleanly");

        // After TTL (2000 + 3000 = 5000), notice expires cleanly.
        const OnlineHudState h2 = ctrl.hud_state(5000);
        expect(h2.notice_line.empty(), "ctrl u16: notice expires at TTL");

        // Remote player interpolation through tick().
        ServerPlayerMoved moved;
        moved.presence = PlayerPresence{"char-peer", "Axel", Cartridge::Ie1Fr, 4, 2, 10.0f, 0.0f, 0.0f, 2, 1, false};
        ctrl.apply_server_message(moved, 2100);
        ctrl.tick(2150);  // Halfway through 100 ms default/clamped window (2100 - 1000 clamped to 250 ms -> 50/250 = 0.2)
        const RemotePlayerState* peer = ctrl.tracker().find("char-peer");
        expect(peer != nullptr && peer->render_x > 0.0f && peer->render_x < 10.0f,
               "ctrl u16: remote peer smoothly interpolated mid-window");
        ctrl.tick(2400);
        peer = ctrl.tracker().find("char-peer");
        expect(peer != nullptr && near_f(peer->render_x, 10.0f),
               "ctrl u16: remote peer reaches target position");

        // Gateway notice / room / match / party / trade notices all produce sanitized HUD lines.
        ctrl.apply_server_message(ServerError{"rate_limit", "Slow down\x1b[31m!"}, 3000);
        expect(ctrl.hud_state(3001).notice_line == "Notice: Slow down!",
               "ctrl u16: ServerError sanitized into HUD notice");

        ctrl.apply_server_message(ServerRoomJoined{"r1", "ABC123", RoomKind::FriendlyMatch, "char-u16", {"char-u16"}, 2}, 3100);
        expect(ctrl.hud_state(3101).notice_line == "Room ABC123 joined", "ctrl u16: room notice");
        {
            const auto hud = ctrl.hud_state(3101);
            expect(hud.notice_text && std::string(hud.notice_text) == "Room %s joined" && hud.notice_args.size() == 1 &&
                       fill_notice("Salon %s rejoint", hud.notice_args) == "Salon ABC123 rejoint",
                   "ctrl u16: a notice can be shown in another language");
        }
        // A name with %s stays a name (the notice of a new member of the group).
        ctrl.apply_server_message(ServerPartyUpdated{"p1", "char-u16", {{"char-u16", "Local"}}}, 3150);
        ctrl.apply_server_message(ServerPartyUpdated{"p1", "char-u16", {{"char-u16", "Local"}, {"char-peer", "Ax%sel"}}}, 3155);
        expect(fill_notice("%s est l\xC3\xA0", ctrl.hud_state(3156).notice_args) == "Ax%sel est l\xC3\xA0",
               "ctrl u16: a name with %s stays a name");
        expect(fill_notice("%s et %s", {"A"}) == "A et ", "fill_notice: missing argument");
        ctrl.apply_server_message(ServerError{"rate_limit", "Slow down"}, 3160);
        expect(!ctrl.hud_state(3161).notice_text && ctrl.hud_state(3161).notice_args.empty(),
               "ctrl u16: the server's own text has no translation");

        // An invitation waits for its answer (a card, not a line that goes away); the same group
        // asking again keeps one, and only the last few groups are kept.
        ctrl.apply_server_message(ServerPartyInvited{"p2", "char-peer", "Ax\x1b[31mel"}, 3200);
        ctrl.apply_server_message(ServerPartyInvited{"p2", "char-peer", "Axel"}, 3210);
        expect(ctrl.party_invites().size() == 1 && ctrl.party_invites()[0].from_name == "Axel" &&
                   ctrl.party_invites()[0].at_ms == 3210,
               "ctrl u16: one invitation per group");
        for (int i = 0; i < 9; i++) ctrl.apply_server_message(ServerPartyInvited{"q" + std::to_string(i), "char-peer", "Axel"}, 3220);
        expect(ctrl.party_invites().size() == kMaxPartyInvites && ctrl.party_invites().back().party_id == "q8",
               "ctrl u16: the oldest invitations go first");
        ctrl.apply_server_message(ServerPartyDisbanded{"q8", "disbanded"}, 3230);
        expect(ctrl.party_invites().size() == kMaxPartyInvites - 1, "ctrl u16: the invitation of a group that is over goes away");
        expect(ctrl.party().active() && ctrl.party().members.size() == 2, "ctrl u16: another group's end leaves mine");
        ctrl.apply_server_message(ServerPartyUpdated{"p1", "char-peer", {{"char-peer", "Axel"}}}, 3240);
        expect(!ctrl.party().active(), "ctrl u16: no longer a member, no longer a group");
        ctrl.apply_server_message(ServerError{"party_full", "The party is full"}, 3250);
        expect(ctrl.hud_state(3251).notice_text && std::string(ctrl.hud_state(3251).notice_text) == "The group is full",
               "ctrl u16: a refusal with a text of ours is translated");

        ctrl.apply_server_message(ServerTradeCompleted{"t1", {}}, 3300);
        expect(ctrl.hud_state(3301).notice_line == "Trade completed", "ctrl u16: trade completed notice");

        // Chat moderation: refused messages and mutes become a translated card, not a raw notice.
        expect(parse_mute_minutes("Automatic mute for 15 minutes: 5 messages blocked by the chat filter within 10 minutes.") == 15,
               "moderation: auto mute minutes parsed");
        expect(parse_mute_minutes("Automatic mute for 1440 minutes: x") == 1440, "moderation: 24 h mute parsed");
        expect(parse_mute_minutes("Your account is currently muted") == -1, "moderation: no duration in plain mute");
        expect(parse_mute_minutes("Automatic mute for minutes") == -1, "moderation: no digits rejected");
        expect(parse_mute_minutes("Automatic mute for 15 seconds") == -1, "moderation: other unit rejected");
        expect(chat_moderation_of("profanity_blocked") == ChatModeration::Blocked &&
                   chat_moderation_of("links_not_allowed") == ChatModeration::LinkBlocked &&
                   chat_moderation_of("muted") == ChatModeration::Muted &&
                   chat_moderation_of("chat_rate_limited") == ChatModeration::RateLimited &&
                   chat_moderation_of("chat_restricted_under_16") == ChatModeration::RestrictedUnder16 &&
                   chat_moderation_of("rate_limit") == ChatModeration::None,
               "moderation: gateway codes mapped");

        ctrl.apply_server_message(ServerError{"profanity_blocked", "Message blocked by moderation filter"}, 4000);
        const OnlineHudState m1 = ctrl.hud_state(4000 + kChatModerationNoticeMs / 2);
        expect(m1.chat_moderation == ChatModeration::Blocked && near_f(m1.chat_moderation_shown, 1.0f) &&
                   m1.mute_remaining_secs == -1,
               "moderation: filter refusal shows the Blocked card");
        expect(m1.notice_line.find("moderation filter") == std::string::npos,
               "moderation: server English text not shown as raw notice");
        expect(ctrl.hud_state(4000 + kChatModerationNoticeMs).chat_moderation == ChatModeration::None,
               "moderation: card expires");

        ctrl.apply_server_message(
            ServerError{"muted", "Automatic mute for 15 minutes: 5 messages blocked by the chat filter within 10 minutes."},
            20000);
        const OnlineHudState m2 = ctrl.hud_state(21000);
        expect(m2.chat_moderation == ChatModeration::Muted && m2.mute_remaining_secs == 15 * 60 - 1,
               "moderation: mute card with the time left");
        // A later plain "muted" refusal keeps the known end of the mute.
        ctrl.apply_server_message(ServerError{"muted", "Your account is currently muted"}, 320000);
        const OnlineHudState m3 = ctrl.hud_state(320000);
        expect(m3.chat_moderation == ChatModeration::Muted && m3.mute_remaining_secs == (920000 - 320000) / 1000,
               "moderation: plain mute refusal shows the remaining time");
        expect(ctrl.hud_state(920000).mute_remaining_secs == -1, "moderation: no time left once the mute is over");

        // Structured fields from the server come before the English text.
        expect(mute_secs_until("2026-12-21T10:15:00Z", 1797847200) == 900, "moderation: RFC 3339 end parsed");
        expect(mute_secs_until("2026-12-21T11:15:00+01:00", 1797847200) == 900, "moderation: offset applied");
        expect(mute_secs_until("2026-12-21T10:14:59.250Z", 1797847200) == 900, "moderation: fraction rounds up");
        expect(mute_secs_until("2026-12-21T09:00:00Z", 1797847200) == 0, "moderation: past end gives 0");
        expect(mute_secs_until("2026-12-21 10:15:00", 1797847200) == -1 && mute_secs_until("soon", 0) == -1 &&
                   mute_secs_until("2026-13-01T00:00:00Z", 0) == -1 && mute_secs_until("2026-12-21T10:15:00Zx", 0) == -1,
               "moderation: malformed dates rejected");

        ServerError with_secs{"muted", "Automatic mute for 15 minutes: 5 messages blocked"};
        with_secs.retry_after_secs = 3600;  // The field wins over the 15 minutes of the text.
        with_secs.muted_until = "2000-01-01T00:00:00Z";
        ctrl.apply_server_message(with_secs, 1000000);
        const OnlineHudState s1 = ctrl.hud_state(1000000);
        expect(s1.chat_moderation == ChatModeration::Muted && s1.mute_remaining_secs == 3600 && !s1.mute_permanent,
               "moderation: retry_after_secs preferred over muted_until and the text");

        // A moderator's mute: no length in the text, only the end date.
        ServerError until_only{"muted", "Your account is currently muted"};
        until_only.muted_until = "2999-01-01T00:00:00Z";
        ctrl.apply_server_message(until_only, 1100000);
        const OnlineHudState s2 = ctrl.hud_state(1100000);
        expect(s2.mute_remaining_secs > 3600 && uint64_t(s2.mute_remaining_secs) <= kMaxMuteSecs,
               "moderation: muted_until used when retry_after_secs is absent");

        ServerError forever{"muted", "Your account is currently muted"};
        forever.permanent = true;
        ctrl.apply_server_message(forever, 1200000);
        const OnlineHudState s3 = ctrl.hud_state(1200000);
        expect(s3.chat_moderation == ChatModeration::Muted && s3.mute_permanent && s3.mute_remaining_secs == -1,
               "moderation: permanent mute has no countdown");
        // A plain refusal keeps the permanent mute; a timed one replaces it.
        ctrl.apply_server_message(ServerError{"muted", "Your account is currently muted"}, 1300000);
        expect(ctrl.hud_state(1300000).mute_permanent, "moderation: plain refusal keeps permanent");
        ServerError timed{"muted", "Your account is currently muted"};
        timed.retry_after_secs = 60;
        ctrl.apply_server_message(timed, 1400000);
        const OnlineHudState s4 = ctrl.hud_state(1400000);
        expect(!s4.mute_permanent && s4.mute_remaining_secs == 60, "moderation: timed mute replaces permanent");

        ctrl.stop();
    }
}

struct MockHooksPvpState {
    std::mutex mu;
    std::vector<ClientMessage> received;
    uint64_t server_seq = 0;
    uint64_t last_ack_seq = 0;
    uint64_t rng_seed = 0x55AA112233447788ULL;
    std::string match_id = "hooks-pvp-53";
    MatchPhase phase = MatchPhase::Warmup;
    uint8_t score_home = 0;
    uint8_t score_away = 0;
    uint32_t tick = 0;
    bool drop_on_seq_2 = true;
    bool dropped_once = false;
    bool reconnect_seen = false;
    bool replayed_seq_2_seen = false;
    bool spectate_left_seen = false;
};

class MockHooksPvpTransport final : public OnlineTransport {
public:
    MockHooksPvpTransport(std::shared_ptr<MockHooksPvpState> srv, bool send_challenge)
        : srv_(std::move(srv)), send_challenge_(send_challenge) {}

    bool connect(const ParsedServerUrl&, uint32_t) override {
        connected_.store(true, std::memory_order_release);
        return true;
    }

    void close() override { connected_.store(false, std::memory_order_release); }
    bool is_connected() const override { return connected_.load(std::memory_order_acquire); }

    void inject_server_message(const ServerMessage& msg) {
        std::lock_guard<std::mutex> lk(io_mu_);
        queue_server_msg_locked(msg);
    }

    TransportIoResult read_nonblocking(uint8_t* buf, size_t cap, size_t& out_bytes) override {
        out_bytes = 0;
        if (!is_connected()) return TransportIoResult::Closed;
        std::lock_guard<std::mutex> lk(io_mu_);
        if (s2c_off_ >= s2c_.size()) {
            if (close_when_drained_) {
                connected_.store(false, std::memory_order_release);
                return TransportIoResult::Closed;
            }
            return TransportIoResult::WouldBlock;
        }
        const size_t n = std::min(cap, s2c_.size() - s2c_off_);
        std::memcpy(buf, s2c_.data() + s2c_off_, n);
        s2c_off_ += n;
        out_bytes = n;
        return TransportIoResult::Ok;
    }

    TransportIoResult write_nonblocking(const uint8_t* buf, size_t len, size_t& out_bytes) override {
        out_bytes = 0;
        if (!is_connected()) return TransportIoResult::Disconnected;
        std::lock_guard<std::mutex> lk(io_mu_);
        out_bytes = len;
        if (!handshake_done_) {
            c2s_hdr_.append(reinterpret_cast<const char*>(buf), len);
            const size_t sep = c2s_hdr_.find("\r\n\r\n");
            if (sep == std::string::npos) return TransportIoResult::Ok;
            const std::string key_prefix = "Sec-WebSocket-Key: ";
            const size_t kpos = c2s_hdr_.find(key_prefix);
            if (kpos == std::string::npos) return TransportIoResult::Disconnected;
            const size_t kend = c2s_hdr_.find("\r\n", kpos);
            const std::string key =
                c2s_hdr_.substr(kpos + key_prefix.size(), kend - (kpos + key_prefix.size()));
            const std::string resp =
                "HTTP/1.1 101 Switching Protocols\r\n"
                "Upgrade: websocket\r\n"
                "Connection: Upgrade\r\n"
                "Sec-WebSocket-Accept: " + ws_compute_accept_key(key) + "\r\n\r\n";
            s2c_.insert(s2c_.end(), resp.begin(), resp.end());
            handshake_done_ = true;
            const size_t body_off = sep + 4;
            if (body_off < c2s_hdr_.size()) {
                c2s_decoder_.append(reinterpret_cast<const uint8_t*>(c2s_hdr_.data() + body_off),
                                    c2s_hdr_.size() - body_off);
            }
        } else {
            c2s_decoder_.append(buf, len);
        }

        while (true) {
            WsFrame f;
            if (c2s_decoder_.next_frame(f) != WsDecodeStatus::FrameReady) break;
            if (f.opcode == WsOpcode::Close) {
                connected_.store(false, std::memory_order_release);
                break;
            }
            if (f.opcode != WsOpcode::Text) continue;
            const std::string_view text(reinterpret_cast<const char*>(f.payload.data()), f.payload.size());
            ClientMessage cli;
            if (decode_client_message(text, cli)) {
                handle_client_msg_locked(cli);
            }
        }
        return TransportIoResult::Ok;
    }

    bool poll_ready(uint32_t timeout_ms, bool) override {
        {
            std::lock_guard<std::mutex> lk(io_mu_);
            if (s2c_off_ < s2c_.size() || close_when_drained_) return true;
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(std::min<uint32_t>(timeout_ms, 5)));
        return false;
    }

private:
    MatchSessionSnapshot make_snapshot_locked() const {
        MatchSessionSnapshot s;
        s.match_id = srv_->match_id;
        s.rng_seed = srv_->rng_seed;
        s.mode = MatchMode::Ranked;
        s.rated = true;
        s.home_character_id = "char-home";
        s.home_name = "Mark";
        s.home_cartridge = Cartridge::Ie1Fr;
        s.away_character_id = "char-away";
        s.away_name = "Axel";
        s.away_cartridge = Cartridge::Ie1En;
        s.phase = srv_->phase;
        s.score_home = srv_->score_home;
        s.score_away = srv_->score_away;
        s.tick = srv_->tick;
        s.home_connected = true;
        s.away_connected = true;
        s.started_at_ms = 1797474000000LL;
        return s;
    }

    void queue_server_msg_locked(const ServerMessage& msg) {
        std::string json;
        if (encode_server_message(msg, json)) {
            ws_encode_frame(WsOpcode::Text,
                            reinterpret_cast<const uint8_t*>(json.data()),
                            json.size(),
                            false,
                            nullptr,
                            s2c_);
        }
    }

    void handle_client_msg_locked(const ClientMessage& cli) {
        std::lock_guard<std::mutex> slk(srv_->mu);
        srv_->received.push_back(cli);

        if (std::holds_alternative<ClientHello>(cli)) {
            queue_server_msg_locked(
                ServerWelcome{"char-home", "Mark", Cartridge::Ie1Fr, 1, 1, 2, 200, false});
            if (send_challenge_) {
                queue_server_msg_locked(
                    ServerMatchChallenged{"ch-hooks-1", "char-away", "Axel", Cartridge::Ie1En});
            }
            return;
        }
        if (const auto* resp = std::get_if<ClientMatchChallengeRespond>(&cli)) {
            if (resp->accept) {
                queue_server_msg_locked(
                    ServerMatchSessionStarted{make_snapshot_locked(), MatchSide::Home});
            } else {
                queue_server_msg_locked(ServerMatchChallengeDeclined{resp->challenge_id, "char-home"});
            }
            return;
        }
        if (const auto* mf = std::get_if<ClientMatchFrame>(&cli)) {
            if (srv_->drop_on_seq_2 && !srv_->dropped_once && mf->frame.seq == 2) {
                srv_->dropped_once = true;
                close_when_drained_ = true;
                return;
            }
            if (srv_->dropped_once && mf->frame.seq == 2) {
                srv_->replayed_seq_2_seen = true;
            }
            srv_->last_ack_seq = std::max(srv_->last_ack_seq, mf->frame.seq);
            srv_->tick = std::max(srv_->tick, mf->frame.tick);
            ++srv_->server_seq;
            queue_server_msg_locked(
                ServerMatchFrameAck{mf->frame.match_id, mf->frame.seq, srv_->server_seq, mf->frame.tick});
            if (mf->frame.tick == 60) {
                ++srv_->server_seq;
                MatchFrame opp{mf->frame.match_id, 1, 60, 0x0008u, 110, 70,
                               MatchActionKind::Input, mf->frame.state_hash};
                queue_server_msg_locked(ServerMatchFrameRelayed{
                    mf->frame.match_id, "char-away", MatchSide::Away, srv_->server_seq, opp});
            }
            return;
        }
        if (const auto* g = std::get_if<ClientMatchGoalEvent>(&cli)) {
            if (g->scorer_side == MatchSide::Home) {
                ++srv_->score_home;
            } else {
                ++srv_->score_away;
            }
            queue_server_msg_locked(ServerMatchScoreUpdated{
                g->match_id, g->tick, srv_->score_home, srv_->score_away, g->scorer_side});
            return;
        }
        if (const auto* ph = std::get_if<ClientMatchPhaseEvent>(&cli)) {
            srv_->phase = ph->next_phase;
            queue_server_msg_locked(ServerMatchPhaseChanged{ph->match_id, ph->tick, ph->next_phase});
            if (ph->next_phase == MatchPhase::Finished) {
                queue_server_msg_locked(
                    ServerMatchCompleted{ph->match_id, MatchStatus::Completed, 16, 1016});
            }
            return;
        }
        if (const auto* rc = std::get_if<ClientMatchReconnect>(&cli)) {
            if (rc->match_id == srv_->match_id) {
                srv_->reconnect_seen = true;
                queue_server_msg_locked(
                    ServerMatchReconnected{make_snapshot_locked(), MatchSide::Home, srv_->last_ack_seq});
            }
            return;
        }
        if (const auto* sp = std::get_if<ClientMatchSpectate>(&cli)) {
            MatchSessionSnapshot snap = make_snapshot_locked();
            snap.match_id = sp->match_id;
            snap.phase = MatchPhase::SecondHalf;
            snap.score_home = 2;
            snap.score_away = 1;
            queue_server_msg_locked(ServerMatchSpectateStarted{snap});
            ++srv_->server_seq;
            queue_server_msg_locked(ServerMatchFrameRelayed{
                sp->match_id, "char-away", MatchSide::Away, srv_->server_seq,
                MatchFrame{sp->match_id, 1, 20, 0x04u, 80, 60, MatchActionKind::Input, std::nullopt}});
            return;
        }
        if (const auto* lsp = std::get_if<ClientMatchLeaveSpectate>(&cli)) {
            srv_->spectate_left_seen = true;
            queue_server_msg_locked(ServerMatchSpectateEnded{lsp->match_id, "left_spectate"});
            return;
        }
    }

    std::shared_ptr<MockHooksPvpState> srv_;
    bool send_challenge_ = false;
    std::atomic<bool> connected_{false};
    std::mutex io_mu_;
    bool handshake_done_ = false;
    bool close_when_drained_ = false;
    std::string c2s_hdr_;
    WsFrameDecoder c2s_decoder_{kMaxWsFrameBytes, false};
    std::vector<uint8_t> s2c_;
    size_t s2c_off_ = 0;
};

void test_realtime_pvp_hooks_and_ram_checkpoint() {
    // 1. Bounds-checked compute_ie1_ram_match_hash().
    std::vector<uint8_t> ram_buf(kArm9MainRamSize, 0);
    constexpr uint32_t kSliceAddr = kArm9MainRamBase + 0x100u;
    for (size_t i = 0; i < 32; ++i) {
        ram_buf[0x100u + i] = static_cast<uint8_t>(0xA0u + i);
    }
    const Arm9RamView ram_view{ram_buf.data(), ram_buf.size(), 0, -1};
    const Arm9RamView null_view{};

    uint64_t h1 = 0, h2 = 0, h_meta = 0;
    expect(compute_ie1_ram_match_hash(ram_view, kSliceAddr, 32, 0x55AA112233447788ULL, 60,
                                      MatchPhase::FirstHalf, 0, 0, h1),
           "pvp_hooks: valid ARM9 RAM checkpoint hash succeeds");
    const uint64_t expected_h1 = compute_match_state_hash(
        0x55AA112233447788ULL, 60, MatchPhase::FirstHalf, 0, 0, ram_buf.data() + 0x100u, 32);
    expect(h1 == expected_h1, "pvp_hooks: ARM9 RAM checkpoint hash matches core FNV-1a");

    // 1-bit flip sensitivity.
    ram_buf[0x100u + 7] ^= 0x01u;
    expect(compute_ie1_ram_match_hash(ram_view, kSliceAddr, 32, 0x55AA112233447788ULL, 60,
                                      MatchPhase::FirstHalf, 0, 0, h2) && h2 != h1,
           "pvp_hooks: 1-bit RAM change alters checkpoint digest");
    ram_buf[0x100u + 7] ^= 0x01u;

    // Zero-len metadata-only succeeds even with null RAM view.
    expect(compute_ie1_ram_match_hash(null_view, 0, 0, 99, 60, MatchPhase::FirstHalf, 1, 2, h_meta) &&
               h_meta == compute_match_state_hash(99, 60, MatchPhase::FirstHalf, 1, 2, nullptr, 0),
           "pvp_hooks: zero-len metadata-only hash succeeds");

    // OOB / invalid ranges cleanly rejected.
    uint64_t h_bad = 0;
    expect(!compute_ie1_ram_match_hash(ram_view, kArm9MainRamBase - 1u, 16, 1, 60,
                                       MatchPhase::FirstHalf, 0, 0, h_bad),
           "pvp_hooks: rejects addr below ARM9 RAM base");
    expect(!compute_ie1_ram_match_hash(ram_view, kArm9MainRamEnd - 4u, 16, 1, 60,
                                       MatchPhase::FirstHalf, 0, 0, h_bad),
           "pvp_hooks: rejects range straddling ARM9 RAM end");
    expect(!compute_ie1_ram_match_hash(null_view, kSliceAddr, 16, 1, 60,
                                       MatchPhase::FirstHalf, 0, 0, h_bad),
           "pvp_hooks: rejects null RAM view when len > 0");

    // 2. Full OnlineSessionController PvP lifecycle with overworld suppression & reconnect replay.
    auto srv = std::make_shared<MockHooksPvpState>();
    MockHooksPvpTransport* raw_tr = nullptr;
    std::mutex tr_mu;

    float fake_x = 1.0f;
    uint32_t fake_map = 10;

    auto make_bridge_opts = [&](bool send_challenge) {
        OnlineBridgeOptions bo;
        bo.keepalive_interval_ms = 0;
        bo.transport_factory = [&, send_challenge](const ParsedServerUrl&) {
            auto t = std::make_unique<MockHooksPvpTransport>(srv, send_challenge);
            std::lock_guard<std::mutex> lk(tr_mu);
            raw_tr = t.get();
            return t;
        };
        return bo;
    };

    OnlineSessionOptions opts;
    opts.notice_ttl_ms = 5000;
    opts.bridge_options = make_bridge_opts(true);
    opts.overworld_reader = [&](Ie1OverworldSnapshot& out) {
        out.in_overworld = true;
        out.map_id = fake_map;
        out.x = fake_x;
        out.has_coordinates = true;
        return true;
    };

    OnlineSessionController ctrl;
    OnlineConfig cfg;
    cfg.server_url = "wss://online.example.org/v1/online/ws";
    cfg.ticket = "iet_NEVER_LEAK_MOCK_SECRET_PVP";

    expect(ctrl.start("YEEF", cfg, opts), "pvp_hooks: start succeeds");

    uint64_t sim_ms = 1000;
    auto wait_tick = [&](auto pred, int timeout_ms = 3000) -> bool {
        const auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(timeout_ms);
        while (std::chrono::steady_clock::now() < deadline) {
            ctrl.tick(ram_view, sim_ms);
            if (pred()) return true;
            sim_ms += 10;
            std::this_thread::sleep_for(std::chrono::milliseconds(5));
        }
        ctrl.tick(ram_view, sim_ms);
        return pred();
    };

    expect(wait_tick([&]() {
               return ctrl.is_welcomed() && ctrl.pending_match_challenge().has_value();
           }),
           "pvp_hooks: welcomed and received challenge");
    // Each answer to a challenge is given once; a message about somebody else's is not one.
    expect(ctrl.challenge_player("char-away"), "pvp_hooks: challenge sent");
    ctrl.apply_server_message(ServerMatchChallengeDeclined{"ch-other", "char-else", "left"}, sim_ms);
    expect(!ctrl.take_challenge_refusal().has_value(), "pvp_hooks: another player's challenge is not an answer");
    ctrl.apply_server_message(ServerMatchChallengeDeclined{"ch-mine", "char-away", std::nullopt}, sim_ms);
    expect(ctrl.take_challenge_refusal() == "", "pvp_hooks: refused");
    expect(!ctrl.take_challenge_refusal().has_value(), "pvp_hooks: said once");
    ctrl.apply_server_message(ServerMatchChallengeDeclined{"ch-mine", "char-away", "left"}, sim_ms);
    expect(!ctrl.take_challenge_refusal().has_value(), "pvp_hooks: no challenge, no answer");
    expect(ctrl.challenge_player("char-away"), "pvp_hooks: challenge sent again");
    ServerError busy;
    busy.code = "player_busy";
    ctrl.apply_server_message(busy, sim_ms);
    expect(ctrl.take_challenge_refusal() == "player_busy", "pvp_hooks: the server's refusal is the answer");
    expect(ctrl.challenge_player("char-away"), "pvp_hooks: challenged again");
    busy.code = "rate_limited";
    ctrl.apply_server_message(busy, sim_ms);
    expect(ctrl.take_challenge_refusal() == "rate_limited", "pvp_hooks: asked too often is an answer too");
    expect(ctrl.hud_state(sim_ms).notice_line.empty(), "pvp_hooks: and not a notice of the badge as well");

    // Verify all 6 language channel tags (en, fr, it, es, de, ja).
    const char* langs[] = {"en", "fr", "it", "es", "de", "ja"};
    const char* tags[] = {"[EN]", "[FR]", "[IT]", "[ES]", "[DE]", "[JA]"};
    for (size_t i = 0; i < 6; ++i) {
        ServerChatMessage cm;
        cm.id = "lang-" + std::to_string(i);
        cm.channel = ChatChannelLanguage{langs[i]};
        cm.from_character_id = "char-away";
        cm.from_name = "Axel";
        cm.text = "Hi";
        ctrl.apply_server_message(cm, sim_ms);
        expect(ctrl.hud_state(sim_ms).notice_line == std::string(tags[i]) + " Axel: Hi",
               "pvp_hooks: language chat tag matches for all 6 languages");
    }

    // Accept challenge -> match live -> overworld ClientMove suppressed!
    expect(ctrl.respond_match_challenge("ch-hooks-1", true), "pvp_hooks: accept challenge");
    expect(wait_tick([&]() { return ctrl.match_state().is_participant(); }),
           "pvp_hooks: MatchSessionStarted applied");
    {
        const OnlineHudState h = ctrl.hud_state(sim_ms);
        expect(h.in_match && !h.match_spectating && h.status_line == "PvP 0-0 | warmup",
               "pvp_hooks: HUD switched to PvP scoreboard");
    }

    sim_ms += 500;
    fake_x = 99.0f;
    fake_map = 25;
    const OnlineTickReport suppressed_rep = ctrl.tick(ram_view, sim_ms);
    expect(!suppressed_rep.move_sent, "pvp_hooks: overworld ClientMove suppressed during active PvP match");

    // Advance phase to FirstHalf.
    expect(ctrl.send_match_phase(10, MatchPhase::FirstHalf), "pvp_hooks: Warmup -> FirstHalf");
    expect(wait_tick([&]() { return ctrl.match_state().phase == MatchPhase::FirstHalf; }),
           "pvp_hooks: phase reached FirstHalf");

    // OOB RAM pointer rejected without consuming local_seq!
    expect(!ctrl.send_match_frame(60, 0x000F, 999, 888, MatchActionKind::Hissatsu,
                                  &ram_view, kArm9MainRamEnd - 4u, 32),
           "pvp_hooks: OOB RAM checkpoint rejected");
    expect(ctrl.match_state().local_seq == 0, "pvp_hooks: rejected frame did not advance local_seq");

    // Valid tick 60 frame with RAM slice -> clamped stylus (255, 191) + exact FNV-1a checkpoint hash.
    expect(ctrl.send_match_frame(60, 0x000F, 999, 888, MatchActionKind::Hissatsu,
                                 &ram_view, kSliceAddr, 32),
           "pvp_hooks: valid tick 60 RAM checkpoint frame sent");
    expect(wait_tick([&]() {
               const auto ms = ctrl.match_state();
               return ms.last_ack_seq == 1 && ms.relayed_frames_received == 1;
           }),
           "pvp_hooks: ack seq 1 and opponent relayed frame received");

    RelayedMatchFrame opp_frame;
    expect(ctrl.poll_relayed_match_frame(opp_frame) && opp_frame.side == MatchSide::Away &&
               opp_frame.frame.state_hash.has_value() && *opp_frame.frame.state_hash == expected_h1,
           "pvp_hooks: polled opponent relayed frame carrying matching state_hash");

    // Send seq 2 -> mock drops socket -> reconnect_session() auto-resumes & replays unacked seq 2!
    expect(ctrl.send_match_frame(61, 0x0002, 50, 40), "pvp_hooks: send seq 2 before drop");
    expect(wait_tick([&]() { return ctrl.state() == OnlineState::Disconnected; }),
           "pvp_hooks: observed transport disconnect");
    expect(!ctrl.send_match_frame(62, 0x0003, 50, 40),
           "pvp_hooks: send_match_frame refused while transport disconnected");

    OnlineConfig recon_cfg = cfg;
    recon_cfg.ticket = "iet_NEVER_LEAK_MOCK_SECRET_PVP";
    expect(ctrl.reconnect_session(recon_cfg, make_bridge_opts(false)),
           "pvp_hooks: reconnect_session succeeded");
    expect(wait_tick([&]() {
               std::lock_guard<std::mutex> lk(srv->mu);
               return srv->reconnect_seen && srv->replayed_seq_2_seen &&
                      ctrl.match_state().last_ack_seq == 2;
           }),
           "pvp_hooks: reconnect_session sent MatchReconnect and replayed unacked seq 2");

    // Goal + OPP DC + Desync Warning + Opponent Reconnect + Finish!
    expect(ctrl.send_match_goal(120, MatchSide::Home), "pvp_hooks: send goal");
    expect(wait_tick([&]() { return ctrl.match_state().score_home == 1; }),
           "pvp_hooks: score updated to 1-0");
    expect(ctrl.hud_state(sim_ms).notice_line == "GOAL! 1-0", "pvp_hooks: goal HUD toast");

    {
        std::lock_guard<std::mutex> lk(tr_mu);
        if (raw_tr) {
            raw_tr->inject_server_message(
                ServerMatchPlayerDisconnected{srv->match_id, "char-away", MatchSide::Away, 30});
            raw_tr->inject_server_message(
                ServerMatchDesyncWarning{srv->match_id, 180, 1, 3, false});
        }
    }
    expect(wait_tick([&]() {
               const auto ms = ctrl.match_state();
               return ms.opponent_disconnected && ms.desync_warning_count == 1;
           }),
           "pvp_hooks: opponent disconnect and desync warning applied");
    {
        const OnlineHudState h = ctrl.hud_state(sim_ms);
        expect(h.match_opponent_disconnected && h.match_desync_warnings == 1 &&
                   h.status_line == "PvP 1-0 | first_half | OPP DC" &&
                   h.notice_line == "Sync check mismatch (1/3)",
               "pvp_hooks: OPP DC badge and desync notice rendered");
    }

    {
        std::lock_guard<std::mutex> lk(tr_mu);
        if (raw_tr) {
            raw_tr->inject_server_message(
                ServerMatchPlayerReconnected{srv->match_id, "char-away", MatchSide::Away});
        }
    }
    expect(wait_tick([&]() { return !ctrl.match_state().opponent_disconnected; }),
           "pvp_hooks: opponent reconnected cleared OPP DC");

    expect(ctrl.send_match_phase(180, MatchPhase::HalfTime), "pvp_hooks: FirstHalf -> HalfTime");
    expect(wait_tick([&]() { return ctrl.match_state().phase == MatchPhase::HalfTime; }),
           "pvp_hooks: phase HalfTime");
    expect(ctrl.send_match_phase(181, MatchPhase::SecondHalf), "pvp_hooks: HalfTime -> SecondHalf");
    expect(wait_tick([&]() { return ctrl.match_state().phase == MatchPhase::SecondHalf; }),
           "pvp_hooks: phase SecondHalf");
    expect(ctrl.send_match_phase(300, MatchPhase::Finished), "pvp_hooks: SecondHalf -> Finished");
    expect(wait_tick([&]() {
               const auto ms = ctrl.match_state();
               return ms.completed && !ms.active && ms.elo_delta == 16;
           }),
           "pvp_hooks: match completed");
    expect(ctrl.hud_state(sim_ms).notice_line == "Match completed (Elo +16)",
           "pvp_hooks: completion notice rendered");

    // Overworld ClientMove resumes immediately after match ends!
    sim_ms += 500;
    fake_x = 123.0f;
    const OnlineTickReport resumed_rep = ctrl.tick(ram_view, sim_ms);
    expect(resumed_rep.move_sent, "pvp_hooks: overworld ClientMove resumes after match completion");

    // Spectator mode -> Spec HUD -> read-only guard -> leave spectate.
    expect(ctrl.spectate_match("hooks-spec-7"), "pvp_hooks: spectate_match sent");
    expect(wait_tick([&]() {
               const auto ms = ctrl.match_state();
               return ms.is_spectator() && ms.relayed_frames_received >= 1;
           }),
           "pvp_hooks: entered spectator mode and received relayed frame");
    {
        const OnlineHudState h = ctrl.hud_state(sim_ms);
        expect(h.in_match && h.match_spectating && h.status_line == "Spec 2-1 | second_half",
               "pvp_hooks: Spec HUD badge rendered");
    }
    expect(!ctrl.send_match_frame(21, 1, 10, 10), "pvp_hooks: spectator cannot send MatchFrame");
    expect(ctrl.leave_spectate(), "pvp_hooks: leave_spectate sent");
    expect(wait_tick([&]() { return !ctrl.match_state().active; }),
           "pvp_hooks: spectator exited cleanly");
    expect(!ctrl.hud_state(sim_ms).in_match, "pvp_hooks: HUD back to overworld after spectate");

    ctrl.stop();
}

void verify_log_hygiene(std::string_view secret_ticket) {
    const char* forbidden[] = {"missing", "not found", "error", "failed"};
    std::lock_guard<std::mutex> lk(g_log_mu);
    for (const std::string& line : g_captured_logs) {
        const std::string low = to_lower_ascii(line);
        for (const char* word : forbidden) {
            if (low.find(word) != std::string::npos) {
                std::printf("FAIL: forbidden log word '%s' in: %s\n", word, line.c_str());
                ++g_failures;
            }
        }
        if (!secret_ticket.empty() && line.find(secret_ticket) != std::string::npos) {
            std::printf("FAIL: secret ticket leaked into logs!\n");
            ++g_failures;
        }
    }
}

int run_live_integration(const char* url, const char* ticket) {
    set_env_var("NTR_ONLINE_SERVER", url);
    set_env_var("NTR_ONLINE_TICKET", ticket);
    set_env_var("NTR_ONLINE_CHARACTER_ID", "char-live-1");
    set_env_var("NTR_ONLINE_CHANNEL_ID", "1");

    // Verify IE2 and YEEJ are refused even when live env vars are present.
    {
        OnlineSessionController wrong_cart;
        expect(!wrong_cart.start_from_env("BEEF"), "live: BEEF refused even with env vars");
        expect(!wrong_cart.start_from_env("YEEJ"), "live: YEEJ refused even with env vars");
    }

    // Prepare 4 MiB simulated ARM9 RAM using the REAL default YEEF pointer-chain layout
    // (ZERO addresses_override — exercises ie1_overworld_addresses(Ie1Fr) directly!).
    std::vector<uint8_t> ram_buf(kArm9MainRamSize, 0);
    const Ie1OverworldAddresses addrs = ie1_overworld_addresses(Cartridge::Ie1Fr);
    constexpr uint32_t kCharMgr = 0x021838E0u;
    constexpr uint32_t kEntity0 = kCharMgr + kIe1CharMgrEntitiesOffset;
    constexpr uint32_t kSceneMgr = 0x02197960u;
    const uint32_t map_outdoor = map_code_to_id("mr01b04", 37u);
    const uint32_t map_clubroom = map_code_to_id("mr01i11", 37u);

    write_u8(ram_buf, addrs.area_id_addr, 37u);
    write_u8(ram_buf, addrs.chapter_addr, 1u);
    write_cstr(ram_buf, addrs.place_map_str_addr, "mr01b04");
    write_u32(ram_buf, addrs.char_mgr_ptr_addr, kCharMgr);
    write_i32(ram_buf, kCharMgr + kIe1CharMgrPartyCountOffset, 1);
    write_u32(ram_buf, kCharMgr + kIe1CharMgrPartyHandlesOffset, 0x100u);
    write_u32(ram_buf, kEntity0 + kIe1EntityHandleOffset, 0x100u);
    write_i32(ram_buf, kEntity0 + kIe1EntityPosXOffset, 10 * 4096);   // 10.0
    write_i32(ram_buf, kEntity0 + kIe1EntityPosYOffset, 0);
    write_i32(ram_buf, kEntity0 + kIe1EntityPosZOffset, 4 * 4096);    // 4.0
    write_u8(ram_buf, kEntity0 + kIe1EntityFacingOffset, 2u);         // East
    write_u16(ram_buf, kEntity0 + kIe1EntityYawOffset, 0x0000u);
    write_u32(ram_buf, kEntity0 + kIe1EntityAnimIdOffset, kIe1AnimIdMove);
    write_i32(ram_buf, kEntity0 + kIe1EntitySpeedOffset, 0x140);      // Walk -> anim 1

    write_u32(ram_buf, addrs.scene_mgr_ptr_addr, kSceneMgr);
    write_u32(ram_buf, kSceneMgr + kIe1SceneMgrDepth0Offset, 0u);
    write_u32(ram_buf, kSceneMgr + kIe1SceneMgrDepth1Offset, 0u);
    write_u32(ram_buf, kSceneMgr + kIe1SceneMgrSubSceneIdOffset, kIe1FieldHudSceneId);

    Arm9RamView ram_view{ram_buf.data(), ram_buf.size(), 0, -1};

    OnlineSessionOptions opts;
    opts.notice_ttl_ms = 2000;
    opts.bridge_options.connect_timeout_ms = 3000;
    opts.bridge_options.handshake_timeout_ms = 3000;
    opts.bridge_options.keepalive_interval_ms = 0;

    OnlineSessionController ctrl;
    expect(ctrl.start_from_env("YEEF", opts), "live: start_from_env succeeds for YEEF");

    // 1. Wait for Welcome + initial PresenceSnapshot + initial ClientMove publish.
    uint64_t sim_ms = 1000;
    bool sent_initial_move = false;
    const auto deadline1 = std::chrono::steady_clock::now() + std::chrono::seconds(6);
    while (std::chrono::steady_clock::now() < deadline1) {
        const OnlineTickReport rep = ctrl.tick(ram_view, sim_ms);
        if (rep.move_sent) sent_initial_move = true;
        if (ctrl.is_welcomed() && ctrl.tracker().count() == 1 && sent_initial_move) break;
        sim_ms += 10;
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
    }
    expect(ctrl.is_welcomed(), "live: welcomed");
    expect(sent_initial_move, "live: initial ClientMove sent from verified ARM9 RAM layout");
    expect(ctrl.map_id() == map_outdoor, "live: local map_id resolved from mr01b04");
    expect(ctrl.tracker().find("char-peer-2") != nullptr, "live: peer tracked from snapshot");
    const OnlineHudState hud0 = ctrl.hud_state(sim_ms);
    expect(hud0.visible && hud0.status_line == "Online Ch 1 | 1 nearby",
           "live: initial HUD badge shows Ch 1 and 1 nearby");

    // 2. Deadband check: jitter of 0.02 world units after 200 ms MUST NOT send a move.
    sim_ms += 200;
    write_i32(ram_buf, kEntity0 + kIe1EntityPosXOffset, 10 * 4096 + 82);  // ~10.02
    const OnlineTickReport jitter_rep = ctrl.tick(ram_view, sim_ms);
    expect(!jitter_rep.move_sent, "live: deadband suppresses 0.02 world-unit jitter");

    // 3. Real movement + 10 Hz throttle check + chat + ping.
    write_i32(ram_buf, kEntity0 + kIe1EntityPosXOffset, 51200);   // 12.5
    write_i32(ram_buf, kEntity0 + kIe1EntityPosZOffset, -13312);  // -3.25
    write_u8(ram_buf, kEntity0 + kIe1EntityFacingOffset, 4u);     // South
    write_i32(ram_buf, kEntity0 + kIe1EntitySpeedOffset, 0x1E0);  // Run -> anim 2
    const OnlineTickReport move2_rep = ctrl.tick(ram_view, sim_ms);
    expect(move2_rep.move_sent && !move2_rep.map_changed, "live: move #2 sent after >= 100 ms");

    // Another big move only 40 ms later MUST be throttled by 10 Hz cap.
    sim_ms += 40;
    write_i32(ram_buf, kEntity0 + kIe1EntityPosXOffset, 81920);  // 20.0
    const OnlineTickReport fast_rep = ctrl.tick(ram_view, sim_ms);
    expect(!fast_rep.move_sent, "live: 10 Hz cap suppresses move only 40 ms after previous");

    // Send chat and ping.
    expect(ctrl.send_chat(ChatChannelLocal{map_outdoor}, "Salut Raimon!"), "live: send_chat");
    expect(ctrl.send_ping(42), "live: send_ping");

    // Wait for server replies: PlayerMoved (peer -> x=15.0), ChatMessage (with ANSI + accent), Pong.
    bool saw_peer_moved = false;
    bool saw_chat_notice = false;
    bool saw_rtt = false;
    const auto deadline2 = std::chrono::steady_clock::now() + std::chrono::seconds(6);
    while (std::chrono::steady_clock::now() < deadline2) {
        // Keep RAM coords unchanged so no extra move fires during wait.
        write_i32(ram_buf, kEntity0 + kIe1EntityPosXOffset, 51200);
        ctrl.tick(ram_view, sim_ms);
        const RemotePlayerState* peer = ctrl.tracker().find("char-peer-2");
        if (peer && near_f(peer->target_x, 15.0f)) saw_peer_moved = true;
        const OnlineHudState h = ctrl.hud_state(sim_ms);
        if (h.notice_line == "[L] Mark: Salut Equipe!") saw_chat_notice = true;
        if (h.rtt_ms >= 0 && h.status_line.find("ms") != std::string::npos) saw_rtt = true;
        if (saw_peer_moved && saw_chat_notice && saw_rtt) break;
        sim_ms += 10;
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
    }
    expect(saw_peer_moved, "live: received PlayerMoved for peer");
    expect(saw_chat_notice, "live: received sanitized ChatMessage toast");
    expect(saw_rtt, "live: RTT reflected in HUD badge after Pong");

    // Verify interpolation completes smoothly.
    sim_ms += 300;
    ctrl.tick(ram_view, sim_ms);
    const RemotePlayerState* peer_done = ctrl.tracker().find("char-peer-2");
    expect(peer_done != nullptr && near_f(peer_done->render_x, 15.0f),
           "live: peer interpolated to final target_x");

    // 4. Map transition (mr01b04 -> mr01i11 within same area_id 37) only 15 ms later flushes
    //    IMMEDIATELY and clears old-map peers!
    sim_ms += 15;
    write_cstr(ram_buf, addrs.place_map_str_addr, "mr01i11");
    write_i32(ram_buf, kEntity0 + kIe1EntityPosXOffset, 2 * 4096);
    write_i32(ram_buf, kEntity0 + kIe1EntityPosZOffset, 1 * 4096);
    write_u32(ram_buf, addrs.event_running_addr, 1u);
    write_u32(ram_buf, addrs.event_state_addr, 2u);
    const OnlineTickReport map_rep = ctrl.tick(ram_view, sim_ms);
    expect(map_rep.move_sent && map_rep.map_changed, "live: map transition flushed immediately");
    expect(ctrl.tracker().count() == 0, "live: old-map peers cleared immediately on map transition");

    // Wait for clubroom PresenceSnapshot ("Jude" on YEEI).
    bool saw_map2_peer = false;
    const auto deadline3 = std::chrono::steady_clock::now() + std::chrono::seconds(6);
    while (std::chrono::steady_clock::now() < deadline3) {
        ctrl.tick(ram_view, sim_ms);
        if (ctrl.tracker().find("char-peer-3") != nullptr && ctrl.map_id() == map_clubroom) {
            saw_map2_peer = true;
            break;
        }
        sim_ms += 10;
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
    }
    expect(saw_map2_peer, "live: received clubroom PresenceSnapshot with YEEI peer");

    // 5. Cutscene suppression (movie overlay 88) prevents any extra ClientMove.
    sim_ms += 200;
    ram_view.active_movie_overlay = 88;
    write_cstr(ram_buf, addrs.place_map_str_addr, "mr01b51");
    const OnlineTickReport movie_rep = ctrl.tick(ram_view, sim_ms);
    expect(!movie_rep.move_sent && !ctrl.last_snapshot().in_overworld,
           "live: movie overlay suppresses overworld move publishing");

    // Verify notice expiry cleanly clears notice_line.
    expect(ctrl.hud_state(sim_ms + 5000).notice_line.empty(), "live: notice expires cleanly");

    ctrl.stop();
    expect(!ctrl.is_active() && ctrl.state() == OnlineState::Dormant && !ctrl.hud_state(sim_ms).visible,
           "live: clean stop returns to Dormant with hidden HUD");

    verify_log_hygiene(ticket);
    if (g_failures == 0) {
        std::printf("live ok\n");
        return 0;
    }
    return 1;
}

}  // namespace

// Remote players on the 3D screen: the camera, projection and viewport captured live on YEEF
// (mr shopping street, "Modelisme" shop, 2026-12-21) and two NPCs whose sprites were on screen at
// DS pixels (39.5, 75.2) and (174.1, 79.0) (feet), the leader at the screen centre (127.5, 95.5).
void test_remote_player_sprites() {
    // Clip coordinates agree with the screen projection, and toward_camera brings the point nearer.
    const Ie1OverworldAddresses fr = ie1_overworld_addresses(Cartridge::Ie1Fr);
    std::vector<uint8_t> ram(kArm9MainRamSize, 0);
    const int32_t proj[16] = {21861, 0, 0, 0, 0, 29146, 0, 0, 0, 0, -4112, -4096, 0, 0, -8208, 0};
    const int32_t cam[12] = {4096, 0, 0, 0, 2896, 2896, 0, -2896, 2896, 32776, 3739, -121660};
    for (uint32_t i = 0; i < 16; i++) write_u32(ram, fr.g3d_glb_addr + kIe1G3dGlbProjOffset + i * 4, uint32_t(proj[i]));
    for (uint32_t i = 0; i < 12; i++) write_u32(ram, fr.g3d_glb_addr + kIe1G3dGlbCameraOffset + i * 4, uint32_t(cam[i]));
    write_u32(ram, fr.g3d_glb_addr + kIe1G3dGlbViewportOffset, 0xBFFF0000u);
    Arm9RamView view;
    view.main_ram = ram.data();
    view.main_ram_size = ram.size();
    double c[4], c_near[4];
    Ie1ScreenPoint p;
    expect(ie1_world_to_clip(view, fr.g3d_glb_addr, -6.0f, 0.21f, 0.5f, c) &&
               project_ie1_world_point(view, fr.g3d_glb_addr, -6.0f, 0.21f, 0.5f, p) &&
               near_f(float((c[0] / c[3] + 1.0) * 0.5 * 255.0), p.x, 0.01f) && near_f(float(c[3]), p.w, 1e-3f),
           "sprites: clip coordinates match the screen projection");
    expect(ie1_world_to_clip(view, fr.g3d_glb_addr, -6.0f, 0.21f, 0.5f, c_near, 0.5f) && near_f(float(c[3] - c_near[3]), 0.5f, 0.01f),
           "sprites: toward_camera moves the point nearer by that much");
    expect(!ie1_world_to_clip(view, 0, 0, 0, 0, c), "sprites: no NNS_G3dGlb, no clip coordinates");

    // The leader's billboard (live numbers of the shopping street): two sprite layers standing on
    // the feet, their two shadows, a follower just behind, the ground, an NPC further away.
    const Ie1ScreenPoint foot{127.5f, 95.5f, 116711.0f / 4096.0f};
    auto poly = [](float x0, float x1, float y0, float y1, float w, uint32_t tex, uint32_t pal) {
        Ie1FramePolygon fp;
        fp.min_x = x0, fp.max_x = x1, fp.min_y = y0, fp.max_y = y1, fp.mean_w = w, fp.teximage = tex, fp.palette = pal;
        return fp;
    };
    std::vector<Ie1FramePolygon> polys = {
        poly(0, 255, 0, 191, 120000, 0x0DA33B60, 0x90),             // ground
        poly(112.2f, 143.8f, 65.1f, 97.0f, 116732, 0x2D204920, 0xB9),  // leader, layer 1
        poly(112.2f, 143.8f, 65.1f, 97.0f, 116732, 0x2D204960, 0xBB),  // leader, layer 2
        poly(112.2f, 143.8f, 46.6f, 78.5f, 119809, 0x2D204D20, 0xD9),  // follower behind
        poly(159.0f, 190.6f, 48.5f, 80.4f, 119640, 0x2D204A20, 0xC1),  // NPC
        poly(112.1f, 158.9f, 74.9f, 96.7f, 120436, 0x2D204920, 0xB9),  // leader's shadow
        poly(112.1f, 158.9f, 74.9f, 96.7f, 120436, 0x2D204960, 0xBB),
        poly(0, 0, 0, 0, 0, 0, 0),                                      // untextured
    };
    const std::vector<size_t> group = select_ie1_leader_billboard(polys, foot);
    expect(group == std::vector<size_t>({1, 2, 5, 6}), "sprites: the leader's layers and shadows, nothing else");
    Ie1ScreenPoint away = foot;
    away.x = 60.0f;
    expect(select_ie1_leader_billboard(polys, away).empty(), "sprites: no sprite on the feet, no billboard");
    Ie1ScreenPoint deeper = foot;
    deeper.w += 1.0f;  // a sprite a world unit nearer than the feet is someone else
    expect(select_ie1_leader_billboard(polys, deeper).empty(), "sprites: a sprite at another depth is not the leader");

    // Walk cycles: A(4) B(2) C(4) B(2) repeated has period 4.
    using Step = Ie1SpriteFrameCache::Step;
    std::vector<Step> runs = {{0, 2}, {1, 2}, {2, 4}, {1, 2}, {0, 4}, {1, 2}, {2, 4}, {1, 2}, {0, 4}, {1, 1}};
    expect(Ie1SpriteFrameCache::find_period(runs) == 4, "sprites: a 4-step walk cycle is found");
    runs = {{0, 2}, {1, 2}, {2, 4}, {1, 2}, {0, 4}, {1, 1}};
    expect(Ie1SpriteFrameCache::find_period(runs) == 0, "sprites: one cycle is not enough to call it a loop");
    runs = {{0, 9}, {1, 2}, {2, 9}, {1, 2}, {0, 9}, {1, 2}, {2, 8}, {1, 2}, {0, 9}, {1, 2}};
    expect(Ie1SpriteFrameCache::find_period(runs) == 4, "sprites: lengths may differ by one frame");

    auto frame = [](uint64_t id) {
        Ie1SpriteFrame f;
        f.id = id;
        f.layers.push_back({0x2D204920, 0xB9, uint16_t(id)});
        Ie1SpritePoly sp;
        sp.count = 4;
        const float u[4] = {0, 0, 32, 32}, v[4] = {0, 32, 32, 0};
        for (int k = 0; k < 4; k++) sp.u[k] = u[k], sp.v[k] = v[k];
        f.polys.push_back(sp);
        return f;
    };
    Ie1SpriteFrameCache cache;
    bool mirrored = true;
    expect(cache.frame_at(2, 1, 0, mirrored) == nullptr, "sprites: nothing seen, nothing to draw");
    const uint64_t cycle[4] = {10, 11, 12, 11};
    const int lengths[4] = {4, 2, 4, 2};
    for (int rep = 0; rep < 3; rep++) {
        for (int i = 0; i < 4; i++) {
            for (int k = 0; k < lengths[i]; k++) cache.observe(2, 1, frame(cycle[i]));
        }
    }
    cache.observe(2, 1, frame(10));
    const std::vector<Step>* loop = cache.loop(2, 1);
    expect(loop && loop->size() == 4 && cache.frame_count(2, 1) == 3, "sprites: the east walk loop is learned");
    // Over one loop (12 frames) the frames come in the game's order and lengths.
    std::vector<uint64_t> shown;
    for (uint64_t t = 0; t < 12; t++) {
        const Ie1SpriteFrame* f = cache.frame_at(2, 1, t, mirrored);
        shown.push_back(f ? f->id : 0);
    }
    std::vector<uint64_t> rotated(shown.begin(), shown.end());
    bool matches = false;
    const std::vector<uint64_t> expected = {10, 10, 10, 10, 11, 11, 12, 12, 12, 12, 11, 11};
    for (size_t r = 0; r < 12 && !matches; r++) {
        std::rotate(rotated.begin(), rotated.begin() + 1, rotated.end());
        matches = rotated == expected;
    }
    expect(matches && !mirrored, "sprites: the loop plays the frames in order");
    const Ie1SpriteFrame* west = cache.frame_at(6, 1, 0, mirrored);
    expect(west != nullptr && mirrored, "sprites: west falls back to east, mirrored");
    const Ie1SpriteFrame* west_run = cache.frame_at(6, 2, 0, mirrored);
    expect(west_run != nullptr && mirrored, "sprites: running west falls back to walking east");
    expect(cache.frame_at(4, 1, 0, mirrored) == nullptr, "sprites: south never seen: the live frame is used");
    expect(cache.frame_at(2, 0, 0, mirrored) == nullptr, "sprites: idle does not borrow a walk frame");
    cache.observe(4, 0, frame(20));
    expect(cache.frame_at(4, 0, 99, mirrored) && cache.frame_at(4, 0, 99, mirrored)->id == 20 && !mirrored,
           "sprites: a single idle frame is used as it is");
    expect(cache.frame_at(4, 1, 0, mirrored) && cache.frame_at(4, 1, 0, mirrored)->id == 20,
           "sprites: walking south before it was seen: standing south");
    cache.observe(4, 1, frame(30));
    expect(cache.frame_at(3, 1, 0, mirrored) && cache.frame_at(3, 1, 0, mirrored)->id == 30 && !mirrored,
           "sprites: walking south-east before it was seen: walking south");
    expect(cache.frame_at(4, 0, 0, mirrored) && cache.frame_at(4, 0, 0, mirrored)->id == 20,
           "sprites: standing south keeps its own frame");
    expect(ie1_mirror_facing(2) == 6 && ie1_mirror_facing(1) == 7 && ie1_mirror_facing(0) == 0 && ie1_mirror_facing(4) == 4,
           "sprites: mirrored facings");
    cache.clear();
    expect(cache.frame_count(2, 1) == 0 && cache.loop(2, 1) == nullptr, "sprites: clear forgets everything");
}

void test_remote_player_projection() {
    const Ie1OverworldAddresses fr = ie1_overworld_addresses(Cartridge::Ie1Fr);
    const Ie1OverworldAddresses en = ie1_overworld_addresses(Cartridge::Ie1En);
    const Ie1OverworldAddresses it = ie1_overworld_addresses(Cartridge::Ie1It);
    const Ie1OverworldAddresses es = ie1_overworld_addresses(Cartridge::Ie1Es);
    expect(fr.g3d_glb_addr == 0x020BF978u && en.g3d_glb_addr == 0x020BF418u && it.g3d_glb_addr == 0x020BF778u &&
               es.g3d_glb_addr == 0x020BF858u,
           "remote: NNS_G3dGlb per cartridge");

    std::vector<uint8_t> ram(kArm9MainRamSize, 0);
    const int32_t proj[16] = {21861, 0, 0, 0, 0, 29146, 0, 0, 0, 0, -4112, -4096, 0, 0, -8208, 0};
    const int32_t cam[12] = {4096, 0, 0, 0, 2896, 2896, 0, -2896, 2896, 32776, 3739, -121660};
    for (uint32_t i = 0; i < 16; i++) write_u32(ram, fr.g3d_glb_addr + kIe1G3dGlbProjOffset + i * 4, uint32_t(proj[i]));
    for (uint32_t i = 0; i < 12; i++) write_u32(ram, fr.g3d_glb_addr + kIe1G3dGlbCameraOffset + i * 4, uint32_t(cam[i]));
    write_u32(ram, fr.g3d_glb_addr + kIe1G3dGlbViewportOffset, 0xBFFF0000u);
    Arm9RamView view;
    view.main_ram = ram.data();
    view.main_ram_size = ram.size();

    auto fx = [](int32_t v) { return float(v) / 4096.0f; };
    Ie1ScreenPoint p;
    expect(project_ie1_world_point(view, fr.g3d_glb_addr, fx(-32776), fx(856), fx(6144), p) &&
               near_f(p.x, 127.5f, 0.6f) && near_f(p.y, 95.5f, 0.6f) && p.w > 0.0f,
           "remote: the leader projects to the screen centre");
    expect(project_ie1_world_point(view, fr.g3d_glb_addr, -11.8f, 0.21f, 0.26f, p) && near_f(p.x, 39.5f, 1.0f) &&
               near_f(p.y, 75.2f, 1.0f),
           "remote: NPC slot 1 (left of the shop) projects onto its sprite");
    expect(project_ie1_world_point(view, fr.g3d_glb_addr, -6.0f, 0.21f, 0.5f, p) && near_f(p.x, 174.1f, 1.0f) &&
               near_f(p.y, 79.0f, 1.0f),
           "remote: NPC slot 2 (right of the shop) projects onto its sprite");
    // Far south of the player: behind the camera, which looks north and down (w < 0): refused.
    expect(!project_ie1_world_point(view, fr.g3d_glb_addr, -8.0f, 0.0f, 80.0f, p),
           "remote: a point behind the camera is refused");
    expect(!project_ie1_world_point(view, en.g3d_glb_addr, -8.0f, 0.2f, 1.5f, p),
           "remote: an empty NNS_G3dGlb (no perspective) is refused");

    std::vector<RemotePlayerState> players(2);
    players[0].name = "Far";
    players[0].render_x = -11.8f, players[0].render_y = 0.21f, players[0].render_z = 0.26f;
    players[0].facing = 2;
    players[1].name = "Near\x1b[31m";
    players[1].render_x = -6.0f, players[1].render_y = 0.21f, players[1].render_z = 2.5f;
    players[1].anim = 1;
    std::vector<Ie1RemoteMarker> markers;
    expect(layout_ie1_remote_markers(view, fr.g3d_glb_addr, players, 0, markers) == 2, "remote: two markers");
    expect(markers.size() == 2 && markers[0].name == "Far" && markers[0].depth >= markers[1].depth,
           "remote: markers sorted far to near");
    expect(markers.size() == 2 && markers[1].name.find('\x1b') == std::string::npos, "remote: names sanitized");
    expect(markers.size() == 2 && markers[0].head_y < markers[0].foot_y - 10.0f && markers[0].facing_dx > 0.9f,
           "remote: head above the feet, facing east points right");
    players[0].render_x = -60.0f;  // far beyond the left edge
    expect(layout_ie1_remote_markers(view, fr.g3d_glb_addr, players, 0, markers) == 1,
           "remote: a player far off screen is left out");

    Ie1OverworldSnapshot local;
    local.map_id = 300;
    local.x = 1.0f, local.y = 0.5f, local.z = -2.0f;
    const RemotePlayerState g0 = ie1_ghost_test_player(local, 0, 3.0f, 8000);
    const RemotePlayerState g1 = ie1_ghost_test_player(local, 2000, 3.0f, 8000);
    expect(near_f(g0.render_x, 4.0f) && near_f(g0.render_z, -2.0f) && g0.facing == 4 && g0.map_id == 300,
           "remote: test ghost starts east of the player walking south");
    expect(near_f(g1.render_x, 1.0f, 1e-2f) && near_f(g1.render_z, 1.0f, 1e-2f) && g1.facing == 6 && g1.anim == 1,
           "remote: a quarter period later it is south, walking west");
}

void test_fair_play_notices() {
    // Solo: a default controller is inactive, so the host's online_rules() leaves fast
    // forward, rewind, savestates, auto A, pokes and Restart alone.
    {
        OnlineSessionController ctrl;
        expect(!ctrl.is_active(), "fair play: Solo controller inactive (nothing blocked)");
    }
    FairPlayNotices n;
    expect(!n.current(1000).has_value(), "fair play: no card before any blocked action");
    expect(n.shown(1000) == 0.0f, "fair play: hidden before any blocked action");

    // The first attempt is told; a held key or repeated press within the repeat delay is not.
    expect(n.blocked(FairPlayLock::FastForward, 1000), "fair play: first fast forward attempt is told");
    expect(n.current(1000) == FairPlayLock::FastForward, "fair play: card shows fast forward");
    expect(n.shown(1000) == 0.0f, "fair play: card starts hidden (slides in)");
    expect(n.shown(1000 + kFairPlayFadeMs) == 1.0f, "fair play: card fully shown after the fade");
    expect(n.shown(1000 + kFairPlayNoticeMs / 2) == 1.0f, "fair play: card fully shown midway");
    expect(!n.blocked(FairPlayLock::FastForward, 1500), "fair play: repeated fast forward press not told again");
    expect(!n.blocked(FairPlayLock::FastForward, 1000 + kFairPlayRepeatMs - 1),
           "fair play: fast forward not told again before the repeat delay");
    expect(n.current(1000 + kFairPlayNoticeMs - 1) == FairPlayLock::FastForward, "fair play: card still up just before it ends");
    expect(!n.current(1000 + kFairPlayNoticeMs).has_value(), "fair play: card gone after its time");
    expect(n.shown(1000 + kFairPlayNoticeMs) == 0.0f, "fair play: card hidden after its time");

    // Another lock is told at once, independently, and replaces the card.
    expect(n.blocked(FairPlayLock::Savestates, 2000), "fair play: savestate attempt told independently");
    expect(n.current(2000) == FairPlayLock::Savestates, "fair play: card switches to savestates");
    expect(n.blocked(FairPlayLock::Rewind, 2100), "fair play: rewind told independently");
    expect(n.blocked(FairPlayLock::AutoA, 2200), "fair play: auto A told independently");
    expect(n.blocked(FairPlayLock::Restart, 2300), "fair play: restart told independently");
    expect(n.current(2300) == FairPlayLock::Restart, "fair play: latest lock on the card");

    // After the repeat delay the same lock is told again.
    expect(n.blocked(FairPlayLock::FastForward, 1000 + kFairPlayRepeatMs), "fair play: fast forward told again after the delay");
    expect(!n.blocked(FairPlayLock::Count, 50000), "fair play: out-of-range lock ignored");

    // A new session starts from scratch.
    n.reset();
    expect(!n.current(1000 + kFairPlayRepeatMs).has_value(), "fair play: reset clears the card");
    expect(n.blocked(FairPlayLock::FastForward, 1000 + kFairPlayRepeatMs + 1), "fair play: reset forgets what was told");
}

// The PokeMMO-style interface (roadmap 5.2): the chat log keeps Unicode, the friends' presence,
// and the automatic online save's signal and status files.
void test_online_interface_state() {
    // sanitize_chat_text keeps accents and Japanese, drops escapes, controls, bidi and private use.
    expect(sanitize_chat_text("Salut \xC3\x89quipe !") == "Salut \xC3\x89quipe !", "chat text: accents kept");
    expect(sanitize_chat_text("\xE3\x81\x93\xE3\x82\x93\xE3\x81\xAB\xE3\x81\xA1\xE3\x81\xAF") ==
               "\xE3\x81\x93\xE3\x82\x93\xE3\x81\xAB\xE3\x81\xA1\xE3\x81\xAF",
           "chat text: Japanese kept");
    expect(sanitize_chat_text("\x1b[31mred\x1b[0m\x07 \xE2\x80\xAE" "evil\t\n  x") == "red evil x",
           "chat text: ANSI, BEL, bidi override and runs of spaces removed");
    expect(sanitize_chat_text("a\xEE\x80\x80" "b\xFF" "c") == "abc", "chat text: private use and invalid UTF-8 dropped");
    expect(sanitize_chat_text("   ") == "", "chat text: blank becomes empty");
    expect(sanitize_chat_text("\xC3\xA9\xC3\xA9\xC3\xA9\xC3\xA9\xC3\xA9", 4) == "\xC3\xA9\xC3\xA9\xC3\xA9\xE2\x80\xA6",
           "chat text: capped by code points with an ellipsis, never inside a character");

    OnlineSessionController ctrl;
    OnlineConfig cfg;
    cfg.server_url = "wss://online.example.org/v1/online/ws";
    cfg.ticket = "iet_NEVER_LEAK_MOCK_SECRET_3";
    OnlineSessionOptions opts;
    opts.bridge_options.keepalive_interval_ms = 0;
    opts.bridge_options.transport_factory = [](const ParsedServerUrl&) {
        return std::make_unique<MockWssTransport>(std::vector<ServerMessage>{
            ServerWelcome{"char-me", "Mark", Cartridge::Ie1Fr, 4, 1, 3, 200, false},
            ServerPresenceSnapshot{4, 1, {PlayerPresence{"char-axel", "Axel", Cartridge::Ie1Fr, 4, 1, 1.0f, 0.0f, 0.0f, 1, 0, false}}},
        });
    };
    expect(ctrl.start("YEEF", cfg, opts), "online ui: start");
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(2);
    while (std::chrono::steady_clock::now() < deadline && (!ctrl.is_welcomed() || ctrl.tracker().count() == 0)) {
        ctrl.tick(1000);
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
    }
    expect(ctrl.is_welcomed() && ctrl.local_name() == "Mark", "online ui: welcomed with the player's name");

    ctrl.apply_server_message(ServerChatMessage{"m1", ChatChannelLocal{4}, "char-axel", "Axel", "Salut \xC3\xA0 tous \x1b[1m!", 1}, 2000);
    ctrl.apply_server_message(ServerChatMessage{"m2", ChatChannelLanguage{"fr"}, "char-me", "Mark", "Coucou", 2}, 2100);
    expect(ctrl.chat_log().size() == 2, "online ui: two chat lines kept");
    const ChatLogLine& first = ctrl.chat_log()[0];
    expect(first.tag == "[L]" && first.from_name == "Axel" && first.text == "Salut \xC3\xA0 tous !" && !first.own &&
               first.at_ms == 2000,
           "online ui: chat line keeps the accents, without the escape");
    expect(ctrl.chat_log()[1].own && ctrl.chat_log()[1].tag == "[FR]", "online ui: own line recognised, language tag");
    expect(ctrl.chat_log()[1].seq == first.seq + 1, "online ui: chat lines numbered in order");
    const OnlineHudState hud = ctrl.hud_state(2100);
    expect(hud.notice_is_chat, "online ui: the badge's strip knows the latest notice is chat");
    ctrl.add_system_chat_line("Partie sauvegard\xC3\xA9" "e", 2200);
    expect(ctrl.chat_log().back().from_name.empty() && ctrl.chat_log().back().tag.empty(), "online ui: a line of the game itself");
    const auto of_kind = [&](ChatKind kind) {
        size_t n = 0;
        for (const ChatLogLine& l : ctrl.chat_log()) n += chat_kind_of(l) == kind;
        return n;
    };
    const size_t others = ctrl.chat_log().size() - of_kind(ChatKind::World);
    ctrl.apply_server_message(ServerChatMessage{"w", ChatChannelPrivate{"char-me"}, "char-axel", "Axel", "psst", 3}, 2900);
    for (int i = 0; i < int(kMaxChatLogLines) + 5; i++) {
        ctrl.apply_server_message(ServerChatMessage{"x", ChatChannelGlobal{}, "char-axel", "Axel", "spam " + std::to_string(i), 3}, 3000);
    }
    expect(of_kind(ChatKind::World) == kMaxChatLogLines && ctrl.chat_log().back().text == "spam " + std::to_string(kMaxChatLogLines + 4),
           "online ui: a channel keeps its last lines only");
    expect(of_kind(ChatKind::Private) == 1 && ctrl.chat_log().size() == kMaxChatLogLines + others + 1,
           "online ui: a busy channel never pushes another one's lines out");

    // Friends: presence events, names found on the map, online first.
    ctrl.apply_server_message(ServerFriendStatusChanged{"char-zed", false, std::nullopt, std::nullopt, std::nullopt}, 4000);
    ctrl.apply_server_message(ServerFriendStatusChanged{"char-axel", true, 4u, uint16_t(1), std::nullopt}, 4100);
    std::vector<FriendPresence> friends = ctrl.friends();
    expect(friends.size() == 2 && friends[0].character_id == "char-axel" && friends[0].online && friends[0].name == "Axel" &&
               friends[0].map_id == 4u,
           "online ui: online friend first, named from the map");
    expect(!friends[1].online && friends[1].name.empty() && !friends[1].map_id, "online ui: offline friend without a place");
    ctrl.apply_server_message(ServerFriendStatusChanged{"char-axel", false, 4u, uint16_t(1), std::nullopt}, 4200);
    friends = ctrl.friends();
    expect(friends.size() == 2 && !friends[0].online && !friends[0].map_id, "online ui: a friend who leaves has no place");
    ctrl.apply_server_message(ServerFriendStatusChanged{"", true, std::nullopt, std::nullopt, std::nullopt}, 4300);
    expect(ctrl.friends().size() == 2, "online ui: an event without a character is ignored");

    // A friend coming online: one notice, with the server's name when it sends one; a map change
    // is not a new arrival; none at all when the player turned the notice off.
    std::vector<std::string> notices = ctrl.take_friend_online_notices();
    expect(notices.size() == 1 && notices[0] == "Axel", "friend notice: Axel's arrival, named from the map");
    expect(ctrl.take_friend_online_notices().empty(), "friend notice: taken once");
    ctrl.apply_server_message(ServerFriendStatusChanged{"char-zed", true, 2u, uint16_t(1), std::string("Zed\x1b[1m")}, 4400);
    ctrl.apply_server_message(ServerFriendStatusChanged{"char-zed", true, 3u, uint16_t(1), std::nullopt}, 4500);
    notices = ctrl.take_friend_online_notices();
    expect(notices.size() == 1 && notices[0] == "Zed", "friend notice: the server's name, cleaned; a map change says nothing");
    OnlinePlayerPrefs quiet;
    quiet.friend_notify = false;
    ctrl.set_player_prefs(quiet);
    ctrl.apply_server_message(ServerFriendStatusChanged{"char-axel", true, 4u, uint16_t(1), std::nullopt}, 4600);
    expect(ctrl.take_friend_online_notices().empty(), "friend notice: off when the player chose so");
    ctrl.stop();
    expect(ctrl.chat_log().empty() && ctrl.friends().empty(), "online ui: a new session starts without chat or friends");

    // The automatic online save.
    expect(online_save_signal_json(3, OnlineSaveReason::GameSaved, 1765850000123, 3621, 7) ==
               "{\"version\":1,\"seq\":3,\"reason\":\"game_saved\",\"at_unix_ms\":1765850000123,\"map_id\":3621,\"save_writes\":7}\n",
           "online save: signal line");
    expect(online_save_signal_json(4, OnlineSaveReason::Exit, 1, 0, 8).find("\"reason\":\"exit\"") != std::string::npos,
           "online save: exit signal");
    OnlineSaveStatus st;
    expect(parse_online_save_status("{\"state\":\"uploaded\",\"version\":12,\"at_unix_ms\":1765850000999}", st) &&
               st.state == OnlineSaveStatus::State::Uploaded && st.version == 12 && st.at_unix_ms == 1765850000999,
           "online save: uploaded status read");
    expect(parse_online_save_status("{ \"error\" : \"rate_limited<script>\", \"state\" : \"error\" }", st) &&
               st.state == OnlineSaveStatus::State::Error && st.error == "rate_limitedscript" && st.version == -1,
           "online save: error status read, code kept to safe characters");
    expect(!parse_online_save_status("{\"state\":\"done\"}", st), "online save: unknown state refused");
    expect(!parse_online_save_status("{\"version\":3}", st), "online save: state required");
    expect(!parse_online_save_status("not json", st), "online save: garbage refused");
}

// --- Online looks: IE1 field sprites read from the cartridge's files (synthetic data only) ------

namespace looks_test {
void put32(std::vector<uint8_t>& d, size_t at, uint32_t v) {
    if (d.size() < at + 4) d.resize(at + 4);
    for (int i = 0; i < 4; i++) d[at + i] = uint8_t(v >> (8 * i));
}
void put16(std::vector<uint8_t>& d, size_t at, uint16_t v) {
    if (d.size() < at + 2) d.resize(at + 2);
    d[at] = uint8_t(v);
    d[at + 1] = uint8_t(v >> 8);
}
// LZ10 with literals only (8 per flag byte).
std::vector<uint8_t> lz_literal(const std::vector<uint8_t>& raw) {
    std::vector<uint8_t> out = {0x10, uint8_t(raw.size()), uint8_t(raw.size() >> 8), uint8_t(raw.size() >> 16)};
    for (size_t i = 0; i < raw.size(); i += 8) {
        out.push_back(0);
        for (size_t k = i; k < std::min(raw.size(), i + 8); k++) out.push_back(raw[k]);
    }
    return out;
}
// A sprite file: 16 animations (one frame of cell 0; anim 6 mirrored; anim 10 plays cells 0
// then 1, 4 frames each) and two cells: a 16x16 square of colour `c` at (8, 0), and an 8x8
// square of colour c + 1 at (0, 24).
std::vector<uint8_t> sprite_file(uint8_t c) {
    std::vector<uint8_t> a;  // section 0
    put32(a, 0, 0x10);       // animation table
    const size_t anims = 0x10;
    put32(a, anims, 16);
    size_t at = anims + 4 + 16 * 4;
    for (uint32_t i = 0; i < 16; i++) {
        put32(a, anims + 4 + 4 * i, uint32_t(at));
        const uint32_t frames = i == 10 ? 2 : 1;
        put32(a, at, frames);
        put32(a, at + 4, i == 6 ? 0x10000000u : 0u);
        for (uint32_t f = 0; f < frames; f++) {
            put32(a, at + 8 + 8 * f, f | ((f + 1) % frames) << 16);
            put32(a, at + 12 + 8 * f, 4);
        }
        at += 8 + 8 * frames;
    }
    const size_t cells = at;
    put32(a, 4, uint32_t(cells));
    put16(a, cells, 2);
    const size_t c0 = cells + 12, c1 = c0 + 28;
    put32(a, cells + 4, uint32_t(c0));
    put32(a, cells + 8, uint32_t(c1));
    // cell 0: one 16x16 piece (attr1 size 1) at (8, 0), pixels at 0
    put32(a, c0 + 8, 1);
    put16(a, c0 + 12, 8);
    put16(a, c0 + 14, 0);
    put32(a, c0 + 16, 0x40000000);
    put32(a, c0 + 20, 0x00010001);
    put32(a, c0 + 24, 0);
    // cell 1: one 8x8 piece (square, size 0) at (0, 24), pixels at 128
    put32(a, c1 + 8, 1);
    put16(a, c1 + 12, 0);
    put16(a, c1 + 14, 24);
    put32(a, c1 + 16, 0);
    put32(a, c1 + 20, 0);
    put32(a, c1 + 24, 128);
    std::vector<uint8_t> pix(128, uint8_t(c | c << 4));
    pix.resize(160, uint8_t((c + 1) | (c + 1) << 4));
    std::vector<uint8_t> f;
    put32(f, 0, 2);
    put32(f, 4, 0x20);
    put32(f, 8, uint32_t(a.size()));
    put32(f, 12, uint32_t(0x20 + a.size()));
    put32(f, 16, uint32_t(pix.size()));
    f.resize(0x20);
    f.insert(f.end(), a.begin(), a.end());
    f.insert(f.end(), pix.begin(), pix.end());
    return f;
}
std::vector<uint8_t> pack_header(size_t count) {
    std::vector<uint8_t> h(0x30, 0);
    std::memcpy(h.data(), "PackNum 20080626", 16);
    put16(h, 0x16, uint16_t(count));
    return h;
}
}  // namespace looks_test

void test_online_looks() {
    using namespace looks_test;
    // LZ10: literals and a back reference ("abcabcabc").
    std::vector<uint8_t> out;
    const std::vector<uint8_t> lz = {0x10, 9, 0, 0, 0x10, 'a', 'b', 'c', 0x30, 0x02};
    expect(ie1_lz10_decompress(lz.data(), lz.size(), out) && std::string(out.begin(), out.end()) == "abcabcabc",
           "looks: lz10 back reference");
    expect(!ie1_lz10_decompress(lz.data(), 6, out), "looks: lz10 truncated refused");

    // A character (ID 10): head 7 (key 750), head palette 3, outfit 2 -> body 5 (key 10550), palette 9.
    std::vector<uint8_t> unitbase(0x60 * 3, 0), wearset(12 * 3, 0);
    put16(unitbase, 0x60 * 2 + 0x42, 10);
    put16(unitbase, 0x60 * 2 + 0x48, 7);
    put16(unitbase, 0x60 * 2 + 0x4A, 3);
    put16(unitbase, 0x60 * 2 + 0x50, 2);
    unitbase[0x60 * 2 + 0x54] = 1;
    wearset[12 * 2 + 4] = 5;
    put16(wearset, 12 * 2 + 6, 9);
    Ie1LookKeys k;
    expect(ie1_look_keys(unitbase, wearset, 10, k) && k.head == 750 && k.head_palette == 3 && k.body == 10550 &&
               k.body_palette == 9,
           "looks: keys as the game computes them");
    expect(!ie1_look_keys(unitbase, wearset, 11, k), "looks: unknown character");

    auto sprite_pack = [](uint32_t key, uint8_t colour, Ie1SpritePack& p) {
        std::vector<uint8_t> h = pack_header(1), b = lz_literal(sprite_file(colour));
        put32(h, 0x30, key);
        put32(h, 0x34, 0);
        put32(h, 0x38, uint32_t(b.size()));
        return p.parse(h, b, false);
    };
    auto palette_pack = [](uint32_t key, uint16_t base, Ie1SpritePack& p) {
        std::vector<uint8_t> h = pack_header(2), b(64, 0);
        put32(h, 0x30, key - 1);
        put32(h, 0x34, key);
        for (int i = 0; i < 16; i++) put16(b, 32 + 2 * i, uint16_t(base + i));
        return p.parse(h, b, true);
    };
    Ie1SpritePack heads, bodies, hpal, bpal;
    expect(sprite_pack(750, 1, heads) && sprite_pack(10550, 4, bodies) && palette_pack(3, 0x100, hpal) &&
               palette_pack(9, 0x200, bpal),
           "looks: packs parse");
    Ie1CharacterSprite sp;
    expect(sp.load_from(unitbase, wearset, heads, hpal, bodies, bpal, 10) && sp.loaded(), "looks: character loads");
    Ie1CharacterSprite missing;
    expect(!missing.load_from(unitbase, wearset, heads, hpal, bodies, hpal, 10), "looks: a missing palette fails");

    std::vector<uint8_t> px;
    auto colour_at = [&](int x, int y) {
        const uint8_t* t = &px[size_t(y * 32 + x) * 4];
        return t[3] ? int(t[0] | t[1] << 5 | t[2] << 10) : -1;
    };
    // Idle south: the head (drawn last) covers the body's square.
    expect(sp.render(ie1_sprite_anim_index(4, 0), 0, px) && px.size() == 32 * 32 * 4, "looks: renders 32x32");
    expect(colour_at(8, 0) == 0x101 && colour_at(23, 15) == 0x101 && colour_at(7, 0) == -1 && colour_at(24, 0) == -1,
           "looks: head square, colour 1 of the head palette, transparent around");
    // Facing 6 (west) is mirrored: the 16x16 square moves to x 8..23 mirrored = 8..23 (centred), so
    // check with the walk cycle's second cell instead: anim 10 (walk east) frame 2 at t 4..7.
    expect(ie1_sprite_anim_index(2, 1) == 10 && ie1_sprite_anim_index(2, 2) == 10 && ie1_sprite_anim_index(6, 0) == 6,
           "looks: animation index (idle 0-7, walk and run 8-15)");
    expect(sp.frame_id(10, 0) != sp.frame_id(10, 4) && sp.frame_id(10, 0) == sp.frame_id(10, 8),
           "looks: the walk loops over its frames");
    expect(sp.render(10, 5, px) && colour_at(0, 24) == 0x102 && colour_at(7, 31) == 0x102 && colour_at(8, 24) == -1,
           "looks: second frame draws the 8x8 cell (head palette colour 2 over the body's)");
    expect(sp.frame_id(99, 0) == -1 && !sp.render(99, 0, px), "looks: unknown animation");

    // With the real files of a dump (development only: IE1_EXTRACT_FILES=<.../files>), Axel loads.
    if (const char* dir = std::getenv("IE1_EXTRACT_FILES"); dir && *dir) {
        auto finder = [&](std::string_view suffix, std::vector<uint8_t>& bytes) {
            std::string path = std::string(dir) + "/" + std::string(suffix);
            if (suffix == "/unitbase.dat") path = std::string(dir) + "/data_iz/logic/fr/unitbase.dat";
            std::ifstream f(path, std::ios::binary);
            if (!f) return false;
            bytes.assign(std::istreambuf_iterator<char>(f), {});
            return true;
        };
        Ie1CharacterSprite axel;
        expect(axel.load(finder, 10), "looks (dump): Axel loads");
        size_t opaque = 0;
        expect(axel.render(ie1_sprite_anim_index(4, 1), 3, px), "looks (dump): Axel walks south");
        for (size_t i = 3; i < px.size(); i += 4) opaque += px[i] != 0;
        expect(opaque > 150 && opaque < 1024, "looks (dump): a character-sized picture");
    }
}

// --- Online avatars: a character built part by part (docs/online/IE1-AVATAR.md) -------------

void test_online_avatar() {
    using namespace looks_test;
    // Text form (test flags) and ranges.
    Ie1Avatar a;
    expect(parse_ie1_avatar("7,3,1,2,0", a) && a.head == 7 && a.head_palette == 3 && a.body_type == 1 &&
               a.outfit == 2 && a.body_palette == 0 && a.hair == Ie1Avatar::kNoColor && a.present(),
           "avatar: parses the five parts");
    expect(format_ie1_avatar(a) == "7,3,1,2,0", "avatar: formats without colours");
    expect(parse_ie1_avatar("7,3,1,2,9,7fff,-,001f,03e0", a) && a.hair == 0x7FFF && a.skin == -1 && a.kit1 == 0x1F &&
               a.kit2 == 0x3E0 && format_ie1_avatar(a) == "7,3,1,2,9,7fff,-,001f,03e0",
           "avatar: colours as hex BGR555 or -, round trip");
    Ie1Avatar keep = a;
    expect(!parse_ie1_avatar("0,3,1,2,0", a) && !parse_ie1_avatar("7,3,2,2,0", a) && !parse_ie1_avatar("7,3,1,0,0", a) &&
               !parse_ie1_avatar("7,3,1,2,0,8000,-,-,-", a) && !parse_ie1_avatar("7,3,1,2", a) &&
               !parse_ie1_avatar("7,3,1,2,0,1", a) && !parse_ie1_avatar("7,x,1,2,0", a) && a == keep,
           "avatar: out of range or malformed refused, the output untouched");
    expect(a.hash() != Ie1Avatar{}.hash() && a.hash() == keep.hash(), "avatar: stable hash");
    Ie1Avatar b = a;
    b.kit2 = 0x3E1;
    expect(b.hash() != a.hash(), "avatar: a colour changes the hash");

    // Ramps: the brightest shade becomes the colour, the others keep their darkness.
    std::array<uint16_t, 16> pal{};
    pal[10] = 5 | 5 << 5 | 5 << 10;     // luma 50
    pal[11] = 10 | 10 << 5 | 10 << 10;  // luma 100
    ie1_recolor_ramp(pal, kIe1HairRamp, 2, 31);  // pure red
    expect(pal[11] == 31 && pal[10] == 16, "avatar: ramp recoloured with its shading");
    // Outfit ramps: runs of used indices that get lighter with a close hue, most pixels first.
    std::array<uint16_t, 16> body{};
    std::array<uint32_t, 16> usage{};
    body[4] = 8 | 2 << 5 | 2 << 10;    // dark red
    body[5] = 16 | 4 << 5 | 4 << 10;   // red
    body[6] = 2 | 2 << 5 | 16 << 10;   // blue: a new ramp
    body[7] = 4 | 4 << 5 | 28 << 10;   // light blue
    body[9] = 20 | 20 << 5 | 20 << 10;  // grey, after an unused index
    usage[4] = 10, usage[5] = 10, usage[6] = 30, usage[7] = 30, usage[9] = 5, usage[2] = 999;
    const auto ramps = ie1_kit_ramps(body, usage);
    expect(ramps.size() == 3 && ramps[0] == std::vector<uint8_t>{6, 7} && ramps[1] == std::vector<uint8_t>{4, 5} &&
               ramps[2] == std::vector<uint8_t>{9},
           "avatar: outfit ramps found and sorted, the shoes (2..3) left out");

    // Parts from the packs of test_online_looks: head 7, palette 3, body type 1, outfit 2 (body 5).
    std::vector<uint8_t> wearset(12 * 3, 0);
    wearset[12 * 2 + 4] = 5;
    put16(wearset, 12 * 2 + 6, 9);
    Ie1LookKeys k;
    expect(parse_ie1_avatar("7,3,1,2,0", a) && ie1_avatar_keys(wearset, a, k) && k.head == 750 && k.head_palette == 3 &&
               k.body == 10550 && k.body_palette == 9,
           "avatar: keys (body palette from the outfit)");
    a.body_palette = 4;
    expect(ie1_avatar_keys(wearset, a, k) && k.body_palette == 4, "avatar: body palette chosen");
    a.outfit = 1;
    expect(!ie1_avatar_keys(wearset, a, k), "avatar: an empty outfit refused");

    auto sprite_pack = [](uint32_t key, uint8_t colour, Ie1SpritePack& p) {
        std::vector<uint8_t> h = pack_header(1), bb = lz_literal(sprite_file(colour));
        put32(h, 0x30, key);
        put32(h, 0x34, 0);
        put32(h, 0x38, uint32_t(bb.size()));
        return p.parse(h, bb, false);
    };
    auto palette_pack = [](uint32_t key, uint16_t base, Ie1SpritePack& p) {
        std::vector<uint8_t> h = pack_header(2), bb(64, 0);
        put32(h, 0x30, key - 1);
        put32(h, 0x34, key);
        for (int i = 0; i < 16; i++) put16(bb, 32 + 2 * i, uint16_t(base + i));
        return p.parse(h, bb, true);
    };
    Ie1SpritePack heads, bodies, hpal, bpal;
    expect(sprite_pack(750, 1, heads) && sprite_pack(10550, 4, bodies) && palette_pack(3, 0x100, hpal) &&
               palette_pack(9, 0x200, bpal),
           "avatar: packs parse");
    Ie1CharacterSprite sp;
    expect(parse_ie1_avatar("7,3,1,2,0", a) && sp.load_avatar_from(wearset, heads, hpal, bodies, bpal, a) && sp.loaded(),
           "avatar: loads from its parts");
    std::vector<uint8_t> px;
    expect(sp.render(ie1_sprite_anim_index(4, 0), 0, px) && px[size_t(0 * 32 + 8) * 4 + 3] == 31 &&
               (px[size_t(8) * 4] | px[size_t(8) * 4 + 1] << 5 | px[size_t(8) * 4 + 2] << 10) == 0x101,
           "avatar: renders head over body");
    a.head = 8;
    expect(!sp.load_avatar_from(wearset, heads, hpal, bodies, bpal, a) && !sp.loaded(), "avatar: a missing head fails");
    expect(parse_ie1_avatar("7,3,0,2,0", a) && !sp.load_avatar_from(wearset, heads, hpal, bodies, bpal, a),
           "avatar: a body type without that body fails");
    expect(parse_ie1_avatar("7,3,1,2,0,7fff,-,-,-", a) && sp.load_avatar_from(wearset, heads, hpal, bodies, bpal, a),
           "avatar: colours do not stop it loading");

    // With the real files of a dump (development only: IE1_EXTRACT_FILES=<.../files>): Axel's head
    // and palette, the Raimon uniform (401), pink hair.
    if (const char* dir = std::getenv("IE1_EXTRACT_FILES"); dir && *dir) {
        auto read = [&](const std::string& rel, std::vector<uint8_t>& bytes) {
            std::ifstream f(std::string(dir) + "/" + rel, std::ios::binary);
            if (!f) return false;
            bytes.assign(std::istreambuf_iterator<char>(f), {});
            return true;
        };
        std::vector<uint8_t> ws, h, d;
        Ie1SpritePack packs[4];
        const char* names[4] = {"pch", "pph", "pcb", "ppb"};
        bool ok = read("data_iz/logic/wearset.dat", ws);
        for (int i = 0; i < 4 && ok; i++) {
            ok = read(std::string("data_iz/spr/char/") + names[i] + ".pkh", h) &&
                 read(std::string("data_iz/spr/char/") + names[i] + ".pkb", d) && packs[i].parse(h, d, i & 1);
        }
        expect(ok, "avatar (dump): files read");
        Ie1CharacterSprite axel;
        expect(parse_ie1_avatar("10,10,0,401,0,7c1f,-,-,-", a) &&
                   axel.load_avatar_from(ws, packs[0], packs[1], packs[2], packs[3], a),
               "avatar (dump): Axel's head on the uniform loads");
        expect(axel.render(ie1_sprite_anim_index(4, 0), 0, px), "avatar (dump): renders");
        bool pink = false;
        for (size_t i = 0; i + 3 < px.size(); i += 4) pink |= px[i + 3] && (px[i] | px[i + 1] << 5 | px[i + 2] << 10) == 0x7C1F;
        expect(pink, "avatar (dump): the hair's lightest shade is the chosen colour");
    }
}

// --- Reconnection without restarting the game (docs/online/IE1-RECONNECT.md) ----------------

#ifndef _WIN32
// A stand-in for the launcher's ticket endpoint: answers `status` + `body` to every request
// that carries the right key, 401 otherwise; counts the requests.
class FakeTicketEndpoint {
public:
    FakeTicketEndpoint() {
        fd_ = ::socket(AF_INET, SOCK_STREAM, 0);
        sockaddr_in a{};
        a.sin_family = AF_INET;
        a.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
        a.sin_port = 0;
        ::bind(fd_, reinterpret_cast<sockaddr*>(&a), sizeof a);
        ::listen(fd_, 8);
        socklen_t len = sizeof a;
        ::getsockname(fd_, reinterpret_cast<sockaddr*>(&a), &len);
        port_ = ntohs(a.sin_port);
        thread_ = std::thread([this] { serve(); });
    }
    ~FakeTicketEndpoint() {
        stop_ = true;
        ::shutdown(fd_, SHUT_RDWR);
        ::close(fd_);
        if (thread_.joinable()) thread_.join();
    }
    std::string url() const { return "http://127.0.0.1:" + std::to_string(port_) + "/v1/online/ticket-refresh"; }
    void answer(int status, std::string body) {
        std::lock_guard<std::mutex> lk(mu_);
        status_ = status;
        body_ = std::move(body);
    }
    int requests() const { return requests_.load(); }

private:
    void serve() {
        while (!stop_) {
            const int c = ::accept(fd_, nullptr, nullptr);
            if (c < 0) return;
            std::string req;
            char buf[512];
            while (req.find("\r\n\r\n") == std::string::npos) {
                const ssize_t n = ::recv(c, buf, sizeof buf, 0);
                if (n <= 0) break;
                req.append(buf, size_t(n));
            }
            requests_++;
            int status;
            std::string body;
            {
                std::lock_guard<std::mutex> lk(mu_);
                status = status_;
                body = body_;
            }
            if (req.rfind("GET /v1/online/ticket-refresh HTTP/1.1\r\n", 0) != 0 ||
                req.find("\r\nAuthorization: Bearer test-key-123\r\n") == std::string::npos) {
                status = 401;
                body = R"({"error":"unauthorized"})";
            }
            const std::string resp = "HTTP/1.1 " + std::to_string(status) + " X\r\nContent-Type: application/json\r\n" +
                                     "Content-Length: " + std::to_string(body.size()) + "\r\nConnection: close\r\n\r\n" + body;
            ::send(c, resp.data(), resp.size(), 0);
            ::close(c);
        }
    }
    int fd_ = -1;
    uint16_t port_ = 0;
    std::thread thread_;
    std::atomic<bool> stop_{false};
    std::atomic<int> requests_{0};
    std::mutex mu_;
    int status_ = 200;
    std::string body_;
};

// A gateway that welcomes, then (the first `drops` times) drops the connection.
class DroppingTransport final : public OnlineTransport {
public:
    DroppingTransport(std::vector<ServerMessage> msgs, bool drop) : inner_(std::move(msgs)), drop_(drop) {}
    bool connect(const ParsedServerUrl& u, uint32_t t) override { return inner_.connect(u, t); }
    void close() override { inner_.close(); }
    bool is_connected() const override { return inner_.is_connected(); }
    TransportIoResult read_nonblocking(uint8_t* buf, size_t cap, size_t& out) override {
        const TransportIoResult r = inner_.read_nonblocking(buf, cap, out);
        if (r == TransportIoResult::Ok) delivered_ = true;
        if (r == TransportIoResult::WouldBlock && drop_ && delivered_) {
            if (++idle_reads_ > 20) return TransportIoResult::Disconnected;
        }
        return r;
    }
    TransportIoResult write_nonblocking(const uint8_t* buf, size_t len, size_t& out) override {
        return inner_.write_nonblocking(buf, len, out);
    }
    bool poll_ready(uint32_t timeout_ms, bool w) override { return inner_.poll_ready(timeout_ms, w); }

private:
    MockWssTransport inner_;
    bool drop_;
    bool delivered_ = false;
    int idle_reads_ = 0;
};
#endif

void test_reconnect() {
    // The policy: waits 1, 2, 4, 8, 15 then 30 s; a welcome starts over; final errors stop it.
    {
        OnlineReconnectPolicy p;
        expect(!p.due(10'000), "reconnect: the drop itself only starts the first wait");
        expect(!p.due(10'999) && p.due(11'000), "reconnect: first try after 1 s");
        p.tried(11'000);
        expect(!p.due(12'999) && p.due(13'000), "reconnect: second try 2 s later");
        p.tried(13'000);
        p.tried(17'000);
        p.tried(25'000);
        p.tried(40'000);
        expect(p.next_at_ms() == 70'000, "reconnect: the wait stops growing at 30 s");
        p.on_connected();
        expect(p.attempts() == 0 && !p.due(80'000) && p.due(81'000), "reconnect: a welcome starts over");
        for (uint32_t i = 0; i < OnlineReconnectPolicy::kMaxAttempts; i++) p.tried(100'000 + i);
        expect(p.gave_up() && !p.due(10'000'000), "reconnect: gives up after kMaxAttempts tries");
        OnlineReconnectPolicy q;
        q.stop_for_good();
        expect(q.gave_up(), "reconnect: stopped for good");
        expect(OnlineReconnectPolicy::is_final_error("session_replaced") &&
                   OnlineReconnectPolicy::is_final_error("account_banned") &&
                   OnlineReconnectPolicy::is_final_error("game_data_modified") &&
                   OnlineReconnectPolicy::is_final_error("game_update_required") &&
                   !OnlineReconnectPolicy::is_final_error("invalid_ticket") &&
                   !OnlineReconnectPolicy::is_final_error("rate_limited"),
               "reconnect: final server errors");
    }
#ifndef _WIN32
    // The launcher's endpoint: a ticket, the queue, a wrong key, nothing listening, not loopback.
    {
        FakeTicketEndpoint ep;
        std::string t;
        ep.answer(200, R"({"ticket":"iet_FRESH_RECONNECT_SECRET","ws_path":"/v1/online/ws"})");
        expect(fetch_launcher_ticket(ep.url(), "test-key-123", t) == TicketFetchResult::Ok &&
                   t == "iet_FRESH_RECONNECT_SECRET",
               "ticket fetch: fresh ticket");
        expect(fetch_launcher_ticket(ep.url(), "wrong-key", t) == TicketFetchResult::Refused && t.empty(),
               "ticket fetch: wrong key refused");
        ep.answer(202, R"({"status":"queued","position":2})");
        expect(fetch_launcher_ticket(ep.url(), "test-key-123", t) == TicketFetchResult::Queued, "ticket fetch: queued");
        ep.answer(200, R"({"nope":1})");
        expect(fetch_launcher_ticket(ep.url(), "test-key-123", t) == TicketFetchResult::Unavailable,
               "ticket fetch: an answer without ticket");
        expect(fetch_launcher_ticket("http://example.org/v1/online/ticket-refresh", "test-key-123", t, 200) ==
                   TicketFetchResult::Unavailable,
               "ticket fetch: never off the PC");
        expect(fetch_launcher_ticket("https://127.0.0.1:1/x", "test-key-123", t, 200) == TicketFetchResult::Unavailable,
               "ticket fetch: http only");
    }
    // The whole loop: welcomed, dropped, a new ticket from the launcher, welcomed again.
    {
        FakeTicketEndpoint ep;
        ep.answer(200, R"({"ticket":"iet_NEVER_LEAK_RECONNECT_SECRET"})");
        std::atomic<int> connections{0};
        OnlineSessionController ctrl;
        OnlineConfig cfg;
        cfg.server_url = "ws://127.0.0.1:9/v1/online/ws";
        cfg.ticket = "iet_NEVER_LEAK_MOCK_SECRET_3";
        OnlineSessionOptions opts;
        opts.bridge_options.keepalive_interval_ms = 0;
        opts.bridge_options.transport_factory = [&connections](const ParsedServerUrl&) {
            const int n = ++connections;
            return std::make_unique<DroppingTransport>(
                std::vector<ServerMessage>{ServerWelcome{"char-r", "Mark", Cartridge::Ie1Fr, 4, 2, 2, 200, false, 10}},
                n == 1);
        };
        // The player stands still on map 4 the whole time.
        opts.overworld_reader = [](Ie1OverworldSnapshot& o) {
            o.in_overworld = true;
            o.map_id = 4;
            o.x = 1.0f;
            o.y = 0.0f;
            o.z = 2.0f;
            return true;
        };
        int moves_first = 0, moves_second = 0;
        expect(ctrl.start("YEEF", cfg, opts), "reconnect loop: start");
        ctrl.set_ticket_source(ep.url(), "test-key-123");
        bool dropped = false, back = false;
        uint64_t now = 1000;
        const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(10);
        while (std::chrono::steady_clock::now() < deadline) {
            if (ctrl.tick(now).move_sent) ++(connections.load() == 1 ? moves_first : moves_second);
            if (ctrl.state() == OnlineState::Disconnected) dropped = true;
            if (dropped && connections.load() == 2 && ctrl.state() == OnlineState::Connected &&
                ctrl.reconnect_policy().attempts() == 0) {
                back = true;
                break;
            }
            now += 50;
            std::this_thread::sleep_for(std::chrono::milliseconds(5));
        }
        expect(dropped, "reconnect loop: the drop is seen");
        expect(back, "reconnect loop: welcomed again on a new connection without a restart");
        expect(ep.requests() == 1, "reconnect loop: one ticket asked for");
        // The new session's server does not know where the player stands: the same position is
        // sent again at once, without waiting for a step or the keepalive.
        for (int i = 0; i < 4 && moves_second == 0; ++i) {
            now += 50;
            if (ctrl.tick(now).move_sent) ++moves_second;
            std::this_thread::sleep_for(std::chrono::milliseconds(5));
        }
        expect(moves_first >= 1, "reconnect loop: position sent in the first session");
        expect(moves_second >= 1, "reconnect loop: still player's position sent again after the reconnection");
        ctrl.stop();
    }
    // A refused ticket (signed out) stops the tries; the player is told.
    {
        FakeTicketEndpoint ep;
        OnlineSessionController ctrl;
        OnlineConfig cfg;
        cfg.server_url = "ws://127.0.0.1:9/v1/online/ws";
        cfg.ticket = "iet_NEVER_LEAK_MOCK_SECRET_3";
        OnlineSessionOptions opts;
        opts.bridge_options.keepalive_interval_ms = 0;
        opts.bridge_options.transport_factory = [](const ParsedServerUrl&) {
            return std::make_unique<DroppingTransport>(
                std::vector<ServerMessage>{ServerWelcome{"char-r", "Mark", Cartridge::Ie1Fr, 4, 2, 2, 200, false, 1}},
                true);
        };
        expect(ctrl.start("YEEF", cfg, opts), "reconnect refused: start");
        ctrl.set_ticket_source(ep.url(), "wrong-key");
        uint64_t now = 1000;
        const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(10);
        while (std::chrono::steady_clock::now() < deadline && !ctrl.reconnect_policy().gave_up()) {
            ctrl.tick(now);
            now += 50;
            std::this_thread::sleep_for(std::chrono::milliseconds(5));
        }
        expect(ctrl.reconnect_policy().gave_up() && ep.requests() == 1, "reconnect refused: one try, then stopped");
        ctrl.stop();
    }
#endif
}

// --- Online boot (docs/online/IE1-ONLINE-BOOT.md) ------------------------------------------

struct BootRam {
    std::vector<uint8_t> bytes = std::vector<uint8_t>(kArm9MainRamSize, 0);
    void w32(uint32_t addr, uint32_t v) {
        const size_t o = addr - kArm9MainRamBase;
        for (int i = 0; i < 4; i++) bytes[o + i] = uint8_t(v >> (8 * i));
    }
    Arm9RamView view() const {
        Arm9RamView v;
        v.main_ram = bytes.data();
        v.main_ram_size = bytes.size();
        return v;
    }
};

Ie1AppState app_state(uint32_t current, uint32_t requested, uint32_t scene) {
    Ie1AppState st;
    st.valid = true;
    st.current_mode = current;
    st.requested_mode = requested;
    st.top_scene = scene;
    return st;
}

void test_online_boot() {
    // g_app, shifted like the rest of the BSS (relocations of 0x0203ECC0 in
    // config/ie1*/dsd/arm9/relocs.txt).
    const Ie1BootAddresses fr = ie1_boot_addresses(Cartridge::Ie1Fr);
    const Ie1BootAddresses en = ie1_boot_addresses(Cartridge::Ie1En);
    const Ie1BootAddresses it = ie1_boot_addresses(Cartridge::Ie1It);
    const Ie1BootAddresses es = ie1_boot_addresses(Cartridge::Ie1Es);
    expect(fr.app_addr == 0x020C4B00u, "boot: YEEF g_app");
    expect(en.app_addr == 0x020C45A0u, "boot: YEEP g_app");
    expect(it.app_addr == 0x020C4900u, "boot: YEEI g_app");
    expect(es.app_addr == 0x020C49E0u, "boot: YEES g_app");
    expect(kIe1OnlineBootResetParameter == 0x15u, "boot: the wireless mode's reset parameter");

    // The application state, as measured live on YEEF (title menu: mode 1, scene 0xA).
    BootRam ram;
    ram.w32(fr.app_addr + 0x08, 0);
    ram.w32(fr.app_addr + 0x0C, 1);
    ram.w32(fr.app_addr + 0x30, 0x021977C0u);
    ram.w32(0x021977C0u + 0x18, 0);
    ram.w32(0x021977C0u + 0x24, 0x0A);
    Ie1AppState st;
    expect(read_ie1_app_state(ram.view(), fr, st) && st.valid && st.current_mode == 1 && st.requested_mode == 0 &&
               st.top_scene == 0x0A,
           "boot: app state read from g_app and its SceneManager");
    ram.w32(0x021977C0u + 0x18, 1);  // a pushed scene: depth 1 -> entry at +0x20 + 0x18
    ram.w32(0x021977C0u + 0x3C, 0x0D);
    expect(read_ie1_app_state(ram.view(), fr, st) && st.top_scene == 0x0D, "boot: the top scene follows the depth");
    ram.w32(0x021977C0u + 0x18, 99);  // a broken depth: no scene, still valid
    expect(read_ie1_app_state(ram.view(), fr, st) && st.valid && st.top_scene == 0, "boot: a broken depth is refused");
    ram.w32(fr.app_addr + 0x30, 0x00001234u);  // a broken pointer
    expect(read_ie1_app_state(ram.view(), fr, st) && st.top_scene == 0, "boot: a broken SceneManager pointer is refused");
    Ie1BootAddresses outside;
    outside.app_addr = 0x01000000u;
    expect(!read_ie1_app_state(ram.view(), outside, st) && !st.valid, "boot: g_app out of RAM is refused");

    // The game's own steps: the same code in the four cartridges, data and overlay 15 shifted
    // (relocations of config/ie1*/dsd); IE2 has its own table.
    const OnlineStartAddresses sf = online_start_addresses(Cartridge::Ie1Fr);
    const OnlineStartAddresses se = online_start_addresses(Cartridge::Ie1En);
    const OnlineStartAddresses ss = online_start_addresses(Cartridge::Ie1Es);
    const OnlineStartAddresses s2 = online_start_addresses(Cartridge::Ie2FrFire);
    expect(sf.mapped() && se.mapped() && ss.mapped() && s2.mapped() && !OnlineStartAddresses{}.mapped(), "start: mapped");
    expect(sf.save_data_addr == 0x020CAC40u && se.save_data_addr == 0x020CA6E0u && s2.save_data_addr == 0x020CA380u,
           "start: the save data, from the slot byte");
    expect(sf.set_black_fn == 0x02132994u && se.set_black_fn == 0x02132434u && ss.set_black_fn == 0x02132874u,
           "start: overlay 15 moves with the BSS");
    expect(se.fade_addr == 0x020C48A0u && ss.field_place_addr == 0x020D4160u && se.main_init_fn == sf.main_init_fn,
           "start: shifted data, same main code");
    expect(s2.ie2 && !sf.ie2 && s2.name_offset == 0x4B0 && sf.name_offset == 0x4AC, "start: IE2's own offsets");
    expect(sf.match_addr + sf.save_count_offset == 0x020FA6FCu && s2.match_addr + s2.save_count_offset == 0x020FA0E8u &&
               se.save_count_offset == sf.save_count_offset,
           "start: the number of saves, where the file screen puts it");

    expect(sf.event_run_fn == 0x0214A11Cu && se.event_run_fn == 0x02149BBCu && ss.event_skip_fn == 0x0214BD60u && s2.event_run_fn == 0x0214BA0Cu && s2.event_skip_fn == 0x0214D874u,
           "start: the event commands, in overlay 15");

    // The cartridge's notices before the opening's movie (script 92010100), and nothing else.
    const auto notice = [](std::vector<uint16_t> ops) {
        return online_start_notice([&](int k) { return size_t(k) < ops.size() ? ops[size_t(k)] : uint16_t(0); });
    };
    const std::vector<uint16_t> opening = {0x2001, 0x3002, 0x3002, 0x2002, 0x2001, 0x3002, 0x2002, 0x3010, 0x3011};
    for (size_t k = 0; k < 7; k++) expect(notice({opening.begin() + long(k), opening.end()}), "start: each command of the notices is passed over");
    const std::vector<uint16_t> opening2 = {0x202C, 0x3002, 0x3002, 0x202D, 0x202C, 0x3002, 0x3002, 0x202D, 0x3010, 0x40B8};
    for (size_t k = 0; k < 8; k++) expect(notice({opening2.begin() + long(k), opening2.end()}), "start: IE2's notices too");
    expect(!notice({0x202C, 0x3002, 0x202D, 0x3004}), "start: a small scene of the story stays");
    expect(!notice({0x3010, 0x3011}) && !notice({0x3011}), "start: the movie and the scene play");
    expect(!notice({0x3002, 0x3010}), "start: a wait before a movie stays");
    expect(!notice({0x2001, 0x3002, 0x2002, 0x301D}) && !notice({0x2001, 0x3002}), "start: a picture of a scene stays");
    expect(!notice(std::vector<uint16_t>(40, 0x2002)), "start: never a long search");

    // The character's name in the game's letters.
    const auto text = [](const std::vector<uint8_t>& v) { return std::string(v.begin(), v.end()); };
    expect(text(online_player_name("Axel")) == "Axel", "start: a plain name");
    expect(text(online_player_name("Ren\xC3\xA9")) == "Ren\xBA", "start: an accent the cartridge has");
    expect(text(online_player_name(" \xE5\x86\x86" "Bo b ")) == "Bo b", "start: other letters and outer spaces left out");
    expect(online_player_name("\xE5\x86\x86\xE5\xA0\x82").empty() && online_player_name("").empty(), "start: no letter left");
    expect(online_player_name(std::string(40, 'a')).size() == kPlayerNameBytes, "start: the name's length");

    // The loading card: Solo never; on until the story mode lights the screens; on again when the
    // game leaves for its title; never for ever.
    HeldBehindCard card_inputs;
    expect(card_inputs.buttons(false, 0x0011) == 0x0011 && card_inputs.pen(false, true), "card: nothing held behind it");
    expect(card_inputs.buttons(true, 0x0011) == 0 && !card_inputs.pen(true, true), "card: the game sees no input");
    expect(card_inputs.buttons(false, 0x0013) == 0x0012, "card: A held from behind it waits, B and right go");
    expect(!card_inputs.pen(false, true) && !card_inputs.pen(false, true), "card: so does the click on « Yes »");
    expect(card_inputs.buttons(false, 0) == 0 && !card_inputs.pen(false, false), "card: let go");
    expect(card_inputs.buttons(false, 0x0001) == 0x0001 && card_inputs.pen(false, true), "card: the next press counts");
    OnlineStart card;
    card.tick(app_state(3, 0, 0x83), 0, 0);
    expect(card.phase() == OnlineStart::Phase::Off && !card.loading(), "start: Solo is untouched");
    card.begin();
    card.tick(app_state(0, 1, 0), kFadeBlack, kFadeBlack);
    card.tick(app_state(3, 0, 0x83), kFadeBlack, kFadeBlack);
    expect(card.loading(), "start: the card stays while the screens are black");
    card.tick(app_state(1, 0, 0x0A), 0, 0);
    expect(card.loading(), "start: no title behind the card is « in the world »");
    card.tick(app_state(3, 0, 0x83), kFadeBlack + 16, kFadeBlack);
    expect(card.loading(), "start: the other screen is waited for");
    card.tick(app_state(3, 0, 0x83), 0, kFadeBlack + 16);
    expect(card.phase() == OnlineStart::Phase::InWorld && card.entries() == 1, "start: in the world with the first light");
    card.begin();
    expect(card.loading() && card.entries() == 1, "start: the world opened again");
    for (uint64_t f = 1; f < OnlineStart::kOneScreenFrames; f++) card.tick(app_state(3, 0, 0x83), 0, kFadeBlack);
    expect(card.loading(), "start: one screen still black");
    card.tick(app_state(3, 0, 0x83), 0, kFadeBlack);
    expect(!card.loading() && !card.timed_out(), "start: a scene that keeps one screen black is not waited for");
    card.begin();
    for (uint64_t f = 0; f <= OnlineStart::kTimeoutFrames; f++) card.tick(app_state(3, 0, 0x83), kFadeBlack, kFadeBlack);
    expect(!card.loading() && card.timed_out(), "start: the card has a time limit");
    expect(std::string(online_start_phase_name(OnlineStart::Phase::InWorld)) == "in the world", "start: phase names");

    // START on the free overworld does nothing; anywhere else it reaches the game.
    Ie1OverworldSnapshot free_ow;
    free_ow.in_overworld = true;
    constexpr uint16_t kDsButtonA = 1;
    const uint16_t start_a = kDsButtonStart | kDsButtonA;
    expect(ie1_online_filter_buttons(start_a, app_state(3, 0, 0x83), free_ow) == kDsButtonA,
           "boot: START on the free overworld is dropped, A kept");
    Ie1OverworldSnapshot busy_ow = free_ow;
    busy_ow.busy = true;
    expect(ie1_online_filter_buttons(start_a, app_state(3, 0, 0x83), busy_ow) == start_a, "boot: START in a menu or event");
    expect(ie1_online_filter_buttons(start_a, app_state(2, 0, 0), free_ow) == start_a, "boot: START in a match");
    expect(ie1_online_filter_buttons(start_a, app_state(3, 0, 0x83), Ie1OverworldSnapshot{}) == start_a,
           "boot: START outside the overworld");
}

void test_online_player_prefs() {
    std::map<std::string, std::string> env;
    const OnlineEnvLookup get = [&](const char* name) -> const char* {
        auto it = env.find(name);
        return it == env.end() ? nullptr : it->second.c_str();
    };
    expect(parse_online_player_prefs(get) == OnlinePlayerPrefs{}, "prefs: defaults without the launcher's variables");
    expect(parse_online_player_prefs(nullptr) == OnlinePlayerPrefs{}, "prefs: defaults without a lookup");
    env = {{"NTR_ONLINE_SHOW_NAMES", "0"},
           {"NTR_ONLINE_CHAT_BUBBLES", "off"},
           {"NTR_ONLINE_FRIEND_NOTIFY", " FALSE "},
           {"NTR_ONLINE_CHAT_CHANNEL", "global"}};
    OnlinePlayerPrefs p = parse_online_player_prefs(get);
    expect(!p.show_names && !p.chat_bubbles && !p.friend_notify && p.chat_channel == OnlineChatDefault::Global,
           "prefs: every value read");
    env = {{"NTR_ONLINE_SHOW_NAMES", "yes"}, {"NTR_ONLINE_CHAT_CHANNEL", "lang"}};
    p = parse_online_player_prefs(get);
    expect(p.show_names && p.chat_channel == OnlineChatDefault::Language, "prefs: yes and the language channel");
    env = {{"NTR_ONLINE_SHOW_NAMES", "maybe"}, {"NTR_ONLINE_CHAT_BUBBLES", ""}, {"NTR_ONLINE_CHAT_CHANNEL", "party"}};
    expect(parse_online_player_prefs(get) == OnlinePlayerPrefs{}, "prefs: unknown values keep the defaults");
}

void test_online_autosave() {
    // The game's save manager and slot byte, shifted like the rest of the BSS (relocations of
    // 0x0203EE60 in config/ie1*/dsd/arm9/relocs.txt); the routines are at the same addresses.
    const Ie1SaveAddresses fr = ie1_save_addresses(Cartridge::Ie1Fr);
    const Ie1SaveAddresses en = ie1_save_addresses(Cartridge::Ie1En);
    const Ie1SaveAddresses it = ie1_save_addresses(Cartridge::Ie1It);
    const Ie1SaveAddresses es = ie1_save_addresses(Cartridge::Ie1Es);
    expect(fr.manager_addr == 0x020C51D0u && fr.slot_addr == 0x020CB134u, "autosave: YEEF manager and slot");
    expect(en.manager_addr == 0x020C4C70u && en.slot_addr == 0x020CABD4u, "autosave: YEEP manager and slot");
    expect(it.manager_addr == 0x020C4FD0u && it.slot_addr == 0x020CAF34u, "autosave: YEEI manager and slot");
    expect(es.manager_addr == 0x020C50B0u && es.slot_addr == 0x020CB014u, "autosave: YEES manager and slot");
    expect(fr.mapped() && en.mapped() && it.mapped() && es.mapped(), "autosave: the four European IE1 mapped");
    expect(kIe1SaveGameFn == 0x020384E0u && kIe1SavePollFn == 0x02038D48u, "autosave: the game's routines");
    expect(fr.save_fn == kIe1SaveGameFn && fr.poll_fn == kIe1SavePollFn && es.save_fn == kIe1SaveGameFn &&
               es.poll_fn == kIe1SavePollFn,
           "autosave: IE1 calls IE1's routines");
    expect(!Ie1SaveAddresses{}.mapped(), "autosave: an empty table is not mapped");

    // The interval: 2 minutes by default, NTR_ONLINE_AUTOSAVE_SECS clamped.
    expect(ie1_autosave_interval_secs(nullptr) == 120 && ie1_autosave_interval_secs("") == 120 &&
               ie1_autosave_interval_secs("abc") == 120 && ie1_autosave_interval_secs("-5") == 120,
           "autosave: default interval");
    expect(ie1_autosave_interval_secs("30") == 30 && ie1_autosave_interval_secs("1") == kIe1AutoSaveMinSecs &&
               ie1_autosave_interval_secs("99999999999999999999") == kIe1AutoSaveMaxSecs,
           "autosave: interval clamped");

    // The field menu's save screen: scene 0x60 on the bottom lane (measured on YEEF).
    const Ie1BootAddresses boot = ie1_boot_addresses(Cartridge::Ie1Fr);
    BootRam ram;
    ram.w32(boot.app_addr + 0x30, 0x021977C0u);
    ram.w32(0x021977C0u + 0x18, 0);
    ram.w32(0x021977C0u + 0x28, 0x83);
    expect(!ie1_save_screen_open(ram.view(), boot.app_addr), "autosave: the field is not the save screen");
    ram.w32(0x021977C0u + 0x18, 1);
    ram.w32(0x021977C0u + 0x40, 0x71);
    expect(!ie1_save_screen_open(ram.view(), boot.app_addr), "autosave: « Joueurs » is not the save screen");
    ram.w32(0x021977C0u + 0x40, 0x60);
    expect(ie1_save_screen_open(ram.view(), boot.app_addr), "autosave: the save screen");
    ram.w32(0x021977C0u + 0x18, 0);  // popped: the stale entry stays, the depth says it is gone
    expect(!ie1_save_screen_open(ram.view(), boot.app_addr), "autosave: a popped save screen");
    ram.w32(boot.app_addr + 0x30, 0x00001234u);
    expect(!ie1_save_screen_open(ram.view(), boot.app_addr), "autosave: a broken SceneManager pointer");

    Ie1AutoSaveInput calm;
    calm.story_mode = true;
    calm.in_overworld = true;
    calm.has_coordinates = true;
    calm.map_id = 1825;
    expect(Ie1AutoSave::safe(calm), "autosave: the free overworld is safe");
    for (int field = 0; field < 6; field++) {
        Ie1AutoSaveInput in = calm;
        if (field == 0) in.story_mode = false;      // title, match, mode change
        if (field == 1) in.in_overworld = false;    // a movie
        if (field == 2) in.busy = true;             // an event, a dialogue, a menu
        if (field == 3) in.has_coordinates = false;
        if (field == 4) in.map_id = 0;              // a map change
        if (field == 5) in.write_pending = true;    // the game's own save is writing
        expect(!Ie1AutoSave::safe(in), "autosave: each unsafe state is refused");
    }

    // Solo: never on.
    Ie1AutoSave solo;
    solo.request(Ie1AutoSave::Reason::Quit);
    expect(!solo.on() && !solo.tick(calm) && !solo.urgent(), "autosave: Solo never saves");

    // Every interval, at a calm moment that lasted kIe1AutoSaveSettleFrames.
    Ie1AutoSave a;
    a.start(600);
    int starts = 0;
    for (int f = 0; f < 599; f++) starts += a.tick(calm);
    expect(starts == 0 && a.phase() == Ie1AutoSave::Phase::Idle, "autosave: nothing before the interval");
    expect(a.tick(calm) && a.phase() == Ie1AutoSave::Phase::Due, "autosave: due at the interval");
    a.on_started(0);
    expect(a.writing() && !a.tick(calm), "autosave: the write runs, no second call");
    a.on_polled(1);
    expect(a.writing(), "autosave: Poll 1 is still writing");
    a.on_polled(0);
    expect(a.phase() == Ie1AutoSave::Phase::Idle && a.saves() == 1 && a.take_outcome() == Ie1AutoSave::Outcome::Saved &&
               a.take_outcome() == Ie1AutoSave::Outcome::None,
           "autosave: saved once, told once");
    starts = 0;
    for (int f = 0; f < 599; f++) starts += a.tick(calm);
    expect(starts == 0 && a.tick(calm), "autosave: the next one an interval later");

    // A menu, an event or a map change: the save waits for a calm overworld again.
    Ie1AutoSave w;
    w.start(10);
    Ie1AutoSaveInput menu = calm;
    menu.busy = true;
    for (int f = 0; f < 200; f++) expect(!w.tick(menu), "autosave: never in a menu");
    starts = 0;
    int first = -1;
    for (int f = 0; f < 60; f++) {
        if (w.tick(calm) && first < 0) first = f;
    }
    expect(first == int(kIe1AutoSaveSettleFrames) - 1, "autosave: after the settle frames once the menu is closed");
    Ie1AutoSave m;
    m.start(1);
    for (uint32_t f = 0; f + 1 < kIe1AutoSaveSettleFrames; f++) m.tick(calm);
    Ie1AutoSaveInput other_map = calm;
    other_map.map_id = 1826;
    expect(!m.tick(other_map) && m.safe_frames() == 1, "autosave: a new map starts the calm again");

    // Refused by the game (no card, its buffer could not be allocated): a retry 30 s later.
    Ie1AutoSave r;
    r.start(60 * 120);
    r.request(Ie1AutoSave::Reason::Disconnect);
    for (uint32_t f = 0; f + 1 < kIe1AutoSaveSettleFrames; f++) expect(!r.tick(calm), "autosave: settling");
    expect(r.tick(calm) && r.urgent() && r.reason() == Ie1AutoSave::Reason::Disconnect, "autosave: connection lost: now");
    r.on_started(-0x7C);
    expect(r.phase() == Ie1AutoSave::Phase::Idle && !r.urgent() && r.take_outcome() == Ie1AutoSave::Outcome::Refused,
           "autosave: refused");
    starts = 0;
    for (uint64_t f = 0; f + 1 < kIe1AutoSaveRetryFrames; f++) starts += r.tick(calm);
    expect(starts == 0 && r.tick(calm), "autosave: retried 30 s later");
    r.on_started(0);
    for (uint32_t f = 0; f <= kIe1AutoSaveWriteTimeoutFrames; f++) r.tick(calm);
    expect(r.take_outcome() == Ie1AutoSave::Outcome::TimedOut && !r.writing(), "autosave: a write that never ends");
    r.on_polled(0);  // a late answer is ignored
    expect(r.saves() == 0, "autosave: a late answer is not a save");

    // Quit during an interval save: the request waits for the write to end.
    Ie1AutoSave q;
    q.start(1);
    for (uint32_t f = 0; f < kIe1AutoSaveSettleFrames; f++) q.tick(calm);
    q.on_started(0);
    q.request(Ie1AutoSave::Reason::Quit);
    expect(q.writing() && q.urgent(), "autosave: Quit while writing");
    q.on_polled(0);
    expect(!q.urgent() && q.saves() == 1, "autosave: Quit's save is the one that was writing");
    // The player saved in the game's menu: the interval starts again.
    Ie1AutoSave g;
    g.start(100);
    for (int f = 0; f < 90; f++) g.tick(calm);
    g.on_game_saved();
    starts = 0;
    for (int f = 0; f < 99; f++) starts += g.tick(calm);
    expect(starts == 0 && g.tick(calm), "autosave: the game's own save restarts the interval");
    expect(std::string(ie1_autosave_reason_name(Ie1AutoSave::Reason::Quit)) == "on quit", "autosave: reason names");

    // The signal file says which save it was.
    expect(online_save_signal_json(5, OnlineSaveReason::AutoSaved, 1, 7, 9).find("\"reason\":\"autosave\"") !=
               std::string::npos,
           "autosave: the signal's reason");
}

int main(int argc, char** argv) {
    if (argc == 4 && std::strcmp(argv[1], "--live") == 0) {
        return run_live_integration(argv[2], argv[3]);
    }

    test_solo_dormancy_zero_allocs();
    test_cartridge_scope_enforcement();
    test_version_aware_addresses_and_ram_reader();
    test_move_throttle();
    test_hud_sanitization();
    test_session_controller_mock_wss_and_hud();
    test_realtime_pvp_hooks_and_ram_checkpoint();
    test_remote_player_projection();
    test_remote_player_sprites();
    test_fair_play_notices();
    test_online_interface_state();
    test_reconnect();
    test_online_looks();
    test_online_avatar();
    test_online_boot();
    test_online_player_prefs();
    test_online_autosave();
    verify_log_hygiene("iet_NEVER_LEAK_RECONNECT_SECRET");
    verify_log_hygiene("iet_NEVER_LEAK_MOCK_SECRET_1");
    verify_log_hygiene("iet_NEVER_LEAK_MOCK_SECRET_2");
    verify_log_hygiene("iet_NEVER_LEAK_MOCK_SECRET_3");
    verify_log_hygiene("iet_NEVER_LEAK_MOCK_SECRET_PVP");
    verify_log_hygiene("iet_NEVER_LEAK_SCOPE_REJECTED_SECRET");

    if (g_failures == 0) {
        std::printf("ok\n");
        return 0;
    }
    return 1;
}
