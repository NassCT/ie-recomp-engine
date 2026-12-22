// Recomp Achievements client (ntr/recomp_achievements.h).
//
// Talks to RecompLauncher over its local line-framed JSON channel (RL_SESSION):
//   Windows:     named pipe (\\.\pipe\...)
//   Linux/macOS: Unix domain socket path
//   Android:     "tcp:<port>:<key>" on 127.0.0.1 (key sent as the first line)
//
// Every write is non-blocking so the game loop never stalls on a slow or closed launcher.
// Important messages (hello, event, save_loaded, casual, lboard) stay queued in order until
// the launcher reads them or reconnects; live-only messages (presence, list_ok) are dropped
// while disconnected.
#include <ntr/recomp_achievements.h>

#include <atomic>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <iterator>
#include <thread>

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#else
#include <arpa/inet.h>
#include <cerrno>
#include <mutex>
#include <fcntl.h>
#include <netinet/in.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <unistd.h>
#ifndef MSG_NOSIGNAL
#define MSG_NOSIGNAL 0
#endif
#endif

namespace ntr {

namespace {

std::filesystem::path utf8_path(const std::string& utf8) {
    return std::filesystem::path(std::u8string(utf8.begin(), utf8.end()));
}

bool read_file_text(const std::string& path, std::string& out) {
    std::ifstream file(utf8_path(path), std::ios::binary);
    if (!file) return false;
    file.seekg(0, std::ios::end);
    const std::streamoff size = file.tellg();
    if (size < 0 || size > 4 * 1024 * 1024) return false;
    file.seekg(0, std::ios::beg);
    out.assign(std::istreambuf_iterator<char>(file), std::istreambuf_iterator<char>());
    return file.good() || file.eof();
}

// Messages worth keeping queued until the launcher reads them.
bool is_kept_message(const std::string& type) {
    return type != "progress" && type != "presence" && type != "mem" && type != "lboard_start" &&
           type != "lboard_cancel" && type != "list_ok";
}

#ifdef _WIN32
HANDLE to_handle(intptr_t conn) { return reinterpret_cast<HANDLE>(conn); }
intptr_t from_handle(HANDLE h) { return h == INVALID_HANDLE_VALUE ? -1 : reinterpret_cast<intptr_t>(h); }
#else
void disable_sigpipe(int fd) {
#ifdef SO_NOSIGPIPE
    const int one = 1;
    setsockopt(fd, SOL_SOCKET, SO_NOSIGPIPE, &one, sizeof one);
#else
    (void)fd;
#endif
}

// Loopback TCP channel ("<port>:<key>"), used on Android and TCP test harnesses.
int open_tcp(const std::string& spec) {
    const size_t colon = spec.find(':');
    if (colon == std::string::npos || colon == 0) return -1;
    const std::string port_str = spec.substr(0, colon);
    for (char c : port_str) {
        if (c < '0' || c > '9') return -1;
    }
    const long port = std::strtol(port_str.c_str(), nullptr, 10);
    if (port <= 0 || port > 65535) return -1;

    const std::string key = spec.substr(colon + 1);
    if (key.empty() || key.size() > 128 || key.find('\n') != std::string::npos || key.find('\r') != std::string::npos) {
        return -1;
    }

    const int fd = ::socket(AF_INET, SOCK_STREAM, 0);
    if (fd < 0) return -1;
    disable_sigpipe(fd);

    sockaddr_in sa{};
    sa.sin_family = AF_INET;
    sa.sin_port = htons(static_cast<uint16_t>(port));
    sa.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    if (::connect(fd, reinterpret_cast<const sockaddr*>(&sa), sizeof sa) != 0) {
        ::close(fd);
        return -1;
    }

    const std::string handshake = key + "\n";
    size_t off = 0;
    while (off < handshake.size()) {
        const ssize_t w = ::send(fd, handshake.data() + off, handshake.size() - off, MSG_NOSIGNAL);
        if (w > 0) {
            off += size_t(w);
            continue;
        }
        if (w < 0 && errno == EINTR) continue;
        ::close(fd);
        return -1;
    }

    const int flags = ::fcntl(fd, F_GETFL);
    if (flags >= 0) ::fcntl(fd, F_SETFL, flags | O_NONBLOCK);
    return fd;
}
#endif

}  // namespace

RecompAchievements::~RecompAchievements() { shutdown(0); }

uint64_t RecompAchievements::now_ms() {
    using namespace std::chrono;
    return uint64_t(duration_cast<milliseconds>(steady_clock::now().time_since_epoch()).count());
}

std::string RecompAchievements::utf8_truncate(const std::string& text, size_t max_bytes) {
    if (text.size() <= max_bytes) return text;
    size_t len = max_bytes;
    // Step back past any incomplete UTF-8 multi-byte sequence at the cut boundary.
    while (len > 0 && (uint8_t(text[len]) & 0xC0) == 0x80) --len;
    return text.substr(0, len);
}

std::string RecompAchievements::encode_message(const Json& obj) {
    return json_write_compact(obj) + "\n";
}

void RecompAchievements::set_info(const std::string& game_id, const std::string& version) {
    std::lock_guard lock(mutex_);
    game_ = game_id;
    version_ = version;
}

void RecompAchievements::set_session(const std::string& session) {
    std::lock_guard lock(mutex_);
    session_ = session;
}

uint64_t RecompAchievements::frame_count() const {
    std::lock_guard lock(mutex_);
    return frame_;
}

intptr_t RecompAchievements::open_conn(const std::string& addr, bool wait) const {
    if (addr.empty()) return kNoConn;
#ifdef _WIN32
    std::string path = addr.rfind("\\\\.\\pipe\\", 0) == 0 ? addr : ("\\\\.\\pipe\\" + addr);
    HANDLE h = INVALID_HANDLE_VALUE;
    const int attempts = wait ? 4 : 1;
    for (int i = 0; i < attempts; ++i) {
        h = CreateFileA(path.c_str(), GENERIC_READ | GENERIC_WRITE, 0, nullptr, OPEN_EXISTING, 0, nullptr);
        if (h != INVALID_HANDLE_VALUE || GetLastError() != ERROR_PIPE_BUSY || !wait) break;
        if (!WaitNamedPipeA(path.c_str(), 1000)) break;
    }
    if (h != INVALID_HANDLE_VALUE) {
        DWORD mode = PIPE_READMODE_BYTE | PIPE_NOWAIT;
        SetNamedPipeHandleState(h, &mode, nullptr, nullptr);
    }
    return from_handle(h);
#else
    (void)wait;
    if (addr.rfind("tcp:", 0) == 0) return open_tcp(addr.substr(4));
    sockaddr_un sa{};
    if (addr.size() >= sizeof sa.sun_path) return kNoConn;
    const int fd = ::socket(AF_UNIX, SOCK_STREAM, 0);
    if (fd < 0) return kNoConn;
    disable_sigpipe(fd);
    sa.sun_family = AF_UNIX;
    std::memcpy(sa.sun_path, addr.c_str(), addr.size() + 1);
    if (::connect(fd, reinterpret_cast<const sockaddr*>(&sa), sizeof sa) != 0) {
        ::close(fd);
        return kNoConn;
    }
    const int flags = ::fcntl(fd, F_GETFL);
    if (flags >= 0) ::fcntl(fd, F_SETFL, flags | O_NONBLOCK);
    return fd;
#endif
}

void RecompAchievements::close_conn_locked() {
    if (conn_ != kNoConn) {
#ifdef _WIN32
        CloseHandle(to_handle(conn_));
#else
        ::close(int(conn_));
#endif
        conn_ = kNoConn;
        retry_at_ = now_ms() + kRetryMs;
    }
    connected_.store(false, std::memory_order_release);
    qoff_ = 0;
    inbuf_.clear();
}

long RecompAchievements::write_some_locked(const char* data, size_t len) const {
    if (conn_ == kNoConn) return -1;
#ifdef _WIN32
    DWORD written = 0;
    if (!WriteFile(to_handle(conn_), data, DWORD(len), &written, nullptr)) {
        return GetLastError() == ERROR_PIPE_BUSY ? 0 : -1;
    }
    return long(written);
#else
    const ssize_t w = ::send(int(conn_), data, len, MSG_NOSIGNAL);
    if (w >= 0) return long(w);
    return (errno == EAGAIN || errno == EWOULDBLOCK || errno == EINTR) ? 0 : -1;
#endif
}

int RecompAchievements::read_some_locked(char* buf, size_t cap) const {
    if (conn_ == kNoConn) return -1;
#ifdef _WIN32
    DWORD avail = 0;
    if (!PeekNamedPipe(to_handle(conn_), nullptr, 0, nullptr, &avail, nullptr)) return -1;
    if (avail == 0) return 0;
    if (avail > DWORD(cap)) avail = DWORD(cap);
    DWORD got = 0;
    if (!ReadFile(to_handle(conn_), buf, avail, &got, nullptr) || got == 0) return -1;
    return int(got);
#else
    const ssize_t r = ::recv(int(conn_), buf, cap, 0);
    if (r > 0) return int(r);
    if (r == 0) return -1;
    return (errno == EAGAIN || errno == EWOULDBLOCK || errno == EINTR) ? 0 : -1;
#endif
}

std::string RecompAchievements::make_hello_line_locked() const {
    Json o = Json::object();
    o.set("t", "hello");
    o.set("sdk", kSdkVersion);
    o.set("console", console_);
    o.set("memory", false);
    if (!game_.empty()) o.set("game", game_);
    if (!version_.empty()) o.set("version", version_);
    return encode_message(o);
}

void RecompAchievements::enqueue_locked(std::string line, bool front) {
    if (front) {
        if (!queue_.empty() && queue_.front().rfind("{\"t\":\"hello\"", 0) == 0) return;
        if (queue_.size() >= kQueueMax) queue_.pop_back();
        queue_.push_front(std::move(line));
        qoff_ = 0;
        return;
    }
    if (queue_.size() >= kQueueMax) return;
    queue_.push_back(std::move(line));
}

void RecompAchievements::reconnect_locked() {
    if (addr_.empty() || conn_ != kNoConn) return;
    const uint64_t now = now_ms();
    if (now < retry_at_) return;
    retry_at_ = now + kRetryMs;
    conn_ = open_conn(addr_, false);
    if (conn_ == kNoConn) return;
    connected_.store(true, std::memory_order_release);
    qoff_ = 0;
    inbuf_.clear();
    last_presence_.clear();
    enqueue_locked(make_hello_line_locked(), true);
}

void RecompAchievements::flush_locked() {
    reconnect_locked();
    while (conn_ != kNoConn && !queue_.empty()) {
        const std::string& line = queue_.front();
        const long w = write_some_locked(line.data() + qoff_, line.size() - qoff_);
        if (w < 0) {
            close_conn_locked();
            return;
        }
        qoff_ += size_t(w);
        if (qoff_ < line.size()) return;
        queue_.pop_front();
        qoff_ = 0;
    }
}

void RecompAchievements::handle_line_locked(const std::string& line) {
    Json msg;
    std::string ignored;
    if (!json_parse(line, msg, ignored) || !msg.is_object()) return;
    const std::string& type = msg.get("t").as_string();
    if (type == "quiet") {
        quiet_toasts_.store(true, std::memory_order_release);
    } else if (type == "list") {
        Json reply = Json::object();
        reply.set("t", "list_ok");
        reply.set("rules", 0);
        reply.set("boards", 0);
        reply.set("presence", false);
        send_obj_locked(reply);
    }
}

void RecompAchievements::pump_locked() {
    if (conn_ == kNoConn) return;
    char chunk[4096];
    for (;;) {
        const int r = read_some_locked(chunk, sizeof chunk);
        if (r < 0) {
            close_conn_locked();
            return;
        }
        if (r == 0) return;
        if (inbuf_.size() + size_t(r) > kMaxLine) {
            inbuf_.clear();
            continue;
        }
        inbuf_.append(chunk, size_t(r));
        for (;;) {
            const size_t nl = inbuf_.find('\n');
            if (nl == std::string::npos) break;
            std::string line = inbuf_.substr(0, nl);
            if (!line.empty() && line.back() == '\r') line.pop_back();
            inbuf_.erase(0, nl + 1);
            if (!line.empty()) handle_line_locked(line);
        }
    }
}

void RecompAchievements::test_say_locked(const std::string& line) {
    std::fprintf(stderr, "[Recomp Achievements] %s\n", line.c_str());
    if (test_log_.is_open()) {
        test_log_ << line << '\n';
        test_log_.flush();
    }
}

void RecompAchievements::test_print_locked(const Json& obj) {
    const std::string& type = obj.get("t").as_string();
    const bool earlier = obj.get("earlier").as_bool();
    const char* had = earlier ? " (already had it: kept, never Ranked)" : "";

    if (type == "event") {
        const std::string& name = obj.get("name").as_string();
        if (test_has_list_) {
            const TestEntry* match = nullptr;
            for (const TestEntry& entry : test_entries_) {
                if (entry.event == name) {
                    match = &entry;
                    break;
                }
            }
            if (match) {
                test_say_locked("Unlocked #" + std::to_string(match->id) + " \"" + match->title + "\" from event \"" +
                                name + "\"" + had);
            } else {
                test_say_locked("PROBLEM: event \"" + name + "\" isn't on your list, so it unlocks nothing. Check the spelling.");
            }
        } else {
            test_say_locked("Event \"" + name + "\"" + had);
        }
    } else if (type == "save_loaded") {
        test_say_locked("Save loaded: unlocks in the next few seconds count as Casual");
    } else if (type == "casual") {
        test_say_locked("From now on unlocks count as Casual (" + obj.get("reason").as_string() + ")");
    } else if (type == "lboard") {
        const uint32_t id = uint32_t(obj.get("id").as_number());
        const int32_t value = int32_t(obj.get("value").as_number());
        test_say_locked("Leaderboard #" + std::to_string(id) + ": " + std::to_string(value));
    } else if (type == "presence") {
        test_say_locked("Now playing: " + obj.get("text").as_string());
    }
}

bool RecompAchievements::start_test_mode_locked() {
    const char* path = std::getenv("RL_ACH_TEST");
    if (!path || !*path || std::strcmp(path, "0") == 0) return false;

    const char* log_env = std::getenv("RL_ACH_TEST_LOG");
    const std::string log_path = (log_env && *log_env) ? std::string(log_env) : std::string("rl_achievements_test.log");
    test_log_.open(utf8_path(log_path), std::ios::binary | std::ios::trunc);
    test_mode_.store(true, std::memory_order_release);
    active_.store(true, std::memory_order_release);
    test_has_list_ = false;
    test_entries_.clear();

    test_say_locked("Test Mode: no launcher, every unlock is written here (console \"" + console_ + "\", no memory reader)");
    if (std::strcmp(path, "1") != 0) {
        std::string text;
        Json doc;
        std::string parse_err;
        if (!read_file_text(path, text) || !json_parse(text, doc, parse_err) || !doc.is_object()) {
            test_say_locked(std::string("PROBLEM: could not read the list at ") + path + " (unreadable or invalid JSON)");
        } else {
            test_has_list_ = true;
            const auto& list = doc.get("achievements").items();
            for (const Json& item : list) {
                if (!item.is_object()) continue;
                TestEntry entry;
                entry.id = uint32_t(item.get("id").as_number());
                entry.title = item.get("title").as_string();
                entry.event = item.get("event").as_string();
                test_entries_.push_back(std::move(entry));
            }
            const size_t boards = doc.get("leaderboards").items().size();
            test_say_locked("List: " + std::to_string(list.size()) +
                            " achievements, memory rules running: 0, leaderboards: " + std::to_string(boards));
        }
    }
    return true;
}

void RecompAchievements::send_obj_locked(const Json& obj) {
    if (test_mode_.load(std::memory_order_acquire)) {
        test_print_locked(obj);
        return;
    }
    if (addr_.empty()) return;
    const bool keep = is_kept_message(obj.get("t").as_string());
    if (keep || conn_ != kNoConn) enqueue_locked(encode_message(obj), false);
    flush_locked();
}

bool RecompAchievements::init(const std::string& console) {
    std::lock_guard lock(mutex_);
    if (ready_) return conn_ != kNoConn;

    ready_ = true;
    console_ = console;
    frame_ = 0;
    qoff_ = 0;
    retry_at_ = 0;
    queue_.clear();
    inbuf_.clear();
    last_presence_.clear();
    casual_reasons_.clear();
    quiet_toasts_.store(false, std::memory_order_release);
    connected_.store(false, std::memory_order_release);
    test_mode_.store(false, std::memory_order_release);
    active_.store(false, std::memory_order_release);

    std::string session = session_;
    if (session.empty()) {
        const char* env = std::getenv("RL_SESSION");
        if (env && *env) session = env;
    }
    if (session.empty()) {
        start_test_mode_locked();
        return false;
    }

    addr_ = session;
    active_.store(true, std::memory_order_release);
    conn_ = open_conn(addr_, true);
    if (conn_ == kNoConn) {
        retry_at_ = now_ms() + kRetryMs;
        return false;
    }
    connected_.store(true, std::memory_order_release);
    enqueue_locked(make_hello_line_locked(), true);
    flush_locked();
    return conn_ != kNoConn;
}

void RecompAchievements::frame() {
    std::lock_guard lock(mutex_);
    if (!ready_) return;
    ++frame_;
    if (addr_.empty()) return;
    pump_locked();
    flush_locked();
}

void RecompAchievements::event(const std::string& name) {
    if (name.empty()) return;
    std::lock_guard lock(mutex_);
    if (!ready_) return;
    Json o = Json::object();
    o.set("t", "event");
    o.set("name", name);
    o.set("frame", double(frame_));
    send_obj_locked(o);
}

void RecompAchievements::event_earlier(const std::string& name) {
    if (name.empty()) return;
    std::lock_guard lock(mutex_);
    if (!ready_) return;
    Json o = Json::object();
    o.set("t", "event");
    o.set("name", name);
    o.set("earlier", true);
    o.set("frame", double(frame_));
    send_obj_locked(o);
}

void RecompAchievements::save_loaded() {
    std::lock_guard lock(mutex_);
    if (!ready_) return;
    Json o = Json::object();
    o.set("t", "save_loaded");
    o.set("frame", double(frame_));
    send_obj_locked(o);
}

void RecompAchievements::casual(const std::string& reason) {
    std::lock_guard lock(mutex_);
    if (!ready_) return;
    if (!casual_reasons_.insert(reason).second) return;  // already sent in this session
    Json o = Json::object();
    o.set("t", "casual");
    o.set("reason", reason);
    send_obj_locked(o);
}

void RecompAchievements::leaderboard(uint32_t id, int32_t value) {
    std::lock_guard lock(mutex_);
    if (!ready_) return;
    Json o = Json::object();
    o.set("t", "lboard");
    o.set("id", double(id));
    o.set("value", double(value));
    o.set("frame", double(frame_));
    send_obj_locked(o);
}

void RecompAchievements::presence(const std::string& text) {
    std::lock_guard lock(mutex_);
    if (!ready_) return;
    const std::string clipped = utf8_truncate(text, kMaxPresenceBytes);
    if (clipped == last_presence_) return;
    last_presence_ = clipped;
    Json o = Json::object();
    o.set("t", "presence");
    o.set("text", last_presence_);
    send_obj_locked(o);
}

void RecompAchievements::flush() {
    std::lock_guard lock(mutex_);
    if (!ready_ || addr_.empty()) return;
    pump_locked();
    flush_locked();
}

void RecompAchievements::shutdown(uint64_t drain_ms) {
    std::unique_lock lock(mutex_);
    if (!ready_) return;
    const uint64_t until = now_ms() + drain_ms;
    while (!addr_.empty() && !queue_.empty()) {
        flush_locked();
        if (queue_.empty() || conn_ == kNoConn || now_ms() >= until) break;
        lock.unlock();
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
        lock.lock();
    }
    close_conn_locked();
    queue_.clear();
    addr_.clear();
    session_.clear();
    last_presence_.clear();
    casual_reasons_.clear();
    retry_at_ = 0;
    frame_ = 0;
    if (test_mode_.load(std::memory_order_acquire)) {
        test_say_locked("Test Mode: game closed");
    }
    if (test_log_.is_open()) test_log_.close();
    test_has_list_ = false;
    test_entries_.clear();
    test_mode_.store(false, std::memory_order_release);
    quiet_toasts_.store(false, std::memory_order_release);
    active_.store(false, std::memory_order_release);
    ready_ = false;
}

}  // namespace ntr
