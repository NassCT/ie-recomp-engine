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
    bridge.stop();

    g_count_allocs.store(false, std::memory_order_release);
    const size_t allocs = g_alloc_count.load(std::memory_order_relaxed);

    expect(!active_before, "solo: inactive on construction");
    expect(state_before == OnlineState::Dormant, "solo: dormant state on construction");
    expect(!started, "solo: start_from_env returns false when unset");
    expect(!active_after, "solo: remains inactive after start_from_env");
    expect(state_after == OnlineState::Dormant, "solo: remains dormant after start_from_env");
    expect(!polled, "solo: poll_message returns false when dormant");
    expect(!sent, "solo: send_ping returns false when dormant");
    expect(st.messages_sent == 0 && st.messages_received == 0, "solo: zero traffic stats");
    expect(allocs == 0, "solo: zero heap allocations while dormant");

    // Verify env parser accepts complete variables and parses optional fields.
    set_env_var("NTR_ONLINE_SERVER", "ws://127.0.0.1:9000/v1/online/ws");
    set_env_var("NTR_ONLINE_TICKET", "iet_secret_env_ticket_12345");
    set_env_var("NTR_ONLINE_CHARACTER_ID", "char-env-1");
    set_env_var("NTR_ONLINE_CHANNEL_ID", "4");

    OnlineConfig cfg;
    expect(load_online_config_from_env(cfg), "env: load_online_config_from_env succeeds when set");
    expect(cfg.server_url == "ws://127.0.0.1:9000/v1/online/ws", "env: server_url parsed");
    expect(cfg.ticket == "iet_secret_env_ticket_12345", "env: ticket parsed");
    expect(cfg.character_id == "char-env-1", "env: character_id parsed");
    expect(cfg.channel_id == 4, "env: channel_id parsed");
    cfg.clear_secret();
    expect(cfg.ticket.empty(), "env: clear_secret empties ticket");

    set_env_var("NTR_ONLINE_SERVER", nullptr);
    set_env_var("NTR_ONLINE_TICKET", nullptr);
    set_env_var("NTR_ONLINE_CHARACTER_ID", nullptr);
    set_env_var("NTR_ONLINE_CHANNEL_ID", nullptr);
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
    expect(!parse_cartridge("YEEJ", cart) && !parse_cartridge("BEEF", cart), "proto: reject YEEJ/BEEF");

    expect(valid_position(12, 10.5f, 0.0f, -42.25f), "proto: valid position");
    expect(!valid_position(kMaxMapId + 1, 0, 0, 0), "proto: reject map_id > MAX_MAP_ID");
    expect(!valid_position(1, std::numeric_limits<float>::quiet_NaN(), 0, 0), "proto: reject NaN");
    expect(!valid_position(1, 0, std::numeric_limits<float>::infinity(), 0), "proto: reject Inf");
    expect(!valid_position(1, 0, 0, kMaxCoordAbs + 1.0f), "proto: reject coord > MAX_COORD_ABS");

    expect(chat_channel_restricted_under_16(ChatChannelGlobal{}), "proto: global restricted <16");
    expect(chat_channel_restricted_under_16(ChatChannelPrivate{"c1"}), "proto: private restricted <16");
    expect(!chat_channel_restricted_under_16(ChatChannelLocal{1}), "proto: local allowed <16");
    expect(!chat_channel_restricted_under_16(ChatChannelParty{"p1"}), "proto: party allowed <16");
    expect(!chat_channel_restricted_under_16(ChatChannelClub{"cl1"}), "proto: club allowed <16");

    expect(valid_trade_items({TradeItem{0, 42, 1}}), "proto: valid trade item");
    expect(valid_trade_items({}), "proto: empty trade offer valid");
    expect(!valid_trade_items({TradeItem{1, 10, 0}}), "proto: qty 0 rejected");
    expect(!valid_trade_items({TradeItem{1, 10, kMaxTradeItemQty + 1}}), "proto: qty > max rejected");
    expect(!valid_trade_items(std::vector<TradeItem>(kMaxTradeItems + 1, TradeItem{1, 1, 1})),
           "proto: > MAX_TRADE_ITEMS rejected");

    // Exhaustive round-trip of ALL 20 ClientMessage variants + all 7 ChatChannel kinds.
    const std::vector<ClientMessage> client_msgs = {
        ClientHello{kProtocolVersion, "iet_tok_123", "0.1.62"},
        ClientPing{9007199254740995ULL},  // > 2^53: tests exact 64-bit integer fidelity!
        ClientMove{7, 12.5f, 0.0f, -3.25f, 2, 1, true},
        ClientSwitchChannel{3},
        ClientChat{ChatChannelLocal{7}, "Salut \"Raimon\" \\\n\t!"},
        ClientChat{ChatChannelLanguage{"fr"}, "Équipe Raimon ⚡"},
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
        ClientSubmitMatchResult{"match-1", 3, 1, false},
        ClientSubmitMatchResult{"match-2", 0, 3, true},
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

    // Verify #[serde(default)] omitted optional booleans on ClientMove and ClientSubmitMatchResult.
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

    // Exhaustive round-trip of ALL 22 ServerMessage variants.
    const PlayerPresence p1{"char-1", "Mark", Cartridge::Ie1Fr, 1, 2, 10.5f, 0.0f, -4.25f, 3, 1, false};
    const PlayerPresence p2{"char-2", "Axel", Cartridge::Ie1En, 1, 2, -2.0f, 1.0f, 8.5f, 1, 2, true};

    const std::vector<ServerMessage> server_msgs = {
        ServerWelcome{"char-1", "Mark", Cartridge::Ie1Fr, 1, 2, 14, 200, false},
        ServerQueued{3, 10, 200, 200, 45},
        ServerPong{9007199254740999ULL, 1765850000123LL},
        ServerPresenceSnapshot{1, 2, {p1, p2}},
        ServerPlayerMoved{p2},
        ServerPlayerLeft{"char-2"},
        ServerChatMessage{"msg-1", ChatChannelClub{"club-1"}, "char-2", "Axel", "Fire Tornado!", 1765850000456LL},
        ServerRoomJoined{"room-1", "ABCDEF", RoomKind::Trade, "char-1", {"char-1", "char-2"}, 2},
        ServerRoomUpdated{"room-1", "ABCDEF", "char-1", {"char-1"}},
        ServerRoomLeft{"room-1"},
        ServerRoomRelayed{"char-2", "AAAA"},
        ServerMatchmakingQueued{MatchMode::Ranked, 5},
        ServerMatchFound{"match-1", "XYZ123", MatchOpponent{"char-2", "Axel", Cartridge::Ie1It, 1080}, MatchMode::Ranked},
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
        ServerFriendStatusChanged{"char-2", true, uint32_t{5}, uint16_t{1}},
        ServerFriendStatusChanged{"char-2", false, std::nullopt, std::nullopt},
        ServerError{"rate_limited", "Slow down"},
    };

    for (size_t i = 0; i < server_msgs.size(); ++i) {
        std::string json;
        expect(encode_server_message(server_msgs[i], json), "server encode");
        ServerMessage decoded;
        expect(decode_server_message(json, decoded), "server decode");
        expect(decoded == server_msgs[i], "server round-trip equality");
    }

    // Verify exact flattened wire layout for ServerPlayerMoved (matches Rust serde newtype variant).
    std::string moved_json;
    expect(encode_server_message(ServerPlayerMoved{p1}, moved_json), "server player_moved encode");
    expect(moved_json.find(R"({"type":"player_moved","character_id":"char-1")") == 0,
           "server player_moved flattened wire layout");

    // Verify malformed/security inputs are cleanly rejected.
    ServerMessage bad_srv;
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
    explicit MockTlsTransport(bool send_queued_state, bool stall_after_handshake = false)
        : send_queued_state_(send_queued_state), stall_after_handshake_(stall_after_handshake) {}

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
        return TransportIoResult::Ok;
    }

    TransportIoResult write_nonblocking(const uint8_t* buf, size_t len, size_t& out_bytes) override {
        out_bytes = 0;
        if (!is_connected()) return TransportIoResult::Disconnected;
        std::lock_guard<std::mutex> lk(mu_);
        if (handshake_done_ && stall_after_handshake_) return TransportIoResult::WouldBlock;

        out_bytes = len;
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

    // 2. wss:// Queued path (server capacity full).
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
            }
        }

        if (got_welcome && got_snapshot && !sent_actions) {
            expect(bridge.state() == OnlineState::Connected, "live: bridge reached Connected state");
            expect(bridge.send_move(1, 12.25f, 0.0f, -7.5f, 2, 1, false), "live: send_move");
            expect(bridge.send_chat(ChatChannelLocal{1}, "Salut \"Raimon\" ⚡"), "live: send_chat");
            expect(bridge.send_ping(777), "live: send_ping");
            sent_actions = true;
        }

        if (got_welcome && got_snapshot && got_moved && got_chat && got_pong) break;
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
    }

    expect(got_welcome, "live: received Welcome");
    expect(got_snapshot, "live: received PresenceSnapshot");
    expect(got_moved, "live: received PlayerMoved");
    expect(got_chat, "live: received ChatMessage");
    expect(got_pong, "live: received Pong");
    expect(tracker.find("char-peer-2") != nullptr, "live: RemotePlayerTracker tracked peer");
    const OnlineStats st = bridge.stats();
    expect(st.messages_sent >= 4 && st.messages_received >= 5, "live: traffic counters populated");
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

int main(int argc, char** argv) {
    if (argc == 4 && std::strcmp(argv[1], "--live") == 0) {
        return run_live_integration(argv[2], argv[3]);
    }

    test_solo_dormant_zero_allocs();
    test_url_security_validation();
    test_crypto_and_rfc6455_handshake();
    test_ws_framing_and_caps();
    test_protocol_codec_all_variants();
    test_remote_player_tracker();
    test_wss_custom_transport_factory();
    test_queue_bounds_and_backpressure();
    verify_log_hygiene("iet_NEVER_LEAK_THIS_SECRET_TICKET_XYZ");

    if (g_failures == 0) {
        std::printf("ok\n");
        return 0;
    }
    return 1;
}
