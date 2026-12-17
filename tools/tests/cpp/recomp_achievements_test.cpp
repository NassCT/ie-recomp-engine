// Standalone test binary for runtime/src/recomp_achievements.cpp and json_write_compact
// (compiled and driven by tools/tests/test_recomp_achievements.py).
//
// Modes:
//   --unit                        JSON compact writer, idle no-op, and RL_ACH_TEST Test Mode
//   --channel [--session=ADDR]    Talks to a fake RecompLauncher over RL_SESSION or --session
//   --reconnect                   Exercises disconnect/reconnect and non-blocking slow-reader queue
//   --bad-tcp                     Exercises invalid tcp: specs cleanly
#include <ntr/json.h>
#include <ntr/recomp_achievements.h>

#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>
#include <thread>

namespace {

int g_failures = 0;

void expect(bool ok, const char* what) {
    if (!ok) {
        std::printf("FAIL: %s\n", what);
        ++g_failures;
    }
}

void set_env(const char* name, const char* value) {
#ifdef _WIN32
    (void)_putenv_s(name, value ? value : "");
#else
    if (value) setenv(name, value, 1);
    else unsetenv(name);
#endif
}

std::string read_text(const std::string& path) {
    std::ifstream in(path, std::ios::binary);
    return std::string(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
}

double monotonic_seconds() {
    using namespace std::chrono;
    return duration_cast<duration<double>>(steady_clock::now().time_since_epoch()).count();
}

void sleep_ms(int ms) { std::this_thread::sleep_for(std::chrono::milliseconds(ms)); }

int run_unit(const std::string& list_path, const std::string& tmp_dir) {
    using namespace ntr;

    // 1. Compact JSON serializer round-trip and single-line guarantee.
    {
        Json obj = Json::object();
        obj.set("t", "event");
        obj.set("name", "chapter_02");
        obj.set("earlier", true);
        obj.set("frame", 42);
        Json nested = Json::array();
        nested.push("a\"b\\c\nd");
        nested.push(Json());
        nested.push(false);
        obj.set("extra", std::move(nested));

        const std::string compact = json_write_compact(obj);
        expect(compact.find('\n') == std::string::npos, "json_write_compact has no newlines");
        expect(compact.find('\r') == std::string::npos, "json_write_compact has no carriage returns");
        expect(compact == R"({"t":"event","name":"chapter_02","earlier":true,"frame":42,"extra":["a\"b\\c\nd",null,false]})",
               "json_write_compact exact output");

        Json parsed;
        std::string err;
        expect(json_parse(compact, parsed, err), "compact JSON parses back");
        expect(parsed.get("name").as_string() == "chapter_02", "parsed string matches");
        expect(parsed.get("earlier").as_bool(), "parsed bool matches");
        expect(parsed.get("frame").as_number() == 42, "parsed number matches");

        const std::string line = RecompAchievements::encode_message(obj);
        expect(!line.empty() && line.back() == '\n', "encode_message ends with newline");
        expect(line.find('\n') == line.size() - 1, "encode_message has exactly one newline");
    }

    // 2. Idle mode: no RL_SESSION and no RL_ACH_TEST -> complete no-op.
    {
        set_env("RL_SESSION", nullptr);
        set_env("RL_ACH_TEST", nullptr);
        set_env("RL_ACH_TEST_LOG", nullptr);
        RecompAchievements ra;
        ra.set_info("ie-recomp--ie2firestorm", "0.1.33");
        expect(!ra.init("nds"), "idle init returns false");
        expect(!ra.active(), "idle active is false");
        expect(!ra.connected(), "idle connected is false");
        expect(!ra.test_mode(), "idle test_mode is false");
        expect(!ra.quiet_toasts(), "idle quiet_toasts is false");
        ra.frame();
        ra.save_loaded();
        ra.event("first_save");
        ra.event_earlier("chapter_02");
        ra.casual("save_state");
        ra.leaderboard(1, 99);
        ra.presence("Title screen");
        ra.flush();
        expect(ra.frame_count() == 1, "frame count advances in idle mode");
        ra.shutdown();
        expect(ra.frame_count() == 0, "shutdown resets frame count");
    }

    // 3. Test Mode with real generated list JSON.
    {
        const std::string log_path = tmp_dir + "/testmode.log";
        set_env("RL_SESSION", nullptr);
        set_env("RL_ACH_TEST", list_path.c_str());
        set_env("RL_ACH_TEST_LOG", log_path.c_str());

        RecompAchievements ra;
        ra.set_info("ie-recomp--ie2firestorm", "0.1.33");
        expect(!ra.init("nds"), "test mode init returns false (no launcher)");
        expect(ra.active(), "test mode active is true");
        expect(ra.test_mode(), "test mode flag is true");
        expect(!ra.connected(), "test mode connected is false");

        ra.save_loaded();
        ra.event_earlier("first_save");
        ra.event("chapter_02");
        ra.event("story_finished");
        ra.event("nonexistent_event");
        ra.casual("save_state");
        ra.casual("save_state");  // deduplicated
        ra.casual("debug");
        ra.leaderboard(1, 1234);
        ra.presence("Chapter 2 · Tokyo");
        ra.presence("Chapter 2 · Tokyo");  // deduplicated
        // Long UTF-8 string (>255 bytes with 2-byte 'é' spanning boundary): must stay valid UTF-8.
        std::string long_utf8(254, 'a');
        long_utf8 += "\xC3\xA9";  // 'é' starts at byte 254, would be split at 255
        ra.presence(long_utf8);
        ra.shutdown();

        const std::string log = read_text(log_path);
        expect(log.find("Test Mode: no launcher") != std::string::npos, "test mode banner written");
        expect(log.find("List: 23 achievements, memory rules running: 0, leaderboards: 0") != std::string::npos,
               "list summary written");
        expect(log.find("Save loaded: unlocks in the next few seconds count as Casual") != std::string::npos,
               "save_loaded logged");
        expect(log.find("Unlocked #1 \"Kickoff\" from event \"first_save\" (already had it: kept, never Ranked)") !=
                   std::string::npos,
               "earlier event logged with title");
        expect(log.find("Unlocked #2 \"Chapter 2\" from event \"chapter_02\"\n") != std::string::npos,
               "live event logged without earlier suffix");
        expect(log.find("Unlocked #11 \"Firestorm\" from event \"story_finished\"\n") != std::string::npos,
               "win achievement logged");
        expect(log.find("PROBLEM: event \"nonexistent_event\" isn't on your list") != std::string::npos,
               "unknown event flagged as PROBLEM");
        const size_t first_casual = log.find("From now on unlocks count as Casual (save_state)");
        expect(first_casual != std::string::npos, "casual save_state logged");
        expect(log.find("From now on unlocks count as Casual (save_state)", first_casual + 1) == std::string::npos,
               "duplicate casual reason deduplicated");
        expect(log.find("From now on unlocks count as Casual (debug)") != std::string::npos, "casual debug logged");
        expect(log.find("Leaderboard #1: 1234") != std::string::npos, "leaderboard logged");
        const size_t first_presence = log.find("Now playing: Chapter 2 · Tokyo");
        expect(first_presence != std::string::npos, "presence logged");
        expect(log.find("Now playing: Chapter 2 · Tokyo", first_presence + 1) == std::string::npos,
               "duplicate presence deduplicated");
        expect(log.find("Now playing: " + std::string(254, 'a') + "\n") != std::string::npos,
               "long UTF-8 presence truncated cleanly at char boundary");
        expect(log.find("Test Mode: game closed") != std::string::npos, "shutdown logged");
    }

    // 4. Test Mode with RL_ACH_TEST=1 (no list file) and bad path.
    {
        const std::string log_path = tmp_dir + "/testmode_nolist.log";
        set_env("RL_SESSION", nullptr);
        set_env("RL_ACH_TEST", "1");
        set_env("RL_ACH_TEST_LOG", log_path.c_str());
        RecompAchievements ra;
        ra.init("nds");
        ra.event("first_save");
        ra.shutdown();
        const std::string log = read_text(log_path);
        expect(log.find("Event \"first_save\"") != std::string::npos, "raw event logged when RL_ACH_TEST=1");
        expect(log.find("PROBLEM:") == std::string::npos, "no PROBLEM when RL_ACH_TEST=1");
    }
    {
        const std::string log_path = tmp_dir + "/testmode_bad.log";
        const std::string bad_path = tmp_dir + "/does-not-exist.json";
        set_env("RL_SESSION", nullptr);
        set_env("RL_ACH_TEST", bad_path.c_str());
        set_env("RL_ACH_TEST_LOG", log_path.c_str());
        RecompAchievements ra;
        ra.init("nds");
        ra.shutdown();
        const std::string log = read_text(log_path);
        expect(log.find("PROBLEM: could not read the list") != std::string::npos, "unreadable list flagged");
    }

    set_env("RL_ACH_TEST", nullptr);
    set_env("RL_ACH_TEST_LOG", nullptr);
    if (g_failures == 0) std::printf("unit ok\n");
    return g_failures == 0 ? 0 : 1;
}

int run_channel(const std::string& explicit_session) {
    ntr::RecompAchievements ra;
    ra.set_info("ie-recomp--ie2firestorm", "0.1.33");
    if (!explicit_session.empty()) ra.set_session(explicit_session);
    if (!ra.init("nds")) {
        std::printf("not connected\n");
        return 1;
    }
    for (int i = 0; i < 150 && !ra.quiet_toasts(); ++i) {
        ra.frame();
        sleep_ms(2);
    }
    ra.save_loaded();
    ra.event_earlier("first_save");
    ra.event("chapter_02");
    ra.casual("save_state");
    ra.casual("save_state");
    ra.casual("debug");
    ra.leaderboard(1, 420);
    ra.presence("Chapter 2 · Tokyo");
    ra.presence("Chapter 2 · Tokyo");
    ra.presence("In a match · Raimon 2 - 1 Royal");
    for (int i = 0; i < 50; ++i) {
        ra.frame();
        sleep_ms(2);
    }
    std::printf("connected=%d quiet=%d\n", ra.connected() ? 1 : 0, ra.quiet_toasts() ? 1 : 0);
    ra.shutdown();
    return 0;
}

int run_reconnect() {
    ntr::RecompAchievements ra;
    ra.set_info("ie-recomp--ie2firestorm", "0.1.33");
    if (!ra.init("nds")) {
        std::printf("not connected\n");
        return 1;
    }
    auto frames = [&](int n) {
        for (int i = 0; i < n; ++i) {
            ra.frame();
            sleep_ms(2);
        }
    };
    frames(50);
    ra.event("drop_me");
    frames(60);
    std::printf("connected_after_drop=%d\n", ra.connected() ? 1 : 0);
    // Important event waits in queue; live-only presence is dropped while disconnected.
    ra.event("while_away");
    ra.presence("dropped_while_offline");
    for (int i = 0; i < 2000 && !ra.connected(); ++i) frames(1);
    frames(50);
    std::printf("reconnected=%d\n", ra.connected() ? 1 : 0);

    // Slow reader: push ~900 KiB of events without stalling the game loop.
    ra.event("go_slow");
    frames(15);
    const std::string pad(592, 'x');
    double slowest = 0.0;
    for (int i = 0; i < 1500; ++i) {
        char prefix[8];
        std::snprintf(prefix, sizeof prefix, "%04d_", i);
        const double t0 = monotonic_seconds();
        ra.event(std::string(prefix) + pad);
        const double dt = monotonic_seconds() - t0;
        if (dt > slowest) slowest = dt;
    }
    std::printf("slowest_ms=%.1f\n", slowest * 1000.0);
    const double wait_start = monotonic_seconds();
    while (monotonic_seconds() - wait_start < 4.0) frames(1);
    ra.event("last");
    ra.shutdown(3000);
    return 0;
}

int run_bad_tcp() {
    for (const char* bad : {"tcp:", "tcp:0:abc", "tcp:99999:abc", "tcp:abc:key", "tcp:1234:", "tcp:1234:bad\nkey"}) {
        ntr::RecompAchievements ra;
        ra.set_session(bad);
        expect(!ra.init("nds"), bad);
        expect(!ra.connected(), "bad tcp spec not connected");
        ra.shutdown();
    }
    if (g_failures == 0) std::printf("bad_tcp ok\n");
    return g_failures == 0 ? 0 : 1;
}

}  // namespace

int main(int argc, char** argv) {
    if (argc < 2) {
        std::fprintf(stderr, "usage: %s --unit <list.json> <tmp_dir> | --channel [--session=ADDR] | --reconnect | --bad-tcp\n",
                     argv[0]);
        return 2;
    }
    const std::string mode = argv[1];
    if (mode == "--unit" && argc == 4) return run_unit(argv[2], argv[3]);
    if (mode == "--channel") {
        std::string session;
        for (int i = 2; i < argc; ++i) {
            if (std::strncmp(argv[i], "--session=", 10) == 0) session = argv[i] + 10;
        }
        return run_channel(session);
    }
    if (mode == "--reconnect") return run_reconnect();
    if (mode == "--bad-tcp") return run_bad_tcp();
    std::fprintf(stderr, "unknown mode: %s\n", mode.c_str());
    return 2;
}
