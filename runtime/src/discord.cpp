// Discord Rich Presence. The player's profile shows "Playing <application>" with the story
// chapter and team level read from the save, what the player is doing, and the time since the
// game started.
//
// No network access and no Discord SDK: the presence is sent to the Discord client running on
// the same machine through its local IPC endpoint (named pipe \\.\pipe\discord-ipc-N on
// Windows, Unix socket discord-ipc-N in the runtime directory elsewhere). When Discord is not
// running, connection attempts are repeated in the background; the game never blocks on it.
//
// Wire format: an 8-byte little-endian header (opcode, payload length) followed by a JSON
// payload. Opcodes: 0 HANDSHAKE ({"v":1,"client_id":...}, answered with a READY dispatch),
// 1 FRAME (commands such as SET_ACTIVITY and their replies), 2 CLOSE, 3 PING, 4 PONG.
// Discord accepts at most 5 SET_ACTIVITY per 20 s, so updates are spaced by kSendGapNs and
// only the latest state is sent. The presence disappears when the connection closes.
#include <algorithm>
#include <chrono>
#include <condition_variable>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <memory>
#include <mutex>
#include <thread>
#include <vector>

#include <ntr/json.h>
#include <ntr/savedata.h>

#include "known_dumps.h"  // NTR_DISCORD_APP
#include "game.h"         // NTR_PRESENCE_SCREENS
#include "runtime.h"

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#else
#include <cerrno>
#include <poll.h>
#include <sys/socket.h>
// macOS has no MSG_NOSIGNAL: the socket is marked SO_NOSIGPIPE instead (IpcChannel::open), so a
// closed Discord never kills the game with SIGPIPE.
#ifndef MSG_NOSIGNAL
#define MSG_NOSIGNAL 0
#endif
#include <sys/time.h>
#include <sys/un.h>
#include <unistd.h>
#endif

namespace ntr {

namespace {

// Application id registered in the Discord Developer Portal (discord_app_id in
// config/<game>/dumps.json, generated into known_dumps.h). Its name follows "Playing" and its
// icon is the fallback picture. Empty disables the presence; NTR_DISCORD_APP_ID overrides it.
constexpr const char* kAppId = NTR_DISCORD_APP;

constexpr int64_t kRetryNs = 20'000'000'000;     // wait before reconnecting to a closed Discord
constexpr int64_t kSendGapNs = 4'000'000'000;    // minimum spacing of SET_ACTIVITY commands
constexpr int64_t kReadyWaitNs = 3'000'000'000;  // how long to wait for READY after the handshake
constexpr uint32_t kMaxMessage = 64 * 1024;
constexpr int kPartyMax = 4;  // party size shown ("1 of 4"), matching the launcher

enum Op : uint32_t { kHandshake = 0, kFrame = 1, kClose = 2, kPing = 3, kPong = 4 };

int64_t now_ns() {
    using namespace std::chrono;
    return duration_cast<nanoseconds>(steady_clock::now().time_since_epoch()).count();
}

uint32_t read_le32(const uint8_t* p) {
    return uint32_t(p[0]) | uint32_t(p[1]) << 8 | uint32_t(p[2]) << 16 | uint32_t(p[3]) << 24;
}

void write_le32(uint8_t* p, uint32_t v) {
    for (int i = 0; i < 4; ++i) p[i] = uint8_t(v >> (8 * i));
}

// --- IPC transport -------------------------------------------------------------------------

#ifdef _WIN32
class IpcChannel {
public:
    ~IpcChannel() { close(); }

    bool open(const std::vector<std::string>&) {
        for (int n = 0; n < 10; ++n) {
            wchar_t name[32];
            swprintf(name, 32, L"\\\\.\\pipe\\discord-ipc-%d", n);
            HANDLE h = CreateFileW(name, GENERIC_READ | GENERIC_WRITE, 0, nullptr, OPEN_EXISTING, 0, nullptr);
            if (h == INVALID_HANDLE_VALUE) continue;
            handle_ = h;
            return true;
        }
        return false;
    }
    bool is_open() const { return handle_ != INVALID_HANDLE_VALUE; }
    void close() {
        if (is_open()) CloseHandle(handle_);
        handle_ = INVALID_HANDLE_VALUE;
    }
    bool write(const void* data, size_t size) {
        DWORD written = 0;
        return WriteFile(handle_, data, DWORD(size), &written, nullptr) && written == size;
    }
    bool read(void* data, size_t size) {
        auto* p = static_cast<uint8_t*>(data);
        while (size > 0) {
            DWORD got = 0;
            if (!ReadFile(handle_, p, DWORD(size), &got, nullptr) || got == 0) return false;
            p += got;
            size -= got;
        }
        return true;
    }
    // True when a read would not block: data is waiting, or the pipe broke (`broken`).
    bool readable(bool& broken) {
        DWORD pending = 0;
        broken = !PeekNamedPipe(handle_, nullptr, 0, nullptr, &pending, nullptr);
        return broken || pending > 0;
    }

private:
    HANDLE handle_ = INVALID_HANDLE_VALUE;
};
#else
class IpcChannel {
public:
    ~IpcChannel() { close(); }

    bool open(const std::vector<std::string>& roots) {
        static const char* const kSubdirs[] = {"", "app/com.discordapp.Discord/", "snap.discord/",
                                               ".flatpak/com.discordapp.Discord/xdg-run/"};
        for (const std::string& root : roots) {
            for (const char* sub : kSubdirs) {
                for (int n = 0; n < 10; ++n) {
                    const std::string path = root + "/" + sub + "discord-ipc-" + std::to_string(n);
                    sockaddr_un addr{};
                    addr.sun_family = AF_UNIX;
                    if (path.size() >= sizeof addr.sun_path) continue;
                    std::memcpy(addr.sun_path, path.c_str(), path.size() + 1);
                    const int fd = socket(AF_UNIX, SOCK_STREAM, 0);
                    if (fd < 0) return false;
                    int rc;
                    do {
                        rc = ::connect(fd, reinterpret_cast<const sockaddr*>(&addr), sizeof addr);
                    } while (rc < 0 && errno == EINTR);
                    if (rc == 0) {
#ifdef SO_NOSIGPIPE
                        const int one = 1;
                        setsockopt(fd, SOL_SOCKET, SO_NOSIGPIPE, &one, sizeof one);
#endif
                        const timeval timeout{2, 0};
                        setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &timeout, sizeof timeout);
                        setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &timeout, sizeof timeout);
                        fd_ = fd;
                        return true;
                    }
                    ::close(fd);
                }
            }
        }
        return false;
    }
    bool is_open() const { return fd_ >= 0; }
    void close() {
        if (is_open()) ::close(fd_);
        fd_ = -1;
    }
    bool write(const void* data, size_t size) {
        auto* p = static_cast<const uint8_t*>(data);
        while (size > 0) {
            const ssize_t sent = send(fd_, p, size, MSG_NOSIGNAL);
            if (sent < 0) {
                if (errno == EINTR) continue;
                return false;
            }
            if (sent == 0) return false;
            p += sent;
            size -= size_t(sent);
        }
        return true;
    }
    bool read(void* data, size_t size) {
        auto* p = static_cast<uint8_t*>(data);
        while (size > 0) {
            const ssize_t got = recv(fd_, p, size, 0);
            if (got < 0) {
                if (errno == EINTR) continue;
                return false;
            }
            if (got == 0) return false;
            p += got;
            size -= size_t(got);
        }
        return true;
    }
    // True when a read would not block: data is waiting, or the socket broke (`broken`).
    bool readable(bool& broken) {
        pollfd entry{fd_, POLLIN, 0};
        int ready;
        do {
            ready = poll(&entry, 1, 0);
        } while (ready < 0 && errno == EINTR);
        broken = ready < 0 || (entry.revents & (POLLERR | POLLNVAL));
        return broken || (ready > 0 && (entry.revents & (POLLIN | POLLHUP)));
    }

private:
    int fd_ = -1;
};
#endif

// --- what the game is doing ----------------------------------------------------------------

enum class Activity { Unknown, Story, Match, Title, Movie };

// The presence the game wants shown; the client thread sends it when it changes.
struct Wanted {
    bool enabled = false;
    bool have_save = false;
    SaveSummary save;
    int paused = 0;  // nesting depth (the pause menu opens over a pause)
    Activity activity = Activity::Unknown;
    std::string place;  // UTF-8 location, e.g. "Tokyo · Cour du collège"; empty when unknown
    std::string match;  // during a match: "Raimon 1 - 0 Occult", or "1 - 0" for an unknown rival
};

#ifdef NTR_PRESENCE_SCREENS
// Overlay loaded in the game's main slot -> activity (game_<game>.h).
struct Screen {
    int overlay;
    Activity activity;
};
constexpr Screen kScreens[] = {NTR_PRESENCE_SCREENS};
#endif

Activity activity_now() {
#ifdef NTR_PRESENCE_MOVIE_AREA
    if (overlay_at(NTR_PRESENCE_MOVIE_AREA) == NTR_PRESENCE_MOVIE_OVERLAY) return Activity::Movie;
#endif
#ifdef NTR_PRESENCE_SCREENS
    const int loaded = overlay_at(NTR_PRESENCE_AREA);
    for (const Screen& screen : kScreens) {
        if (screen.overlay == loaded) return screen.activity;
    }
#endif
    return Activity::Unknown;
}

#if defined(NTR_PLACE_MAP) || defined(NTR_MATCH_GOALS) || defined(NTR_CHARSET_HIGH)
// Raw bytes of a NUL-terminated guest string, at most `limit` bytes.
std::string guest_string(uint32_t addr, size_t limit) {
    std::string bytes;
    for (size_t i = 0; i < limit; ++i) {
        const uint8_t b = rd8(addr + uint32_t(i));
        if (b == 0) break;
        bytes.push_back(char(b));
    }
    return bytes;
}

// A guest string in the game's single-byte charset, converted to UTF-8: printable ASCII and
// (when NTR_CHARSET_HIGH is defined) the accented letters 0xA1-0xDF (game_<game>.h). Anything
// else (Shift-JIS, control codes) means it is not a single-byte name: returns "".
std::string guest_text(uint32_t addr, size_t limit) {
#ifdef NTR_CHARSET_HIGH
    static const char* const kHigh[] = {NTR_CHARSET_HIGH};
#endif
    std::string utf8;
    for (char c : guest_string(addr, limit)) {
        const uint8_t b = uint8_t(c);
        if (b >= 0x20 && b < 0x7F) {
            utf8.push_back(c);
#ifdef NTR_CHARSET_HIGH
        } else if (b >= 0xA1 && b <= 0xDF) {
            utf8 += kHigh[b - 0xA1];
#endif
        } else {
            return "";
        }
    }
    return utf8;
}
#endif

// The current location: the region of the map, then the name of the place when the banner
// shown belongs to this map ("Tokyo · Cour du collège"), or just the region; "" when unknown.
std::string place_now() {
#ifdef NTR_PLACE_MAP
    const std::string map = guest_string(NTR_PLACE_MAP, 8);
    std::string where;
#ifdef NTR_PLACE_REGIONS
    struct Region {
        const char* group;
        const char* name;
    };
    static constexpr Region kRegions[] = {NTR_PLACE_REGIONS};
    for (const Region& region : kRegions) {
        if (map.compare(0, 4, region.group) == 0) where = region.name;
    }
#endif
    if (map.size() >= 4 && guest_string(NTR_PLACE_LABEL, 16) == map + "_mn") {
        const std::string name = guest_text(NTR_PLACE_NAME, 40);
        if (!name.empty()) {
            if (!where.empty()) where += " · ";
            where += name;
        }
    }
    return where;
#else
    return "";
#endif
}

// The score of the match in progress, the game's own team first as on the top screen,
// framed by the team names when both are known; "" outside a match.
std::string match_now(Activity activity) {
#ifdef NTR_MATCH_GOALS
    if (activity != Activity::Match) return "";
    const unsigned ours = rd8(NTR_MATCH_GOALS);
    const unsigned theirs = rd8(NTR_MATCH_GOALS + 1);
    if (ours > 99 || theirs > 99) return "";
    const std::string home = guest_text(NTR_MATCH_TEAMS, NTR_MATCH_TEAM_NAME);
    const std::string away = guest_text(NTR_MATCH_TEAMS + NTR_MATCH_TEAM_SIZE, NTR_MATCH_TEAM_NAME);
    const std::string score = std::to_string(ours) + " - " + std::to_string(theirs);
    const bool rival_unknown = away.find_first_not_of('?') == std::string::npos;  // "???" or ""
    if (home.empty() || rival_unknown) return score;
    return home + " " + score + " " + away;
#else
    (void)activity;
    return "";
#endif
}

const char* activity_label(Activity activity) {
    switch (activity) {
        case Activity::Story: return L("Story mode");
        case Activity::Match: return L("In a match");
        case Activity::Title: return L("Title screen");
        case Activity::Movie: return L("Watching a cutscene");
        default: return "";
    }
}

// --- presence text -------------------------------------------------------------------------

// Discord fields are built in 128-byte buffers: at most 127 bytes are kept.
constexpr size_t kFieldMax = 127;

std::string clip_utf8(std::string text, size_t max_bytes) {
    if (text.size() <= max_bytes) return text;
    size_t len = 0;
    while (len < max_bytes) {
        const uint8_t b = uint8_t(text[len]);
        size_t step = 1;
        if ((b & 0x80) == 0) step = 1;
        else if (b >= 0xC2 && b <= 0xDF) step = 2;
        else if (b >= 0xE0 && b <= 0xEF) step = 3;
        else if (b >= 0xF0 && b <= 0xF4) step = 4;
        else break;
        if (len + step > max_bytes) break;
        bool valid = true;
        for (size_t k = 1; k < step; ++k) {
            if ((uint8_t(text[len + k]) & 0xC0) != 0x80) {
                valid = false;
                break;
            }
        }
        if (!valid) break;
        len += step;
    }
    text.resize(len);
    return text;
}

std::string clip(std::string text) { return clip_utf8(std::move(text), kFieldMax); }

template <typename... Args>
std::string format(const char* fmt, Args... args) {
    char buffer[256];
    std::snprintf(buffer, sizeof buffer, fmt, args...);
    return clip(buffer);
}

// Appends " · <extra>" when the result still fits in a field.
void append_part(std::string& field, const std::string& extra) {
    if (extra.empty() || field.size() + extra.size() + 6 >= kFieldMax + 1) return;
    field += " · ";
    field += extra;
}

// --- the client thread ---------------------------------------------------------------------

// Snapshot Discord's candidate socket roots on the main thread before spawning the worker so
// the background thread never calls getenv().
std::vector<std::string> collect_ipc_roots() {
    std::vector<std::string> roots;
#ifndef _WIN32
    for (const char* var : {"XDG_RUNTIME_DIR", "TMPDIR", "TMP", "TEMP"}) {
        const char* value = std::getenv(var);
        if (!value || !*value) continue;
        std::string root = value;
        while (root.size() > 1 && root.back() == '/') root.pop_back();
        if (std::find(roots.begin(), roots.end(), root) == roots.end()) roots.push_back(root);
    }
    if (std::find(roots.begin(), roots.end(), "/tmp") == roots.end()) roots.push_back("/tmp");
#endif
    return roots;
}

// Shared between the game and the joinable client thread.
struct Shared {
    std::mutex mutex;
    std::condition_variable wake;
    Wanted wanted;
    uint64_t version = 0;  // incremented on every change of `wanted`
    bool stop = false;
    std::string app_id;
    int64_t started = 0;  // unix time of the game start ("elapsed" in the presence)
    std::vector<std::string> ipc_roots;
};

class PresenceClient {
public:
    explicit PresenceClient(Shared& shared) : shared_(shared) {}

    void run() {
        constexpr uint64_t kNothingSent = ~0ull;
        uint64_t sent_version = kNothingSent;
        uint64_t seen_version = kNothingSent;
        bool active = false;
        bool first = true;
        int64_t next_attempt = 0;
        int64_t last_sent = now_ns() - kSendGapNs;
        for (;;) {
            Wanted wanted;
            uint64_t version;
            {
                std::unique_lock lock(shared_.mutex);
                if (shared_.stop) break;
                if (!first) {
                    if (!active || refused_) {
                        shared_.wake.wait(lock, [&] { return shared_.stop || shared_.version != seen_version; });
                    } else if (!channel_.is_open()) {
                        const int64_t wait_ns = next_attempt - now_ns();
                        if (wait_ns > 0) {
                            shared_.wake.wait_for(lock, std::chrono::nanoseconds(wait_ns),
                                                  [&] { return shared_.stop || !shared_.wanted.enabled; });
                        }
                    } else {
                        int64_t wait_ns = std::chrono::nanoseconds(std::chrono::seconds(1)).count();
                        if (seen_version != sent_version) {
                            wait_ns = std::min(wait_ns, std::max<int64_t>(0, last_sent + kSendGapNs - now_ns()));
                        }
                        if (wait_ns > 0) {
                            shared_.wake.wait_for(lock, std::chrono::nanoseconds(wait_ns),
                                                  [&] { return shared_.stop || shared_.version != seen_version; });
                        }
                    }
                }
                if (shared_.stop) break;
                first = false;
                wanted = shared_.wanted;
                version = seen_version = shared_.version;
            }
            if (!wanted.enabled) {
                if (channel_.is_open()) {
                    NTR_LOG("[discord] turned off\n");
                    channel_.close();
                }
                active = false;
                continue;
            }
            if (!active) next_attempt = 0;  // just enabled: try to connect right away
            active = true;
            const int64_t now = now_ns();
            if (!channel_.is_open()) {
                if (refused_ || now < next_attempt) continue;
                next_attempt = now + kRetryNs;
                if (!connect()) continue;
                sent_version = kNothingSent;
            }
            if (stop_requested()) break;
            if (!handle_incoming()) {
                if (stop_requested()) break;
                drop("Discord closed the connection");
                next_attempt = now_ns() + kRetryNs;
                continue;
            }
            if (version == sent_version || now - last_sent < kSendGapNs) continue;
            if (stop_requested()) break;
            if (!send(kFrame, set_activity(wanted))) {
                if (stop_requested()) break;
                drop("cannot write to Discord");
                next_attempt = now_ns() + kRetryNs;
                continue;
            }
            sent_version = version;
            last_sent = now;
        }
        channel_.close();
    }

private:
    bool send(uint32_t op, const Json& payload) {
        const std::string body = json_write(payload);
        uint8_t header[8];
        write_le32(header, op);
        write_le32(header + 4, uint32_t(body.size()));
        return channel_.write(header, sizeof header) && channel_.write(body.data(), body.size());
    }

    // Reads one complete message. False when the connection failed or the size is absurd;
    // a payload that is not valid JSON reads as null.
    bool receive(uint32_t& op, Json& payload) {
        uint8_t header[8];
        if (!channel_.read(header, sizeof header)) return false;
        op = read_le32(header);
        const uint32_t size = read_le32(header + 4);
        if (size > kMaxMessage) return false;
        std::string body(size, '\0');
        if (!channel_.read(body.data(), size)) return false;
        std::string error;
        if (!json_parse(body, payload, error)) payload = Json();
        return true;
    }

    // Processes whatever Discord sent since the last call: replies to SET_ACTIVITY (errors
    // are logged), pings and close requests. False when the connection is gone.
    bool handle_incoming() {
        for (;;) {
            bool broken = false;
            if (!channel_.readable(broken)) return true;
            uint32_t op;
            Json payload;
            if (broken || !receive(op, payload)) return false;
            switch (op) {
                case kClose:
                    NTR_LOG("[discord] closed by Discord: %s\n", payload.get("message").as_string().c_str());
                    return false;
                case kPing:
                    if (!send(kPong, payload)) return false;
                    break;
                case kFrame:
                    if (payload.get("evt").as_string() == "ERROR") {
                        NTR_LOG("[discord] %s: %s\n", payload.get("cmd").as_string().c_str(),
                                payload.get("data").get("message").as_string().c_str());
                    }
                    break;
                default: break;
            }
        }
    }

    bool stop_requested() const {
        std::lock_guard lock(shared_.mutex);
        return shared_.stop;
    }

    // Opens the channel and performs the handshake. Silent when Discord is not running.
    bool connect() {
        if (stop_requested() || !channel_.open(shared_.ipc_roots)) return false;
        Json handshake = Json::object();
        handshake.set("v", 1);
        handshake.set("client_id", shared_.app_id);
        if (!send(kHandshake, handshake)) {
            channel_.close();
            return false;
        }
        const int64_t deadline = now_ns() + kReadyWaitNs;
        while (now_ns() < deadline) {
            bool broken = false;
            if (!channel_.readable(broken)) {
                std::unique_lock lock(shared_.mutex);
                if (shared_.wake.wait_for(lock, std::chrono::milliseconds(50), [&] { return shared_.stop; })) {
                    channel_.close();
                    return false;
                }
                continue;
            }
            uint32_t op;
            Json payload;
            if (broken || !receive(op, payload)) break;
            if (op == kFrame && payload.get("evt").as_string() == "READY") {
                NTR_LOG("[discord] connected\n");
                return true;
            }
            if (op == kClose) {
                // Typically an invalid application id: retrying cannot help.
                NTR_LOG("[discord] handshake refused, off until the game restarts: %s\n",
                        payload.get("message").as_string().c_str());
                refused_ = true;
                break;
            }
        }
        channel_.close();
        return false;
    }

    void drop(const char* reason) {
        NTR_LOG("[discord] %s; trying again later\n", reason);
        channel_.close();
    }

    // The SET_ACTIVITY command for the wanted state.
    Json set_activity(const Wanted& w) {
        const SaveSummary& save = w.save;
        const bool new_game = !w.have_save || !save.valid || save.empty || save.unknown;

        // First line: progress in the story, then the place.
        std::string details;
        std::string team;
        if (new_game) {
            details = clip(L("New game"));
        } else {
            details = save.finished ? clip(L("Story finished"))
                                    : format(L("Chapter %d"), save.chapter);
            team = format(L("Team level %d · %d players"), save.level, save.members);
        }
        append_part(details, w.place);

        // Second line: the activity (with the score in a match), else the team; "Paused"
        // overrides both.
        std::string state = clip(activity_label(w.activity));
        append_part(state, w.match);
        if (state.empty()) state = team;
        if (w.paused > 0) state = clip(L("Paused"));

        Json activity = Json::object();
        activity.set("details", details);
        if (!state.empty()) activity.set("state", state);

        // Large picture: the project logo; small badge: this game. Both are https URLs; when
        // neither is set, Discord shows the application icon.
        const bool has_logo = *NTR_DISCORD_LOGO != '\0';
        const GameVersion& version = game_version();  // Tempête de Feu or de Glace
        const bool has_badge = *version.discord_image != '\0';
        Json assets = Json::object();
        if (has_logo) {
            assets.set("large_image", NTR_DISCORD_LOGO);
            assets.set("large_text", !team.empty() && w.activity != Activity::Unknown ? team : std::string("IE Recomp"));
        }
        if (has_badge) {
            assets.set("small_image", version.discord_image);
            assets.set("small_text", std::string("Inazuma Eleven " NTR_GAME_NUMBER " - ") + version.subtitle);
        }
        if (has_logo || has_badge) activity.set("assets", assets);

        // A one-player party ("1 of 4") and a join secret: the player can "Invite to play" from a
        // chat, and a friend's "Join" opens their launcher (registered by the launcher's
        // discord.rs). No custom buttons: Discord refuses them next to a join secret.
        if (has_logo) {
            const std::string secret = "ier-" + std::to_string(shared_.started);
            Json size = Json::array();
            size.push(1.0);
            size.push(double(kPartyMax));
            Json party = Json::object();
            party.set("id", secret + "-party");
            party.set("size", size);
            activity.set("party", party);
            Json secrets = Json::object();
            secrets.set("join", secret);
            activity.set("secrets", secrets);
        }

        Json timestamps = Json::object();
        timestamps.set("start", double(shared_.started));
        activity.set("timestamps", timestamps);

        Json args = Json::object();
#ifdef _WIN32
        args.set("pid", double(GetCurrentProcessId()));
#else
        args.set("pid", double(getpid()));
#endif
        args.set("activity", activity);
        Json command = Json::object();
        command.set("cmd", "SET_ACTIVITY");
        command.set("args", args);
        command.set("nonce", std::to_string(++nonce_));
        return command;
    }

    Shared& shared_;
    IpcChannel channel_;
    uint64_t nonce_ = 0;
    bool refused_ = false;  // the handshake was rejected: stay off
};

// Concise English status line for Recomp Achievements rich presence (independent of UI
// language and active even when Discord itself is not running).
std::string presence_summary(const Wanted& w) {
    if (w.activity == Activity::Title) return "Title screen";
    if (w.activity == Activity::Movie) return "Watching a cutscene";
    if (w.activity == Activity::Match) {
        std::string line = "In a match";
        append_part(line, w.match);
        return line;
    }
    const SaveSummary& save = w.save;
    const bool new_game = !w.have_save || !save.valid || save.empty || save.unknown;
    std::string line = new_game ? "New game"
                     : save.finished ? "Story finished"
                                     : format("Chapter %d", save.chapter);
    append_part(line, w.place);
    return line;
}

// Owns the joinable Discord IPC thread and joins it cleanly before static destructors run.
struct DiscordRuntime {
    std::mutex lifecycle;
    std::shared_ptr<Shared> shared;
    std::thread worker;

    ~DiscordRuntime() { shutdown(); }

    void start(const std::string& app_id, std::vector<std::string> ipc_roots) {
        std::lock_guard lock(lifecycle);
        if (worker.joinable()) return;
        auto state = std::make_shared<Shared>();
        state->app_id = app_id;
        state->started = int64_t(std::time(nullptr));
        state->wanted.enabled = true;
        state->ipc_roots = std::move(ipc_roots);
        shared = state;
        worker = std::thread([state] { PresenceClient(*state).run(); });
    }

    void shutdown() {
        std::shared_ptr<Shared> state;
        std::thread to_join;
        {
            std::lock_guard lock(lifecycle);
            state = std::move(shared);
            if (worker.joinable() && worker.get_id() != std::this_thread::get_id()) {
                to_join = std::move(worker);
            }
        }
        if (state) {
            {
                std::lock_guard lock(state->mutex);
                state->stop = true;
            }
            state->wake.notify_all();
        }
        if (to_join.joinable()) to_join.join();
    }

    std::shared_ptr<Shared> current() {
        std::lock_guard lock(lifecycle);
        return shared;
    }
};

DiscordRuntime& discord_runtime() {
    static DiscordRuntime runtime;
    return runtime;
}

// Applies a change to the wanted presence and wakes the client thread.
template <typename Change>
void update(Change&& change) {
    const std::shared_ptr<Shared> state = discord_runtime().current();
    if (!state) return;
    std::string summary;
    {
        std::lock_guard lock(state->mutex);
        change(state->wanted);
        state->version++;
        summary = presence_summary(state->wanted);
    }
    state->wake.notify_one();
    achievements_presence(summary);
}

}  // namespace

bool match_goals_now(int& ours, int& theirs) {
#if defined(NTR_MATCH_GOALS) && defined(NTR_MATCH_GOALS_REAL)
    if (activity_now() != Activity::Match) return false;
    // The real counts, which change when the goal is scored (the display copy follows later).
    ours = rd8(NTR_MATCH_GOALS_REAL);
    theirs = rd8(NTR_MATCH_GOALS_REAL + 1);
    return ours <= 99 && theirs <= 99;
#else
    (void)ours;
    (void)theirs;
    return false;
#endif
}

std::string discord_place() {
    const std::string place = place_now();
    return place.empty() ? match_now(activity_now()) : place;
}

int presence_screen() {
    switch (activity_now()) {
        case Activity::Story: return 1;
        case Activity::Match: return 2;
        case Activity::Title: return 3;
        case Activity::Movie: return 4;
        default: return 0;
    }
}

std::string presence_team_name(int team) {
#ifdef NTR_MATCH_GOALS
    const std::string name = guest_text(NTR_MATCH_TEAMS + (team ? NTR_MATCH_TEAM_SIZE : 0), NTR_MATCH_TEAM_NAME);
    return name.find_first_not_of('?') == std::string::npos ? "" : name;
#else
    (void)team;
    return "";
#endif
}

void discord_init() {
    const char* override_id = std::getenv("NTR_DISCORD_APP_ID");
    const std::string app_id = override_id && *override_id ? override_id : kAppId;
    if (app_id.empty()) {
        NTR_LOG("[discord] off: no application id in this build\n");
        return;
    }
    discord_runtime().start(app_id, collect_ipc_roots());
}

void discord_shutdown() { discord_runtime().shutdown(); }

void discord_save_changed(const SaveSummary& save) {
    update([&](Wanted& w) {
        w.have_save = true;
        w.save = save;
    });
}

void discord_overlay_loaded() {
    const std::shared_ptr<Shared> state = discord_runtime().current();
    if (!state) return;
    const Activity activity = activity_now();
    {
        std::lock_guard lock(state->mutex);
        if (state->wanted.activity == activity) return;
    }
    update([&](Wanted& w) { w.activity = activity; });
}

void discord_frame(uint64_t frame) {
    if (frame % 30 != 0) return;  // twice a second is enough
    const std::shared_ptr<Shared> state = discord_runtime().current();
    if (!state) return;
    // Polled rather than only on overlay loads: loading a savestate loads no overlay.
    const Activity activity = activity_now();
    const std::string place = place_now();
    const std::string match = match_now(activity);
    {
        std::lock_guard lock(state->mutex);
        const Wanted& w = state->wanted;
        if (w.activity == activity && w.place == place && w.match == match) return;
    }
    update([&](Wanted& w) {
        w.activity = activity;
        w.place = place;
        w.match = match;
    });
}

void discord_paused(bool paused) {
    update([&](Wanted& w) { w.paused = std::max(0, w.paused + (paused ? 1 : -1)); });
}

std::string discord_clip_utf8(std::string text, size_t max_bytes) {
    return clip_utf8(std::move(text), max_bytes);
}

}  // namespace ntr
