// Unit and live loopback integration tests for runtime/src/ie1_online_hooks.cpp.
// Compiled and run by tools/tests/test_ie1_online_hooks.py.
//
// Usage:
//   ie1_online_hooks_test                        -> runs full offline unit test suite
//   ie1_online_hooks_test --live <url> <ticket>  -> runs live loopback WS session test
#include <ntr/common.h>
#include <ntr/ie1_online_hooks.h>

#include <atomic>
#include <cctype>
#include <chrono>
#include <cmath>
#include <cstdarg>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <limits>
#include <mutex>
#include <new>
#include <string>
#include <thread>
#include <vector>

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
        expect(!hud.visible && hud.state == OnlineState::Dormant &&
                   hud.status_line.empty() && hud.notice_line.empty(),
               "solo: hud_state is invisible and empty");

        expect(!ctrl.send_ping(1), "solo: send_ping returns false");
        expect(!ctrl.switch_channel(1), "solo: switch_channel returns false");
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

        ctrl.apply_server_message(ServerPartyInvited{"p1", "char-peer", "Axel"}, 3200);
        expect(ctrl.hud_state(3201).notice_line == "Party invite from Axel", "ctrl u16: party invite notice");

        ctrl.apply_server_message(ServerTradeCompleted{"t1", {}}, 3300);
        expect(ctrl.hud_state(3301).notice_line == "Trade completed", "ctrl u16: trade completed notice");

        ctrl.stop();
    }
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
    verify_log_hygiene("iet_NEVER_LEAK_MOCK_SECRET_1");
    verify_log_hygiene("iet_NEVER_LEAK_MOCK_SECRET_2");
    verify_log_hygiene("iet_NEVER_LEAK_SCOPE_REJECTED_SECRET");

    if (g_failures == 0) {
        std::printf("ok\n");
        return 0;
    }
    return 1;
}
