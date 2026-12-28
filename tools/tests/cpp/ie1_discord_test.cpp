// Unit and IPC integration tests for IE1 Discord Rich Presence & match score across all 5 IE1
// headers (game_ie1.h, game_ie1en.h, game_ie1it.h, game_ie1es.h, game_ie1jp.h).
// Compiled against runtime/src/discord.cpp and runtime/src/json.cpp by tools/tests/test_ie1_discord.py.
//
// Usage:
//   ie1_discord_test                -> runs offline unit checks (overlay, place, match, charset)
//   ie1_discord_test --ipc <dir>    -> also runs live mock Discord IPC socket handshake & SET_ACTIVITY
#include <atomic>
#include <cctype>
#include <chrono>
#include <cstdarg>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <mutex>
#include <string>
#include <thread>
#include <unordered_map>
#include <vector>

#include <ntr/common.h>
#include <ntr/guest.h>
#include <ntr/savedata.h>

#include "game.h"
#include "known_dumps.h"
#include "runtime.h"

namespace {

constexpr uint32_t kMainRamBase = 0x02000000u;

std::vector<uint8_t> g_main_ram(ntr::kMainRamSize, 0);
std::unordered_map<uint32_t, int> g_overlays;
std::mutex g_presence_mu;
std::vector<std::string> g_ach_presence;
std::mutex g_log_mu;
std::vector<std::string> g_logs;
std::atomic<bool> g_use_fr{false};
int g_failures = 0;

void expect(bool ok, const char* what) {
    if (!ok) {
        std::fprintf(stderr, "FAIL: %s\n", what);
        ++g_failures;
    }
}

void expect_eq(const std::string& got, const std::string& want, const char* what) {
    if (got != want) {
        std::fprintf(stderr, "FAIL: %s: got='%s' want='%s'\n", what, got.c_str(), want.c_str());
        ++g_failures;
    }
}

void write_bytes(uint32_t addr, const void* data, size_t n) {
    if (addr < kMainRamBase || addr - kMainRamBase + n > g_main_ram.size()) return;
    std::memcpy(g_main_ram.data() + (addr - kMainRamBase), data, n);
}

void write_u8(uint32_t addr, uint8_t v) { write_bytes(addr, &v, 1); }

void write_cstr(uint32_t addr, const char* s, size_t field_size) {
    std::vector<uint8_t> buf(field_size, 0);
    const size_t len = std::min(std::strlen(s), field_size > 0 ? field_size - 1 : 0);
    std::memcpy(buf.data(), s, len);
    write_bytes(addr, buf.data(), buf.size());
}

void clear_ram() {
    std::fill(g_main_ram.begin(), g_main_ram.end(), 0);
    g_overlays.clear();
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

std::string to_lower_ascii(const std::string& s) {
    std::string out;
    out.reserve(s.size());
    for (char c : s) out.push_back(static_cast<char>(std::tolower(static_cast<unsigned char>(c))));
    return out;
}

}  // namespace

// --- Minimal runtime stubs needed by runtime/src/discord.cpp ---
namespace ntr {

uint8_t* g_read_pages[1u << 20] = {};
uint8_t* g_write_pages[1u << 20] = {};

uint8_t slow_read8(uint32_t addr) {
    if (addr >= kMainRamBase && addr - kMainRamBase < g_main_ram.size()) {
        return g_main_ram[addr - kMainRamBase];
    }
    return 0;
}
uint16_t slow_read16(uint32_t) { return 0; }
uint32_t slow_read32(uint32_t) { return 0; }
void slow_write8(uint32_t, uint8_t) {}
void slow_write16(uint32_t, uint16_t) {}
void slow_write32(uint32_t, uint32_t) {}

int overlay_at(uint32_t addr) {
    const auto it = g_overlays.find(addr);
    return it == g_overlays.end() ? -1 : it->second;
}

const char* L(const char* en) {
    if (g_use_fr.load(std::memory_order_acquire)) {
        if (std::strcmp(en, "Story finished") == 0) return "Histoire terminée";
        if (std::strcmp(en, "In a match") == 0) return "En match";
        if (std::strcmp(en, "Title screen") == 0) return "Écran titre";
    }
    return en;
}

const GameVersion& game_version() {
    static const GameVersion kTestVersion = {
        "YEEF", "ie1", "Inazuma Eleven", "", "", "", "en",
    };
    return kTestVersion;
}

std::string discord_clip_utf8(std::string text, size_t max_bytes);

void achievements_presence(const std::string& text) {
    std::lock_guard lock(g_presence_mu);
    g_ach_presence.push_back(text);
}

void log_printf(const char* fmt, ...) {
    char buf[512];
    va_list args;
    va_start(args, fmt);
    std::vsnprintf(buf, sizeof buf, fmt, args);
    va_end(args);
    std::lock_guard lock(g_log_mu);
    g_logs.emplace_back(buf);
}

}  // namespace ntr

static void run_unit_tests() {
    clear_ram();

    // Compile-time structural invariants common to all 5 IE1 builds.
    static_assert(NTR_PRESENCE_AREA >= 0x020F0000u && NTR_PRESENCE_AREA < 0x02110000u);
    static_assert(NTR_MATCH_GOALS >= 0x020E0000u && NTR_MATCH_GOALS < 0x02110000u);
    static_assert(NTR_MATCH_GOALS_REAL >= 0x020C0000u && NTR_MATCH_GOALS_REAL < 0x020D0000u);
    static_assert(NTR_MATCH_TEAMS >= 0x020D0000u && NTR_MATCH_TEAMS < 0x02100000u);
    static_assert(NTR_MATCH_TEAM_SIZE == 0x40u);
    static_assert(NTR_MATCH_TEAM_NAME == 32);

#ifdef NTR_PLACE_MAP
    // EU IE1 builds (ie1, ie1en, ie1it, ie1es): place names + 63-entry EU high charset.
    static_assert(NTR_PRESENCE_MOVIE_OVERLAY == 88);
    {
        static const char* const kHigh[] = {NTR_CHARSET_HIGH};
        static_assert(sizeof(kHigh) / sizeof(kHigh[0]) == 63, "EU high charset must cover 0xA1..0xDF");
    }

    // 1. Overworld ASCII place name.
    g_overlays[NTR_PRESENCE_AREA] = 0;
    write_cstr(NTR_PLACE_MAP, "mr01b04", 16);
    write_cstr(NTR_PLACE_LABEL, "mr01b04_mn", 20);
    write_cstr(NTR_PLACE_NAME, "Foyer sportif", 40);
    expect_eq(ntr::discord_place(), "Foyer sportif", "EU ASCII place name");

    // 2. Stale banner guard: label belongs to previous map during fade-in -> must suppress.
    write_cstr(NTR_PLACE_MAP, "mr01i11", 16);
    expect_eq(ntr::discord_place(), "", "stale banner suppressed on map transition");

    // 3. Matching label updates cleanly.
    write_cstr(NTR_PLACE_LABEL, "mr01i11_mn", 20);
    write_cstr(NTR_PLACE_NAME, "Local du club", 40);
    expect_eq(ntr::discord_place(), "Local du club", "matching banner after transition");

    // 4. Accented French, Spanish, and Italian single-byte names (0xA1..0xDF -> UTF-8).
    // 0xB9 = 'è', 0xB8 = 'ç', 0xB3 = 'â', 0xD1 = 'Á', 0xB1 = 'à', 0xBA = 'é'
    write_cstr(NTR_PLACE_MAP, "mr02b03", 16);
    write_cstr(NTR_PLACE_LABEL, "mr02b03_mn", 20);
    write_cstr(NTR_PLACE_NAME, "Terrain de la rivi\xB9re", 40);
    expect_eq(ntr::discord_place(), "Terrain de la rivière", "French grave accent è");

    write_cstr(NTR_PLACE_NAME, "Quartier commer\xB8""ant", 40);
    expect_eq(ntr::discord_place(), "Quartier commerçant", "French cedilla ç");

    write_cstr(NTR_PLACE_NAME, "B\xB3timent principal", 40);
    expect_eq(ntr::discord_place(), "Bâtiment principal", "French circumflex â");

    write_cstr(NTR_PLACE_NAME, "\xD1rea de la caseta", 40);
    expect_eq(ntr::discord_place(), "Área de la caseta", "Spanish acute Á");

    write_cstr(NTR_PLACE_NAME, "Citt\xB1", 40);
    expect_eq(ntr::discord_place(), "Città", "Italian grave à");

    // 5. Invalid / Shift-JIS bytes in place name are rejected cleanly (no mojibake).
    write_cstr(NTR_PLACE_NAME, "\x83\x89\x83\x43\x83\x82\x83\x93", 40);
    expect_eq(ntr::discord_place(), "", "Shift-JIS bytes rejected in EU place");

    // Clear place so discord_place() falls through to match_now() during overlay 1.
    write_cstr(NTR_PLACE_MAP, "", 16);
    write_cstr(NTR_PLACE_LABEL, "", 20);
    write_cstr(NTR_PLACE_NAME, "", 40);
#else
    // JP IE1 (ie1jp, pure Shift-JIS): NTR_CHARSET_HIGH must stay undefined and place stays empty.
#ifdef NTR_CHARSET_HIGH
#error "ie1jp must not define NTR_CHARSET_HIGH (pure Shift-JIS)"
#endif
    g_overlays[NTR_PRESENCE_AREA] = 0;
    expect_eq(ntr::discord_place(), "", "JP overworld omits Shift-JIS place");
#endif

    // 6. Match overlay (overlay 1): team names + live score.
    g_overlays[NTR_PRESENCE_AREA] = 1;
    write_u8(NTR_MATCH_GOALS, 0);
    write_u8(NTR_MATCH_GOALS + 1, 0);
    write_cstr(NTR_MATCH_TEAMS, "Raimon", NTR_MATCH_TEAM_SIZE);
    write_cstr(NTR_MATCH_TEAMS + NTR_MATCH_TEAM_SIZE, "Club de rugby", NTR_MATCH_TEAM_SIZE);
    expect_eq(ntr::discord_place(), "Raimon 0 - 0 Club de rugby", "match 0 - 0 with ASCII teams");

    // Live score update (2 - 1).
    write_u8(NTR_MATCH_GOALS, 2);
    write_u8(NTR_MATCH_GOALS + 1, 1);
    expect_eq(ntr::discord_place(), "Raimon 2 - 1 Club de rugby", "match live score update 2 - 1");

#ifdef NTR_CHARSET_HIGH
    // Accented team name on EU builds (0xBA = 'é').
    write_cstr(NTR_MATCH_TEAMS + NTR_MATCH_TEAM_SIZE, "Acad\xBAmie Alius", NTR_MATCH_TEAM_SIZE);
    expect_eq(ntr::discord_place(), "Raimon 2 - 1 Académie Alius", "EU accented match team name");
#endif

    // Shift-JIS team names (standard in ie1jp) -> safe numeric score fallback without mojibake.
    write_cstr(NTR_MATCH_TEAMS, "\x83\x89\x83\x43\x83\x82\x83\x93", NTR_MATCH_TEAM_SIZE);
    write_cstr(NTR_MATCH_TEAMS + NTR_MATCH_TEAM_SIZE, "\x92\xE9\x8D\x91", NTR_MATCH_TEAM_SIZE);
    expect_eq(ntr::discord_place(), "2 - 1", "Shift-JIS team names fall back to numeric score");

    // Unknown rival "???" -> safe numeric score fallback.
    write_cstr(NTR_MATCH_TEAMS, "Raimon", NTR_MATCH_TEAM_SIZE);
    write_cstr(NTR_MATCH_TEAMS + NTR_MATCH_TEAM_SIZE, "???", NTR_MATCH_TEAM_SIZE);
    expect_eq(ntr::discord_place(), "2 - 1", "unknown rival ??? falls back to numeric score");

    // Out-of-range score guard (>99) -> empty.
    write_u8(NTR_MATCH_GOALS, 100);
    expect_eq(ntr::discord_place(), "", "out-of-range goals rejected");

    // Outside match (overlay 0), match score is never returned.
    write_u8(NTR_MATCH_GOALS, 3);
    write_u8(NTR_MATCH_GOALS + 1, 0);
    g_overlays[NTR_PRESENCE_AREA] = 0;
    expect_eq(ntr::discord_place(), "", "no match score outside overlay 1");

    // UTF-8 clipping preserves multibyte sequences cleanly.
    const std::string accented = "Terrain de la rivière";
    const std::string clipped = ntr::discord_clip_utf8(accented, 19);
    expect_eq(clipped, "Terrain de la rivi", "UTF-8 clip never splits multibyte character");
}

static void run_ipc_test(const char* ipc_dir) {
    clear_ram();
    {
        std::lock_guard lock(g_presence_mu);
        g_ach_presence.clear();
    }
    set_env_var("XDG_RUNTIME_DIR", ipc_dir);
    set_env_var("NTR_DISCORD_APP_ID", nullptr);

    ntr::discord_init();

    // Wait briefly for the background worker to connect & complete READY handshake, then send
    // post-game save + match state -> verify SET_ACTIVITY reaches the mock Discord socket!
    ntr::SaveSummary save{};
    save.valid = true;
    save.empty = false;
    save.unknown = false;
    save.chapter = 11;
    save.finished = true;
    save.level = 50;
    save.members = 16;

    // 1. Title screen (overlay 3)
    g_overlays[NTR_PRESENCE_AREA] = 3;
    ntr::discord_save_changed(save);
    ntr::discord_overlay_loaded();
    ntr::discord_frame(30);
    std::this_thread::sleep_for(std::chrono::milliseconds(400));

    // 2. Story mode with post-game save & accented place (on EU)
    g_overlays[NTR_PRESENCE_AREA] = 0;
#ifdef NTR_PLACE_MAP
    write_cstr(NTR_PLACE_MAP, "mr02b03", 16);
    write_cstr(NTR_PLACE_LABEL, "mr02b03_mn", 20);
    write_cstr(NTR_PLACE_NAME, "Terrain de la rivi\xB9re", 40);
#endif
    ntr::discord_frame(60);

    // 3. Match overlay 1 with live score 2 - 1 (wait past kSendGapNs = 4s so IPC sends it!)
    g_overlays[NTR_PRESENCE_AREA] = 1;
    write_u8(NTR_MATCH_GOALS, 2);
    write_u8(NTR_MATCH_GOALS + 1, 1);
#ifdef NTR_CHARSET_HIGH
    write_cstr(NTR_MATCH_TEAMS, "Raimon", NTR_MATCH_TEAM_SIZE);
    write_cstr(NTR_MATCH_TEAMS + NTR_MATCH_TEAM_SIZE, "Royal Academy", NTR_MATCH_TEAM_SIZE);
#else
    write_cstr(NTR_MATCH_TEAMS, "\x83\x89\x83\x43\x83\x82\x83\x93", NTR_MATCH_TEAM_SIZE);
    write_cstr(NTR_MATCH_TEAMS + NTR_MATCH_TEAM_SIZE, "\x92\xE9\x8D\x91", NTR_MATCH_TEAM_SIZE);
#endif
    ntr::discord_frame(90);

    // Wait >4.1s so the throttled SET_ACTIVITY for the live match flushes over the Unix socket.
    std::this_thread::sleep_for(std::chrono::milliseconds(4300));

    // Switch language to French and trigger discord_refresh() -> next SET_ACTIVITY must be translated.
    g_use_fr.store(true, std::memory_order_release);
    ntr::discord_refresh();
    std::this_thread::sleep_for(std::chrono::milliseconds(4300));
    g_use_fr.store(false, std::memory_order_release);

    // Verify RecompAchievements presence summaries captured all transitions.
    {
        std::lock_guard lock(g_presence_mu);
        bool saw_title = false;
        bool saw_story = false;
        bool saw_match = false;
        for (const std::string& p : g_ach_presence) {
            if (p == "Title screen") saw_title = true;
#ifdef NTR_PLACE_MAP
            if (p == "Story finished · Terrain de la rivière") saw_story = true;
            if (p == "In a match · Raimon 2 - 1 Royal Academy") saw_match = true;
#else
            if (p == "Story finished") saw_story = true;
            if (p == "In a match · 2 - 1") saw_match = true;
#endif
        }
        expect(saw_title, "achievements_presence saw Title screen");
        expect(saw_story, "achievements_presence saw Story finished (+ place on EU)");
        expect(saw_match, "achievements_presence saw In a match with live 2 - 1 score");
    }

    // Pause / unpause nesting should stay balanced and clean.
    ntr::discord_paused(true);
    ntr::discord_paused(false);

    ntr::discord_shutdown();

    // Check log hygiene: no RecompLauncher Troubleshoot trigger words in normal logs.
    {
        std::lock_guard lock(g_log_mu);
        for (const std::string& line : g_logs) {
            const std::string low = to_lower_ascii(line);
            expect(low.find("missing") == std::string::npos, "log free of 'missing'");
            expect(low.find("not found") == std::string::npos, "log free of 'not found'");
            expect(low.find("error") == std::string::npos, "log free of 'error'");
            expect(low.find("failed") == std::string::npos, "log free of 'failed'");
        }
    }
}

static void run_refused_test(const char* ipc_dir) {
    clear_ram();
    g_use_fr.store(false, std::memory_order_release);
    set_env_var("XDG_RUNTIME_DIR", ipc_dir);
    set_env_var("NTR_DISCORD_APP_ID", nullptr);

    ntr::discord_init();
    g_overlays[NTR_PRESENCE_AREA] = 3;
    ntr::discord_overlay_loaded();
    // Compiled with short backoff (100ms, 200ms, 400ms cap) by test_ie1_discord.py.
    std::this_thread::sleep_for(std::chrono::milliseconds(1500));
    ntr::discord_shutdown();

    bool saw_retrying = false;
    {
        std::lock_guard lock(g_log_mu);
        for (const std::string& line : g_logs) {
            if (line.find("handshake refused, retrying in") != std::string::npos) saw_retrying = true;
            const std::string low = to_lower_ascii(line);
            expect(low.find("missing") == std::string::npos, "refused log free of 'missing'");
            expect(low.find("not found") == std::string::npos, "refused log free of 'not found'");
            expect(low.find("error") == std::string::npos, "refused log free of 'error'");
            expect(low.find("failed") == std::string::npos, "refused log free of 'failed'");
        }
    }
    expect(saw_retrying, "handshake refusal logs retrying message");
}

int main(int argc, char** argv) {
    run_unit_tests();
    if (argc >= 3 && std::strcmp(argv[1], "--ipc") == 0) {
        run_ipc_test(argv[2]);
    } else if (argc >= 3 && std::strcmp(argv[1], "--refused") == 0) {
        run_refused_test(argv[2]);
    }
    if (g_failures > 0) {
        std::fprintf(stderr, "ie1_discord_test: %d failure(s)\n", g_failures);
        return 1;
    }
    std::printf("ie1_discord_test ok\n");
    return 0;
}
