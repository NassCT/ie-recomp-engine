// Recomp Achievements client (RecompLauncher channel protocol, SDK version 1).
//
// Sends achievement events, save-load / casual markers, leaderboard results and rich presence
// to RecompLauncher over its local session channel (named pipe on Windows, Unix domain socket
// on Linux/macOS, loopback TCP with key on Android). Started outside RecompLauncher (no
// RL_SESSION and no RL_ACH_TEST), every call is a cheap no-op, so it is safe to ship in every
// build while keeping IE Recomp's own offline achievements and popups intact.
//
// Written directly from the documented Recomp Achievements channel protocol (source: "events"),
// with no external dependencies.
#pragma once

#include <atomic>
#include <cstdint>
#include <deque>
#include <fstream>
#include <mutex>
#include <set>
#include <string>
#include <vector>

#include <ntr/json.h>

namespace ntr {

class RecompAchievements {
public:
    static constexpr int kSdkVersion = 1;
    static constexpr size_t kQueueMax = 2048;
    static constexpr uint64_t kRetryMs = 2000;
    static constexpr size_t kMaxLine = 262144;
    static constexpr size_t kMaxPresenceBytes = 255;

    RecompAchievements() = default;
    ~RecompAchievements();
    RecompAchievements(const RecompAchievements&) = delete;
    RecompAchievements& operator=(const RecompAchievements&) = delete;

    // Optional, before init(): catalog game id (e.g. "ie-recomp--ie2firestorm") and version.
    void set_info(const std::string& game_id, const std::string& version);
    // Optional, before init(): explicit session address (Android intent extra or tests);
    // otherwise init() reads the RL_SESSION environment variable.
    void set_session(const std::string& session);

    // Starts the channel (or Test Mode when RL_ACH_TEST is set and no session is present).
    // Returns true when connected right away, false otherwise. Does nothing when neither a
    // session nor RL_ACH_TEST is present.
    bool init(const std::string& console = "");

    // Once per frame: pumps incoming messages (quiet, list), flushes queued outgoing lines,
    // and retries a dropped or delayed connection every kRetryMs ms.
    void frame();

    // A live achievement event (eligible for Ranked).
    void event(const std::string& name);
    // An achievement already earned before this session (e.g. from a loaded save; kept as
    // Casual, never Ranked).
    void event_earlier(const std::string& name);

    // A save was loaded (unlocks right after a load count as Casual).
    void save_loaded();
    // Marks unlocks for the rest of the session as Casual (e.g. "save_state", "debug").
    // Repeated calls with the same reason in one session are sent only once.
    void casual(const std::string& reason);

    // Optional: submits a leaderboard result (board id from the hosted list, 32-bit value).
    void leaderboard(uint32_t id, int32_t value);
    // Optional: rich presence line ("Chapter 2 · Tokyo"), sent only when it changes.
    void presence(const std::string& text);

    // Flushes queued lines without closing the channel (e.g. when entering background).
    void flush();
    // Drains queued lines for up to `drain_ms` ms, then closes the channel and resets state.
    void shutdown(uint64_t drain_ms = 250);

    bool active() const { return active_.load(std::memory_order_acquire); }
    bool connected() const { return connected_.load(std::memory_order_acquire); }
    bool quiet_toasts() const { return quiet_toasts_.load(std::memory_order_acquire); }
    bool test_mode() const { return test_mode_.load(std::memory_order_acquire); }
    uint64_t frame_count() const;

    // Formats a message object as one wire line (compact JSON followed by '\n').
    static std::string encode_message(const Json& obj);

private:
    static constexpr intptr_t kNoConn = -1;

    struct TestEntry {
        uint32_t id = 0;
        std::string title;
        std::string event;
    };

    static uint64_t now_ms();
    static std::string utf8_truncate(const std::string& text, size_t max_bytes);

    bool start_test_mode_locked();
    void test_say_locked(const std::string& line);
    void test_print_locked(const Json& obj);

    intptr_t open_conn(const std::string& addr, bool wait) const;
    void close_conn_locked();
    long write_some_locked(const char* data, size_t len) const;
    int read_some_locked(char* buf, size_t cap) const;

    std::string make_hello_line_locked() const;
    void enqueue_locked(std::string line, bool front);
    void reconnect_locked();
    void flush_locked();
    void pump_locked();
    void handle_line_locked(const std::string& line);
    void send_obj_locked(const Json& obj);

    mutable std::mutex mutex_;
    bool ready_ = false;
    intptr_t conn_ = kNoConn;
    std::string session_;
    std::string addr_;
    std::string game_;
    std::string version_;
    std::string console_;
    std::string inbuf_;
    std::string last_presence_;
    std::deque<std::string> queue_;
    size_t qoff_ = 0;
    uint64_t retry_at_ = 0;
    uint64_t frame_ = 0;
    std::set<std::string> casual_reasons_;

    bool test_has_list_ = false;
    std::vector<TestEntry> test_entries_;
    std::ofstream test_log_;

    std::atomic<bool> active_{false};
    std::atomic<bool> connected_{false};
    std::atomic<bool> quiet_toasts_{false};
    std::atomic<bool> test_mode_{false};
};

}  // namespace ntr
