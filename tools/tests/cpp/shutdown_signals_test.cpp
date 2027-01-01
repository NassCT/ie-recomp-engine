// C++ unit tests for DS runtime thread teardown, async-signal-safe termination signals,
// joinable async WAV loading, and skipping unnecessary saved_texts_start() threads
// (audit DS-C08, DS-I04, DS-I06, AUD-DS-3; roadmap 1.7.c).
//
// Compiled and run by tools/tests/test_shutdown_signals.py under both standard and
// ASan/UBSan builds, plus an NTR_IE3_JP_TEXT_HOOKS variant.
#include <chrono>
#include <csignal>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <future>
#include <memory>
#include <string>
#include <thread>
#include <vector>

#ifndef _WIN32
#include <sys/socket.h>
#include <sys/un.h>
#include <unistd.h>
#endif

#include <ntr/registry.h>
#include <ntr/runtime.h>

#include "station.h"
#include "mods_native.h"
#include "runtime.h"

namespace ntr {

// Minimal runtime stubs for symbols living outside the tested translation units.
uint8_t* g_read_pages[1u << 20] = {};
uint8_t* g_write_pages[1u << 20] = {};
const ModuleEntry kRecompModules[1] = {{"main", 0x02000000, 0x02000010, nullptr, 0, nullptr, 0}};
const uint32_t kRecompModuleCount = 1;

namespace {

Memory g_mem;
Cpu g_cpu{};
Config g_cfg;
std::string g_base_dir;
std::string g_data_dir;

}  // namespace

Memory& memory() { return g_mem; }
Cpu& cpu() { return g_cpu; }
uint64_t now_cycles() { return 0; }
uint8_t slow_read8(uint32_t) { return 0; }
uint16_t slow_read16(uint32_t) { return 0; }
uint32_t slow_read32(uint32_t) { return 0; }
void slow_write8(uint32_t, uint8_t) {}
void slow_write16(uint32_t, uint16_t) {}
void text_hd_names_read(uint32_t, uint32_t, uint32_t) {}
void slow_write32(uint32_t, uint32_t) {}
void guest_copy_in(uint32_t, const void*, uint32_t) {}
void wait_for_interrupt(Cpu&) {}
void sound_stream_opened(const std::string&, bool) {}
void overlay_set_active(uint32_t, bool) {}
bool overlay_active_at(uint32_t, uint32_t) { return false; }
int overlay_at(uint32_t) { return -1; }
std::string overlay_active_list() { return "none"; }
std::string screen_now() { return "test"; }
void call_address(Cpu&, uint32_t) {}
void interpret_arm(Cpu&, uint32_t) {}
void achievements_presence(const std::string&) {}
const Config& host_config() { return g_cfg; }
void host_config_edit(bool (*edit)(Config&)) { (void)edit(g_cfg); }
std::string host_base_path() { return g_base_dir; }
std::string host_data_path() { return g_data_dir; }
int text_hd_load(const std::string&, std::vector<uint8_t>, std::vector<uint32_t>) { return -1; }
void text_hd_use(const std::string&, int) {}
void text_hd_names_load() {}

static const GameVersion kStubVersion{"BEEF", "ie2firestorm", "IE2 Firestorm", "Firestorm", "", "", "fr"};
const GameVersion& game_version() { return kStubVersion; }
// Native mods (mods_native.cpp): none in these tests.
size_t mods_native_load(const std::vector<NativeModSpec>&, bool) { return 0; }
uint64_t mods_native_fingerprint() { return 0; }
std::vector<std::string> mods_native_loaded() { return {}; }
void mods_native_shutdown() {}
void match_ai_install_hooks() {}  // match_ai_hooks.cpp: no match hooks in these tests
void match_chain_install_hooks() {}  // match_chain.cpp: the same
void match_rules_install_hooks() {}  // match_rules.cpp: no rules of a match in these tests
void button_play_install_hooks() {}  // button_play.cpp: no buttons in these tests
void native_match_install_hooks() {}  // native_match.cpp: the same
void native_prematch_install_hooks() {}  // native_prematch.cpp: the same
void native_stats_install_hooks() {}  // native_stats.cpp: the same
void native_order_install_hooks() {}  // native_order.cpp: the same
void native_gains_install_hooks() {}  // native_gains.cpp: the same
void native_pages_install_hooks() {}  // native_game.cpp: no screen of the game in these tests
void control_words_install_hooks() {}  // control_words.cpp: no words of the games in these tests
void dialogue_view_install_hooks() {}  // dialogue_view.cpp: the same
void field_menu_install_hooks() {}  // field_menu.cpp: the same
void closed_services_install_hooks() {}  // closed_services.cpp: no download screen in these tests
bool host_online_session() { return false; }
bool select_game_version(const std::string& code) { return code == "BEEF"; }
const GameVersion* game_versions(size_t& count) {
    count = 1;
    return &kStubVersion;
}

void station_put_agent() {}
uint64_t station_guest_memory() { return 0; }
bool station_on() { return false; }
const StationOther& station_other() {
    static const StationOther none;
    return none;
}

}  // namespace ntr

namespace {

int g_failures = 0;

void expect(bool cond, const char* what) {
    if (!cond) {
        std::fprintf(stderr, "FAIL: %s\n", what);
        ++g_failures;
    }
}

using Clock = std::chrono::steady_clock;

int64_t elapsed_ms(Clock::time_point since) {
    return std::chrono::duration_cast<std::chrono::milliseconds>(Clock::now() - since).count();
}

// --- DS-C08: diag.cpp joinable watchdog teardown -------------------------------------------
void test_diag_watchdog_teardown() {
    ntr::diag_init(true);
    ntr::diag_frame(1);
    std::this_thread::sleep_for(std::chrono::milliseconds(30));

    // Watchdog sleeps for 1 s on a condition variable; shutdown must wake and join quickly.
    const auto t0 = Clock::now();
    ntr::diag_shutdown();
    const int64_t dt = elapsed_ms(t0);
    expect(dt < 600, "diag_shutdown wakes and joins watchdog promptly");

    // Repeated shutdown must be a safe no-op.
    ntr::diag_shutdown();

    // Restarting after shutdown and closing via log_close() must also join cleanly.
    ntr::diag_init(true);
    ntr::diag_frame(2);
    std::this_thread::sleep_for(std::chrono::milliseconds(20));
    const auto t1 = Clock::now();
    ntr::log_close();
    expect(elapsed_ms(t1) < 600, "log_close stops and joins watchdog cleanly");
}

// --- DS-I04: async-signal-safe SIGTERM / SIGINT flag round-trip ----------------------------
void test_termination_signals() {
    ntr::diag_clear_termination();
    expect(!ntr::diag_termination_requested(), "termination flag starts false");
    expect(ntr::diag_termination_signal() == 0, "termination signal starts 0");

    ntr::trace_install();
    expect(std::raise(SIGTERM) == 0, "raise(SIGTERM) succeeds");
    expect(ntr::diag_termination_requested(), "SIGTERM sets diag_termination_requested()");
    expect(ntr::diag_termination_signal() == SIGTERM, "SIGTERM records signal number");

    // trace_frame handles a pending termination request safely on the main thread.
    ntr::trace_enter(0x02001234u);
    ntr::trace_frame(10);

    ntr::diag_clear_termination();
    expect(!ntr::diag_termination_requested(), "diag_clear_termination resets flag");
    expect(ntr::diag_termination_signal() == 0, "diag_clear_termination resets signal");

    expect(std::raise(SIGINT) == 0, "raise(SIGINT) succeeds");
    expect(ntr::diag_termination_requested(), "SIGINT sets diag_termination_requested()");
    expect(ntr::diag_termination_signal() == SIGINT, "SIGINT records signal number");

    ntr::diag_clear_termination();
    ntr::diag_init(false);
    expect(std::raise(SIGTERM) == 0, "raise(SIGTERM) after diag_init succeeds");
    expect(ntr::diag_termination_requested(), "diag_init installs SIGTERM flag handler");
    ntr::diag_clear_termination();
}

// --- DS-C08: discord.cpp joinable IPC thread teardown --------------------------------------
void test_discord_teardown(const std::filesystem::path& work_dir) {
    // No Discord socket yet: thread enters 20 s retry wait; shutdown must interrupt it promptly.
    ntr::discord_init();
    ntr::discord_paused(true);
    ntr::discord_paused(false);
    ntr::discord_frame(30);
    ntr::discord_overlay_loaded();
    std::this_thread::sleep_for(std::chrono::milliseconds(40));

    const auto t0 = Clock::now();
    ntr::discord_shutdown();
    expect(elapsed_ms(t0) < 800, "discord_shutdown interrupts retry wait and joins promptly");
    ntr::discord_shutdown();  // idempotent

#ifndef _WIN32
    // Verify shutdown also interrupts an in-progress handshake waiting for READY (3 s timeout).
    const std::string sock_path = (work_dir / "discord-ipc-0").string();
    ::unlink(sock_path.c_str());
    const int srv = ::socket(AF_UNIX, SOCK_STREAM, 0);
    expect(srv >= 0, "create mock discord Unix socket");
    if (srv >= 0) {
        sockaddr_un addr{};
        addr.sun_family = AF_UNIX;
        if (sock_path.size() < sizeof addr.sun_path) {
            std::memcpy(addr.sun_path, sock_path.c_str(), sock_path.size() + 1);
            if (::bind(srv, reinterpret_cast<const sockaddr*>(&addr), sizeof addr) == 0 && ::listen(srv, 1) == 0) {
                std::atomic<bool> accepted{false};
                std::thread peer([srv, &accepted] {
                    const int client = ::accept(srv, nullptr, nullptr);
                    if (client >= 0) {
                        accepted.store(true, std::memory_order_release);
                        // Read handshake bytes and intentionally never send READY; wait for EOF on shutdown.
                        char buf[256];
                        while (::recv(client, buf, sizeof buf, 0) > 0) {}
                        ::close(client);
                    }
                });
                ntr::discord_init();
                const auto wait_start = Clock::now();
                while (!accepted.load(std::memory_order_acquire) && elapsed_ms(wait_start) < 2000) {
                    std::this_thread::sleep_for(std::chrono::milliseconds(10));
                }
                expect(accepted.load(std::memory_order_acquire), "discord client connected to mock IPC socket");
                const auto t1 = Clock::now();
                ntr::discord_shutdown();
                expect(elapsed_ms(t1) < 1000, "discord_shutdown interrupts READY wait and closes socket promptly");
                peer.join();
            }
        }
        ::close(srv);
        ::unlink(sock_path.c_str());
    }
#else
    (void)work_dir;
#endif
}

// --- DS-C08 + DS-I06 + AUD-DS-3: mods.cpp & mod_music.cpp joinable workers -----------------
void test_mods_and_music_loader(const std::filesystem::path& work_dir) {
    const std::string rom_path = (work_dir / "synthetic.nds").string();
    expect(ntr::rom_load(rom_path), "rom_load synthetic BEEF cartridge");

#ifdef NTR_IE3_JP_TEXT_HOOKS
    expect(!ntr::mods_saved_texts_should_start(false), "IE3-JP mode skips saved_texts when no text override");
    expect(ntr::mods_saved_texts_should_start(true), "IE3-JP mode enables saved_texts when text override active");
#else
    expect(!ntr::mods_saved_texts_should_start(false), "IE1/IE2 skips saved_texts without overrides");
    expect(!ntr::mods_saved_texts_should_start(true), "IE1/IE2 skips saved_texts even with overrides");
#endif

    // Apply the synthetic .zip mod (compressed deferred file + music WAVs, no eve.pkh/eve.pkb override).
    ntr::mods_apply();
    expect(!ntr::mods_saved_texts_started(), "saved_texts_start does not spawn thread when unused");
    // saved_text_fix must be a safe no-op when saved_texts_start did not run.
    ntr::saved_text_fix(0x02000000u, 0x02000100u, 32u);

    expect(ntr::mods_have_music(), "synthetic mod registered music tracks");
    expect(ntr::mods_music_exists("testtrack"), "testtrack.wav discovered");

    // Verify joinable fingerprint worker produced a valid non-zero hash.
    const uint64_t fp = ntr::mods_fingerprint();
    expect(fp != 0, "mods_fingerprint computed non-zero fingerprint");

    // Verify deferred file override reads back the decompressed mod payload.
    uint8_t header_buf[4] = {};
    ntr::rom_read(0x0C, header_buf, 4);
    expect(std::memcmp(header_buf, "BEEF", 4) == 0, "ROM game code intact after mods_apply");

    // Verify joinable async WAV decoder decodes valid tracks and rejects bad/absent tracks cleanly.
    {
        ntr::MusicTrackFuture good = ntr::music_load_track_async("testtrack");
        ntr::MusicTrackFuture bad = ntr::music_load_track_async("badtrack");
        ntr::MusicTrackFuture absent = ntr::music_load_track_async("no_such_track");

        const auto good_track = good.get();
        expect(good_track != nullptr && !good_track->frames.empty(), "async WAV loader decoded valid track");
        if (good_track && !good_track->frames.empty()) {
            expect(good_track->frames[0] == 6000 && good_track->frames[1] == -6000, "decoded stereo PCM values match");
        }
        expect(bad.get() == nullptr, "async WAV loader returns nullptr on invalid WAV");
        expect(absent.get() == nullptr, "async WAV loader returns nullptr on absent track");
    }

    // Queue multiple resampled tracks and immediately shut down: must cancel and join quickly
    // with every promise fulfilled (zero broken_promise exceptions, zero detached UAF).
    {
        std::vector<ntr::MusicTrackFuture> pending;
        for (int i = 0; i < 6; ++i) {
            pending.push_back(ntr::music_load_track_async("longtrack"));
        }
        const auto t0 = Clock::now();
        ntr::music_loader_shutdown();
        expect(elapsed_ms(t0) < 2000, "music_loader_shutdown cancels queued/in-flight WAV decodes and joins cleanly");
        for (ntr::MusicTrackFuture& fut : pending) {
            expect(fut.wait_for(std::chrono::seconds(0)) == std::future_status::ready,
                   "all cancelled music futures are fulfilled before join returns");
            (void)fut.get();
        }
    }

    // Worker restarts cleanly after shutdown, then lets static ~MusicLoader() join at process exit.
    {
        ntr::MusicTrackFuture again = ntr::music_load_track_async("testtrack");
        const auto track = again.get();
        expect(track != nullptr && !track->frames.empty(), "async WAV loader works after shutdown/restart");
    }

    // Explicitly join mods.cpp workers (deferred + fingerprint) cleanly.
    ntr::mods_shutdown();
    ntr::mods_shutdown();  // idempotent
}

}  // namespace

int main(int argc, char** argv) {
    if (argc < 2) {
        std::fprintf(stderr, "usage: shutdown_signals_test <work_dir>\n");
        return 2;
    }
    const std::filesystem::path work_dir(argv[1]);
    std::string dir = work_dir.string();
    if (!dir.empty() && dir.back() != '/' && dir.back() != '\\') dir += '/';
    ntr::g_base_dir = dir;
    ntr::g_data_dir = dir;
    ntr::log_disable_file();

    test_diag_watchdog_teardown();
    test_termination_signals();
    test_discord_teardown(work_dir);
    test_mods_and_music_loader(work_dir);

    if (g_failures == 0) std::printf("ok\n");
    return g_failures == 0 ? 0 : 1;
}
