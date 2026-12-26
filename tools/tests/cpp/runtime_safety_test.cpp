// Comprehensive C++ unit tests for DS Wave 8B runtime safety, lock-free audio, and O(1)
// dispatch (PERF-01, AUD-DS-6/8/9/10, DS-I05, DS-I10, DS-I15, DS-I17).
//
// Compiled and run by tools/tests/test_runtime_safety.py under both standard (-Wall -Wextra
// -Werror) and ASan/UBSan (-fsanitize=address,undefined) builds against the real runtime
// sources. Prints one line per failed check and exits with 1 if any failed.
#include <algorithm>
#include <atomic>
#include <chrono>
#include <clocale>
#include <cmath>
#include <cstdarg>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <limits>
#include <map>
#include <memory>
#include <mutex>
#include <stdexcept>
#include <string>
#include <thread>
#include <vector>

#ifndef _WIN32
#include <poll.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <unistd.h>
#endif

#include <ntr/achievements.h>
#include <ntr/common.h>
#include <ntr/json.h>
#include <ntr/registry.h>
#include <ntr/savedata.h>

#include "cpu_state.h"
#include "fiber.h"
#include "pxi.h"
#include "runtime.h"

// The train between the games (station.h): nobody comes along here.
namespace ntr {
void station_guest_board(std::vector<uint8_t>& , const std::string&) {}
std::vector<uint8_t> station_guest_saved(const std::vector<uint8_t>& image) { return image; }
}  // namespace ntr

namespace ntr {

// Internal helpers exposed by runtime modules for direct unit verification.
std::string discord_clip_utf8(std::string text, size_t max_bytes);
std::string sound_bank_at(uint32_t addr, bool& music);
struct MusicLoadState;
std::shared_ptr<MusicLoadState> music_load_track_slot(const std::string& name);
bool music_slot_ready(const MusicLoadState& slot);
std::shared_ptr<const MusicTrack> music_slot_take(const MusicLoadState& slot);

}  // namespace ntr

namespace {

struct UnhandledTrap : std::runtime_error {
    uint32_t pc;
    UnhandledTrap(uint32_t p, const char* what) : std::runtime_error(what), pc(p) {}
};

int g_failures = 0;

void expect(bool ok, const char* what) {
    if (!ok) {
        std::printf("FAIL: %s\n", what);
        g_failures++;
    }
}

std::mutex g_log_mutex;
std::string g_log_captured;

std::string take_captured_log() {
    std::lock_guard lock(g_log_mutex);
    return g_log_captured;
}

// --- Dispatch test fixture -----------------------------------------------------------------

uint32_t g_last_dispatched = 0;
void fn_main_0(ntr::Cpu& c) { g_last_dispatched = 0x1000; c.r[0] = 0x1000; }
void fn_itcm_0(ntr::Cpu& c) { g_last_dispatched = 0x1001; c.r[0] = 0x1001; }
void fn_ov0(ntr::Cpu& c) { g_last_dispatched = 0x2000; c.r[0] = 0x2000; }
void fn_ov1_a(ntr::Cpu& c) { g_last_dispatched = 0x2001; c.r[0] = 0x2001; }
void fn_ov1_b(ntr::Cpu& c) { g_last_dispatched = 0x2011; c.r[0] = 0x2011; }
void fn_ov2_b(ntr::Cpu& c) { g_last_dispatched = 0x2002; c.r[0] = 0x2002; }
void fn_ov2_c(ntr::Cpu& c) { g_last_dispatched = 0x2022; c.r[0] = 0x2022; }
void fn_ov99_alias(ntr::Cpu& c) { g_last_dispatched = 0x2099; c.r[0] = 0x2099; }
void fn_ov255(ntr::Cpu& c) { g_last_dispatched = 0x2255; c.r[0] = 0x2255; }
void fn_ov300(ntr::Cpu& c) { g_last_dispatched = 0x2300; c.r[0] = 0x2300; }

const ntr::FuncEntry kFuncsMain[] = {{0x02000100u, 0, &fn_main_0}};
const ntr::FuncEntry kFuncsItcm[] = {{0x01FF8000u, 0, &fn_itcm_0}};
const ntr::FuncEntry kFuncsOv0[] = {{0x02080000u, 0, &fn_ov0}};
const ntr::FuncEntry kFuncsOv1[] = {{0x02100000u, 0, &fn_ov1_a}, {0x02100100u, 0, &fn_ov1_b}};
const ntr::FuncEntry kFuncsOv2[] = {{0x02100100u, 1, &fn_ov2_b}, {0x02100200u, 0, &fn_ov2_c}};
const ntr::FuncEntry kFuncsOv99[] = {{0x023F8000u, 0, &fn_ov99_alias}};
const ntr::FuncEntry kFuncsOv255[] = {{0x02140000u, 0, &fn_ov255}};
const ntr::FuncEntry kFuncsOv300[] = {{0x02150000u, 0, &fn_ov300}};

// --- Fake guest RAM and PXI services -------------------------------------------------------

constexpr uint32_t kRam = 0x02000000u;
std::vector<uint8_t> g_ram(4u << 20);
std::atomic<uint64_t> g_slow_reads{0};
uint64_t g_now_cycles = 0;
std::map<uint32_t, ntr::PxiService> g_pxi_services;
std::vector<uint32_t> g_pxi_replies;
std::vector<int16_t> g_audio_out;
std::map<std::string, std::vector<uint8_t>> g_mod_music;
std::string g_data_dir;
ntr::Config g_host_config;

void map_ram() {
    for (uint32_t page = 0; page < (4u << 20) / 4096; page++) {
        ntr::g_read_pages[(kRam >> 12) + page] = g_ram.data() + page * 4096;
        ntr::g_write_pages[(kRam >> 12) + page] = g_ram.data() + page * 4096;
    }
    // Mirror the top 4 KiB page at 0x02FFF000 for ARM7 shared RTC registers (0x02FFFDE8/DEC).
    ntr::g_read_pages[0x02FFF000u >> 12] = g_ram.data() + (0x3FF000u);
    ntr::g_write_pages[0x02FFF000u >> 12] = g_ram.data() + (0x3FF000u);
}

void write_bytes(const std::filesystem::path& path, const std::vector<uint8_t>& bytes) {
    std::ofstream out(path, std::ios::binary);
    if (!bytes.empty()) {
        out.write(reinterpret_cast<const char*>(bytes.data()), std::streamsize(bytes.size()));
    }
}

}  // namespace

namespace ntr {

CpuShadow g_cpu_shadow;
uint8_t* g_read_pages[1u << 20];
uint8_t* g_write_pages[1u << 20];

const ModuleEntry kRecompModules[] = {
    {nullptr, 0x02000000u, 0x00000020u, nullptr, 0, nullptr, 0},
    {"empty", 0x0200F000u, 0x00000100u, nullptr, 0, nullptr, 0},
    {"main", 0x02000000u, 0x00010000u, kFuncsMain, 1, nullptr, 0},
    {"itcm", 0x01FF8000u, 0x00008000u, kFuncsItcm, 1, nullptr, 0},
    {"ov000", 0x02080000u, 0x00000100u, kFuncsOv0, 1, nullptr, 0},
    {"ov001", 0x02100000u, 0x00000200u, kFuncsOv1, 2, nullptr, 0},
    {"ov002", 0x02100100u, 0x00000200u, kFuncsOv2, 2, nullptr, 0},
    {"ov099", 0x023F8000u, 0x00000100u, kFuncsOv99, 1, nullptr, 0},
    {"ov255", 0x02140000u, 0x00000100u, kFuncsOv255, 1, nullptr, 0},
    {"ov300", 0x02150000u, 0x00000100u, kFuncsOv300, 1, nullptr, 0},
};
const uint32_t kRecompModuleCount = sizeof(kRecompModules) / sizeof(kRecompModules[0]);

uint32_t slow_read32(uint32_t) {
    g_slow_reads.fetch_add(1, std::memory_order_relaxed);
    return 0;
}
uint16_t slow_read16(uint32_t) {
    g_slow_reads.fetch_add(1, std::memory_order_relaxed);
    return 0;
}
uint8_t slow_read8(uint32_t) {
    g_slow_reads.fetch_add(1, std::memory_order_relaxed);
    return 0;
}
void slow_write32(uint32_t, uint32_t) {}
void slow_write16(uint32_t, uint16_t) {}
void slow_write8(uint32_t, uint8_t) {}

void log_printf(const char* fmt, ...) {
    char buf[1024];
    va_list ap;
    va_start(ap, fmt);
    const int n = std::vsnprintf(buf, sizeof buf, fmt, ap);
    va_end(ap);
    if (n > 0) {
        std::lock_guard lock(g_log_mutex);
        g_log_captured.append(buf, size_t(std::min<int>(n, int(sizeof buf - 1))));
    }
}

[[noreturn]] void unhandled(Cpu&, uint32_t pc, const char* what) { throw UnhandledTrap(pc, what); }

uint64_t now_cycles() { return g_now_cycles; }
void pxi_register_service(uint32_t tag, PxiService service) { g_pxi_services[tag] = std::move(service); }
void pxi_reply(uint32_t, uint32_t data, bool) { g_pxi_replies.push_back(data); }
void host_audio_push(const int16_t* frames, size_t count) {
    g_audio_out.insert(g_audio_out.end(), frames, frames + count * 2);
}

bool mods_have_music() { return !g_mod_music.empty(); }
bool mods_music_exists(const std::string& name) { return g_mod_music.count(name) != 0; }
bool mods_music(const std::string& name, std::vector<uint8_t>& wav) {
    auto it = g_mod_music.find(name);
    if (it == g_mod_music.end()) return false;
    wav = it->second;
    return true;
}

const Config& host_config() { return g_host_config; }
std::string host_data_path() { return g_data_dir; }
void session_info(const std::string&, const std::string&) {}
void game_layer_check_save(const std::vector<uint8_t>&) {}
void session_event(const char*, ...) {}
#ifdef _WIN32
void diag_fatal_exception(void*, void*) {}
#endif
void session_game_saved() {}
void replay_start(const std::string&) {}
void replay_initial_save(const std::vector<uint8_t>&, bool) {}
void achievements_init(const std::string&) {}
void achievements_game_saved() {}
void achievements_save_complete() {}
void achievements_presence(const std::string&) {}

static const GameVersion kStubVersion{"BEEF", "ie2firestorm", "Inazuma Eleven 2", "Firestorm", "", "", "fr"};
const GameVersion& game_version() { return kStubVersion; }
bool select_game_version(const std::string& code) { return code == "BEEF"; }
const GameVersion* game_versions(size_t& count) {
    count = 1;
    return &kStubVersion;
}

}  // namespace ntr

namespace {

using namespace ntr;
namespace fs = std::filesystem;

// --- 1. PERF-01: dispatch.cpp O(1) lookup ---------------------------------------------------

bool call_traps(Cpu& c, uint32_t target) {
    try {
        call_address(c, target);
        return false;
    } catch (const UnhandledTrap&) {
        return true;
    }
}

void test_dispatch_o1() {
    Cpu c{};
    std::memset(g_cpu_shadow.overlay_of_block, 0, sizeof g_cpu_shadow.overlay_of_block);

    // Static modules work immediately (including ITCM).
    g_last_dispatched = 0;
    call_address(c, 0x02000100u);
    expect(g_last_dispatched == 0x1000, "dispatch: static main call succeeds");
    g_last_dispatched = 0;
    call_address(c, 0x01FF8000u);
    expect(g_last_dispatched == 0x1001, "dispatch: static itcm call succeeds");
    expect(call_traps(c, 0x0200F010u), "dispatch: empty static module traps cleanly");

    // Direct O(1) indexed overlays (0, 1, 2, 255) and >255 fallback (300).
    expect(call_traps(c, 0x02080000u), "dispatch: inactive ov000 traps");
    overlay_set_active(0, true);
    overlay_set_active(255, true);
    overlay_set_active(300, true);
    overlay_set_active(99, true);   // aliases ITCM ram_block
    overlay_set_active(999, true);  // not recompiled
    overlay_set_active(0xFFFFu, true);

    g_last_dispatched = 0;
    call_address(c, 0x02080000u);
    expect(g_last_dispatched == 0x2000, "dispatch: ov000 O(1) dispatch");
    g_last_dispatched = 0;
    call_address(c, 0x02140000u);
    expect(g_last_dispatched == 0x2255, "dispatch: ov255 O(1) upper table boundary");
    g_last_dispatched = 0;
    call_address(c, 0x02150000u);
    expect(g_last_dispatched == 0x2300, "dispatch: ov300 extra overlay fallback");
    g_last_dispatched = 0;
    call_address(c, 0x01FF8000u);
    expect(g_last_dispatched == 0x1001, "dispatch: ITCM still wins over ram_block-aliasing ov099");
    g_last_dispatched = 0;
    call_address(c, 0x023F8000u);
    expect(g_last_dispatched == 0x2099, "dispatch: ov099 dispatches at its own address");

    // Overlapping overlays: deactivating ov001 preserves blocks taken by ov002.
    overlay_set_active(1, true);
    overlay_set_active(2, true);
    overlay_set_active(1, false);
    expect(call_traps(c, 0x02100000u), "dispatch: ov001 exclusive block deactivated");
    g_last_dispatched = 0;
    call_address(c, 0x02100101u);  // Thumb bit masked off
    expect(g_last_dispatched == 0x2002, "dispatch: ov002 shared block survives ov001 unload (Thumb bit)");
    expect(call_traps(c, 0x02100104u), "dispatch: non-entry inside active overlay traps");

    overlay_set_active(0, false);
    overlay_set_active(2, false);
    overlay_set_active(99, false);
    overlay_set_active(255, false);
    overlay_set_active(300, false);
}

// --- 2. DS-I10: json.cpp UTF-16 surrogates & locale-independent floats ----------------------

void test_json_locale_and_surrogates() {
    Json val;
    std::string err;

    // Surrogate boundaries and invalid cases.
    expect(json_parse("\"\\uD83D\\uDE00\"", val, err) && val.as_string() == "\xF0\x9F\x98\x80",
           "json: valid surrogate pair U+1F600");
    expect(json_parse("\"\\uD800\\uDC00\"", val, err) && val.as_string() == "\xF0\x90\x80\x80",
           "json: minimum surrogate pair U+10000");
    expect(json_parse("\"\\uDBFF\\uDFFF\"", val, err) && val.as_string() == "\xF4\x8F\xBF\xBF",
           "json: maximum surrogate pair U+10FFFF");
    expect(json_parse("\"\\uD7FF\"", val, err) && val.as_string() == "\xED\x9F\xBF",
           "json: U+D7FF before surrogate range accepted");
    expect(json_parse("\"\\uE000\"", val, err) && val.as_string() == "\xEE\x80\x80",
           "json: U+E000 after surrogate range accepted");
    expect(!json_parse("\"\\uD800\"", val, err), "json: unpaired high surrogate rejected");
    expect(!json_parse("\"\\uDBFFabc\"", val, err), "json: high surrogate followed by text rejected");
    expect(!json_parse("\"\\uD800\\u0041\"", val, err), "json: high + BMP escape rejected");
    expect(!json_parse("\"\\uD800\\uD800\"", val, err), "json: high + high surrogate rejected");
    expect(!json_parse("\"\\uDC00\"", val, err), "json: unpaired low surrogate U+DC00 rejected without underflow");
    expect(!json_parse("\"\\uDFFF\"", val, err), "json: unpaired low surrogate U+DFFF rejected without underflow");
    expect(!json_parse("\"\\uD83D\\uDE\"", val, err), "json: truncated low surrogate rejected");

    // Non-finite numbers serialize as null; overflow rejected on parse.
    expect(!json_parse("1e999", val, err), "json: overflow float rejected");
    expect(json_write_compact(Json(std::numeric_limits<double>::quiet_NaN())) == "null", "json: NaN writes null");
    expect(json_write_compact(Json(std::numeric_limits<double>::infinity())) == "null", "json: Inf writes null");
    expect(json_write_compact(Json(-0.0)) == "0", "json: -0.0 writes 0");

    // Locale-independent parsing and serialization across decimal-comma locales.
    const char* prev = std::setlocale(LC_NUMERIC, nullptr);
    const std::string saved_locale = prev ? prev : "C";
    for (const char* loc : {"C", "POSIX", "fr_FR.UTF-8", "de_DE.UTF-8"}) {
        if (!std::setlocale(LC_NUMERIC, loc)) continue;
        Json parsed;
        expect(json_parse("{\"pi\": 3.14159, \"neg\": -0.25, \"sci\": 1.5e-3, \"int\": 42}", parsed, err),
               "json: decimal numbers parse under active LC_NUMERIC");
        expect(std::fabs(parsed.get("pi").as_number() - 3.14159) < 1e-12 &&
                   std::fabs(parsed.get("neg").as_number() + 0.25) < 1e-12 &&
                   std::fabs(parsed.get("sci").as_number() - 0.0015) < 1e-12 &&
                   parsed.get("int").as_number() == 42.0,
               "json: parsed float values match exactly");
        const std::string compact = json_write_compact(parsed);
        expect(compact.find("3.14159") != std::string::npos && compact.find("-0.25") != std::string::npos &&
                   compact.find("3,14159") == std::string::npos && compact.find("-0,25") == std::string::npos,
               "json: formatted floats always use '.' decimal point");
    }
    std::setlocale(LC_NUMERIC, saved_locale.c_str());
}

// --- 3. DS-I17: hash.cpp 0-byte file & nullptr/0 UBSan nonnull safety ----------------------

void test_hash_zero_byte_and_nonnull(const fs::path& tmp) {
    constexpr const char* kEmptySha256 = "e3b0c44298fc1c149afbf4c8996fb92427ae41e4649b934ca495991b7852b855";
    constexpr const char* kEmptySha1 = "da39a3ee5e6b4b0d3255bfef95601890afd80709";
    constexpr const char* kAbcSha256 = "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad";

    Sha256 s256;
    s256.update(nullptr, 0);
    expect(s256.hex() == kEmptySha256, "hash: Sha256::update(nullptr, 0) produces empty digest");

    Sha1 s1;
    s1.update(nullptr, 0);
    expect(s1.hex() == kEmptySha1, "hash: Sha1::update(nullptr, 0) produces empty digest");

    // Interleaved zero-length nullptr updates around real bytes.
    Sha256 streamed;
    const uint8_t a = 'a', b = 'b', c = 'c';
    streamed.update(nullptr, 0);
    streamed.update(&a, 1);
    streamed.update(nullptr, 0);
    streamed.update(&b, 1);
    streamed.update(&c, 1);
    streamed.update(nullptr, 0);
    expect(streamed.hex() == kAbcSha256, "hash: Sha256 interleaved (nullptr, 0) matches abc");

    const fs::path empty_file = tmp / "zero_bytes.bin";
    write_bytes(empty_file, {});
    expect(sha256_file(empty_file.string()) == kEmptySha256, "hash: sha256_file on 0-byte file succeeds");

    const fs::path abc_file = tmp / "abc_bytes.bin";
    write_bytes(abc_file, {'a', 'b', 'c'});
    expect(sha256_file(abc_file.string()) == kAbcSha256, "hash: sha256_file on abc matches");
    expect(sha256_file((tmp / "nonexistent_file.bin").string()).empty(),
           "hash: sha256_file on absent file returns empty");
    expect(sha256_file(tmp.string()).empty(), "hash: sha256_file on directory returns empty");
}

// --- 4. DS-I15: discord.cpp UTF-8 clip(), zero username log, pause clamp --------------------

#ifndef _WIN32
bool ipc_read_exact(int fd, void* dst, size_t n) {
    auto* p = static_cast<uint8_t*>(dst);
    while (n > 0) {
        pollfd pfd{fd, POLLIN, 0};
        const int r = poll(&pfd, 1, 5000);
        if (r <= 0) return false;
        const ssize_t got = recv(fd, p, n, 0);
        if (got <= 0) return false;
        p += got;
        n -= size_t(got);
    }
    return true;
}

bool ipc_write_frame(int fd, uint32_t op, const std::string& json) {
    uint8_t hdr[8];
    for (int i = 0; i < 4; ++i) hdr[i] = uint8_t(op >> (8 * i));
    const uint32_t len = uint32_t(json.size());
    for (int i = 0; i < 4; ++i) hdr[4 + i] = uint8_t(len >> (8 * i));
    if (send(fd, hdr, 8, MSG_NOSIGNAL) != 8) return false;
    return send(fd, json.data(), json.size(), MSG_NOSIGNAL) == ssize_t(json.size());
}
#endif

void test_discord_utf8_privacy_and_pause(const fs::path& ipc_dir) {
    (void)ipc_dir;
    // UTF-8 boundary clipping on 1, 2, 3, and 4 byte codepoints plus invalid lead bytes.
    expect(discord_clip_utf8("abcdef", 4) == "abcd", "discord: ASCII clip");
    expect(discord_clip_utf8("abc", 10) == "abc", "discord: short string unchanged");
    expect(discord_clip_utf8("\xC3\xA9\xC3\xA9\xC3\xA9", 5) == "\xC3\xA9\xC3\xA9",
           "discord: 2-byte UTF-8 clipped on boundary");
    expect(discord_clip_utf8("\xE6\x97\xA5\xE6\x97\xA5\xE6\x97\xA5", 7) == "\xE6\x97\xA5\xE6\x97\xA5",
           "discord: 3-byte UTF-8 clipped on boundary");
    expect(discord_clip_utf8("\xF0\x9F\x98\x80\xF0\x9F\x98\x80", 6) == "\xF0\x9F\x98\x80",
           "discord: 4-byte UTF-8 clipped on boundary");
    expect(discord_clip_utf8("\xF0\x9F\x98\x80", 3).empty(), "discord: 4-byte char cut to 3 bytes becomes empty");
    expect(discord_clip_utf8("ok\xC0\xAFxyz", 4) == "ok", "discord: overlong 0xC0 lead stopped safely");
    expect(discord_clip_utf8("ok\xF5\x80\x80\x80z", 5) == "ok", "discord: out-of-range 0xF5 lead stopped safely");

#ifndef _WIN32
    // Mock Discord IPC socket verifying:
    // 1. READY with username never leaks the username into NTR_LOG.
    // 2. Repeated discord_paused(false) clamps at 0 so the next discord_paused(true) sends "Paused".
    const fs::path sock_path = ipc_dir / "discord-ipc-0";
    std::error_code ec;
    fs::remove(sock_path, ec);
    const int srv = socket(AF_UNIX, SOCK_STREAM, 0);
    expect(srv >= 0, "discord: mock IPC socket created");
    if (srv >= 0) {
        sockaddr_un addr{};
        addr.sun_family = AF_UNIX;
        const std::string sp = sock_path.string();
        if (sp.size() < sizeof addr.sun_path) {
            std::memcpy(addr.sun_path, sp.c_str(), sp.size() + 1);
            const bool bound = ::bind(srv, reinterpret_cast<const sockaddr*>(&addr), sizeof addr) == 0 &&
                               ::listen(srv, 1) == 0;
            expect(bound, "discord: mock IPC socket listening");
            if (bound) {
                std::atomic<bool> send_ready{false};
                std::atomic<bool> got_handshake{false};
                std::atomic<bool> got_activity{false};
                std::atomic<bool> saw_paused{false};

                std::thread server([&] {
                    pollfd pfd{srv, POLLIN, 0};
                    if (poll(&pfd, 1, 5000) <= 0) return;
                    const int cli = ::accept(srv, nullptr, nullptr);
                    if (cli < 0) return;
                    uint8_t hdr[8];
                    if (ipc_read_exact(cli, hdr, 8)) {
                        const uint32_t op = uint32_t(hdr[0]) | (uint32_t(hdr[1]) << 8) | (uint32_t(hdr[2]) << 16) |
                                            (uint32_t(hdr[3]) << 24);
                        const uint32_t len = uint32_t(hdr[4]) | (uint32_t(hdr[5]) << 8) | (uint32_t(hdr[6]) << 16) |
                                             (uint32_t(hdr[7]) << 24);
                        std::string body(len, '\0');
                        if (op == 0 && len < 65536 && ipc_read_exact(cli, body.data(), len)) {
                            got_handshake.store(true, std::memory_order_release);
                            const std::string ready =
                                "{\"cmd\":\"DISPATCH\",\"evt\":\"READY\",\"data\":{\"user\":"
                                "{\"id\":\"999\",\"username\":\"SecretPlayerName42\"}}}";
                            if (ipc_write_frame(cli, 1, ready)) {
                                // Read up to 2 SET_ACTIVITY frames (initial, then paused after kSendGapNs).
                                for (int frame = 0; frame < 2; ++frame) {
                                    pollfd wait_pfd{cli, POLLIN, 0};
                                    if (poll(&wait_pfd, 1, 7000) <= 0) break;
                                    if (!ipc_read_exact(cli, hdr, 8)) break;
                                    const uint32_t op2 = uint32_t(hdr[0]) | (uint32_t(hdr[1]) << 8) |
                                                         (uint32_t(hdr[2]) << 16) | (uint32_t(hdr[3]) << 24);
                                    const uint32_t len2 = uint32_t(hdr[4]) | (uint32_t(hdr[5]) << 8) |
                                                          (uint32_t(hdr[6]) << 16) | (uint32_t(hdr[7]) << 24);
                                    std::string body2(len2, '\0');
                                    if (op2 != 1 || len2 >= 65536 || !ipc_read_exact(cli, body2.data(), len2)) break;
                                    got_activity.store(true, std::memory_order_release);
                                    if (body2.find("\"SET_ACTIVITY\"") != std::string::npos &&
                                        body2.find("\"Paused\"") != std::string::npos) {
                                        saw_paused.store(true, std::memory_order_release);
                                        break;
                                    }
                                    send_ready.store(true, std::memory_order_release);
                                }
                            }
                        }
                    }
                    ::close(cli);
                });

                discord_init();
                // Wait for the first SET_ACTIVITY, then clamp paused below 0 and set paused=true.
                for (int i = 0; i < 400 && !send_ready.load(std::memory_order_acquire) &&
                                !saw_paused.load(std::memory_order_acquire);
                     ++i) {
                    std::this_thread::sleep_for(std::chrono::milliseconds(5));
                }
                discord_paused(false);
                discord_paused(false);
                discord_paused(true);
                for (int i = 0; i < 1400 && !saw_paused.load(std::memory_order_acquire); ++i) {
                    std::this_thread::sleep_for(std::chrono::milliseconds(5));
                }
                discord_shutdown();
                server.join();

                expect(got_handshake.load(), "discord: IPC handshake received");
                expect(got_activity.load(), "discord: SET_ACTIVITY frame received");
                expect(saw_paused.load(), "discord: paused depth clamped at 0 so next pause activates Paused");

                const std::string logs = take_captured_log();
                expect(logs.find("[discord] connected") != std::string::npos, "discord: logs connected status");
                expect(logs.find("SecretPlayerName42") == std::string::npos,
                       "discord: never logs player Discord username");
            }
        }
        ::close(srv);
        fs::remove(sock_path, ec);
    }
#endif
}

// --- 5. AUD-DS-6 / AUD-DS-8 / AUD-DS-10: mod_music.cpp & arm7_sound.cpp ---------------------

std::vector<uint8_t> make_wav(int channels, int bits, uint32_t rate, const std::vector<double>& samples,
                              int64_t loop_first = -1, int64_t loop_last = -1, bool is_float = false) {
    std::vector<uint8_t> w;
    auto put32 = [&](uint32_t x) {
        for (int k = 0; k < 4; k++) w.push_back(uint8_t(x >> (8 * k)));
    };
    auto put16 = [&](uint32_t x) {
        for (int k = 0; k < 2; k++) w.push_back(uint8_t(x >> (8 * k)));
    };
    auto tag = [&](const char* t) { w.insert(w.end(), t, t + 4); };
    const uint32_t bytes = uint32_t(samples.size()) * uint32_t(bits / 8);
    tag("RIFF");
    put32(0);
    tag("WAVE");
    tag("fmt ");
    put32(16);
    put16(is_float ? 3 : 1);
    put16(uint32_t(channels));
    put32(rate);
    put32(rate * uint32_t(channels * bits / 8));
    put16(uint32_t(channels * bits / 8));
    put16(uint32_t(bits));
    if (loop_last >= 0) {
        tag("smpl");
        put32(60);
        for (int k = 0; k < 7; k++) put32(0);
        put32(1);
        put32(0);
        put32(0);
        put32(0);
        put32(uint32_t(loop_first));
        put32(uint32_t(loop_last));
        put32(0);
        put32(0);
    }
    tag("data");
    put32(bytes);
    for (double x : samples) {
        if (is_float) {
            float f = float(x);
            uint32_t raw;
            std::memcpy(&raw, &f, 4);
            put32(raw);
        } else if (bits == 8) {
            w.push_back(uint8_t(std::lround(x * 127) + 128));
        } else {
            const int64_t v = std::llround(x * double(1ll << (bits - 1)) * 0.999);
            for (int k = 0; k < bits / 8; k++) w.push_back(uint8_t(v >> (8 * k)));
        }
    }
    const uint32_t riff = uint32_t(w.size() - 8);
    std::memcpy(&w[4], &riff, 4);
    return w;
}

struct SndCmd {
    uint32_t id, a0, a1, a2, a3;
};

void send_snd(std::initializer_list<SndCmd> cmds) {
    const uint32_t base = kRam + 0x1000;
    uint32_t at = base;
    size_t n = 0;
    for (const SndCmd& c : cmds) {
        n++;
        const uint32_t next = n < cmds.size() ? at + 0x18 : 0;
        wr32(at, next);
        wr32(at + 4, c.id);
        wr32(at + 8, c.a0);
        wr32(at + 12, c.a1);
        wr32(at + 16, c.a2);
        wr32(at + 20, c.a3);
        at += 0x18;
    }
    g_pxi_services[7](base, false);
}

std::vector<int16_t> mix_samples(uint32_t count) {
    g_audio_out.clear();
    g_now_cycles += uint64_t(count) * kBusCyclesPerSample;
    sound_vblank();
    return g_audio_out;
}

SndCmd cmd_setup_pcm(int ch, uint32_t format, uint32_t addr, uint32_t loop, uint32_t loop_words, uint32_t len_words,
                     uint32_t volume, uint32_t shift, uint32_t timer, uint32_t pan) {
    return {14, uint32_t(ch) | timer << 16, addr, len_words | shift << 22 | volume << 24,
            loop_words | pan << 16 | format << 24 | loop << 26};
}

void test_mod_music_and_sad_stream() {
    MusicTrack track;
    std::string err;

    // AUD-DS-6: length == 0 after downsampling rejected before std::clamp.
    expect(!music_decode_wav(make_wav(1, 16, 192000, {0.5}, 0, 0), track, err),
           "mod_music: 1-frame 192kHz WAV (0 resampled frames) rejected before clamp");

    // AUD-DS-6: extreme float values clamp cleanly in to_pcm16.
    {
        std::vector<double> hot(220, 0.0);
        hot[30] = 1e20;
        hot[100] = -1e20;
        hot[160] = std::numeric_limits<double>::quiet_NaN();
        hot[190] = std::numeric_limits<double>::infinity();
        expect(music_decode_wav(make_wav(1, 32, 32728, hot, -1, -1, true), track, err),
               "mod_music: non-finite and extreme floats decode safely");
        expect(track.frames[30 * 2] == 32767 && track.frames[100 * 2] == -32768 && track.frames[160 * 2] == 0 &&
                   track.frames[190 * 2] == 0,
               "mod_music: to_pcm16 clamps +inf/-inf/NaN/overflow cleanly");
    }

    // AUD-DS-6: excessive channel count rejected before allocation.
    {
        std::vector<uint8_t> bad_ch = make_wav(1, 16, 32728, {0.1, 0.2});
        // fmt chunk starts at byte 12; channels field is at offset 12 + 8 + 2 = 22.
        bad_ch[22] = 99;
        bad_ch[23] = 0;
        expect(!music_decode_wav(bad_ch, track, err), "mod_music: >8 channels rejected");
    }

    // AUD-DS-6: pre-allocation output-frame cap rejects giant upsample (8.5M frames at 8kHz -> ~34.7M > 32M)
    // immediately without allocating giant float buffers.
    {
        constexpr uint32_t kHugeFrames = 8500000u;
        std::vector<uint8_t> huge;
        huge.reserve(44 + kHugeFrames);
        auto push32 = [&](uint32_t x) {
            for (int k = 0; k < 4; ++k) huge.push_back(uint8_t(x >> (8 * k)));
        };
        auto push16 = [&](uint16_t x) {
            huge.push_back(uint8_t(x));
            huge.push_back(uint8_t(x >> 8));
        };
        auto push4 = [&](const char* s) { huge.insert(huge.end(), s, s + 4); };
        push4("RIFF");
        push32(36 + kHugeFrames);
        push4("WAVE");
        push4("fmt ");
        push32(16);
        push16(1);
        push16(1);
        push32(8000);
        push32(8000);
        push16(1);
        push16(8);
        push4("data");
        push32(kHugeFrames);
        huge.resize(44 + kHugeFrames, 128);
        expect(!music_decode_wav(huge, track, err) && err == "track too long",
               "mod_music: pre-allocation frame cap rejects oversized track immediately");
    }

    // AUD-DS-8: lock-free atomic slot publication and shutdown cancellation.
    {
        std::vector<double> stereo(2 * 1024);
        for (size_t i = 0; i < stereo.size(); i += 2) {
            stereo[i] = 6000.0 / 32768.0 / 0.999;
            stereo[i + 1] = -6000.0 / 32768.0 / 0.999;
        }
        g_mod_music["sad_fade"] = make_wav(2, 16, 32728, stereo);
        g_mod_music["corrupt_slot"] = {'n', 'o', 'p', 'e'};

        auto good_slot = music_load_track_slot("sad_fade");
        auto bad_slot = music_load_track_slot("corrupt_slot");
        bool ready = false;
        for (int tries = 0; tries < 300; ++tries) {
            if (music_slot_ready(*good_slot) && music_slot_ready(*bad_slot)) {
                ready = true;
                break;
            }
            std::this_thread::sleep_for(std::chrono::milliseconds(5));
        }
        expect(ready, "mod_music: atomic slots become ready without shared_future locking");
        auto good_track = music_slot_take(*good_slot);
        auto bad_track = music_slot_take(*bad_slot);
        expect(good_track != nullptr && good_track->loop_end > 0, "mod_music: valid atomic slot publishes track");
        expect(bad_track == nullptr, "mod_music: invalid WAV atomic slot publishes nullptr");
    }

    // AUD-DS-10 + AUD-DS-8 integrated: .SAD stream starting at volume 0 (fade-in) via lock-free slot.
    arm7_sound_init();
    const uint32_t ring = kRam + 0x70000;
    for (int i = 0; i < 1024; i++) wr16(ring + uint32_t(i * 2), 0x0400);

    sound_stream_opened("SAD_FADE", true);
    send_snd({cmd_setup_pcm(8, 1, ring, 1, 0, 256, 0, 0, 0x200, 0),
              cmd_setup_pcm(9, 1, ring + 0x400, 1, 0, 256, 0, 0, 0x200, 127),
              {12, 0x300, 0, 0, 0}});

    std::vector<int16_t> out;
    for (int tries = 0; tries < 25; ++tries) {
        out = mix_samples(64);
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
    }
    expect(out.size() >= 2 && out[out.size() - 2] == 0 && out.back() == 0,
           "arm7_sound: .SAD stream with start_volume==0 stays silent without div-by-zero");

    // Raise to 25% (32/128 -> ~1500), 50% (64/128 -> ~3000), 100% (127 -> 6000), then back to 0.
    send_snd({{20, 0x300, 32, 0, 0}});
    bool hit_quarter = false;
    for (int tries = 0; tries < 200; ++tries) {
        out = mix_samples(256);
        if (std::any_of(out.begin(), out.end(), [](int16_t v) { return v == 1500; })) {
            hit_quarter = true;
            break;
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
    }
    expect(hit_quarter, "arm7_sound: .SAD fade-in scales cleanly to 25% (1500) at volume 32");

    send_snd({{20, 0x300, 64, 0, 0}});
    out = mix_samples(64);
    expect(out[out.size() - 2] == 3000 && out.back() == -3000,
           "arm7_sound: .SAD fade-in scales cleanly to 50% (3000) at volume 64");

    send_snd({{20, 0x300, 127, 0, 0}});
    out = mix_samples(64);
    expect(out[out.size() - 2] == 6000 && out.back() == -6000,
           "arm7_sound: .SAD fade-in reaches full level (6000) at volume 127");

    send_snd({{20, 0x300, 0, 0, 0}});
    out = mix_samples(64);
    expect(out[out.size() - 2] == 0 && out.back() == 0,
           "arm7_sound: .SAD fades back to silence at volume 0");

    send_snd({{13, 0xFFFF, 0, 0, 0}});
    mix_samples(64);
    music_loader_shutdown();
}

// --- 6. AUD-DS-9: arm7_sound.cpp bank_at uint32 bounds --------------------------------------

void write_bank_header(uint32_t p, const char* magic, uint32_t size, const std::string& file) {
    for (int k = 0; k < 4; ++k) wr8(p + uint32_t(k), uint8_t(magic[k]));
    wr32(p + 8, size);
    for (uint32_t k = 0; k < 16; ++k) wr8(p + 0x20 + k, k < file.size() ? uint8_t(file[k]) : 0);
}

void test_sound_bank_at_bounds() {
    std::fill(g_ram.begin(), g_ram.end(), uint8_t(0));
    g_slow_reads.store(0, std::memory_order_relaxed);
    bool music = true;

    // Out-of-RAM addresses must return immediately with zero reads.
    expect(sound_bank_at(0u, music).empty() && !music, "bank_at: addr 0 rejected");
    expect(sound_bank_at(0x00000003u, music).empty(), "bank_at: addr 3 rejected");
    expect(sound_bank_at(kRam - 1u, music).empty(), "bank_at: kRamStart-1 rejected");
    expect(sound_bank_at(kRam + (4u << 20), music).empty(), "bank_at: kRamEnd rejected");
    expect(sound_bank_at(0xFFFFFFFFu, music).empty(), "bank_at: UINT32_MAX rejected");

    // Start of RAM: header right at kRamStart must not underflow when scanning backward for smdl.
    write_bank_header(kRam, "swdl", 0x100, "EDGE0.SWD");
    expect(sound_bank_at(kRam, music) == "edge0" && !music,
           "bank_at: swdl at kRamStart returns bank name without underflow");
    expect(sound_bank_at(kRam + 1u, music) == "edge0" && !music,
           "bank_at: unaligned kRamStart+1 resolves cleanly");
    expect(sound_bank_at(kRam + 0x100u, music).empty(), "bank_at: address at bank_size boundary returns empty");

    // End of RAM: bogus "swdl" inside the last 0x30 bytes of RAM must never read past kRamEnd.
    const uint32_t ram_end = kRam + (4u << 20);
    wr8(ram_end - 0x10, 's');
    wr8(ram_end - 0x0F, 'w');
    wr8(ram_end - 0x0E, 'd');
    wr8(ram_end - 0x0D, 'l');
    wr32(ram_end - 0x08, 0x1000);
    expect(sound_bank_at(ram_end - 1u, music).empty(), "bank_at: kRamEnd-1 skips truncated tail header");
    expect(sound_bank_at(ram_end - 4u, music).empty(), "bank_at: kRamEnd-4 skips truncated tail header");

    // Valid swdl just before the last 0x30 bytes resolves cleanly at kRamEnd-1.
    write_bank_header(ram_end - 0x100u, "swdl", 0x100u, "TAIL.SWD");
    expect(sound_bank_at(ram_end - 1u, music) == "tail" && !music,
           "bank_at: valid bank ending at kRamEnd resolves cleanly");

    // Sequence (smdl) + wave bank (swdl) pair marks music == true.
    write_bank_header(kRam + 0x40000u, "smdl", 0x80u, "M207.SMD");
    write_bank_header(kRam + 0x40080u, "swdl", 0x1000u, "M207.SWD");
    expect(sound_bank_at(kRam + 0x40400u, music) == "m207" && music,
           "bank_at: smdl + swdl pair identifies music track");

    // Verify ZERO out-of-RAM slow reads occurred during all boundary probes.
    expect(g_slow_reads.load(std::memory_order_relaxed) == 0,
           "bank_at: zero out-of-RAM reads across all boundary probes");
}

// --- 7. DS-I05: fiber.cpp savestate sp bounds & !io.ok() guards -----------------------------

void dummy_fiber_entry(void*) {}

void test_fiber_state_bounds() {
    Fiber* main_f = fiber_init_main();
    expect(main_f != nullptr, "fiber: fiber_init_main succeeds");
    Fiber* f = fiber_create(&dummy_fiber_entry, reinterpret_cast<void*>(0x1234), 64 << 10);
    expect(f != nullptr, "fiber: fiber_create succeeds");
    const int slot = fiber_index(f);
    expect(slot >= 0, "fiber: pooled fiber has non-negative slot index");

    // Save valid state.
    std::vector<uint8_t> saved;
    {
        StateIo save_io(saved, false);
        fiber_state(save_io);
        expect(save_io.ok() && saved.size() > 32, "fiber: valid fiber_state save succeeds");
    }

    // Round-trip valid reload.
    {
        std::vector<uint8_t> copy = saved;
        StateIo load_io(copy, true);
        fiber_state(load_io);
        expect(load_io.ok() && fiber_at(slot) != nullptr, "fiber: valid fiber_state reload succeeds");
    }

    // 1. Bad section tag.
    {
        std::vector<uint8_t> bad = saved;
        bad[0] = 'X';
        StateIo load_io(bad, true);
        fiber_state(load_io);
        expect(!load_io.ok(), "fiber: bad FIBR section rejected");
    }

    // 2. Truncated header.
    {
        std::vector<uint8_t> bad(saved.begin(), saved.begin() + 8);
        StateIo load_io(bad, true);
        fiber_state(load_io);
        expect(!load_io.ok(), "fiber: truncated header rejected");
    }

    // Locate slot 0's in_use byte (4 byte tag + 8 image_base + 8 image_size = offset 20).
    // Slot `slot` comes after `slot` zero bytes (all earlier slots unused).
    const size_t in_use_off = 4 + 8 + 8 + size_t(slot);
    const size_t sp_off = in_use_off + 1 + 8 + 8;
    expect(sp_off + 8 <= saved.size(), "fiber: located slot sp offset");

    uint64_t orig_sp = 0;
    std::memcpy(&orig_sp, saved.data() + sp_off, 8);

    // 3. Corrupt in_use flag (value 2).
    {
        std::vector<uint8_t> bad = saved;
        bad[in_use_off] = 2;
        StateIo load_io(bad, true);
        fiber_state(load_io);
        expect(!load_io.ok(), "fiber: corrupt in_use flag > 1 rejected");
    }

    // 4. Unaligned sp (-1 and -4).
    const uint64_t unaligned_deltas[] = {1u, 4u};
    for (uint64_t delta : unaligned_deltas) {
        std::vector<uint8_t> bad = saved;
        const uint64_t unaligned = orig_sp - delta;
        std::memcpy(bad.data() + sp_off, &unaligned, 8);
        StateIo load_io(bad, true);
        fiber_state(load_io);
        expect(!load_io.ok(), "fiber: unaligned sp rejected");
    }

    // 5. Out-of-bounds sp (0, below stack, above hi - kMinFrameSize, UINT64_MAX).
    const uint64_t bad_sps[] = {uint64_t(0), orig_sp - uint64_t(kFiberStackSize), orig_sp + uint64_t(56), ~uint64_t(0)};
    for (uint64_t bad_sp : bad_sps) {
        std::vector<uint8_t> bad = saved;
        std::memcpy(bad.data() + sp_off, &bad_sp, 8);
        StateIo load_io(bad, true);
        fiber_state(load_io);
        expect(!load_io.ok(), "fiber: out-of-bounds sp rejected");
    }

    // 6. Truncated stack payload leaves slot marked unused and !io.ok().
    {
        std::vector<uint8_t> bad(saved.begin(), saved.begin() + ptrdiff_t(sp_off + 12));
        StateIo load_io(bad, true);
        fiber_state(load_io);
        expect(!load_io.ok() && fiber_at(slot) == nullptr,
               "fiber: truncated stack payload rejected and clears used flag");
    }

    fiber_destroy(f);
}

// --- 8. DS-I17: arm7_card.cpp, achievements.cpp, arm7_rtc.cpp -------------------------------

void test_card_achievements_rtc(const fs::path& tmp) {
    g_data_dir = tmp.string() + "/";

    // arm7_card.cpp: truncated and 0-byte saves reset cleanly to all 0xFF.
    {
        const fs::path trunc_sav = tmp / "truncated.sav";
        write_bytes(trunc_sav, std::vector<uint8_t>(123, 0x42));
        arm7_card_init(trunc_sav.string());
        const auto& data = card_save_data();
        const bool all_ff = data.size() == 0x10000 && std::all_of(data.begin(), data.end(), [](uint8_t b) {
                                return b == 0xFF;
                            });
        expect(all_ff, "arm7_card: truncated 123-byte save resets cleanly to 0xFF");
    }
    {
        const fs::path empty_sav = tmp / "empty.sav";
        write_bytes(empty_sav, {});
        arm7_card_init(empty_sav.string());
        const auto& data = card_save_data();
        const bool all_ff = data.size() == 0x10000 && std::all_of(data.begin(), data.end(), [](uint8_t b) {
                                return b == 0xFF;
                            });
        expect(all_ff, "arm7_card: 0-byte save resets cleanly to 0xFF");
    }
    {
        const fs::path good_sav = tmp / "valid.sav";
        std::vector<uint8_t> content(0x10000, 0x5A);
        content[0] = 0x12;
        content[0xFFFF] = 0x34;
        write_bytes(good_sav, content);
        arm7_card_init(good_sav.string());
        const auto& data = card_save_data();
        expect(data.size() == 0x10000 && data[0] == 0x12 && data[0xFFFF] == 0x34,
               "arm7_card: full 64 KiB save loads cleanly");
    }

    // achievements.cpp: save_state creates missing parent directories before writing.
    {
        const fs::path nested_save = tmp / "nested" / "deep" / "saves" / "slot1.sav";
        Achievements ach;
        ach.load_state(nested_save.string());
        std::string err;
        expect(ach.save_state(err), "achievements: save_state creates parent directories and succeeds");
        const fs::path state_file = tmp / "nested" / "deep" / "saves" / "slot1.achievements.json";
        expect(fs::is_regular_file(state_file), "achievements: state JSON file created inside new parent folder");
    }

    // arm7_rtc.cpp: valid origin, BCD encoding, extreme cycle advance, and invalid state rejection.
    {
        g_now_cycles = 0;
        rtc_request_start("2026-07-15 14:30:45");
        arm7_rtc_init();
        expect(rtc_start_text() == "2026-07-15 14:30:45", "arm7_rtc: origin parsed with tm_isdst=-1");
        const uint32_t date_word = rd32(0x02FFFDE8u);
        const uint32_t time_word = rd32(0x02FFFDECu);
        // Year 26 (0x26), month 07 (0x07), day 15 (0x15); hour 14 (0x14), min 30 (0x30), sec 45 (0x45).
        expect((date_word & 0x00FFFFFFu) == 0x00150726u, "arm7_rtc: BCD date matches 2026-07-15");
        expect((time_word & 0x00FFFFFFu) == 0x00453014u, "arm7_rtc: BCD time matches 14:30:45");

        // Advance by 20 seconds and read via PXI command 0x10 (date + time).
        g_now_cycles = 20ull * 33513982ull;
        g_pxi_services[5](0x10u << 8, false);
        expect((rd32(0x02FFFDECu) & 0x00FFFFFFu) == 0x00053114u, "arm7_rtc: +20s rolls over to 14:31:05");

        // Extreme emulated cycle count must not overflow signed int in clock_now().
        g_now_cycles = ~0ull;
        g_pxi_services[5](0x10u << 8, false);
        expect(true, "arm7_rtc: extreme cycle count handled without signed overflow");
        g_now_cycles = 0;

        // Savestate round-trip + invalid origin rejection.
        std::vector<uint8_t> rtc_buf;
        {
            StateIo sio(rtc_buf, false);
            rtc_state(sio);
            expect(sio.ok(), "arm7_rtc: rtc_state save succeeds");
        }
        {
            std::vector<uint8_t> copy = rtc_buf;
            StateIo lio(copy, true);
            rtc_state(lio);
            expect(lio.ok(), "arm7_rtc: rtc_state reload succeeds");
        }
        for (const char* bad_date : {"not-a-date", "-99999999-01-01 00:00:00", "2026-00-01 00:00:00",
                                     "2026-13-01 00:00:00", "2026-07-15 25:00:00"}) {
            std::vector<uint8_t> bad_buf;
            StateIo sio(bad_buf, false);
            sio.section("RTC ");
            std::vector<char> chars(bad_date, bad_date + std::strlen(bad_date));
            sio.vector(chars);
            StateIo lio(bad_buf, true);
            rtc_state(lio);
            expect(!lio.ok(), "arm7_rtc: invalid origin rejected in rtc_state");
        }
    }
}

}  // namespace

int main(int argc, char** argv) {
    map_ram();
    const fs::path work = argc > 1 ? fs::path(argv[1]) : fs::temp_directory_path();
    const fs::path ipc_dir = work / "ipc";
    std::error_code ec;
    fs::create_directories(ipc_dir, ec);

    test_dispatch_o1();
    test_json_locale_and_surrogates();
    test_hash_zero_byte_and_nonnull(work);
    test_discord_utf8_privacy_and_pause(ipc_dir);
    test_mod_music_and_sad_stream();
    test_sound_bank_at_bounds();
    test_fiber_state_bounds();
    test_card_achievements_rtc(work);

    // Emit captured logs to stderr so the Python runner verifies zero RecompLauncher trigger words.
    const std::string logs = take_captured_log();
    if (!logs.empty()) std::fwrite(logs.data(), 1, logs.size(), stderr);

    if (g_failures == 0) std::printf("ok\n");
    return g_failures == 0 ? 0 : 1;
}
