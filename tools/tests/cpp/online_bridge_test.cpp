// Unit and live loopback integration tests for runtime/src/online_bridge.cpp.
// Compiled and run by tools/tests/test_online_bridge.py.
//
// Usage:
//   online_bridge_test                        -> runs full offline unit test suite
//   online_bridge_test --live <url> <ticket>  -> connects to live loopback WS test server
#include <ntr/common.h>
#include <ntr/online_bridge.h>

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

// Allocation counter enabled only around strict zero-allocation Solo-mode checks.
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

void test_solo_dormant_zero_allocs() {
    set_env_var("NTR_ONLINE_SERVER", nullptr);
    set_env_var("NTR_ONLINE_TICKET", nullptr);
    set_env_var("NTR_ONLINE_CHARACTER_ID", nullptr);
    set_env_var("NTR_ONLINE_CHANNEL_ID", nullptr);
    set_env_var("NTR_ONLINE_RECONNECT_MATCH_ID", nullptr);

    g_alloc_count.store(0, std::memory_order_relaxed);
    g_count_allocs.store(true, std::memory_order_release);

    OnlineBridge bridge;
    const bool active_before = bridge.is_active();
    const OnlineState state_before = bridge.state();
    const bool started = bridge.start_from_env();
    const bool active_after = bridge.is_active();
    const OnlineState state_after = bridge.state();
    const OnlineStats st = bridge.stats();
    ServerMessage msg;
    const bool polled = bridge.poll_message(msg);
    const bool sent = bridge.send_ping(1);
    const bool sent_mm = bridge.send_join_matchmaking(MatchMode::Ranked);
    const bool sent_lm = bridge.send_leave_matchmaking();
    const bool sent_mf = bridge.send_match_frame(60, 0x1, 10, 20);
    const bool sent_mg = bridge.send_match_goal_event(60, MatchSide::Home);
    const bool sent_mp = bridge.send_match_phase_event(60, MatchPhase::FirstHalf);
    const bool sent_ls = bridge.send_match_leave_spectate();
    const bool sent_mr = bridge.send_submit_match_result(1, 0, false);
    const RealtimeMatchState ms = bridge.match_state();
    const auto chall = bridge.pending_match_challenge();
    RelayedMatchFrame rel_frame;
    const bool polled_rel = bridge.poll_relayed_match_frame(rel_frame);
    bridge.stop();

    MatchSessionClient dormant_match;
    const bool dm_active = dormant_match.has_active_match();
    const bool dm_part = dormant_match.is_participant();
    const bool dm_spec = dormant_match.is_spectator();
    const bool dm_polled = dormant_match.poll_relayed_frame(rel_frame);
    const auto dm_ch = dormant_match.latest_challenge();
    dormant_match.reset();

    g_count_allocs.store(false, std::memory_order_release);
    const size_t allocs = g_alloc_count.load(std::memory_order_relaxed);

    expect(!active_before, "solo: inactive on construction");
    expect(state_before == OnlineState::Dormant, "solo: dormant state on construction");
    expect(!started, "solo: start_from_env returns false when unset");
    expect(!active_after, "solo: remains inactive after start_from_env");
    expect(state_after == OnlineState::Dormant, "solo: remains dormant after start_from_env");
    expect(!polled, "solo: poll_message returns false when dormant");
    expect(!sent, "solo: send_ping returns false when dormant");
    expect(!sent_mm && !sent_lm && !sent_mf && !sent_mg && !sent_mp && !sent_ls && !sent_mr,
           "solo: all PvP match outbound helpers return false when dormant");
    expect(!ms.active && !chall.has_value() && !polled_rel,
           "solo: match_state/challenge/relayed_frame inactive when dormant");
    expect(!dm_active && !dm_part && !dm_spec && !dm_polled && !dm_ch.has_value(),
           "solo: default MatchSessionClient inactive");
    expect(st.messages_sent == 0 && st.messages_received == 0, "solo: zero traffic stats");
    expect(allocs == 0, "solo: zero heap allocations while dormant");

    // Verify env parser accepts complete variables and parses optional fields.
    set_env_var("NTR_ONLINE_SERVER", "ws://127.0.0.1:9000/v1/online/ws");
    set_env_var("NTR_ONLINE_TICKET", "iet_secret_env_ticket_12345");
    set_env_var("NTR_ONLINE_CHARACTER_ID", "char-env-1");
    set_env_var("NTR_ONLINE_CHANNEL_ID", "4");
    set_env_var("NTR_ONLINE_RECONNECT_MATCH_ID", "match-resume-42");

    OnlineConfig cfg;
    expect(load_online_config_from_env(cfg), "env: load_online_config_from_env succeeds when set");
    expect(cfg.server_url == "ws://127.0.0.1:9000/v1/online/ws", "env: server_url parsed");
    expect(cfg.ticket == "iet_secret_env_ticket_12345", "env: ticket parsed");
    expect(cfg.character_id == "char-env-1", "env: character_id parsed");
    expect(cfg.channel_id == 4, "env: channel_id parsed");
    expect(cfg.reconnect_match_id == "match-resume-42", "env: reconnect_match_id parsed");
    cfg.clear_secret();
    expect(cfg.ticket.empty(), "env: clear_secret empties ticket");

    set_env_var("NTR_ONLINE_SERVER", nullptr);
    set_env_var("NTR_ONLINE_TICKET", nullptr);
    set_env_var("NTR_ONLINE_CHARACTER_ID", nullptr);
    set_env_var("NTR_ONLINE_CHANNEL_ID", nullptr);
    set_env_var("NTR_ONLINE_RECONNECT_MATCH_ID", nullptr);
}

void test_url_security_validation() {
    ParsedServerUrl u;

    // Accepted URLs.
    expect(parse_and_validate_server_url("wss://online.example.org/v1/online/ws", u) &&
               u.use_tls && !u.is_loopback && u.host == "online.example.org" && u.port == 443 &&
               u.host_header == "online.example.org" && u.path == "/v1/online/ws",
           "url: accept wss default port");
    expect(parse_and_validate_server_url("WSS://Online.Example.ORG:8443/v1/online/ws?v=1", u) &&
               u.use_tls && u.host == "online.example.org" && u.port == 8443 &&
               u.host_header == "online.example.org:8443" && u.path == "/v1/online/ws?v=1",
           "url: accept wss custom port and query");
    expect(parse_and_validate_server_url("ws://127.0.0.1:8080/v1/online/ws", u) &&
               !u.use_tls && u.is_loopback && u.host == "127.0.0.1" && u.port == 8080 &&
               u.host_header == "127.0.0.1:8080",
           "url: accept loopback 127.0.0.1");
    expect(parse_and_validate_server_url("ws://localhost:3000", u) &&
               !u.use_tls && u.is_loopback && u.host == "localhost" && u.port == 3000 && u.path == "/",
           "url: accept loopback localhost without trailing slash");
    expect(parse_and_validate_server_url("ws://[::1]:8081/ws", u) &&
               !u.use_tls && u.is_loopback && u.host == "::1" && u.port == 8081 &&
               u.host_header == "[::1]:8081" && u.path == "/ws",
           "url: accept loopback IPv6 [::1]");
    expect(parse_and_validate_server_url("wss://[::1]/v1/online/ws", u) &&
               u.use_tls && u.is_loopback && u.host == "::1" && u.port == 443 && u.host_header == "[::1]",
           "url: accept wss IPv6 [::1]");

    // Rejected URLs.
    const char* bad_urls[] = {
        "",
        "ws://online.example.org/v1/online/ws",
        "ws://192.168.1.10:8080/v1/online/ws",
        "ws://localhost.evil.com/v1/online/ws",
        "ws://127.0.0.1.evil.com/v1/online/ws",
        "ws://sub.localhost/v1/online/ws",
        "ws://evil-localhost/v1/online/ws",
        "ws://localhost@evil.com/v1/online/ws",
        "wss://user:pass@online.example.org/v1/online/ws",
        "http://127.0.0.1:8080/v1/online/ws",
        "https://online.example.org/v1/online/ws",
        "wss://online.example.org:0/ws",
        "wss://online.example.org:65536/ws",
        "wss://online.example.org:abc/ws",
        "wss://online.example.org:/ws",
        "wss://online.example.org/ws\r\nX-Injected: yes",
        "wss://online.example.org/ws#fragment",
        "ws://[::1/ws",
        "ws://::1:8080/ws",
        "ws://.localhost/ws",
        "ws://localhost./ws",
        "wss://bad..host.example/ws",
    };
    for (const char* bad : bad_urls) {
        expect(!parse_and_validate_server_url(bad, u), bad);
    }

    // PlainSocketTransport MUST refuse wss:// even on loopback.
    ParsedServerUrl wss_loopback;
    expect(parse_and_validate_server_url("wss://127.0.0.1:443/v1/online/ws", wss_loopback),
           "url: parse wss loopback");
    PlainSocketTransport plain;
    expect(!plain.connect(wss_loopback, 50), "transport: PlainSocketTransport rejects wss://");

    // OnlineBridge MUST refuse wss:// cleanly when no TLS transport factory is registered.
    OnlineBridge bridge;
    OnlineConfig wss_cfg;
    wss_cfg.server_url = "wss://online.example.org/v1/online/ws";
    wss_cfg.ticket = "iet_NEVER_LEAK_THIS_SECRET_TICKET_XYZ";
    expect(!bridge.start(wss_cfg), "bridge: refuses wss without registered TLS backend");
    expect(!bridge.is_active(), "bridge: remains dormant after wss rejection");

    // OnlineBridge rejects remote ws:// cleanly without logging ticket.
    OnlineConfig bad_cfg;
    bad_cfg.server_url = "ws://localhost.evil.com/v1/online/ws";
    bad_cfg.ticket = "iet_NEVER_LEAK_THIS_SECRET_TICKET_XYZ";
    expect(!bridge.start(bad_cfg), "bridge: rejects remote plaintext ws://");
    expect(!bridge.is_active(), "bridge: remains dormant after url rejection");
}

void test_crypto_and_rfc6455_handshake() {
    // FIPS 180-4 SHA-1 test vectors.
    const auto empty_sha1 = sha1_digest(nullptr, 0);
    const std::array<uint8_t, 20> kEmptyExpected = {
        0xda, 0x39, 0xa3, 0xee, 0x5e, 0x6b, 0x4b, 0x0d, 0x32, 0x55,
        0xbf, 0xef, 0x95, 0x60, 0x18, 0x90, 0xaf, 0xd8, 0x07, 0x09};
    expect(empty_sha1 == kEmptyExpected, "sha1: empty input vector");

    const char* abc = "abc";
    const auto abc_sha1 = sha1_digest(reinterpret_cast<const uint8_t*>(abc), 3);
    const std::array<uint8_t, 20> kAbcExpected = {
        0xa9, 0x99, 0x3e, 0x36, 0x47, 0x06, 0x81, 0x6a, 0xba, 0x3e,
        0x25, 0x71, 0x78, 0x50, 0xc2, 0x6c, 0x9c, 0xd0, 0xd8, 0x9d};
    expect(abc_sha1 == kAbcExpected, "sha1: abc vector");

    // Multi-block (>64 bytes) SHA-1 vector.
    const std::string long_in = "abcdbcdecdefdefgefghfghighijhijkijkljklmklmnlmnomnopnopq";
    const auto long_sha1 = sha1_digest(reinterpret_cast<const uint8_t*>(long_in.data()), long_in.size());
    const std::array<uint8_t, 20> kLongExpected = {
        0x84, 0x98, 0x3e, 0x44, 0x1c, 0x3b, 0xd2, 0x6e, 0xba, 0xae,
        0x4a, 0xa1, 0xf9, 0x51, 0x29, 0xe5, 0xe5, 0x46, 0x70, 0xf1};
    expect(long_sha1 == kLongExpected, "sha1: 56-byte two-block padding vector");

    // RFC 4648 Base64 vectors.
    const std::pair<const char*, const char*> b64_cases[] = {
        {"", ""},
        {"f", "Zg=="},
        {"fo", "Zm8="},
        {"foo", "Zm9v"},
        {"foob", "Zm9vYg=="},
        {"fooba", "Zm9vYmE="},
        {"foobar", "Zm9vYmFy"},
    };
    for (const auto& [raw, enc] : b64_cases) {
        const std::string got = base64_encode(reinterpret_cast<const uint8_t*>(raw), std::strlen(raw));
        expect(got == enc, "base64: encode vector");
        std::vector<uint8_t> dec;
        expect(base64_decode(enc, dec), "base64: decode vector");
        expect(std::string(dec.begin(), dec.end()) == raw, "base64: round-trip match");
    }
    std::vector<uint8_t> bad_b64;
    expect(!base64_decode("Zg=", bad_b64), "base64: reject non-multiple-of-4");
    expect(!base64_decode("Zh==", bad_b64), "base64: reject non-canonical padding bits");
    expect(!base64_decode("!!!!", bad_b64), "base64: reject invalid characters");

    // RFC 6455 section 1.3 official handshake vector.
    const std::string accept = ws_compute_accept_key("dGhlIHNhbXBsZSBub25jZQ==");
    expect(accept == "s3pPLMBiTxaQ9kYGzzhZRbK+xOo=", "rfc6455: Sec-WebSocket-Accept test vector");

    // Handshake request and response validation.
    ParsedServerUrl url;
    expect(parse_and_validate_server_url("ws://127.0.0.1:8080/v1/online/ws", url), "ws: parse url");
    const std::string req = ws_build_handshake_request(url, "dGhlIHNhbXBsZSBub25jZQ==", "0.1.62");
    expect(req.find("GET /v1/online/ws HTTP/1.1\r\n") == 0, "ws: handshake GET line");
    expect(req.find("Host: 127.0.0.1:8080\r\n") != std::string::npos, "ws: handshake Host header");
    expect(req.find("Sec-WebSocket-Key: dGhlIHNhbXBsZSBub25jZQ==\r\n") != std::string::npos, "ws: handshake Key header");
    expect(req.find("Sec-WebSocket-Version: 13\r\n") != std::string::npos, "ws: handshake Version header");

    const std::string good_resp =
        "HTTP/1.1 101 Switching Protocols\r\n"
        "upgrade: WebSocket\r\n"
        "Connection: keep-alive, Upgrade\r\n"
        "Sec-WebSocket-Accept: s3pPLMBiTxaQ9kYGzzhZRbK+xOo=\r\n";
    expect(ws_validate_handshake_response(good_resp, accept), "ws: valid 101 response accepted");

    const std::string wrong_accept =
        "HTTP/1.1 101 Switching Protocols\r\n"
        "Upgrade: websocket\r\n"
        "Connection: Upgrade\r\n"
        "Sec-WebSocket-Accept: AAAAAAAAAAAAAAAAAAAAAAAAAAA=\r\n";
    expect(!ws_validate_handshake_response(wrong_accept, accept), "ws: wrong accept rejected");

    const std::string wrong_status =
        "HTTP/1.1 200 OK\r\n"
        "Upgrade: websocket\r\n"
        "Connection: Upgrade\r\n"
        "Sec-WebSocket-Accept: s3pPLMBiTxaQ9kYGzzhZRbK+xOo=\r\n";
    expect(!ws_validate_handshake_response(wrong_status, accept), "ws: non-101 status rejected");

    // CSPRNG sanity check.
    uint8_t r1[16] = {};
    uint8_t r2[16] = {};
    expect(csprng_bytes(r1, sizeof(r1)) && csprng_bytes(r2, sizeof(r2)), "csprng: succeeds");
    expect(std::memcmp(r1, r2, sizeof(r1)) != 0, "csprng: produces distinct outputs");
}

void test_ws_framing_and_caps() {
    // 1. Masked frame encode & decode across 7-bit, 16-bit, and 64-bit length encodings.
    const size_t sizes[] = {0, 5, 125, 126, 1024, kMaxWsFrameBytes};
    const uint8_t mask_key[4] = {0x37, 0xFA, 0x21, 0x3D};

    for (size_t sz : sizes) {
        std::string payload(sz, 'A');
        for (size_t i = 0; i < sz; ++i) payload[i] = static_cast<char>('A' + (i % 26));

        std::vector<uint8_t> wire;
        expect(ws_encode_frame(WsOpcode::Text,
                               reinterpret_cast<const uint8_t*>(payload.data()),
                               payload.size(),
                               true,
                               mask_key,
                               wire),
               "ws frame: encode masked");

        if (sz >= 4) {
            // Confirm payload bytes on wire are actually XOR-masked.
            const size_t hdr = 2 + (sz <= 125 ? 0 : (sz <= 65535 ? 2 : 8)) + 4;
            expect(wire[hdr] == static_cast<uint8_t>(payload[0] ^ mask_key[0]), "ws frame: masked byte matches XOR");
            expect(wire[hdr] != static_cast<uint8_t>(payload[0]), "ws frame: masked byte differs from plaintext");
        }

        // Strict client decoder (require_unmasked = true) must reject masked server frames.
        WsFrameDecoder strict_dec(kMaxWsFrameBytes, true);
        expect(strict_dec.append(wire.data(), wire.size()), "ws frame: append to strict decoder");
        WsFrame f;
        expect(strict_dec.next_frame(f) == WsDecodeStatus::ProtocolViolation,
               "ws frame: client rejects masked server frame");

        // Server-side mode (require_unmasked = false) must unmask cleanly.
        WsFrameDecoder unmask_dec(kMaxWsFrameBytes, false);
        expect(unmask_dec.append(wire.data(), wire.size()), "ws frame: append to unmask decoder");
        expect(unmask_dec.next_frame(f) == WsDecodeStatus::FrameReady, "ws frame: decode masked frame");
        expect(f.opcode == WsOpcode::Text && f.payload.size() == sz, "ws frame: opcode and size match");
        expect(sz == 0 || std::memcmp(f.payload.data(), payload.data(), sz) == 0,
               "ws frame: unmasked payload exact match");
    }

    // 2. Oversized frame (> 64 KiB) rejected on encode AND decode without OOM.
    std::vector<uint8_t> oversize(kMaxWsFrameBytes + 1, 'X');
    std::vector<uint8_t> wire;
    expect(!ws_encode_frame(WsOpcode::Text, oversize.data(), oversize.size(), true, mask_key, wire),
           "ws frame: encode rejects > 64 KiB");

    // Craft raw unmasked header claiming payload length = 65537 (64-bit extended).
    const uint8_t huge_hdr[10] = {0x81, 0x7F, 0x00, 0x00, 0x00, 0x00, 0x00, 0x01, 0x00, 0x01};
    WsFrameDecoder cap_dec(kMaxWsFrameBytes, true);
    expect(cap_dec.append(huge_hdr, sizeof(huge_hdr)), "ws frame: append oversize header");
    WsFrame out;
    expect(cap_dec.next_frame(out) == WsDecodeStatus::FrameTooLarge,
           "ws frame: decoder rejects > 64 KiB frame immediately");

    // 3. Fragmented text message interleaved with a Ping control frame, fed byte-by-byte.
    std::vector<uint8_t> stream;
    // Fragment 1: FIN=0, Text, "Hello "
    stream.push_back(0x01);
    stream.push_back(0x06);
    for (char c : std::string_view("Hello ")) stream.push_back(static_cast<uint8_t>(c));
    // Interleaved Ping: FIN=1, Ping, "p"
    stream.push_back(0x89);
    stream.push_back(0x01);
    stream.push_back('p');
    // Fragment 2: FIN=1, Continuation, "IE1!"
    stream.push_back(0x80);
    stream.push_back(0x04);
    for (char c : std::string_view("IE1!")) stream.push_back(static_cast<uint8_t>(c));

    WsFrameDecoder frag_dec(kMaxWsFrameBytes, true);
    std::vector<WsFrame> got;
    for (uint8_t b : stream) {
        expect(frag_dec.append(&b, 1), "ws frag: append byte");
        while (true) {
            WsFrame f;
            const WsDecodeStatus s = frag_dec.next_frame(f);
            if (s == WsDecodeStatus::NeedMoreData) break;
            expect(s == WsDecodeStatus::FrameReady, "ws frag: valid frame");
            got.push_back(std::move(f));
        }
    }
    expect(got.size() == 2, "ws frag: received ping + reassembled text");
    expect(got[0].opcode == WsOpcode::Ping && got[0].payload.size() == 1 && got[0].payload[0] == 'p',
           "ws frag: interleaved ping decoded first");
    expect(got[1].opcode == WsOpcode::Text &&
               std::string(got[1].payload.begin(), got[1].payload.end()) == "Hello IE1!",
           "ws frag: fragmented text reassembled");

    // 4. Reject RSV bits, invalid UTF-8 text frame, and control frame > 125 bytes.
    const uint8_t rsv_frame[] = {0xC1, 0x00};
    WsFrameDecoder bad_dec(kMaxWsFrameBytes, true);
    bad_dec.append(rsv_frame, sizeof(rsv_frame));
    expect(bad_dec.next_frame(out) == WsDecodeStatus::ProtocolViolation, "ws frame: reject RSV1 set");

    const uint8_t bad_utf8_frame[] = {0x81, 0x02, 0xFF, 0xFE};
    bad_dec.reset();
    bad_dec.append(bad_utf8_frame, sizeof(bad_utf8_frame));
    expect(bad_dec.next_frame(out) == WsDecodeStatus::ProtocolViolation, "ws frame: reject invalid UTF-8 text");

    const uint8_t big_ping_hdr[] = {0x89, 126, 0x00, 126};
    bad_dec.reset();
    bad_dec.append(big_ping_hdr, sizeof(big_ping_hdr));
    expect(bad_dec.next_frame(out) == WsDecodeStatus::ProtocolViolation, "ws frame: reject >125 byte control frame");
}

void test_protocol_codec_all_variants() {
    // Helper validations matching ie-protocol unit tests.
    Cartridge cart = Cartridge::Ie1Fr;
    expect(parse_cartridge("YEEF", cart) && cart == Cartridge::Ie1Fr && std::string(cartridge_language(cart)) == "fr",
           "proto: cartridge YEEF");
    expect(parse_cartridge("YEEP", cart) && cart == Cartridge::Ie1En && std::string(cartridge_language(cart)) == "en",
           "proto: cartridge YEEP");
    expect(parse_cartridge("YEEI", cart) && cart == Cartridge::Ie1It && std::string(cartridge_language(cart)) == "it",
           "proto: cartridge YEEI");
    expect(parse_cartridge("YEES", cart) && cart == Cartridge::Ie1Es && std::string(cartridge_language(cart)) == "es",
           "proto: cartridge YEES");
    // IE2 French (private test, docs/online/IE2-HOOKS.md): known on the wire, never issued yet.
    expect(parse_cartridge("BEEF", cart) && cart == Cartridge::Ie2FrFire && std::string(cartridge_code(cart)) == "BEEF",
           "proto: cartridge BEEF (IE2 private test)");
    expect(parse_cartridge("BEBF", cart) && cart == Cartridge::Ie2FrBlizzard && std::string(cartridge_language(cart)) == "fr",
           "proto: cartridge BEBF (IE2 private test)");
    const std::pair<const char*, const char*> others[] = {{"BEEP", "en"}, {"BEBP", "en"}, {"BEEI", "it"},
                                                          {"BEBI", "it"}, {"BEES", "es"}, {"BEBS", "es"}};
    for (const auto& [code, language] : others) {
        expect(parse_cartridge(code, cart) && std::string(cartridge_code(cart)) == code &&
                   std::string(cartridge_language(cart)) == language, "proto: IE2 in another language");
    }
    expect(!parse_cartridge("YEEJ", cart) && !parse_cartridge("BEEJ", cart) && !parse_cartridge("ie2fr", cart),
           "proto: reject YEEJ, BEEJ, build IDs");

    expect(valid_position(12, 10.5f, 0.0f, -42.25f), "proto: valid position");
    expect(!valid_position(kMaxMapId + 1, 0, 0, 0), "proto: reject map_id > MAX_MAP_ID");
    expect(!valid_position(1, std::numeric_limits<float>::quiet_NaN(), 0, 0), "proto: reject NaN");
    expect(!valid_position(1, 0, std::numeric_limits<float>::infinity(), 0), "proto: reject Inf");
    expect(!valid_position(1, 0, 0, kMaxCoordAbs + 1.0f), "proto: reject coord > MAX_COORD_ABS");

    expect(chat_channel_restricted_under_16(ChatChannelGlobal{}), "proto: global restricted <16");
    expect(chat_channel_restricted_under_16(ChatChannelPrivate{"c1"}), "proto: private restricted <16");
    expect(!chat_channel_restricted_under_16(ChatChannelLocal{1}), "proto: local allowed <16");
    expect(!chat_channel_restricted_under_16(ChatChannelLanguage{"de"}), "proto: language de allowed <16");
    expect(!chat_channel_restricted_under_16(ChatChannelLanguage{"es"}), "proto: language es allowed <16");
    expect(!chat_channel_restricted_under_16(ChatChannelParty{"p1"}), "proto: party allowed <16");
    expect(!chat_channel_restricted_under_16(ChatChannelClub{"cl1"}), "proto: club allowed <16");

    // All 6 project languages supported for language chat channels.
    for (const char* lang : {"en", "fr", "it", "es", "de", "ja"}) {
        expect(is_supported_chat_language(lang), "proto: supported chat language");
    }
    expect(!is_supported_chat_language("") && !is_supported_chat_language("xx") &&
               !is_supported_chat_language("DE"),
           "proto: unsupported chat language rejected");

    expect(valid_trade_items({TradeItem{0, 42, 1}}), "proto: valid trade item");
    expect(valid_trade_items({}), "proto: empty trade offer valid");
    expect(!valid_trade_items({TradeItem{1, 10, 0}}), "proto: qty 0 rejected");
    expect(!valid_trade_items({TradeItem{1, 10, kMaxTradeItemQty + 1}}), "proto: qty > max rejected");
    expect(!valid_trade_items(std::vector<TradeItem>(kMaxTradeItems + 1, TradeItem{1, 1, 1})),
           "proto: > MAX_TRADE_ITEMS rejected");

    const MatchFrame sample_frame{
        "m1",
        42,
        120,
        0x001Fu,
        128,
        96,
        MatchActionKind::Hissatsu,
        uint64_t{0xDEADBEEFCAFEBABEULL},
    };
    const MatchFrame sample_frame_no_hash{
        "m1",
        1,
        1,
        0x0001u,
        0,
        0,
        MatchActionKind::Input,
        std::nullopt,
    };
    const MatchSessionSnapshot sample_snapshot{
        "m1",
        0x0123456789ABCDEFULL,
        MatchMode::Ranked,
        true,
        "char-1",
        "Mark",
        Cartridge::Ie1Fr,
        "char-2",
        "Axel",
        Cartridge::Ie1En,
        MatchPhase::FirstHalf,
        2,
        1,
        120,
        3,
        true,
        true,
        1797474000000LL,
    };

    // Exhaustive round-trip of ALL 28 ClientMessage variants + all 7 ChatChannel kinds & 6 languages.
    const std::vector<ClientMessage> client_msgs = {
        ClientHello{kProtocolVersion, "iet_tok_123", "0.1.62"},
        ClientPing{9007199254740995ULL},  // > 2^53: tests exact 64-bit integer fidelity!
        ClientMove{7, 12.5f, 0.0f, -3.25f, 2, 1, true},
        ClientSwitchChannel{3},
        ClientChat{ChatChannelLocal{7}, "Salut \"Raimon\" \\\n\t!"},
        ClientChat{ChatChannelLanguage{"en"}, "Let's play football!"},
        ClientChat{ChatChannelLanguage{"fr"}, "Équipe Raimon ⚡"},
        ClientChat{ChatChannelLanguage{"it"}, "Forza Raimon!"},
        ClientChat{ChatChannelLanguage{"es"}, "¡Golazo de España! ñ"},
        ClientChat{ChatChannelLanguage{"de"}, "Hallo! Unser Torwart hält jeden Schuss — ÄÖÜäöüß"},
        ClientChat{ChatChannelLanguage{"ja"}, "サッカーやろうぜ！"},
        ClientChat{ChatChannelGlobal{}, "Hello world"},
        ClientChat{ChatChannelPrivate{"char-2"}, "DM test"},
        ClientChat{ChatChannelRoom{"room-1"}, "GL HF"},
        ClientChat{ChatChannelParty{"party-1"}, "Ready!"},
        ClientChat{ChatChannelClub{"club-1"}, "GG!"},
        ClientCreateRoom{RoomKind::FriendlyMatch, 2},
        ClientCreateRoom{RoomKind::RankedMatch, 2},
        ClientCreateRoom{RoomKind::Trade, 2},
        ClientCreateRoom{RoomKind::CoopChallenge, 4},
        ClientJoinRoom{"AB12CD"},
        ClientLeaveRoom{},
        ClientRoomRelay{"AQIDBA=="},
        ClientJoinMatchmaking{MatchMode::Friendly},
        ClientJoinMatchmaking{MatchMode::Ranked},
        ClientLeaveMatchmaking{},
        ClientMatchChallenge{"char-2"},
        ClientMatchChallengeRespond{"ch1", true},
        ClientMatchChallengeRespond{"ch2", false},
        ClientMatchChallengeRespond{"ch3", false, "other_version"},
        ClientMatchFrame{sample_frame},
        ClientMatchFrame{sample_frame_no_hash},
        ClientMatchFrame{MatchFrame{"m1", 43, 121, 0, 255, 191, MatchActionKind::Tactics, std::nullopt}},
        ClientMatchFrame{MatchFrame{"m1", 44, 122, 0, 10, 20, MatchActionKind::Substitution, std::nullopt}},
        ClientMatchFrame{MatchFrame{"m1", 45, 123, 0, 10, 20, MatchActionKind::Timeout, std::nullopt}},
        ClientMatchGoalEvent{"m1", 240, MatchSide::Home},
        ClientMatchGoalEvent{"m1", 250, MatchSide::Away},
        ClientMatchPhaseEvent{"m1", 60, MatchPhase::FirstHalf},
        ClientMatchPhaseEvent{"m1", 300, MatchPhase::HalfTime},
        ClientMatchPhaseEvent{"m1", 360, MatchPhase::SecondHalf},
        ClientMatchPhaseEvent{"m1", 600, MatchPhase::ExtraTime},
        ClientMatchPhaseEvent{"m1", 720, MatchPhase::Penalties},
        ClientMatchPhaseEvent{"m1", 800, MatchPhase::Finished},
        ClientMatchSpectate{"m1"},
        ClientMatchLeaveSpectate{"m1"},
        ClientMatchReconnect{"m1"},
        ClientSubmitMatchResult{"match-1", 3, 1, false},
        ClientSubmitMatchResult{"match-2", 0, 3, true},
        ClientSubmitMatchResult{"match-3", 1, 1, false, 4, 3},
        ClientTradeSetOffer{{TradeItem{0, 101, 2}, TradeItem{2, 300, 5}}},
        ClientTradeSetReady{true},
        ClientTradeConfirm{},
        ClientPartyInvite{"char-2"},
        ClientPartyRespond{"party-1", true},
        ClientPartyLeave{},
        ClientPartyKick{"char-2"},
        ClientPartySyncChannel{},
    };

    for (size_t i = 0; i < client_msgs.size(); ++i) {
        std::string json;
        expect(encode_client_message(client_msgs[i], json), "client encode");
        ClientMessage decoded;
        expect(decode_client_message(json, decoded), "client decode");
        expect(decoded == client_msgs[i], "client round-trip equality");
    }

    // Golden JSON wire parity checks against Rust ie-protocol (commit ba84abd).
    auto check_client_golden = [](const ClientMessage& msg, std::string_view expected_json, const char* label) {
        std::string encoded;
        expect(encode_client_message(msg, encoded) && encoded == expected_json, label);
        ClientMessage decoded;
        expect(decode_client_message(expected_json, decoded) && decoded == msg, label);
    };
    check_client_golden(
        ClientMatchChallenge{"char-2"},
        R"({"type":"match_challenge","target_character_id":"char-2"})",
        "golden client: match_challenge");
    check_client_golden(
        ClientMatchChallengeRespond{"ch1", true},
        R"({"type":"match_challenge_respond","challenge_id":"ch1","accept":true})",
        "golden client: match_challenge_respond");
    check_client_golden(
        ClientMatchFrame{sample_frame},
        R"({"type":"match_frame","match_id":"m1","seq":42,"tick":120,"input_bits":31,"stylus_x":128,"stylus_y":96,"action_kind":"hissatsu","state_hash":16045690984503098046})",
        "golden client: match_frame with state_hash");
    check_client_golden(
        ClientMatchFrame{sample_frame_no_hash},
        R"({"type":"match_frame","match_id":"m1","seq":1,"tick":1,"input_bits":1,"stylus_x":0,"stylus_y":0,"action_kind":"input"})",
        "golden client: match_frame omits nullopt state_hash");
    check_client_golden(
        ClientMatchGoalEvent{"m1", 240, MatchSide::Home},
        R"({"type":"match_goal_event","match_id":"m1","tick":240,"scorer_side":"home"})",
        "golden client: match_goal_event");
    check_client_golden(
        ClientMatchPhaseEvent{"m1", 300, MatchPhase::HalfTime},
        R"({"type":"match_phase_event","match_id":"m1","tick":300,"next_phase":"half_time"})",
        "golden client: match_phase_event");
    check_client_golden(
        ClientMatchSpectate{"m1"},
        R"({"type":"match_spectate","match_id":"m1"})",
        "golden client: match_spectate");
    check_client_golden(
        ClientMatchLeaveSpectate{"m1"},
        R"({"type":"match_leave_spectate","match_id":"m1"})",
        "golden client: match_leave_spectate");
    check_client_golden(
        ClientMatchReconnect{"m1"},
        R"({"type":"match_reconnect","match_id":"m1"})",
        "golden client: match_reconnect");

    // Verify #[serde(default)] omitted fields on ClientMove, ClientSubmitMatchResult, and ClientMatchFrame.
    ClientMessage default_move;
    expect(decode_client_message(R"({"type":"move","map_id":1,"x":1.5,"y":0,"z":-2.5,"dir":0,"anim":0})",
                                 default_move) &&
               std::holds_alternative<ClientMove>(default_move) && !std::get<ClientMove>(default_move).busy,
           "client decode: omitted busy defaults false");
    ClientMessage default_submit;
    expect(decode_client_message(R"({"type":"submit_match_result","match_id":"m1","my_score":2,"opponent_score":1})",
                                 default_submit) &&
               std::holds_alternative<ClientSubmitMatchResult>(default_submit) &&
               !std::get<ClientSubmitMatchResult>(default_submit).forfeited,
           "client decode: omitted forfeited defaults false");
    ClientMessage default_frame;
    expect(decode_client_message(
               R"({"type":"match_frame","match_id":"m1","seq":5,"tick":10,"input_bits":0,"stylus_x":12,"stylus_y":34,"state_hash":null})",
               default_frame) &&
               std::holds_alternative<ClientMatchFrame>(default_frame) &&
               std::get<ClientMatchFrame>(default_frame).frame.action_kind == MatchActionKind::Input &&
               !std::get<ClientMatchFrame>(default_frame).frame.state_hash.has_value(),
           "client decode: omitted action_kind defaults Input and null state_hash decodes nullopt");

    // Exhaustive round-trip of ALL 35 ServerMessage variants.
    const PlayerPresence p1{"char-1", "Mark", Cartridge::Ie1Fr, 1, 2, 10.5f, 0.0f, -4.25f, 3, 1, false};
    const PlayerPresence p2{"char-2", "Axel", Cartridge::Ie1En, 1, 2, -2.0f, 1.0f, 8.5f, 1, 2, true};

    const std::vector<ServerMessage> server_msgs = {
        ServerWelcome{"char-1", "Mark", Cartridge::Ie1Fr, 1, 2, 14, 200, false},
        ServerQueued{3, 10, 200, 200, 45},
        ServerPong{9007199254740999ULL, 1765850000123LL},
        ServerPresenceSnapshot{1, 2, {p1, p2}},
        ServerPlayerMoved{p2},
        ServerPlayerLeft{"char-2"},
        ServerChatMessage{"msg-1", ChatChannelLanguage{"de"}, "char-2", "Lukas", "Torwart hält!", 1765850000455LL},
        ServerChatMessage{"msg-2", ChatChannelClub{"club-1"}, "char-2", "Axel", "Fire Tornado!", 1765850000456LL},
        ServerRoomJoined{"room-1", "ABCDEF", RoomKind::Trade, "char-1", {"char-1", "char-2"}, 2},
        ServerRoomUpdated{"room-1", "ABCDEF", "char-1", {"char-1"}},
        ServerRoomLeft{"room-1"},
        ServerRoomRelayed{"char-2", "AAAA"},
        ServerMatchmakingQueued{MatchMode::Ranked, 5},
        ServerMatchFound{"match-1", "XYZ123", MatchOpponent{"char-2", "Axel", Cartridge::Ie1It, 1080}, MatchMode::Ranked},
        ServerMatchChallenged{"ch1", "char-1", "Mark", Cartridge::Ie1Fr},
        ServerMatchChallengeDeclined{"ch1", "char-2"},
        ServerMatchChallengeDeclined{"ch2", "char-2", "left"},
        ServerMatchSessionStarted{sample_snapshot, MatchSide::Home},
        ServerMatchFrameAck{"m1", 42, 99, 120},
        ServerMatchFrameRelayed{"m1", "char-1", MatchSide::Home, 99, sample_frame},
        ServerMatchScoreUpdated{"m1", 240, 2, 1, MatchSide::Home},
        ServerMatchPhaseChanged{"m1", 300, MatchPhase::HalfTime},
        ServerMatchDesyncWarning{"m1", 360, 1, kMatchMaxDesyncMismatches, false},
        ServerMatchDesyncWarning{"m1", 480, 3, kMatchMaxDesyncMismatches, true},
        ServerMatchSpectateStarted{sample_snapshot},
        ServerMatchSpectateEnded{"m1", "match_finished"},
        ServerMatchPlayerDisconnected{"m1", "char-2", MatchSide::Away, 30},
        ServerMatchPlayerReconnected{"m1", "char-2", MatchSide::Away},
        ServerMatchReconnected{sample_snapshot, MatchSide::Away, 41},
        ServerMatchCompleted{"match-1", MatchStatus::Completed, 16, 1016},
        ServerMatchCompleted{"match-2", MatchStatus::Disputed, 0, 1016},
        ServerMatchCompleted{"match-3", MatchStatus::Cancelled, -12, 1004},
        ServerTradeStateUpdated{"room-1", 42,
                                {TradeParticipantState{"char-1", {TradeItem{0, 10, 1}}, true, false},
                                 TradeParticipantState{"char-2", {TradeItem{1, 55, 3}}, true, true}}},
        ServerTradeCompleted{"trade-1", {TradeItem{1, 55, 3}}},
        ServerTradeCancelled{"room-1", "partner_left"},
        ServerPartyInvited{"party-1", "char-1", "Mark"},
        ServerPartyUpdated{"party-1", "char-1", {PartyMember{"char-1", "Mark", Cartridge::Ie1Fr, 1, 2}}},
        ServerPartyDisbanded{"party-1", "disbanded"},
        ServerFriendStatusChanged{"char-2", true, uint32_t{5}, uint16_t{1}, std::nullopt},
        ServerFriendStatusChanged{"char-2", false, std::nullopt, std::nullopt, std::nullopt},
        ServerFriendStatusChanged{"char-2", true, uint32_t{5}, uint16_t{1}, std::string("Axel")},
        ServerError{"rate_limited", "Slow down"},
        ServerError{"muted", "Automatic mute for 15 minutes", std::string("2026-12-21T10:15:00Z"), uint64_t{900}, false},
        ServerError{"muted", "Your account is currently muted", std::nullopt, std::nullopt, true},
    };

    for (size_t i = 0; i < server_msgs.size(); ++i) {
        std::string json;
        expect(encode_server_message(server_msgs[i], json), "server encode");
        ServerMessage decoded;
        expect(decode_server_message(json, decoded), "server decode");
        expect(decoded == server_msgs[i], "server round-trip equality");
    }

    // Golden JSON wire parity checks for ALL 13 new ServerMessage variants against Rust ie-protocol.
    const std::string snap_json =
        R"({"match_id":"m1","rng_seed":81985529216486895,"mode":"ranked","rated":true,"home_character_id":"char-1","home_name":"Mark","home_cartridge":"YEEF","away_character_id":"char-2","away_name":"Axel","away_cartridge":"YEEP","phase":"first_half","score_home":2,"score_away":1,"tick":120,"spectator_count":3,"home_connected":true,"away_connected":true,"started_at_ms":1797474000000})";
    auto check_server_golden = [](const ServerMessage& msg, std::string_view expected_json, const char* label) {
        std::string encoded;
        expect(encode_server_message(msg, encoded) && encoded == expected_json, label);
        ServerMessage decoded;
        expect(decode_server_message(expected_json, decoded) && decoded == msg, label);
    };
    // `error`: the mute fields only when set (Rust skip_serializing_if), older frames still parse.
    check_server_golden(ServerError{"rate_limited", "Slow down"},
                        R"({"type":"error","code":"rate_limited","message":"Slow down"})", "golden server: error");
    check_server_golden(
        ServerError{"muted", "m", std::string("2026-12-21T10:15:00Z"), uint64_t{900}, false},
        R"({"type":"error","code":"muted","message":"m","muted_until":"2026-12-21T10:15:00Z","retry_after_secs":900})",
        "golden server: timed muted error");
    check_server_golden(ServerError{"muted", "m", std::nullopt, std::nullopt, true},
                        R"({"type":"error","code":"muted","message":"m","permanent":true})",
                        "golden server: permanent muted error");
    {
        ServerMessage bad;
        expect(!decode_server_message(R"({"type":"error","code":"muted","message":"m","retry_after_secs":"soon"})", bad),
               "server decode: wrong type of retry_after_secs rejected");
    }
    check_server_golden(
        ServerMatchChallenged{"ch1", "char-1", "Mark", Cartridge::Ie1Fr},
        R"({"type":"match_challenged","challenge_id":"ch1","from_character_id":"char-1","from_name":"Mark","from_cartridge":"YEEF"})",
        "golden server: match_challenged");
    check_server_golden(
        ServerMatchChallengeDeclined{"ch1", "char-2"},
        R"({"type":"match_challenge_declined","challenge_id":"ch1","by_character_id":"char-2"})",
        "golden server: match_challenge_declined");
    check_server_golden(
        ServerMatchSessionStarted{sample_snapshot, MatchSide::Home},
        std::string(R"({"type":"match_session_started","session":)") + snap_json + R"(,"your_side":"home"})",
        "golden server: match_session_started");
    check_server_golden(
        ServerMatchFrameAck{"m1", 42, 99, 120},
        R"({"type":"match_frame_ack","match_id":"m1","seq":42,"server_seq":99,"tick":120})",
        "golden server: match_frame_ack");
    check_server_golden(
        ServerMatchFrameRelayed{"m1", "char-1", MatchSide::Home, 99, sample_frame},
        R"({"type":"match_frame_relayed","match_id":"m1","from_character_id":"char-1","side":"home","server_seq":99,"frame":{"match_id":"m1","seq":42,"tick":120,"input_bits":31,"stylus_x":128,"stylus_y":96,"action_kind":"hissatsu","state_hash":16045690984503098046}})",
        "golden server: match_frame_relayed");
    check_server_golden(
        ServerMatchScoreUpdated{"m1", 240, 2, 1, MatchSide::Home},
        R"({"type":"match_score_updated","match_id":"m1","tick":240,"score_home":2,"score_away":1,"scorer_side":"home"})",
        "golden server: match_score_updated");
    check_server_golden(
        ServerMatchPhaseChanged{"m1", 300, MatchPhase::HalfTime},
        R"({"type":"match_phase_changed","match_id":"m1","tick":300,"phase":"half_time"})",
        "golden server: match_phase_changed");
    check_server_golden(
        ServerMatchDesyncWarning{"m1", 360, 1, 3, false},
        R"({"type":"match_desync_warning","match_id":"m1","tick":360,"mismatch_count":1,"max_mismatches":3,"aborted":false})",
        "golden server: match_desync_warning");
    check_server_golden(
        ServerMatchSpectateStarted{sample_snapshot},
        std::string(R"({"type":"match_spectate_started","session":)") + snap_json + "}",
        "golden server: match_spectate_started");
    check_server_golden(
        ServerMatchSpectateEnded{"m1", "match_finished"},
        R"({"type":"match_spectate_ended","match_id":"m1","reason":"match_finished"})",
        "golden server: match_spectate_ended");
    check_server_golden(
        ServerMatchPlayerDisconnected{"m1", "char-2", MatchSide::Away, 30},
        R"({"type":"match_player_disconnected","match_id":"m1","character_id":"char-2","side":"away","grace_secs":30})",
        "golden server: match_player_disconnected");
    check_server_golden(
        ServerMatchPlayerReconnected{"m1", "char-2", MatchSide::Away},
        R"({"type":"match_player_reconnected","match_id":"m1","character_id":"char-2","side":"away"})",
        "golden server: match_player_reconnected");
    check_server_golden(
        ServerMatchReconnected{sample_snapshot, MatchSide::Away, 41},
        std::string(R"({"type":"match_reconnected","session":)") + snap_json + R"(,"your_side":"away","last_ack_seq":41})",
        "golden server: match_reconnected");

    // Looks (server IE1_LOOKS): sent in welcome and every presence; older servers omit them (Mark).
    {
        ServerMessage m;
        expect(decode_server_message(
                   R"({"type":"player_moved","character_id":"c","name":"Axel","cartridge":"YEEP","map_id":3,"channel_id":1,"x":1,"y":0,"z":2,"dir":2,"anim":1,"busy":false,"look":10})",
                   m) &&
                   std::get<ServerPlayerMoved>(m).presence.look == 10,
               "look: player_moved carries the look");
        expect(decode_server_message(
                   R"({"type":"player_moved","character_id":"c","name":"Axel","cartridge":"YEEP","map_id":3,"channel_id":1,"x":1,"y":0,"z":2,"dir":2,"anim":1,"busy":false})",
                   m) &&
                   std::get<ServerPlayerMoved>(m).presence.look == kDefaultLook,
               "look: a presence without look is Mark");
        expect(!decode_server_message(
                   R"({"type":"player_moved","character_id":"c","name":"Axel","cartridge":"YEEP","map_id":3,"channel_id":1,"x":1,"y":0,"z":2,"dir":2,"anim":1,"busy":false,"look":70000})",
                   m),
               "look: out of range refused");
        expect(decode_server_message(
                   R"({"type":"welcome","character_id":"c","name":"Jude","cartridge":"YEEF","map_id":1,"channel_id":1,"online_players":2,"max_players":100,"chat_restricted_by_age":false,"look":30})",
                   m) &&
                   std::get<ServerWelcome>(m).look == 30,
               "look: welcome carries the player's own look");
        RemotePlayerTracker t;
        t.set_local_context("me", 3, 1);
        PlayerPresence jude{"j", "Jude", Cartridge::Ie1Fr, 3, 1, 0, 0, 0, 0, 0, false, 30};
        t.apply_server_message(ServerPresenceSnapshot{3, 1, {jude}}, 1000);
        expect(t.find("j") && t.find("j")->sprite_id == 30, "look: snapshot sets the sprite");
        jude.look = 10;
        t.apply_player_moved(jude, 1100);
        expect(t.find("j") && t.find("j")->sprite_id == 10, "look: a move updates the sprite");
    }

    // Protocol 2 (server ie-protocol PROTOCOL_VERSION): IE2 cartridge codes in welcome and
    // presence, next to the optional avatar; the hello announces 2.
    {
        expect(kProtocolVersion == 2, "proto2: hello announces protocol 2");
        ServerMessage m;
        expect(decode_server_message(
                   R"({"type":"welcome","character_id":"c2","name":"Axel","cartridge":"BEBF","map_id":7,"channel_id":1,"online_players":2,"max_players":100,"chat_restricted_by_age":false,"look":1})",
                   m) &&
                   std::get<ServerWelcome>(m).cartridge == Cartridge::Ie2FrBlizzard &&
                   !std::get<ServerWelcome>(m).avatar.present(),
               "proto2: IE2 welcome (Glace) decodes, no avatar");
        expect(decode_server_message(
                   R"({"type":"player_moved","character_id":"c","name":"Axel","cartridge":"BEEF","map_id":3,"channel_id":1,"x":1,"y":0,"z":2,"dir":2,"anim":1,"busy":false,"look":1})",
                   m) &&
                   std::get<ServerPlayerMoved>(m).presence.cartridge == Cartridge::Ie2FrFire,
               "proto2: IE2 presence (Feu) decodes");
        expect(decode_server_message(
                   R"({"type":"player_moved","character_id":"d","name":"Jude","cartridge":"YEEI","map_id":3,"channel_id":1,"x":1,"y":0,"z":2,"dir":2,"anim":1,"busy":false,"look":30,"avatar":{"head":30,"head_palette":30,"outfit":431}})",
                   m) &&
                   std::get<ServerPlayerMoved>(m).presence.cartridge == Cartridge::Ie1It &&
                   std::get<ServerPlayerMoved>(m).presence.avatar.outfit == 431,
               "proto2: IE1 presence with an avatar still decodes");
    }

    // What the game says it plays (docs/online/FAIR-PLAY.md): an optional digest in the hello, never
    // sent empty; whether the server lets test tools play (`dev_tools`), off unless it says so.
    {
        std::string out;
        ClientHello hello{kProtocolVersion, "iet_t", "0.1.65"};
        expect(encode_client_message(hello, out) && out.find("game_data") == std::string::npos,
               "fair play: no digest, no field");
        hello.game_data = std::string(64, 'a');
        expect(encode_client_message(hello, out) &&
                   out.find("\"game_data\":\"" + std::string(64, 'a') + "\"") != std::string::npos,
               "fair play: the digest is sent");
        const std::string welcome =
            R"({"type":"welcome","character_id":"c","name":"Axel","cartridge":"YEEF","map_id":7,"channel_id":1,"online_players":2,"max_players":100,"chat_restricted_by_age":false)";
        ServerMessage m;
        expect(decode_server_message(welcome + "}", m) && !std::get<ServerWelcome>(m).dev_tools,
               "fair play: test tools off by default");
        expect(decode_server_message(welcome + R"(,"dev_tools":true})", m) && std::get<ServerWelcome>(m).dev_tools,
               "fair play: a test server allows them");
        expect(!decode_server_message(welcome + R"(,"dev_tools":"yes"})", m), "fair play: dev_tools is a boolean");
    }

    // Avatars (docs/online/IE1-AVATAR.md): optional object next to the look; an invalid one is
    // dropped without refusing the message (the player is then drawn with the look).
    {
        const std::string head =
            R"({"type":"player_moved","character_id":"c","name":"Axel","cartridge":"YEEP","map_id":3,"channel_id":1,"x":1,"y":0,"z":2,"dir":2,"anim":1,"busy":false,"look":10)";
        ServerMessage m;
        expect(decode_server_message(
                   head + R"(,"avatar":{"head":10,"head_palette":10,"body_type":0,"outfit":401,"body_palette":0,"hair":31744,"kit1":31}})",
                   m),
               "avatar: presence with an avatar decodes");
        const Ie1Avatar& a = std::get<ServerPlayerMoved>(m).presence.avatar;
        expect(a.present() && a.head == 10 && a.outfit == 401 && a.hair == 31744 && a.skin == Ie1Avatar::kNoColor &&
                   a.kit1 == 31 && a.kit2 == Ie1Avatar::kNoColor,
               "avatar: parts and colours read, absent colours none");
        expect(decode_server_message(head + R"(,"avatar":null})", m) && !std::get<ServerPlayerMoved>(m).presence.avatar.present(),
               "avatar: null is none");
        expect(decode_server_message(head + R"(,"avatar":{"head":0,"head_palette":1,"outfit":1}})", m) &&
                   !std::get<ServerPlayerMoved>(m).presence.avatar.present() &&
                   std::get<ServerPlayerMoved>(m).presence.look == 10,
               "avatar: out of range dropped, the look kept");
        expect(decode_server_message(head + R"(,"avatar":{"head":5,"head_palette":5,"outfit":1,"skin":40000}})", m) &&
                   !std::get<ServerPlayerMoved>(m).presence.avatar.present(),
               "avatar: a colour over 0x7FFF dropped");
        // Round trip through the encoder (only the colours that are set are written).
        PlayerPresence p{"j", "Jude", Cartridge::Ie1Fr, 3, 1, 0, 0, 0, 0, 0, false, 30};
        p.avatar.head = 30;
        p.avatar.head_palette = 30;
        p.avatar.outfit = 431;
        p.avatar.kit2 = 0x3E0;
        std::string json;
        expect(encode_server_message(ServerPlayerMoved{p}, json) &&
                   json.find(R"("avatar":{"head":30,"head_palette":30,"body_type":0,"outfit":431,"body_palette":0,"kit2":992})") !=
                       std::string::npos,
               "avatar: encoded compactly");
        expect(decode_server_message(json, m) && std::get<ServerPlayerMoved>(m).presence == p, "avatar: round trip");
        expect(decode_server_message(
                   R"({"type":"welcome","character_id":"c","name":"Jude","cartridge":"YEEF","map_id":1,"channel_id":1,"online_players":2,"max_players":100,"chat_restricted_by_age":false,"look":30,"avatar":{"head":30,"head_palette":30,"outfit":431}})",
                   m) &&
                   std::get<ServerWelcome>(m).avatar.outfit == 431,
               "avatar: welcome carries the player's own avatar");
        RemotePlayerTracker t;
        t.set_local_context("me", 3, 1);
        t.apply_server_message(ServerPresenceSnapshot{3, 1, {p}}, 1000);
        expect(t.find("j") && t.find("j")->avatar == p.avatar, "avatar: snapshot keeps it for drawing");
        p.avatar = {};
        t.apply_player_moved(p, 1100);
        expect(t.find("j") && !t.find("j")->avatar.present(), "avatar: a move without it clears it");
    }

    // Verify exact flattened wire layout for ServerPlayerMoved (matches Rust serde newtype variant).
    std::string moved_json;
    expect(encode_server_message(ServerPlayerMoved{p1}, moved_json), "server player_moved encode");
    expect(moved_json.find(R"({"type":"player_moved","character_id":"char-1")") == 0,
           "server player_moved flattened wire layout");

    // Verify malformed/security inputs (including 5.3 variants) are cleanly rejected.
    ServerMessage bad_srv;
    ClientMessage bad_cli;
    expect(!decode_server_message(R"({"type":"unknown_msg"})", bad_srv), "json: reject unknown type");
    expect(!decode_server_message(R"({"type":"player_left","character_id":"\uD800"})", bad_srv),
           "json: reject unpaired UTF-16 surrogate");
    std::string bad_utf8_json = "{\"type\":\"player_left\",\"character_id\":\"\xC0\xAF\"}";
    expect(!decode_server_message(bad_utf8_json, bad_srv), "json: reject overlong UTF-8");
    std::string deep(40, '[');
    deep.append(40, ']');
    expect(!decode_server_message(deep, bad_srv), "json: reject excessive nesting depth");
    std::string nan_out;
    expect(!encode_client_message(ClientMove{1, std::numeric_limits<float>::quiet_NaN(), 0, 0, 0, 0, false}, nan_out),
           "json: reject NaN float on encode");
    expect(!decode_server_message(R"({"type":"pong","seq":-1,"server_time_ms":0})", bad_srv),
           "json: reject negative unsigned");
    expect(!decode_client_message(R"({"type":"match_phase_event","match_id":"m1","tick":10,"next_phase":"bogus"})", bad_cli),
           "json: reject unknown MatchPhase");
    expect(!decode_client_message(R"({"type":"match_goal_event","match_id":"m1","tick":10,"scorer_side":"neutral"})", bad_cli),
           "json: reject unknown MatchSide");
    expect(!decode_client_message(R"({"type":"match_frame","match_id":"m1","seq":1,"tick":1,"input_bits":0,"stylus_x":0,"stylus_y":0,"action_kind":"cheat"})", bad_cli),
           "json: reject unknown MatchActionKind");
    expect(!decode_client_message(R"({"type":"match_frame","match_id":"m1","seq":1,"tick":1,"input_bits":0,"stylus_x":70000,"stylus_y":0})", bad_cli),
           "json: reject u16 overflow in stylus_x");
    expect(!decode_server_message(R"({"type":"match_frame_relayed","match_id":"m1","from_character_id":"c1","side":"home","server_seq":1,"frame":"not_obj"})", bad_srv),
           "json: reject non-object nested frame");
    expect(!decode_server_message(R"({"type":"match_desync_warning","match_id":"m1","tick":60,"mismatch_count":1,"max_mismatches":3})", bad_srv),
           "json: reject missing aborted field");
}

void test_remote_player_tracker() {
    RemotePlayerTracker tracker(/*max_players=*/4, /*stale_timeout_ms=*/5000, /*default_interp_ms=*/100);

    // Welcome sets local context (local character must be excluded if echoed).
    tracker.apply_server_message(
        ServerWelcome{"local-1", "Mark", Cartridge::Ie1Fr, 10, 1, 2, 200, false}, 1000);

    const PlayerPresence self_echo{"local-1", "Mark", Cartridge::Ie1Fr, 10, 1, 0, 0, 0, 0, 0, false};
    const PlayerPresence peer_a{"peer-a", "Axel", Cartridge::Ie1En, 10, 1, 0.0f, 0.0f, 0.0f, 1, 0, false};
    const PlayerPresence wrong_map{"peer-x", "Jude", Cartridge::Ie1It, 99, 1, 1.0f, 0.0f, 0.0f, 0, 0, false};

    tracker.apply_server_message(ServerPresenceSnapshot{10, 1, {self_echo, peer_a, wrong_map}}, 1000);
    expect(tracker.count() == 1, "tracker: excludes local player and wrong-map entries");
    expect(tracker.set_player_visuals("peer-a", 42, "RAIM"), "tracker: set visuals");

    const RemotePlayerState* a = tracker.find("peer-a");
    expect(a != nullptr && a->sprite_id == 42 && a->club_tag == "RAIM", "tracker: visuals stored");

    // Move peer-a at t=1100 (dt=100ms -> interp_window=100ms) from (0,0,0) to (10,20,-30).
    PlayerPresence peer_a_moved = peer_a;
    peer_a_moved.x = 10.0f;
    peer_a_moved.y = 20.0f;
    peer_a_moved.z = -30.0f;
    peer_a_moved.dir = 3;
    expect(tracker.apply_player_moved(peer_a_moved, 1100), "tracker: apply move");

    tracker.tick(1150);
    a = tracker.find("peer-a");
    expect(a != nullptr && near_f(a->render_x, 5.0f) && near_f(a->render_y, 10.0f) && near_f(a->render_z, -15.0f),
           "tracker: 50% linear interpolation");

    tracker.tick(1175);
    a = tracker.find("peer-a");
    expect(a != nullptr && near_f(a->render_x, 7.5f) && near_f(a->render_y, 15.0f) && near_f(a->render_z, -22.5f),
           "tracker: 75% linear interpolation");

    tracker.tick(1300);
    a = tracker.find("peer-a");
    expect(a != nullptr && near_f(a->render_x, 10.0f) && near_f(a->render_y, 20.0f) && near_f(a->render_z, -30.0f),
           "tracker: clamps cleanly at target");

    // Teleport (>50 units) snaps immediately.
    PlayerPresence peer_a_tp = peer_a_moved;
    peer_a_tp.x = 200.0f;
    tracker.apply_player_moved(peer_a_tp, 1400);
    tracker.tick(1410);
    a = tracker.find("peer-a");
    expect(a != nullptr && near_f(a->render_x, 200.0f), "tracker: large jump snaps cleanly");

    // Hard cap = 4 players: add 5 more peers -> strictly capped at 4.
    for (int i = 0; i < 5; ++i) {
        PlayerPresence p{"peer-" + std::to_string(i), "P" + std::to_string(i), Cartridge::Ie1Fr,
                         10, 1, float(i), 0.0f, 0.0f, 0, 0, false};
        tracker.apply_player_moved(p, 2000);
    }
    expect(tracker.count() == 4, "tracker: enforces hard player cap");

    // Stale eviction: peer-a last updated at 1400 -> still present at 6399, evicted at 6400.
    expect(tracker.tick(6399) == 0 && tracker.find("peer-a") != nullptr, "tracker: not evicted before timeout");
    expect(tracker.tick(6400) == 1 && tracker.find("peer-a") == nullptr, "tracker: stale entity evicted");

    // PlayerLeft removes entity immediately.
    tracker.apply_server_message(ServerPlayerLeft{"peer-0"}, 6450);
    expect(tracker.find("peer-0") == nullptr, "tracker: player_left removes entity");

    // Map change clears tracked entities.
    tracker.apply_server_message(ServerPresenceSnapshot{11, 1, {}}, 6500);
    expect(tracker.count() == 0 && tracker.current_map_id() == 11, "tracker: zone switch clears players");
}

class MockTlsTransport final : public OnlineTransport {
public:
    explicit MockTlsTransport(bool send_queued_state, bool stall_after_handshake = false,
                              std::shared_ptr<std::atomic<size_t>> backlog = nullptr,
                              std::shared_ptr<std::atomic<size_t>> sent = nullptr)
        : send_queued_state_(send_queued_state), stall_after_handshake_(stall_after_handshake),
          backlog_(std::move(backlog)), sent_(std::move(sent)) {}

    bool connect(const ParsedServerUrl& url, uint32_t) override {
        if (!url.use_tls || url.host != "online.example.org") return false;
        connected_.store(true, std::memory_order_release);
        return true;
    }

    void close() override { connected_.store(false, std::memory_order_release); }
    bool is_connected() const override { return connected_.load(std::memory_order_acquire); }

    TransportIoResult read_nonblocking(uint8_t* buf, size_t cap, size_t& out_bytes) override {
        out_bytes = 0;
        if (!is_connected()) return TransportIoResult::Closed;
        std::lock_guard<std::mutex> lk(mu_);
        if (s2c_off_ >= s2c_.size()) return TransportIoResult::WouldBlock;
        const size_t n = std::min(cap, s2c_.size() - s2c_off_);
        std::memcpy(buf, s2c_.data() + s2c_off_, n);
        s2c_off_ += n;
        out_bytes = n;
        if (backlog_ && handshake_done_) *backlog_ = s2c_.size() - s2c_off_;
        return TransportIoResult::Ok;
    }

    TransportIoResult write_nonblocking(const uint8_t* buf, size_t len, size_t& out_bytes) override {
        out_bytes = 0;
        if (!is_connected()) return TransportIoResult::Disconnected;
        std::lock_guard<std::mutex> lk(mu_);
        if (handshake_done_ && stall_after_handshake_) return TransportIoResult::WouldBlock;

        out_bytes = len;
        if (handshake_done_ && sent_) *sent_ += len;
        if (!handshake_done_) {
            c2s_hdr_.append(reinterpret_cast<const char*>(buf), len);
            const size_t sep = c2s_hdr_.find("\r\n\r\n");
            if (sep != std::string::npos) {
                const std::string key_prefix = "Sec-WebSocket-Key: ";
                const size_t kpos = c2s_hdr_.find(key_prefix);
                if (kpos == std::string::npos) return TransportIoResult::Disconnected;
                const size_t kend = c2s_hdr_.find("\r\n", kpos);
                const std::string key = c2s_hdr_.substr(kpos + key_prefix.size(), kend - (kpos + key_prefix.size()));
                const std::string accept = ws_compute_accept_key(key);
                std::string resp =
                    "HTTP/1.1 101 Switching Protocols\r\n"
                    "Upgrade: websocket\r\n"
                    "Connection: Upgrade\r\n"
                    "Sec-WebSocket-Accept: " + accept + "\r\n\r\n";
                s2c_.insert(s2c_.end(), resp.begin(), resp.end());

                // Coalesce an initial server WS frame directly behind HTTP 101 to verify leftover handling.
                ServerMessage initial = send_queued_state_
                    ? ServerMessage(ServerQueued{2, 8, 200, 200, 30})
                    : ServerMessage(ServerWelcome{"char-wss-1", "Jude", Cartridge::Ie1It, 4, 2, 12, 200, true});
                std::string json;
                if (encode_server_message(initial, json)) {
                    ws_encode_frame(WsOpcode::Text,
                                    reinterpret_cast<const uint8_t*>(json.data()),
                                    json.size(),
                                    false,
                                    nullptr,
                                    s2c_);
                }
                // What a network holds back during a cut: much more than the decoder keeps.
                for (int i = 0; backlog_ && i < 8000; i++) {
                    const std::string error = "{\"type\":\"error\",\"code\":\"rate_limited\",\"message\":\"backlog\"}";
                    ws_encode_frame(WsOpcode::Text, reinterpret_cast<const uint8_t*>(error.data()), error.size(),
                                    false, nullptr, s2c_);
                }
                handshake_done_ = true;
            }
            return TransportIoResult::Ok;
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
    bool send_queued_state_ = false;
    bool stall_after_handshake_ = false;
    std::shared_ptr<std::atomic<size_t>> backlog_;
    std::shared_ptr<std::atomic<size_t>> sent_;
    std::atomic<bool> connected_{false};
    std::mutex mu_;
    bool handshake_done_ = false;
    std::string c2s_hdr_;
    std::vector<uint8_t> s2c_;
    size_t s2c_off_ = 0;
};

void test_wss_custom_transport_factory() {
    // 1. wss:// Connected path with coalesced HTTP 101 + ServerWelcome frame.
    {
        OnlineBridge bridge;
        OnlineConfig cfg;
        cfg.server_url = "wss://online.example.org/v1/online/ws";
        cfg.ticket = "iet_NEVER_LEAK_THIS_SECRET_TICKET_XYZ";
        cfg.engine_version = "0.1.62";

        OnlineBridgeOptions opts;
        opts.keepalive_interval_ms = 0;
        opts.transport_factory = [](const ParsedServerUrl&) {
            return std::make_unique<MockTlsTransport>(false, false);
        };

        expect(bridge.start(cfg, opts), "wss mock: start succeeds with injected TLS transport");
        bool got_welcome = false;
        const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(2);
        while (std::chrono::steady_clock::now() < deadline && !got_welcome) {
            ServerMessage m;
            if (bridge.poll_message(m)) {
                if (const auto* w = std::get_if<ServerWelcome>(&m)) {
                    expect(w->character_id == "char-wss-1" && w->cartridge == Cartridge::Ie1It &&
                               w->chat_restricted_by_age,
                           "wss mock: coalesced Welcome decoded");
                    got_welcome = true;
                }
            } else {
                std::this_thread::sleep_for(std::chrono::milliseconds(5));
            }
        }
        expect(got_welcome, "wss mock: received Welcome");
        expect(bridge.state() == OnlineState::Connected, "wss mock: state is Connected");
        bridge.stop();
        expect(!bridge.is_active(), "wss mock: dormant after stop");
    }

    // Half a megabyte of messages at once, as after a cut: read in passes, the link holds.
    {
        OnlineBridge bridge;
        OnlineConfig cfg;
        cfg.server_url = "wss://online.example.org/v1/online/ws";
        cfg.ticket = "iet_NEVER_LEAK_THIS_SECRET_TICKET_XYZ";
        OnlineBridgeOptions opts;
        opts.keepalive_interval_ms = 0;
        const auto left = std::make_shared<std::atomic<size_t>>(size_t(-1));
        opts.transport_factory = [left](const ParsedServerUrl&) {
            return std::make_unique<MockTlsTransport>(false, false, left);
        };
        expect(bridge.start(cfg, opts), "backlog: start succeeds");
        const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(10);
        while (std::chrono::steady_clock::now() < deadline && *left != 0) {
            ServerMessage m;
            while (bridge.poll_message(m)) {}
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
        }
        expect(*left == 0, "backlog: read to the end");
        expect(bridge.state() == OnlineState::Connected, "backlog: still connected");
        bridge.stop();
    }

    // Stopped just after messages were given (a match given up as the window closes): they leave.
    {
        OnlineBridge bridge;
        OnlineConfig cfg;
        cfg.server_url = "wss://online.example.org/v1/online/ws";
        cfg.ticket = "iet_NEVER_LEAK_THIS_SECRET_TICKET_XYZ";
        OnlineBridgeOptions opts;
        opts.keepalive_interval_ms = 0;
        const auto sent = std::make_shared<std::atomic<size_t>>(0);
        opts.transport_factory = [sent](const ParsedServerUrl&) {
            return std::make_unique<MockTlsTransport>(false, false, nullptr, sent);
        };
        expect(bridge.start(cfg, opts), "last words: start succeeds");
        const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(10);
        while (std::chrono::steady_clock::now() < deadline && bridge.state() != OnlineState::Connected) {
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
        }
        const std::string text(200, 'x');
        for (int i = 0; i < 20; i++) expect(bridge.send_chat(ChatChannelLocal{}, text), "last words: queued");
        bridge.stop();
        expect(*sent > 20 * text.size(), "last words: sent before the close");
    }

    // 2. A server that goes silent: counted, then the connection is closed (a cable pulled out).
    {
        OnlineBridge bridge;
        OnlineConfig cfg;
        cfg.server_url = "wss://online.example.org/v1/online/ws";
        cfg.ticket = "iet_NEVER_LEAK_THIS_SECRET_TICKET_XYZ";
        OnlineBridgeOptions opts;
        opts.keepalive_interval_ms = 50;
        opts.dead_peer_ms = 600;
        opts.transport_factory = [](const ParsedServerUrl&) { return std::make_unique<MockTlsTransport>(false, false); };
        expect(bridge.start(cfg, opts), "silent server: start succeeds");
        bool connected = false, silent = false, closed = false;
        const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(6);
        while (std::chrono::steady_clock::now() < deadline && !closed) {
            const OnlineState st = bridge.state();
            connected = connected || st == OnlineState::Connected;
            silent = silent || (st == OnlineState::Connected && bridge.stats().quiet_ms > 200);
            closed = connected && st == OnlineState::Disconnected;
            std::this_thread::sleep_for(std::chrono::milliseconds(5));
        }
        expect(connected && silent && closed, "silent server: seen, then closed so that the game reconnects");
        bridge.stop();
    }

    // 3. wss:// Queued path (server capacity full).
    {
        OnlineBridge bridge;
        OnlineConfig cfg;
        cfg.server_url = "wss://online.example.org/v1/online/ws";
        cfg.ticket = "iet_NEVER_LEAK_THIS_SECRET_TICKET_XYZ";

        OnlineBridgeOptions opts;
        opts.keepalive_interval_ms = 0;
        opts.transport_factory = [](const ParsedServerUrl&) {
            return std::make_unique<MockTlsTransport>(true, false);
        };

        expect(bridge.start(cfg, opts), "wss queued: start succeeds");
        bool got_queued = false;
        const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(2);
        while (std::chrono::steady_clock::now() < deadline && !got_queued) {
            ServerMessage m;
            if (bridge.poll_message(m)) {
                if (const auto* q = std::get_if<ServerQueued>(&m)) {
                    expect(q->position == 2 && q->queue_len == 8 && q->estimated_wait_secs == 30,
                           "wss queued: Queued payload matches");
                    got_queued = true;
                }
            } else {
                std::this_thread::sleep_for(std::chrono::milliseconds(5));
            }
        }
        expect(got_queued, "wss queued: received Queued");
        expect(bridge.state() == OnlineState::Queued, "wss queued: state is Queued");
        bridge.stop();
    }
}

void test_queue_bounds_and_backpressure() {
    OnlineBridge bridge;
    OnlineConfig cfg;
    cfg.server_url = "wss://online.example.org/v1/online/ws";
    cfg.ticket = "iet_NEVER_LEAK_THIS_SECRET_TICKET_XYZ";

    OnlineBridgeOptions opts;
    opts.keepalive_interval_ms = 0;
    opts.transport_factory = [](const ParsedServerUrl&) {
        return std::make_unique<MockTlsTransport>(false, true);  // stall outbound writes after handshake
    };

    expect(bridge.start(cfg, opts), "backpressure: start succeeds");
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(2);
    while (std::chrono::steady_clock::now() < deadline && bridge.state() != OnlineState::Connected) {
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
    }
    expect(bridge.state() == OnlineState::Connected, "backpressure: connected");

    // Push large RoomRelay payloads so tx_buf fills and send_queue reaches kSendQueueCapacity (128).
    const std::string pad(2048, 'A');
    size_t dropped = 0;
    for (size_t i = 0; i < kSendQueueCapacity + 120; ++i) {
        if (!bridge.send(ClientRoomRelay{pad})) ++dropped;
    }
    expect(dropped > 0, "backpressure: send returns false when bounded queue is full");
    expect(bridge.stats().send_dropped == dropped, "backpressure: send_dropped counter matches");
    bridge.stop();
}

void test_match_state_hash_and_helpers() {
    // 1. Stylus bounds & strict DS clamping (0..255 x 0..191).
    expect(valid_match_stylus(0, 0), "stylus: (0,0) valid");
    expect(valid_match_stylus(255, 191), "stylus: (255,191) valid");
    expect(valid_match_stylus(kDsScreenWidth, kDsScreenHeight), "stylus: (256,192) valid per server");
    expect(!valid_match_stylus(kDsScreenWidth + 1, 0), "stylus: x=257 rejected");
    expect(!valid_match_stylus(0, kDsScreenHeight + 1), "stylus: y=193 rejected");

    uint16_t sx = 500, sy = 400;
    clamp_match_stylus(sx, sy);
    expect(sx == 255 && sy == 191, "stylus: clamp strictly caps to 255x191");
    sx = 120;
    sy = 80;
    clamp_match_stylus(sx, sy);
    expect(sx == 120 && sy == 80, "stylus: in-range coordinates unchanged");

    // 2. Checkpoint tick helper (every 60 ticks, tick > 0).
    expect(!is_match_checkpoint_tick(0), "checkpoint: tick 0 is false");
    expect(!is_match_checkpoint_tick(1) && !is_match_checkpoint_tick(59), "checkpoint: ticks 1..59 false");
    expect(is_match_checkpoint_tick(60) && is_match_checkpoint_tick(120) && is_match_checkpoint_tick(180),
           "checkpoint: multiples of 60 are true");

    // 3. Authoritative phase transition validation matrix (mirrors match_session.rs).
    expect(valid_match_phase_transition(MatchPhase::Warmup, MatchPhase::FirstHalf, 0, 0),
           "phase: Warmup -> FirstHalf allowed");
    expect(!valid_match_phase_transition(MatchPhase::Warmup, MatchPhase::SecondHalf, 0, 0),
           "phase: Warmup -> SecondHalf rejected");
    expect(valid_match_phase_transition(MatchPhase::FirstHalf, MatchPhase::HalfTime, 1, 0),
           "phase: FirstHalf -> HalfTime allowed");
    expect(valid_match_phase_transition(MatchPhase::HalfTime, MatchPhase::SecondHalf, 1, 0),
           "phase: HalfTime -> SecondHalf allowed");
    expect(valid_match_phase_transition(MatchPhase::SecondHalf, MatchPhase::ExtraTime, 1, 1),
           "phase: SecondHalf -> ExtraTime allowed on draw");
    expect(!valid_match_phase_transition(MatchPhase::SecondHalf, MatchPhase::ExtraTime, 2, 1),
           "phase: SecondHalf -> ExtraTime rejected when not tied");
    expect(valid_match_phase_transition(MatchPhase::SecondHalf, MatchPhase::Finished, 2, 1),
           "phase: SecondHalf -> Finished allowed");
    expect(valid_match_phase_transition(MatchPhase::ExtraTime, MatchPhase::Penalties, 2, 2),
           "phase: ExtraTime -> Penalties allowed on draw");
    expect(!valid_match_phase_transition(MatchPhase::ExtraTime, MatchPhase::Penalties, 3, 2),
           "phase: ExtraTime -> Penalties rejected when not tied");
    expect(valid_match_phase_transition(MatchPhase::ExtraTime, MatchPhase::Finished, 3, 2),
           "phase: ExtraTime -> Finished allowed");
    expect(valid_match_phase_transition(MatchPhase::Penalties, MatchPhase::Finished, 3, 2),
           "phase: Penalties -> Finished allowed");
    expect(!valid_match_phase_transition(MatchPhase::Finished, MatchPhase::Warmup, 0, 0),
           "phase: no transitions out of Finished");
    expect(match_side_other(MatchSide::Home) == MatchSide::Away &&
               match_side_other(MatchSide::Away) == MatchSide::Home,
           "side: match_side_other toggles cleanly");

    // 4. Deterministic FNV-1a state_hash repeatability & sensitivity.
    std::vector<uint8_t> ram_a = {0x10, 0x20, 0x30, 0x40, 0x55, 0xAA, 0x01, 0xFF};
    const uint64_t h0 = compute_match_state_hash(0x1122334455667788ULL, 60, MatchPhase::FirstHalf,
                                                 1, 0, ram_a.data(), ram_a.size());
    const uint64_t h0_repeat = compute_match_state_hash(0x1122334455667788ULL, 60, MatchPhase::FirstHalf,
                                                        1, 0, ram_a.data(), ram_a.size());
    expect(h0 == h0_repeat && h0 != 0, "state_hash: repeatable non-zero FNV-1a digest");

    // Null pointer safety (nonzero len with nullptr degrades cleanly to empty slice).
    const uint64_t h_null1 = compute_match_state_hash(1, 60, MatchPhase::FirstHalf, 0, 0, nullptr, 0);
    const uint64_t h_null2 = compute_match_state_hash(1, 60, MatchPhase::FirstHalf, 0, 0, nullptr, 128);
    expect(h_null1 == h_null2, "state_hash: nullptr with nonzero len safely matches empty");

    // Single-field / single-bit sensitivity checks.
    expect(h0 != compute_match_state_hash(0x1122334455667789ULL, 60, MatchPhase::FirstHalf,
                                          1, 0, ram_a.data(), ram_a.size()),
           "state_hash: sensitive to rng_seed");
    expect(h0 != compute_match_state_hash(0x1122334455667788ULL, 120, MatchPhase::FirstHalf,
                                          1, 0, ram_a.data(), ram_a.size()),
           "state_hash: sensitive to tick");
    expect(h0 != compute_match_state_hash(0x1122334455667788ULL, 60, MatchPhase::SecondHalf,
                                          1, 0, ram_a.data(), ram_a.size()),
           "state_hash: sensitive to phase");
    expect(h0 != compute_match_state_hash(0x1122334455667788ULL, 60, MatchPhase::FirstHalf,
                                          2, 0, ram_a.data(), ram_a.size()),
           "state_hash: sensitive to score_home");
    expect(h0 != compute_match_state_hash(0x1122334455667788ULL, 60, MatchPhase::FirstHalf,
                                          1, 1, ram_a.data(), ram_a.size()),
           "state_hash: sensitive to score_away");
    expect(h0 != compute_match_state_hash(0x1122334455667788ULL, 60, MatchPhase::FirstHalf,
                                          1, 0, ram_a.data(), ram_a.size() - 1),
           "state_hash: sensitive to RAM snapshot length");
    std::vector<uint8_t> ram_b = ram_a;
    ram_b[4] ^= 0x01u;
    expect(h0 != compute_match_state_hash(0x1122334455667788ULL, 60, MatchPhase::FirstHalf,
                                          1, 0, ram_b.data(), ram_b.size()),
           "state_hash: sensitive to 1-bit RAM flip");
}

void test_match_session_client_state_machine() {
    MatchSessionClient client(/*relay_ring_capacity=*/4, /*pending_history_capacity=*/8);

    // 1. Incoming challenge queue (bounded & dismissible).
    for (int i = 0; i < 10; ++i) {
        client.apply_server_message(
            ServerMatchChallenged{"ch-" + std::to_string(i), "c-from", "Axel", Cartridge::Ie1En});
    }
    auto ch = client.latest_challenge();
    expect(ch.has_value() && ch->challenge_id == "ch-9", "match_client: latest challenge tracked");
    client.apply_server_message(ServerMatchChallengeDeclined{"ch-9", "c-from"});
    ch = client.latest_challenge();
    expect(ch.has_value() && ch->challenge_id == "ch-8", "match_client: declined challenge removed");

    // 2. Session started -> clears challenges, sets rng_seed and Home role.
    MatchSessionSnapshot snap;
    snap.match_id = "match-sm-1";
    snap.rng_seed = 0xCAFEBABE12345678ULL;
    snap.mode = MatchMode::Ranked;
    snap.rated = true;
    snap.home_character_id = "char-home";
    snap.home_name = "Mark";
    snap.home_cartridge = Cartridge::Ie1Fr;
    snap.away_character_id = "char-away";
    snap.away_name = "Axel";
    snap.away_cartridge = Cartridge::Ie1En;
    snap.phase = MatchPhase::Warmup;
    snap.home_connected = true;
    snap.away_connected = true;

    expect(client.apply_server_message(ServerMatchSessionStarted{snap, MatchSide::Home}),
           "match_client: handles MatchSessionStarted");
    expect(client.has_active_match() && client.is_participant() && !client.is_spectator(),
           "match_client: active participant role");
    expect(!client.latest_challenge().has_value(), "match_client: challenges cleared on match start");

    // Back after the server has closed the match: it is over here too.
    {
        MatchSessionClient late;
        late.apply_server_message(ServerMatchSessionStarted{snap, MatchSide::Home});
        ServerError error;
        error.code = "chat_too_fast";
        late.apply_server_message(error);
        expect(late.has_active_match(), "match_client: another refusal leaves the match open");
        error.code = "match_not_found";
        expect(late.apply_server_message(error) && !late.has_active_match(), "match_client: too late, the match is closed");
    }

    // 3. Build local frames: stylus clamping, non-checkpoint omits hash, tick 60 auto-hashes.
    const uint8_t ram_slice[4] = {1, 2, 3, 4};
    MatchFrame f1;
    expect(client.build_local_frame(1, 0x000F, 999, 888, MatchActionKind::Input,
                                    ram_slice, sizeof(ram_slice), std::nullopt, f1),
           "match_client: build tick 1 frame");
    expect(f1.seq == 1 && f1.tick == 1 && f1.stylus_x == 255 && f1.stylus_y == 191 &&
               !f1.state_hash.has_value(),
           "match_client: tick 1 clamps stylus to 255x191 and omits state_hash");

    // Regressing tick or > kMaxMatchTicks rejected cleanly without advancing seq.
    MatchFrame bad_f;
    expect(!client.build_local_frame(0, 0, 0, 0, MatchActionKind::Input, nullptr, 0, std::nullopt, bad_f),
           "match_client: rejects regressing local tick");
    expect(!client.build_local_frame(kMaxMatchTicks + 1, 0, 0, 0, MatchActionKind::Input,
                                     nullptr, 0, std::nullopt, bad_f),
           "match_client: rejects tick > kMaxMatchTicks");

    // Tick 60 checkpoint computes exact deterministic FNV-1a state_hash.
    MatchFrame f60;
    expect(client.build_local_frame(60, 0x0010, 128, 96, MatchActionKind::Hissatsu,
                                    ram_slice, sizeof(ram_slice), std::nullopt, f60),
           "match_client: build checkpoint tick 60 frame");
    const uint64_t expected_h60 = compute_match_state_hash(
        snap.rng_seed, 60, MatchPhase::Warmup, 0, 0, ram_slice, sizeof(ram_slice));
    expect(f60.seq == 2 && f60.state_hash.has_value() && *f60.state_hash == expected_h60,
           "match_client: checkpoint tick 60 auto-attaches deterministic state_hash");

    // 4. Ack seq 1 -> prunes seq 1, retains seq 2; build seq 3 & 4 for reconnect replay test.
    client.apply_server_message(ServerMatchFrameAck{"match-sm-1", 1, 1, 1});
    expect(client.unacked_frame_count() == 1, "match_client: ack prunes seq 1");
    MatchFrame f3, f4;
    expect(client.build_local_frame(61, 0x01, 10, 20, MatchActionKind::Input, nullptr, 0, std::nullopt, f3),
           "match_client: build seq 3");
    expect(client.build_local_frame(62, 0x02, 11, 21, MatchActionKind::Input, nullptr, 0, std::nullopt, f4),
           "match_client: build seq 4");
    expect(client.unacked_frame_count() == 3, "match_client: tracks seq 2..4 unacked");

    // Simulate disconnect + MatchReconnected(last_ack_seq=2) -> only seq 3 & 4 remain to replay!
    client.mark_transport_disconnected();
    expect(client.pending_reconnect_match_id() == "match-sm-1", "match_client: records pending reconnect");
    MatchSessionSnapshot recon_snap = snap;
    recon_snap.phase = MatchPhase::FirstHalf;
    recon_snap.score_home = 1;
    recon_snap.tick = 60;
    client.apply_server_message(ServerMatchReconnected{recon_snap, MatchSide::Home, 2});
    expect(client.pending_reconnect_match_id().empty(), "match_client: clears pending reconnect flag");
    std::vector<MatchFrame> replay;
    expect(client.collect_replay_frames(replay) == 2 && replay.size() == 2 &&
               replay[0].seq == 3 && replay[1].seq == 4,
           "match_client: replays strictly unacknowledged frames > last_ack_seq");

    // 5. Relayed frame ring overflow + malformed frame rejection.
    // Reject bad stylus (>256), wrong match_id, seq==0, and duplicate server_seq.
    client.apply_server_message(ServerMatchFrameRelayed{
        "match-sm-1", "char-away", MatchSide::Away, 10,
        MatchFrame{"match-sm-1", 1, 60, 0, 300, 10, MatchActionKind::Input, std::nullopt}});
    client.apply_server_message(ServerMatchFrameRelayed{
        "match-sm-1", "char-away", MatchSide::Away, 11,
        MatchFrame{"wrong-id", 1, 60, 0, 10, 10, MatchActionKind::Input, std::nullopt}});
    client.apply_server_message(ServerMatchFrameRelayed{
        "match-sm-1", "char-away", MatchSide::Away, 12,
        MatchFrame{"match-sm-1", 0, 60, 0, 10, 10, MatchActionKind::Input, std::nullopt}});
    expect(client.state().relayed_frames_rejected == 3 && client.relayed_queue_size() == 0,
           "match_client: invalid relayed frames rejected safely");

    // Push 6 valid frames into capacity-4 ring -> oldest 2 dropped, newest 4 drained in FIFO order.
    for (uint64_t i = 1; i <= 6; ++i) {
        client.apply_server_message(ServerMatchFrameRelayed{
            "match-sm-1", "char-away", MatchSide::Away, 100 + i,
            MatchFrame{"match-sm-1", i, uint32_t(60 + i), uint32_t(i), 50, 50,
                       MatchActionKind::Input, std::nullopt}});
    }
    // Duplicate server_seq (106 <= 106) rejected.
    client.apply_server_message(ServerMatchFrameRelayed{
        "match-sm-1", "char-away", MatchSide::Away, 106,
        MatchFrame{"match-sm-1", 7, 67, 7, 50, 50, MatchActionKind::Input, std::nullopt}});

    RealtimeMatchState st = client.state();
    expect(st.relayed_frames_received == 6 && st.relayed_frames_dropped == 2 &&
               st.relayed_frames_rejected == 4 && client.relayed_queue_size() == 4,
           "match_client: bounded relay ring evicts oldest cleanly without OOM");

    std::vector<RelayedMatchFrame> drained;
    expect(client.drain_relayed_frames(drained, 10) == 4 && drained.size() == 4 &&
               drained[0].frame.seq == 3 && drained[3].frame.seq == 6,
           "match_client: drains 4 newest frames in FIFO order");

    // 6. Score, phase, opponent disconnect/reconnect, desync warnings, and completion.
    client.apply_server_message(ServerMatchScoreUpdated{"match-sm-1", 120, 2, 1, MatchSide::Home});
    client.apply_server_message(ServerMatchPhaseChanged{"match-sm-1", 180, MatchPhase::HalfTime});
    client.apply_server_message(ServerMatchPlayerDisconnected{"match-sm-1", "char-away", MatchSide::Away, 30});
    st = client.state();
    expect(st.score_home == 2 && st.score_away == 1 && st.phase == MatchPhase::HalfTime &&
               st.opponent_disconnected && st.opponent_disconnect_grace_secs == 30 && !st.away_connected,
           "match_client: score, phase, and opponent disconnect tracked");

    client.apply_server_message(ServerMatchPlayerReconnected{"match-sm-1", "char-away", MatchSide::Away});
    client.apply_server_message(ServerMatchDesyncWarning{"match-sm-1", 240, 1, 3, false});
    st = client.state();
    expect(!st.opponent_disconnected && st.away_connected &&
               st.desync_warning_count == 1 && !st.desync_aborted,
           "match_client: opponent reconnect and non-fatal desync warning tracked");

    client.apply_server_message(ServerMatchCompleted{"match-sm-1", MatchStatus::Completed, 16, 1016});
    st = client.state();
    expect(!st.active && st.completed && st.phase == MatchPhase::Finished &&
               st.final_status == MatchStatus::Completed && st.elo_delta == 16 && st.new_elo == 1016,
           "match_client: completion clears active flag and stores Elo outcome");

    // 7. Spectator mode is strictly read-only and cleans up on MatchSpectateEnded.
    snap.match_id = "match-spec-9";
    snap.phase = MatchPhase::FirstHalf;
    client.apply_server_message(ServerMatchSpectateStarted{snap});
    expect(client.has_active_match() && client.is_spectator() && !client.is_participant(),
           "match_client: spectator mode active");
    expect(!client.build_local_frame(10, 1, 10, 10, MatchActionKind::Input, nullptr, 0, std::nullopt, bad_f),
           "match_client: spectator cannot build outbound frames");
    client.apply_server_message(ServerMatchFrameRelayed{
        "match-spec-9", "char-home", MatchSide::Home, 1,
        MatchFrame{"match-spec-9", 1, 10, 1, 10, 10, MatchActionKind::Input, std::nullopt}});
    client.apply_server_message(ServerMatchFrameRelayed{
        "match-spec-9", "char-away", MatchSide::Away, 2,
        MatchFrame{"match-spec-9", 1, 10, 2, 20, 20, MatchActionKind::Input, std::nullopt}});
    // Concurrent server tasks may enqueue Away (server_seq=4) ahead of Home (server_seq=3)
    // into a spectator stream; both sides remain strictly monotonic independently.
    client.apply_server_message(ServerMatchFrameRelayed{
        "match-spec-9", "char-away", MatchSide::Away, 4,
        MatchFrame{"match-spec-9", 2, 11, 2, 21, 21, MatchActionKind::Input, std::nullopt}});
    client.apply_server_message(ServerMatchFrameRelayed{
        "match-spec-9", "char-home", MatchSide::Home, 3,
        MatchFrame{"match-spec-9", 2, 11, 1, 11, 11, MatchActionKind::Input, std::nullopt}});
    expect(client.relayed_queue_size() == 4 && client.state().relayed_frames_rejected == 0,
           "match_client: spectator accepts interleaved Home/Away server_seq across sides");
    // Same-side duplicate server_seq and duplicate frame.seq are still strictly rejected.
    client.apply_server_message(ServerMatchFrameRelayed{
        "match-spec-9", "char-home", MatchSide::Home, 3,
        MatchFrame{"match-spec-9", 3, 12, 1, 12, 12, MatchActionKind::Input, std::nullopt}});
    client.apply_server_message(ServerMatchFrameRelayed{
        "match-spec-9", "char-away", MatchSide::Away, 5,
        MatchFrame{"match-spec-9", 2, 12, 2, 22, 22, MatchActionKind::Input, std::nullopt}});
    expect(client.state().relayed_frames_rejected == 2,
           "match_client: spectator rejects same-side duplicate server_seq and frame.seq");
    client.apply_server_message(ServerMatchSpectateEnded{"match-spec-9", "match_finished"});
    st = client.state();
    expect(!st.active && !client.is_spectator() && st.spectate_end_reason == "match_finished" &&
               client.relayed_queue_size() == 0,
           "match_client: spectate end cleans up cleanly");
}

// Stateful mock WebSocket server shared across reconnects for full 5.3 lifecycle testing.
struct MockMatchServerState {
    std::mutex mu;
    std::vector<ClientMessage> received;
    uint64_t server_seq = 0;
    uint64_t last_ack_seq = 0;
    uint64_t rng_seed = 0x1122334455667788ULL;
    std::string active_match_id = "match-live-53";
    MatchPhase phase = MatchPhase::Warmup;
    uint8_t score_home = 0;
    uint8_t score_away = 0;
    uint32_t tick = 0;
    bool drop_on_seq_2 = true;
    bool dropped_once = false;
    bool replayed_seq_2_seen = false;
    bool reconnected_seen = false;
    bool challenge_declined_seen = false;
    bool challenge_accepted_seen = false;
    bool spectate_left_seen = false;
    bool finish_seen = false;
};

class MockRealtimeMatchTransport final : public OnlineTransport {
public:
    explicit MockRealtimeMatchTransport(std::shared_ptr<MockMatchServerState> srv,
                                        bool send_initial_challenge)
        : srv_(std::move(srv)), send_initial_challenge_(send_initial_challenge) {}

    bool connect(const ParsedServerUrl& url, uint32_t) override {
        if (!url.use_tls || url.host != "online.example.org") return false;
        connected_.store(true, std::memory_order_release);
        return true;
    }

    void close() override { connected_.store(false, std::memory_order_release); }
    bool is_connected() const override { return connected_.load(std::memory_order_acquire); }
    void block_writes(bool blocked) { writes_blocked_.store(blocked, std::memory_order_release); }

    void inject_server_message(const ServerMessage& msg) {
        std::lock_guard<std::mutex> lk(io_mu_);
        queue_server_msg_locked(msg);
    }

    void inject_raw_text(std::string_view raw) {
        std::lock_guard<std::mutex> lk(io_mu_);
        ws_encode_frame(WsOpcode::Text,
                        reinterpret_cast<const uint8_t*>(raw.data()),
                        raw.size(),
                        false,
                        nullptr,
                        s2c_);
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
        if (writes_blocked_.load(std::memory_order_acquire)) return TransportIoResult::WouldBlock;
        std::lock_guard<std::mutex> lk(io_mu_);
        // A real transport can write only part of a large buffered burst.
        len = std::min<size_t>(len, 16 * 1024);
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
            const std::string accept = ws_compute_accept_key(key);
            const std::string resp =
                "HTTP/1.1 101 Switching Protocols\r\n"
                "Upgrade: websocket\r\n"
                "Connection: Upgrade\r\n"
                "Sec-WebSocket-Accept: " + accept + "\r\n\r\n";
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
            const WsDecodeStatus ds = c2s_decoder_.next_frame(f);
            if (ds != WsDecodeStatus::FrameReady) break;
            if (f.opcode == WsOpcode::Close) {
                connected_.store(false, std::memory_order_release);
                break;
            }
            if (f.opcode != WsOpcode::Text) continue;

            const std::string_view text(reinterpret_cast<const char*>(f.payload.data()), f.payload.size());
            ClientMessage cli;
            if (!decode_client_message(text, cli)) continue;
            handle_client_msg_locked(cli);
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
        s.match_id = srv_->active_match_id;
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
        s.spectator_count = 1;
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
            if (send_initial_challenge_) {
                queue_server_msg_locked(
                    ServerMatchChallenged{"chal-1", "char-away", "Axel", Cartridge::Ie1En});
            }
            return;
        }

        if (const auto* resp = std::get_if<ClientMatchChallengeRespond>(&cli)) {
            if (!resp->accept) {
                srv_->challenge_declined_seen = true;
                queue_server_msg_locked(ServerMatchChallengeDeclined{resp->challenge_id, "char-home"});
                queue_server_msg_locked(
                    ServerMatchChallenged{"chal-2", "char-away", "Axel", Cartridge::Ie1En});
            } else {
                srv_->challenge_accepted_seen = true;
                queue_server_msg_locked(
                    ServerMatchSessionStarted{make_snapshot_locked(), MatchSide::Home});
            }
            return;
        }

        if (const auto* mf = std::get_if<ClientMatchFrame>(&cli)) {
            if (srv_->drop_on_seq_2 && !srv_->dropped_once && mf->frame.seq == 2) {
                // Drop connection BEFORE acking seq 2 so client must reconnect & replay seq 2!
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

            // Echo an opponent frame back on tick 60 checkpoint.
            if (mf->frame.tick == 60) {
                ++srv_->server_seq;
                MatchFrame opp_frame{mf->frame.match_id, 1, 60, 0x0022u, 64, 48,
                                     MatchActionKind::Input, mf->frame.state_hash};
                queue_server_msg_locked(ServerMatchFrameRelayed{
                    mf->frame.match_id, "char-away", MatchSide::Away, srv_->server_seq, opp_frame});
            }
            return;
        }

        if (const auto* g = std::get_if<ClientMatchGoalEvent>(&cli)) {
            if (g->scorer_side == MatchSide::Home) {
                ++srv_->score_home;
            } else {
                ++srv_->score_away;
            }
            srv_->tick = std::max(srv_->tick, g->tick);
            queue_server_msg_locked(ServerMatchScoreUpdated{
                g->match_id, g->tick, srv_->score_home, srv_->score_away, g->scorer_side});
            return;
        }

        if (const auto* ph = std::get_if<ClientMatchPhaseEvent>(&cli)) {
            srv_->phase = ph->next_phase;
            srv_->tick = std::max(srv_->tick, ph->tick);
            queue_server_msg_locked(ServerMatchPhaseChanged{ph->match_id, ph->tick, ph->next_phase});
            if (ph->next_phase == MatchPhase::Finished) {
                srv_->finish_seen = true;
                queue_server_msg_locked(
                    ServerMatchCompleted{ph->match_id, MatchStatus::Completed, 16, 1016});
            }
            return;
        }

        if (const auto* rc = std::get_if<ClientMatchReconnect>(&cli)) {
            if (rc->match_id == srv_->active_match_id) {
                srv_->reconnected_seen = true;
                queue_server_msg_locked(
                    ServerMatchReconnected{make_snapshot_locked(), MatchSide::Home, srv_->last_ack_seq});
            }
            return;
        }

        if (const auto* sp = std::get_if<ClientMatchSpectate>(&cli)) {
            MatchSessionSnapshot spec_snap = make_snapshot_locked();
            spec_snap.match_id = sp->match_id;
            spec_snap.phase = MatchPhase::FirstHalf;
            spec_snap.score_home = 1;
            spec_snap.score_away = 0;
            queue_server_msg_locked(ServerMatchSpectateStarted{spec_snap});
            ++srv_->server_seq;
            queue_server_msg_locked(ServerMatchFrameRelayed{
                sp->match_id, "char-home", MatchSide::Home, srv_->server_seq,
                MatchFrame{sp->match_id, 1, 10, 0x01u, 100, 100, MatchActionKind::Input, std::nullopt}});
            return;
        }

        if (const auto* lsp = std::get_if<ClientMatchLeaveSpectate>(&cli)) {
            srv_->spectate_left_seen = true;
            queue_server_msg_locked(ServerMatchSpectateEnded{lsp->match_id, "left_spectate"});
            return;
        }
    }

    std::shared_ptr<MockMatchServerState> srv_;
    bool send_initial_challenge_ = true;
    std::atomic<bool> connected_{false};
    std::atomic<bool> writes_blocked_{false};
    std::mutex io_mu_;
    bool handshake_done_ = false;
    bool close_when_drained_ = false;
    std::string c2s_hdr_;
    WsFrameDecoder c2s_decoder_{kMaxWsFrameBytes, false};
    std::vector<uint8_t> s2c_;
    size_t s2c_off_ = 0;
};

void test_mock_ws_realtime_pvp_full_lifecycle() {
    auto srv = std::make_shared<MockMatchServerState>();
    MockRealtimeMatchTransport* raw_tr = nullptr;
    std::mutex tr_mu;

    auto make_opts = [&](bool send_challenge) {
        OnlineBridgeOptions opts;
        opts.keepalive_interval_ms = 0;
        opts.transport_factory = [&, send_challenge](const ParsedServerUrl&) {
            auto t = std::make_unique<MockRealtimeMatchTransport>(srv, send_challenge);
            std::lock_guard<std::mutex> lk(tr_mu);
            raw_tr = t.get();
            return t;
        };
        return opts;
    };

    auto wait_until = [](auto pred, int timeout_ms = 3000) -> bool {
        const auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(timeout_ms);
        while (std::chrono::steady_clock::now() < deadline) {
            if (pred()) return true;
            std::this_thread::sleep_for(std::chrono::milliseconds(5));
        }
        return pred();
    };

    OnlineBridge bridge;
    OnlineConfig cfg;
    cfg.server_url = "wss://online.example.org/v1/online/ws";
    cfg.ticket = "iet_NEVER_LEAK_THIS_SECRET_TICKET_XYZ";
    cfg.engine_version = "0.1.62";

    expect(bridge.start(cfg, make_opts(true)), "pvp_ws: start succeeds");
    expect(wait_until([&]() {
               return bridge.state() == OnlineState::Connected && bridge.pending_match_challenge().has_value();
           }),
           "pvp_ws: connected and received challenge #1");

    // 1. Simulate a stalled local transport. Once the bounded send queue fills,
    // a failed attempt must leave exactly the invitation that the player can retry.
    {
        std::lock_guard<std::mutex> lk(tr_mu);
        expect(raw_tr != nullptr, "pvp_ws: mock transport for backpressure");
        raw_tr->block_writes(true);
    }
    const std::string fixture_payload(32000, 'x');
    // Send large valid synthetic messages only to this in-memory mock to fill
    // both the pending frame buffer and the bounded local send queue.
    expect(wait_until([&]() { return !bridge.send_chat(ChatChannelGlobal{}, fixture_payload); }),
           "pvp_ws: local send queue saturated");
    expect(!bridge.send_match_challenge_respond("chal-1", false), "pvp_ws: unsent reply returns false");
    expect(bridge.pending_match_challenge().has_value() && bridge.pending_match_challenge()->challenge_id == "chal-1",
           "pvp_ws: unsent reply preserves exact invitation");
    {
        std::lock_guard<std::mutex> lk(tr_mu);
        raw_tr->block_writes(false);
    }
    // Retry the same ID only until admitted. The server still has the last word.
    expect(wait_until([&]() { return bridge.send_match_challenge_respond("chal-1", false); }),
           "pvp_ws: retry exact chal-1 after local backpressure");
    expect(wait_until([&]() {
               auto c = bridge.pending_match_challenge();
               return c.has_value() && c->challenge_id == "chal-2";
           }),
           "pvp_ws: received chal-2 after declining chal-1");
    expect(bridge.send_match_challenge_respond("chal-2", true), "pvp_ws: accept chal-2");
    expect(wait_until([&]() {
               const auto st = bridge.match_state();
               return st.active && st.is_participant() && st.rng_seed == srv->rng_seed;
           }),
           "pvp_ws: MatchSessionStarted populated rng_seed and Home role");

    // 2. Phase Warmup -> FirstHalf.
    expect(!bridge.send_match_phase_event(10, MatchPhase::Finished),
           "pvp_ws: rejects invalid Warmup -> Finished transition client-side");
    expect(bridge.send_match_phase_event(10, MatchPhase::FirstHalf), "pvp_ws: Warmup -> FirstHalf");
    expect(wait_until([&]() { return bridge.match_state().phase == MatchPhase::FirstHalf; }),
           "pvp_ws: phase advanced to FirstHalf");

    // 3. Send tick 60 checkpoint frame with out-of-bounds stylus (500, 400 -> clamped 255, 191) + RAM slice.
    const uint8_t ram_buf[8] = {0x12, 0x34, 0x56, 0x78, 0x9A, 0xBC, 0xDE, 0xF0};
    expect(bridge.send_match_frame(60, 0x001Fu, 500, 400, MatchActionKind::Hissatsu, ram_buf, sizeof(ram_buf)),
           "pvp_ws: send checkpoint frame seq 1");
    expect(wait_until([&]() {
               const auto st = bridge.match_state();
               return st.last_ack_seq == 1 && st.relayed_frames_received == 1;
           }),
           "pvp_ws: received MatchFrameAck(seq=1) and opponent MatchFrameRelayed");

    RelayedMatchFrame opp_rel;
    expect(bridge.poll_relayed_match_frame(opp_rel) && opp_rel.side == MatchSide::Away &&
               opp_rel.frame.tick == 60 && opp_rel.frame.state_hash.has_value(),
           "pvp_ws: polled opponent relayed frame at tick 60");

    // Verify wire frame sent by client had clamped stylus (255, 191) and deterministic checkpoint hash.
    {
        std::lock_guard<std::mutex> lk(srv->mu);
        bool verified_clamped_seq1 = false;
        const uint64_t exp_hash = compute_match_state_hash(
            srv->rng_seed, 60, MatchPhase::FirstHalf, 0, 0, ram_buf, sizeof(ram_buf));
        for (const ClientMessage& m : srv->received) {
            if (const auto* mf = std::get_if<ClientMatchFrame>(&m); mf && mf->frame.seq == 1) {
                verified_clamped_seq1 =
                    (mf->frame.stylus_x == 255 && mf->frame.stylus_y == 191 &&
                     mf->frame.state_hash.has_value() && *mf->frame.state_hash == exp_hash);
            }
        }
        expect(verified_clamped_seq1, "pvp_ws: wire frame seq 1 clamped stylus and exact state_hash");
    }

    // 4. Send seq 2 (server drops socket before acking seq 2) -> reconnect() auto-sends MatchReconnect + replays seq 2!
    expect(bridge.send_match_frame(61, 0x0002u, 100, 90, MatchActionKind::Input),
           "pvp_ws: send frame seq 2 before simulated drop");
    expect(wait_until([&]() { return bridge.state() == OnlineState::Disconnected; }),
           "pvp_ws: observed transport drop before seq 2 ack");
    expect(bridge.match_state().reconnect_pending, "pvp_ws: match marked reconnect_pending on drop");

    OnlineConfig recon_cfg = cfg;
    recon_cfg.ticket = "iet_NEVER_LEAK_THIS_SECRET_TICKET_XYZ";
    expect(bridge.reconnect(recon_cfg, make_opts(false)), "pvp_ws: bridge.reconnect succeeds");
    expect(wait_until([&]() {
               std::lock_guard<std::mutex> lk(srv->mu);
               return srv->reconnected_seen && srv->replayed_seq_2_seen &&
                      bridge.match_state().last_ack_seq == 2 && !bridge.match_state().reconnect_pending;
           }),
           "pvp_ws: MatchReconnect triggered automatically and replayed unacked seq 2");

    // 5. Goal event, HalfTime -> SecondHalf, opponent disconnect/reconnect, desync warning, malformed payload!
    expect(bridge.send_match_goal_event(120, MatchSide::Home), "pvp_ws: send goal event");
    expect(wait_until([&]() { return bridge.match_state().score_home == 1; }),
           "pvp_ws: authoritative score updated to 1-0");

    expect(bridge.send_match_phase_event(180, MatchPhase::HalfTime), "pvp_ws: FirstHalf -> HalfTime");
    expect(wait_until([&]() { return bridge.match_state().phase == MatchPhase::HalfTime; }),
           "pvp_ws: phase HalfTime");
    expect(bridge.send_match_phase_event(181, MatchPhase::SecondHalf), "pvp_ws: HalfTime -> SecondHalf");
    expect(wait_until([&]() { return bridge.match_state().phase == MatchPhase::SecondHalf; }),
           "pvp_ws: phase SecondHalf");

    // Inject opponent disconnect, reconnect, desync warning, and malformed JSON (must survive cleanly!).
    {
        std::lock_guard<std::mutex> lk(tr_mu);
        expect(raw_tr != nullptr, "pvp_ws: active mock transport available");
        if (raw_tr) {
            raw_tr->inject_raw_text(R"({"type":"match_frame_relayed","bad_payload":true})");
            raw_tr->inject_server_message(
                ServerMatchPlayerDisconnected{srv->active_match_id, "char-away", MatchSide::Away, 30});
            raw_tr->inject_server_message(
                ServerMatchDesyncWarning{srv->active_match_id, 240, 1, 3, false});
            raw_tr->inject_server_message(
                ServerMatchPlayerReconnected{srv->active_match_id, "char-away", MatchSide::Away});
        }
    }
    expect(wait_until([&]() {
               const auto st = bridge.match_state();
               return st.desync_warning_count == 1 && !st.opponent_disconnected &&
                      bridge.stats().decode_rejected >= 1;
           }),
           "pvp_ws: handled desync warning, disconnect/reconnect, and ignored malformed payload cleanly");

    // 6. Finish match -> MatchCompleted with +16 Elo.
    expect(bridge.send_match_phase_event(300, MatchPhase::Finished), "pvp_ws: SecondHalf -> Finished");
    expect(wait_until([&]() {
               const auto st = bridge.match_state();
               return st.completed && !st.active && st.elo_delta == 16 && st.new_elo == 1016;
           }),
           "pvp_ws: match completed with authoritative Elo delta");

    // 7. Spectator join -> receive relayed frame -> refuse outbound frame -> leave spectate cleanly.
    expect(bridge.send_match_spectate("match-spec-live"), "pvp_ws: send_match_spectate");
    expect(wait_until([&]() {
               const auto st = bridge.match_state();
               return st.is_spectator() && st.match_id == "match-spec-live" && st.relayed_frames_received >= 1;
           }),
           "pvp_ws: entered spectator mode and received relayed frame");
    expect(!bridge.send_match_frame(11, 1, 10, 10), "pvp_ws: spectator cannot send MatchFrame");
    expect(bridge.send_match_leave_spectate(), "pvp_ws: leave spectate");
    expect(wait_until([&]() {
               const auto st = bridge.match_state();
               return !st.active && st.spectate_end_reason == "left_spectate";
           }),
           "pvp_ws: spectator exited cleanly");

    // Verify server observed every milestone.
    {
        std::lock_guard<std::mutex> lk(srv->mu);
        expect(srv->challenge_declined_seen && srv->challenge_accepted_seen &&
                   srv->reconnected_seen && srv->replayed_seq_2_seen &&
                   srv->finish_seen && srv->spectate_left_seen,
               "pvp_ws: mock server observed complete lifecycle");
    }

    bridge.stop();
    expect(!bridge.is_active() && bridge.state() == OnlineState::Dormant, "pvp_ws: clean stop");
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

    OnlineBridgeOptions opts;
    opts.connect_timeout_ms = 3000;
    opts.handshake_timeout_ms = 3000;
    opts.keepalive_interval_ms = 0;  // explicit Ping controlled by test

    OnlineBridge bridge;
    expect(bridge.start_from_env(opts), "live: start_from_env connects");

    RemotePlayerTracker tracker;
    bool got_welcome = false;
    bool got_snapshot = false;
    bool got_moved = false;
    bool got_chat = false;
    bool got_pong = false;
    bool sent_actions = false;
    bool sent_match_challenge = false;
    bool sent_match_frame = false;
    bool sent_match_goal_and_finish = false;
    bool got_match_completed = false;

    const uint8_t sample_ram[4] = {0xAA, 0xBB, 0xCC, 0xDD};
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(8);
    while (std::chrono::steady_clock::now() < deadline) {
        std::vector<ServerMessage> batch;
        bridge.drain_messages(batch, 32);
        for (const ServerMessage& msg : batch) {
            tracker.apply_server_message(msg, 1000);
            if (const auto* w = std::get_if<ServerWelcome>(&msg)) {
                expect(w->character_id == "char-live-1" && w->name == "Mark" && w->cartridge == Cartridge::Ie1Fr,
                       "live: Welcome payload matches");
                got_welcome = true;
            } else if (const auto* snap = std::get_if<ServerPresenceSnapshot>(&msg)) {
                expect(snap->map_id == 1 && snap->channel_id == 1 && snap->players.size() == 1,
                       "live: PresenceSnapshot payload matches");
                got_snapshot = true;
            } else if (const auto* mv = std::get_if<ServerPlayerMoved>(&msg)) {
                expect(mv->presence.character_id == "char-peer-2" && near_f(mv->presence.x, 15.5f),
                       "live: PlayerMoved payload matches");
                got_moved = true;
            } else if (const auto* ch = std::get_if<ServerChatMessage>(&msg)) {
                expect(ch->text == "Salut \"Raimon\" ⚡" &&
                           std::holds_alternative<ChatChannelLocal>(ch->channel),
                       "live: ChatMessage payload matches");
                got_chat = true;
            } else if (const auto* pg = std::get_if<ServerPong>(&msg)) {
                expect(pg->seq == 777 && pg->server_time_ms == 1765850001000LL, "live: Pong payload matches");
                got_pong = true;
            } else if (const auto* done = std::get_if<ServerMatchCompleted>(&msg)) {
                expect(done->status == MatchStatus::Completed && done->elo_delta == 16 && done->new_elo == 1016,
                       "live: MatchCompleted payload matches");
                got_match_completed = true;
            }
        }

        if (got_welcome && got_snapshot && !sent_actions) {
            expect(bridge.state() == OnlineState::Connected, "live: bridge reached Connected state");
            expect(bridge.send_move(1, 12.25f, 0.0f, -7.5f, 2, 1, false), "live: send_move");
            expect(bridge.send_chat(ChatChannelLocal{1}, "Salut \"Raimon\" ⚡"), "live: send_chat");
            expect(bridge.send_ping(777), "live: send_ping");
            sent_actions = true;
        }

        if (got_welcome && got_snapshot && got_moved && got_chat && got_pong && !sent_match_challenge) {
            expect(bridge.send_match_challenge("char-peer-2"), "live: send_match_challenge");
            sent_match_challenge = true;
        }

        const RealtimeMatchState ms = bridge.match_state();
        if (ms.is_participant() && !sent_match_frame) {
            expect(bridge.send_match_frame(60, 0x001Fu, 400, 300, MatchActionKind::Hissatsu,
                                           sample_ram, sizeof(sample_ram)),
                   "live: send_match_frame tick 60");
            sent_match_frame = true;
        }
        if (ms.is_participant() && ms.last_ack_seq == 1 && ms.relayed_frames_received >= 1 &&
            !sent_match_goal_and_finish) {
            expect(bridge.send_match_goal_event(120, MatchSide::Home), "live: send_match_goal_event");
            expect(bridge.send_match_phase_event(180, MatchPhase::Finished), "live: send_match_phase_event");
            sent_match_goal_and_finish = true;
        }

        if (got_match_completed) break;
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
    }

    expect(got_welcome, "live: received Welcome");
    expect(got_snapshot, "live: received PresenceSnapshot");
    expect(got_moved, "live: received PlayerMoved");
    expect(got_chat, "live: received ChatMessage");
    expect(got_pong, "live: received Pong");
    expect(got_match_completed, "live: completed real-time PvP match over loopback WS");
    expect(tracker.find("char-peer-2") != nullptr, "live: RemotePlayerTracker tracked peer");
    const OnlineStats st = bridge.stats();
    expect(st.messages_sent >= 8 && st.messages_received >= 9, "live: traffic counters populated");
    expect(st.last_rtt_ms >= 0, "live: RTT measured from Pong");
    expect(st.decode_rejected == 0 && st.send_dropped == 0 && st.recv_dropped == 0, "live: zero drops/rejections");

    bridge.stop();
    expect(!bridge.is_active() && bridge.state() == OnlineState::Dormant, "live: clean stop to Dormant");

    verify_log_hygiene(ticket);
    if (g_failures == 0) {
        std::printf("live ok\n");
        return 0;
    }
    return 1;
}

}  // namespace

// The online state protocol goes through as it is written (ntr/online_state.h reads it).
void test_state_messages() {
    ServerMessage m;
    const std::string ack = R"({"type":"state_ack","seq":418})";
    expect(decode_server_message(ack, m) && std::holds_alternative<ServerStateMessage>(m) && std::get<ServerStateMessage>(m).json == ack,
           "a state message, as it came");
    std::string out;
    const std::string batch = R"({"type":"state_batch","seq":1})";
    expect(encode_client_message(ClientStateMessage{batch}, out) && out == batch, "a state message, as it was made");
    expect(!encode_client_message(ClientStateMessage{std::string(kMaxWsFrameBytes + 1, 'a')}, out), "a state message too long");
}

// Friends, blocks and reports asked to the launcher (docs/online/IE1-SOCIAL.md).
void test_social_messages() {
    SocialState st;
    expect(parse_social_state(R"({"friends":[{"id":"f1","character_id":"c1","name":"Axel","online":true,"map_id":4,"channel_id":2,"game":"ie2"},)"
                              R"({"id":"f2","name":"no character"},{"id":"f3","character_id":"c3","name":"Nelly","online":false,"map_id":null}],)"
                              R"("incoming_requests":[{"id":"r1","character_id":"c4","name":"Jude"}],"outgoing_requests":[],)"
                              R"("club":{"id":"k","name":"Raimon","tag":"RAI"},"blocked":["c9",7]})", st),
           "social: the lists are read");
    expect(st.friends.size() == 2 && st.friends[0].map_id == 4u && st.friends[0].channel_id == uint16_t(2) && st.friends[0].online &&
               !st.friends[1].map_id && st.friends[1].name == "Nelly" && st.friends[0].game == "ie2" && st.friends[1].game.empty(),
           "social: an incomplete friend is left out");
    expect(st.incoming.size() == 1 && st.incoming[0].id == "r1" && st.outgoing.empty(), "social: requests");
    expect(st.club && st.club->tag == "RAI" && st.blocked == std::vector<std::string>{"c9"}, "social: club and blocked characters");
    expect(parse_social_state("{}", st) && st.friends.empty() && !st.club, "social: nothing yet");
    expect(!parse_social_state("[]", st) && !parse_social_state("{", st), "social: not an object");

    SocialAsk ask;
    ask.action = SocialAction::Report;
    ask.character_id = "c1";
    ask.name = "Axel";
    ask.category = "chat";
    ask.excerpt = "\"quoted\"\n";
    ask.channel = "local";
    const std::string body = social_ask_json(ask);
    expect(body.find(R"("action":"report")") != std::string::npos && body.find(R"("character_id":"c1")") != std::string::npos &&
               body.find(R"(\"quoted\"\n)") != std::string::npos && body.find(R"("channel":"local")") != std::string::npos,
           "social: a report, escaped");
    expect(body.find("Axel") == std::string::npos, "social: the name shown is never sent");
}

int main(int argc, char** argv) {
    if (argc == 4 && std::strcmp(argv[1], "--live") == 0) {
        return run_live_integration(argv[2], argv[3]);
    }

    test_solo_dormant_zero_allocs();
    test_url_security_validation();
    test_crypto_and_rfc6455_handshake();
    test_ws_framing_and_caps();
    test_protocol_codec_all_variants();
    test_state_messages();
    test_social_messages();
    test_remote_player_tracker();
    test_wss_custom_transport_factory();
    test_queue_bounds_and_backpressure();
    test_match_state_hash_and_helpers();
    test_match_session_client_state_machine();
    test_mock_ws_realtime_pvp_full_lifecycle();
    verify_log_hygiene("iet_NEVER_LEAK_THIS_SECRET_TICKET_XYZ");

    if (g_failures == 0) {
        std::printf("ok\n");
        return 0;
    }
    return 1;
}
