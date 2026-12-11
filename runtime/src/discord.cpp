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
#include <poll.h>
#include <sys/socket.h>
// macOS has no MSG_NOSIGNAL: the socket is marked SO_NOSIGPIPE instead (IpcChannel::open), so a
// closed Discord never kills the game with SIGPIPE.
#ifndef MSG_NOSIGNAL
#define MSG_NOSIGNAL 0
#endif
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

    bool open() {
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

    bool open() {
        // Discord's socket lives in the runtime directory (XDG_RUNTIME_DIR on Linux, the
        // per-user TMPDIR on macOS); Flatpak and Snap builds use a subdirectory of it. Every
        // candidate is tried: a Mac may have XDG_RUNTIME_DIR set by a shell tool.
        std::vector<std::string> roots;
        for (const char* var : {"XDG_RUNTIME_DIR", "TMPDIR", "TMP", "TEMP"}) {
            const char* value = std::getenv(var);
            if (!value || !*value) continue;
            std::string root = value;
            while (root.size() > 1 && root.back() == '/') root.pop_back();
            if (std::find(roots.begin(), roots.end(), root) == roots.end()) roots.push_back(root);
        }
        if (std::find(roots.begin(), roots.end(), "/tmp") == roots.end()) roots.push_back("/tmp");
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
                    if (::connect(fd, reinterpret_cast<const sockaddr*>(&addr), sizeof addr) == 0) {
#ifdef SO_NOSIGPIPE
                        const int one = 1;
                        setsockopt(fd, SOL_SOCKET, SO_NOSIGPIPE, &one, sizeof one);
#endif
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
            if (sent <= 0) return false;
            p += sent;
            size -= size_t(sent);
        }
        return true;
    }
    bool read(void* data, size_t size) {
        auto* p = static_cast<uint8_t*>(data);
        while (size > 0) {
            const ssize_t got = recv(fd_, p, size, 0);
            if (got <= 0) return false;
            p += got;
            size -= size_t(got);
        }
        return true;
    }
    // True when a read would not block: data is waiting, or the socket broke (`broken`).
    bool readable(bool& broken) {
        pollfd entry{fd_, POLLIN, 0};
        const int ready = poll(&entry, 1, 0);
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

#if defined(NTR_PLACE_MAP) || defined(NTR_CHARSET_HIGH)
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
#endif

#ifdef NTR_CHARSET_HIGH
// A guest string in the game's single-byte charset, converted to UTF-8: printable ASCII and
// the accented letters 0xA1-0xDF (game_<game>.h). Anything else (Shift-JIS, control codes)
// means it is not a name: returns "".
std::string guest_text(uint32_t addr, size_t limit) {
    static const char* const kHigh[] = {NTR_CHARSET_HIGH};
    std::string utf8;
    for (char c : guest_string(addr, limit)) {
        const uint8_t b = uint8_t(c);
        if (b >= 0x20 && b < 0x7F) {
            utf8.push_back(c);
        } else if (b >= 0xA1 && b <= 0xDF) {
            utf8 += kHigh[b - 0xA1];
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

std::string clip(std::string text) {
    if (text.size() > kFieldMax) text.resize(kFieldMax);
    return text;
}

template <typename... Args>
std::string format(const char* fmt, Args... args) {
    char buffer[kFieldMax + 1];
    std::snprintf(buffer, sizeof buffer, fmt, args...);
    return buffer;
}

// Appends " · <extra>" when the result still fits in a field.
void append_part(std::string& field, const std::string& extra) {
    if (extra.empty() || field.size() + extra.size() + 6 >= kFieldMax + 1) return;
    field += " · ";
    field += extra;
}

// --- the client thread ---------------------------------------------------------------------

// Shared between the game and the client thread. Allocated once and never freed: the
// detached thread may outlive static destructors.
struct Shared {
    std::mutex mutex;
    std::condition_variable wake;
    Wanted wanted;
    uint64_t version = 0;  // incremented on every change of `wanted`
    std::string app_id;
    int64_t started = 0;  // unix time of the game start ("elapsed" in the presence)
};
Shared* g_shared = nullptr;

class PresenceClient {
public:
    explicit PresenceClient(Shared& shared) : shared_(shared) {}

    void run() {
        constexpr uint64_t kNothingSent = ~0ull;
        uint64_t sent_version = kNothingSent;
        bool active = false;
        int64_t next_attempt = 0;
        int64_t last_sent = -kSendGapNs;
        for (;;) {
            Wanted wanted;
            uint64_t version;
            {
                std::unique_lock lock(shared_.mutex);
                shared_.wake.wait_for(lock, std::chrono::seconds(1));
                wanted = shared_.wanted;
                version = shared_.version;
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
            if (!handle_incoming()) {
                drop("Discord closed the connection");
                continue;
            }
            if (version == sent_version || now - last_sent < kSendGapNs) continue;
            if (!send(kFrame, set_activity(wanted))) {
                drop("cannot write to Discord");
                continue;
            }
            sent_version = version;
            last_sent = now;
        }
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

    // Opens the channel and performs the handshake. Silent when Discord is not running.
    bool connect() {
        if (!channel_.open()) return false;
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
                std::this_thread::sleep_for(std::chrono::milliseconds(50));
                continue;
            }
            uint32_t op;
            Json payload;
            if (broken || !receive(op, payload)) break;
            if (op == kFrame && payload.get("evt").as_string() == "READY") {
                const Json& user = payload.get("data").get("user");
                NTR_LOG("[discord] connected (%s)\n", user.get("username").as_string().c_str());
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
        if (w.paused) state = clip(L("Paused"));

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

// Applies a change to the wanted presence and wakes the client thread.
template <typename Change>
void update(Change&& change) {
    if (!g_shared) return;
    {
        std::lock_guard lock(g_shared->mutex);
        change(g_shared->wanted);
        g_shared->version++;
    }
    g_shared->wake.notify_one();
}

}  // namespace

std::string discord_place() {
    const std::string place = place_now();
    return place.empty() ? match_now(activity_now()) : place;
}

void discord_init() {
    const char* override_id = std::getenv("NTR_DISCORD_APP_ID");
    const std::string app_id = override_id && *override_id ? override_id : kAppId;
    if (app_id.empty()) {
        NTR_LOG("[discord] off: no application id in this build\n");
        return;
    }
    g_shared = new Shared;
    g_shared->app_id = app_id;
    g_shared->started = int64_t(std::time(nullptr));
    g_shared->wanted.enabled = true;
    std::thread([shared = g_shared] { PresenceClient(*shared).run(); }).detach();
}

void discord_save_changed(const SaveSummary& save) {
    update([&](Wanted& w) {
        w.have_save = true;
        w.save = save;
    });
}

void discord_overlay_loaded() {
    if (!g_shared) return;
    const Activity activity = activity_now();
    {
        std::lock_guard lock(g_shared->mutex);
        if (g_shared->wanted.activity == activity) return;
    }
    update([&](Wanted& w) { w.activity = activity; });
}

void discord_frame(uint64_t frame) {
    if (!g_shared || frame % 30 != 0) return;  // twice a second is enough
    // Polled rather than only on overlay loads: loading a savestate loads no overlay.
    const Activity activity = activity_now();
    const std::string place = place_now();
    const std::string match = match_now(activity);
    {
        std::lock_guard lock(g_shared->mutex);
        const Wanted& w = g_shared->wanted;
        if (w.activity == activity && w.place == place && w.match == match) return;
    }
    update([&](Wanted& w) {
        w.activity = activity;
        w.place = place;
        w.match = match;
    });
}

void discord_paused(bool paused) {
    update([&](Wanted& w) { w.paused += paused ? 1 : -1; });
}

}  // namespace ntr
