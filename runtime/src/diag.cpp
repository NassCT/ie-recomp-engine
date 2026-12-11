// Diagnostics that help with players' bug reports.
//
// A run of the game is one session, named after its start time (YYYY-MM-DD_HH-MM-SS). Its
// files live under logs/ in the data directory; only the 20 newest sessions are kept:
//
//   logs/sessions/<session>.log   everything the runtime logged during the session
//   logs/replays/<session>.txt   the player's input, plus <session>.sav, the save it began with
//   logs/history.txt             never pruned: a line when a player session starts and one
//                                when it ends (version, mods, save, duration, end reason, last
//                                screen). A start line with no end line means the process was
//                                killed.
//
// What this file provides:
// - The log file. NTR_LOG output is copied to the session log, every line prefixed with the
//   frame number and the wall-clock time. log_detail writes to the file only (noisy details
//   such as file opens). NTR_LOG_FILE overrides the path; an empty value turns the file off.
//   [session] lines record what the player did (saves, savestates, pause menu, screens).
// - Crash reporting: fatal signals, and unhandled SEH exceptions on Windows, go to the log.
// - A watchdog: when no frame has been presented for 5 s, a note and a state dump are logged.
// - debug_dump (F8): display, brightness and interrupt registers, overlays, threads, heaps.
// - Input recording: windowed sessions write their input in NTR_INPUT syntax to
//   logs/replays/<session>.txt, with the RTC start and the starting save, so that
//     NTR_REPLAY=logs/replays/<session>.txt NTR_SAVE=<copy of <session>.sav> <game>
//   plays the session back exactly. Scripted and headless runs are not written to history.txt.
#include <algorithm>
#include <atomic>
#include <cctype>
#include <chrono>
#include <csignal>
#include <cstdarg>
#include <cstdlib>
#include <ctime>
#include <filesystem>
#include <fstream>
#include <mutex>
#include <thread>

#ifdef _WIN32
#include <windows.h>
#endif

#include <ntr/runtime.h>

#include "known_dumps.h"
#include "game.h"
#include "runtime.h"

namespace ntr {

namespace {

namespace fs = std::filesystem;

constexpr size_t kKeptSessions = 20;
constexpr uint64_t kStallMs = 5000;        // watchdog threshold
constexpr uint64_t kSaveBurstFrames = 60;  // backup writes closer than this are one save

// --- shared state ------------------------------------------------------------------------

// Guards the log file, the session record and the history file. Recursive because a
// session line is logged while the session record is held.
std::recursive_mutex g_lock;

struct LogFile {
    FILE* file = nullptr;
    bool resolved = false;  // the path was decided (or the file disabled)
    bool at_line_start = true;
    std::time_t stamp_second = -1;
    char stamp[16] = "";  // "HH:MM:SS" of stamp_second
};
LogFile g_logf;

std::atomic<uint64_t> g_frame{0};
std::atomic<uint64_t> g_last_frame_ms{0};  // 0 until the first frame

fs::path g_logs_root;      // logs/, resolved on first use
std::string g_session_id;  // the session's base file name, decided once

struct SessionRecord {
    bool tracked = false;   // a player's session, reported in history.txt
    bool started = false;   // the start line was written
    bool finished = false;  // the end line was written
    uint64_t begin_ms = 0;
    std::vector<std::pair<std::string, std::string>> facts;  // key/value pairs of the start line
    uint64_t prev_save_frame = 0;
    int saves = 0;
    int states_saved = 0;
    int states_loaded = 0;
    int slow_seconds = 0;
    int hangs = 0;
};
SessionRecord g_rec;

// The input held now and the frame it began on; written out as one range when it changes.
struct PadState {
    uint16_t keys = 0;
    bool touching = false;
    int tx = 0, ty = 0;
    bool operator==(const PadState&) const = default;
};
struct Recorder {
    bool wanted = false;
    FILE* out = nullptr;
    PadState held;
    uint64_t held_from = 0;
};
Recorder g_recorder;

// NTR_INPUT key names, by bit of the runtime's key mask.
const char* const kPadNames[12] = {"A", "B", "SELECT", "START", "RIGHT", "LEFT", "UP", "DOWN", "R", "L", "X", "Y"};

// --- helpers -----------------------------------------------------------------------------

uint64_t steady_ms() {
    auto t = std::chrono::steady_clock::now().time_since_epoch();
    return uint64_t(std::chrono::duration_cast<std::chrono::milliseconds>(t).count());
}

std::string local_time(const char* format) {
    std::time_t now = std::time(nullptr);
    char text[32];
    std::strftime(text, sizeof text, format, std::localtime(&now));
    return text;
}

const fs::path& logs_root() {
    if (g_logs_root.empty()) g_logs_root = logs_dir(host_data_path());
    return g_logs_root;
}

fs::path session_file(const char* folder, const std::string& name, const char* ext) {
    return logs_root() / folder / (name + ext);
}

// Start time of the first call; a "-2", "-3"... suffix when files with that name already
// exist (the game restarted within the same second).
const std::string& session_id() {
    if (!g_session_id.empty()) return g_session_id;
    const std::string base = local_time("%Y-%m-%d_%H-%M-%S");
    std::error_code ec;
    for (int attempt = 1; g_session_id.empty(); ++attempt) {
        std::string candidate = attempt == 1 ? base : base + "-" + std::to_string(attempt);
        bool taken = fs::exists(session_file("sessions", candidate, ".log"), ec) ||
                     fs::exists(session_file("replays", candidate, ".txt"), ec);
        if (!taken) g_session_id = candidate;
    }
    return g_session_id;
}

// Deletes the logs and recordings of all but the kKeptSessions newest sessions (names sort
// by start time).
void prune_old_sessions() {
    std::error_code ec;
    std::vector<std::string> logs;
    for (const fs::directory_entry& entry : fs::directory_iterator(logs_root() / "sessions", ec)) {
        if (entry.path().extension() == ".log") logs.push_back(utf8_string(entry.path().stem()));
    }
    if (logs.size() <= kKeptSessions) return;
    std::sort(logs.begin(), logs.end());
    const std::string cutoff = logs[logs.size() - kKeptSessions];
    std::vector<fs::path> doomed;
    for (const char* folder : {"sessions", "replays"}) {
        for (const fs::directory_entry& entry : fs::directory_iterator(logs_root() / folder, ec)) {
            if (utf8_string(entry.path().stem()) < cutoff) doomed.push_back(entry.path());
        }
    }
    for (const fs::path& path : doomed) fs::remove(path, ec);
}

// The log file, opened on first use (null when disabled or unwritable).
FILE* log_stream() {
    if (g_logf.resolved) return g_logf.file;
    g_logf.resolved = true;
    if (const char* custom = std::getenv("NTR_LOG_FILE")) {
        if (*custom) g_logf.file = open_file(fs::path(custom), "w");
        return g_logf.file;
    }
    std::error_code ec;
    fs::create_directories(logs_root() / "sessions", ec);
    g_logf.file = open_file(session_file("sessions", session_id(), ".log"), "w");
    prune_old_sessions();
    return g_logf.file;
}

// Wall-clock "HH:MM:SS", reformatted only when the second changes.
const char* stamp_now() {
    std::time_t now = std::time(nullptr);
    if (now != g_logf.stamp_second) {
        g_logf.stamp_second = now;
        std::strftime(g_logf.stamp, sizeof g_logf.stamp, "%H:%M:%S", std::localtime(&now));
    }
    return g_logf.stamp;
}

// Appends text to the log file, prefixing each new line with the frame and the time.
void append_to_file(const char* text) {
    FILE* f = log_stream();
    if (!f) return;
    for (; *text; ++text) {
        if (g_logf.at_line_start) std::fprintf(f, "%7llu %s| ", (unsigned long long)g_frame.load(), stamp_now());
        std::fputc(*text, f);
        g_logf.at_line_start = *text == '\n';
    }
    std::fflush(f);
}

void emit(bool terminal, const char* fmt, va_list args) {
    char line[2048];
    std::vsnprintf(line, sizeof line, fmt, args);
    std::lock_guard guard(g_lock);
    if (terminal) std::fputs(line, stderr);
    append_to_file(line);
}

// Appends "<date time>  <session>  <text>" to logs/history.txt.
void append_history(const std::string& text) {
    FILE* f = open_file(logs_root() / "history.txt", "a");
    if (!f) return;
    const std::string when = local_time("%Y-%m-%d %H:%M:%S");
    std::fprintf(f, "%s  %s  %s\n", when.c_str(), session_id().c_str(), text.c_str());
    std::fclose(f);
}

// "v<version>" from sdk/version.txt beside the executable (release builds), else "dev".
std::string build_version() {
    std::string base = host_base_path();
    std::ifstream in(fs_path(base.empty() ? "." : base) / "sdk" / "version.txt");
    std::string line;
    std::getline(in, line);
    while (!line.empty() && std::isspace(uint8_t(line.back()))) line.pop_back();
    if (line.empty()) return "dev";
    return "v" + line;
}

void write_start_line() {
    std::lock_guard guard(g_lock);
    if (g_rec.started) return;
    g_rec.started = true;
    std::string line = "start  " + build_version();
    for (const auto& fact : g_rec.facts) line += "  " + fact.first + ": " + fact.second;
    NTR_LOG("[session] %s\n", line.c_str());
    append_history(line);
}

// Writes the input held since held_from, up to end_frame (exclusive), unless nothing was held.
void flush_input(uint64_t end_frame) {
    Recorder& r = g_recorder;
    if (!r.out || end_frame <= r.held_from) return;
    if (r.held.keys == 0 && !r.held.touching) return;
    std::fprintf(r.out, "%llu-%llu:", (unsigned long long)r.held_from, (unsigned long long)(end_frame - 1));
    const char* sep = "";
    for (int bit = 0; bit < 12; ++bit) {
        if (r.held.keys & (1u << bit)) {
            std::fprintf(r.out, "%s%s", sep, kPadNames[bit]);
            sep = "+";
        }
    }
    if (r.held.touching) std::fprintf(r.out, "%sTOUCH@%d,%d", sep, r.held.tx, r.held.ty);
    std::fputc('\n', r.out);
    std::fflush(r.out);
}

// --- crashes and stalls ------------------------------------------------------------------

void report_fatal(const char* what) {
    // Once: writing the report can itself crash (a damaged heap aborts in malloc), and the lock
    // below is recursive, so a second report would run inside the first and could hang there.
    static std::atomic<bool> reporting{false};
    if (reporting.exchange(true)) return;
    // The process may be in any state: give up if the lock is taken. The lock is never
    // released: the process exits right after.
    if (!g_lock.try_lock()) return;
    char line[160];
    std::snprintf(line, sizeof line, "\n[fatal] %s at frame %llu; the game stopped\n", what,
                  (unsigned long long)g_frame.load());
    std::fputs(line, stderr);
    append_to_file(line);
    debug_dump("fatal");
    flush_input(g_frame.load() + 1);  // the input up to and including the crash frame
    session_end((std::string("crash: ") + what).c_str());
}

const char* signal_label(int sig) {
    switch (sig) {
        case SIGSEGV: return "invalid memory access (SIGSEGV)";
        case SIGILL: return "illegal instruction (SIGILL)";
        case SIGFPE: return "arithmetic error (SIGFPE)";
        default: return "abort (SIGABRT)";
    }
}

void fatal_signal(int sig) {
    report_fatal(signal_label(sig));
    std::_Exit(128 + sig);
}

#ifdef _WIN32
LONG WINAPI fatal_exception(EXCEPTION_POINTERS* info) {
    char what[96];
    std::snprintf(what, sizeof what, "exception %08lX at host address %p", info->ExceptionRecord->ExceptionCode,
                  info->ExceptionRecord->ExceptionAddress);
    report_fatal(what);
    return EXCEPTION_EXECUTE_HANDLER;
}
#endif

void watchdog_loop() {
    bool stalled_before = false;
    for (;;) {
        std::this_thread::sleep_for(std::chrono::seconds(1));
        const uint64_t last = g_last_frame_ms.load();
        if (last == 0) continue;  // no frame yet
        const bool stalled = steady_ms() - last > kStallMs;
        if (stalled && !stalled_before) {
            NTR_LOG("[watchdog] no frame for 5 s after frame %llu: the game may be stuck\n",
                    (unsigned long long)g_frame.load());
            debug_dump("watchdog");
            g_rec.hangs++;
        } else if (!stalled && stalled_before) {
            NTR_LOG("[watchdog] frames are coming again\n");
        }
        stalled_before = stalled;
    }
}

// printf-style appending into a fixed buffer; output past its end is dropped.
struct LineBuilder {
    char text[1024];
    int used = 0;
    template <typename... Args>
    void add(const char* fmt, Args... args) {
        if (used < 0 || size_t(used) >= sizeof text) return;
        used += std::snprintf(text + used, sizeof text - size_t(used), fmt, args...);
    }
};

}  // namespace

// --- logging -----------------------------------------------------------------------------

void log_disable_file() { g_logf.resolved = true; }

void log_printf(const char* fmt, ...) {
    va_list args;
    va_start(args, fmt);
    emit(true, fmt, args);
    va_end(args);
}

void log_detail(const char* fmt, ...) {
    va_list args;
    va_start(args, fmt);
    emit(false, fmt, args);
    va_end(args);
}

void log_close() {
    std::lock_guard guard(g_lock);
    if (g_logf.file) std::fclose(g_logf.file);
    g_logf.file = nullptr;
    g_logf.resolved = true;  // anything logged afterwards goes to the terminal only
}

void diag_init(bool windowed) {
    for (int sig : {SIGSEGV, SIGILL, SIGFPE, SIGABRT}) std::signal(sig, fatal_signal);
#ifdef _WIN32
    SetUnhandledExceptionFilter(fatal_exception);
#endif
    if (windowed) std::thread(watchdog_loop).detach();
}

void diag_frame(uint64_t frame) {
    g_frame = frame;
    g_last_frame_ms = steady_ms();
    // By the first frame the save and the mods are known: the start line can be written.
    if (g_rec.tracked && !g_rec.started) write_start_line();
}

// --- the session record ------------------------------------------------------------------

void session_track() {
    g_rec.tracked = true;
    g_rec.begin_ms = steady_ms();
    session_info("mods", "none");  // replaced by mods_apply when mods are on
}

void session_info(const std::string& key, const std::string& value) {
    std::lock_guard guard(g_lock);
    auto it = std::find_if(g_rec.facts.begin(), g_rec.facts.end(), [&](const auto& f) { return f.first == key; });
    if (it != g_rec.facts.end()) {
        it->second = value;
    } else {
        g_rec.facts.emplace_back(key, value);
    }
}

void session_event(const char* fmt, ...) {
    char text[512];
    va_list args;
    va_start(args, fmt);
    std::vsnprintf(text, sizeof text, fmt, args);
    va_end(args);
    NTR_LOG("[session] %s\n", text);
}

void session_game_saved() {
    // The game writes one save as a burst of backup writes over a few frames.
    const uint64_t frame = g_frame.load();
    const bool continuing = g_rec.saves != 0 && frame - g_rec.prev_save_frame < kSaveBurstFrames;
    g_rec.prev_save_frame = frame;
    if (continuing) return;
    g_rec.saves++;
    session_event("the game saved (%d this session)", g_rec.saves);
}

void session_savestate(bool saved, int slot) {
    if (!saved) {
        g_rec.states_loaded++;
        session_event("savestate loaded from slot %d (the input recording ends here)", slot);
        return;
    }
    g_rec.states_saved++;
    session_event("savestate saved to slot %d", slot);
}

void session_slow_second() { g_rec.slow_seconds++; }

void session_end(const char* reason) {
    std::lock_guard guard(g_lock);
    if (!g_rec.tracked || g_rec.finished) return;
    if (!g_rec.started) write_start_line();
    g_rec.finished = true;
    const uint64_t secs = (steady_ms() - g_rec.begin_ms) / 1000;
    LineBuilder line;
    line.add("end  %lluh%02llum%02llus  %llu frames  reason: %s  game saves: %d", (unsigned long long)(secs / 3600),
             (unsigned long long)(secs / 60 % 60), (unsigned long long)(secs % 60), (unsigned long long)g_frame.load(),
             reason, g_rec.saves);
    if (g_rec.states_saved || g_rec.states_loaded) {
        line.add("  savestates: %d saved, %d loaded", g_rec.states_saved, g_rec.states_loaded);
    }
    if (g_rec.slow_seconds) line.add("  seconds with FPS drops: %d", g_rec.slow_seconds);
    if (g_rec.hangs) line.add("  hangs: %d", g_rec.hangs);
    line.add("  last screen: %s", screen_now().c_str());
    NTR_LOG("[session] %s\n", line.text);
    append_history(line.text);
}

// --- input recording ---------------------------------------------------------------------

void replay_enable() { g_recorder.wanted = true; }

void replay_start(const std::string& rtc_start) {
    Recorder& r = g_recorder;
    if (!r.wanted) return;
    std::error_code ec;
    fs::create_directories(logs_root() / "replays", ec);
    const std::string shown = "logs/replays/" + session_id();
    r.out = open_file(session_file("replays", session_id(), ".txt"), "w");
    if (!r.out) return;
    std::fprintf(r.out, "# Session recording (input per frame, NTR_INPUT syntax).\n");
    std::fprintf(r.out, "# Replay: NTR_REPLAY=%s.txt NTR_SAVE=<copy of %s.sav> " NTR_FILE_STEM "\n", shown.c_str(),
                 shown.c_str());
    std::fprintf(r.out, "# rtc %s\n", rtc_start.c_str());
    std::fflush(r.out);
}

void replay_initial_save(const std::vector<uint8_t>& data, bool existed) {
    Recorder& r = g_recorder;
    if (!r.out) return;
    const std::string what = existed ? session_id() + ".sav" : std::string("none (new game)");
    std::fprintf(r.out, "# save %s\n", what.c_str());
    std::fflush(r.out);
    if (!existed) return;
    std::ofstream copy(session_file("replays", session_id(), ".sav"), std::ios::binary);
    copy.write(reinterpret_cast<const char*>(data.data()), std::streamsize(data.size()));
}

void replay_record(uint64_t frame, uint16_t keys, bool touch, int x, int y) {
    Recorder& r = g_recorder;
    if (!r.out) return;
    PadState now;
    now.keys = keys;
    now.touching = touch;
    if (touch) {
        now.tx = x;
        now.ty = y;
    }
    if (now == r.held) return;
    flush_input(frame);
    r.held = now;
    r.held_from = frame;
}

void replay_finish(uint64_t frame) {
    Recorder& r = g_recorder;
    if (!r.out) return;
    flush_input(frame + 1);
    std::fclose(r.out);
    r.out = nullptr;
}

// --- state dump --------------------------------------------------------------------------

void debug_dump(const char* reason) {
    const uint8_t* io = memory().io.data();
    auto h = [io](uint32_t at) { return uint32_t(io[at] | io[at + 1] << 8); };
    auto w = [io](uint32_t at) { return load32(io + at); };
    NTR_LOG("[dump] %s, frame %llu, cycle %llu\n", reason, (unsigned long long)g_frame.load(),
            (unsigned long long)now_cycles());
    NTR_LOG("[dump] DISPCNT A %08X B %08X  MASTER_BRIGHT A %04X B %04X  POWCNT1 %04X\n", w(0x000), w(0x1000),
            h(0x06C), h(0x106C), h(0x304));
    NTR_LOG("[dump] BLDCNT A %04X B %04X  BLDALPHA A %04X B %04X  BLDY A %02X B %02X\n", h(0x050), h(0x1050), h(0x052),
            h(0x1052), io[0x054], io[0x1054]);
    NTR_LOG("[dump] VRAMCNT A-I %02X %02X %02X %02X %02X %02X %02X %02X %02X  DISP3DCNT %04X  IME %u IE %08X IF %08X\n",
            io[0x240], io[0x241], io[0x242], io[0x243], io[0x244], io[0x245], io[0x246], io[0x248], io[0x249], h(0x060),
            io[0x208] & 1, w(0x210), w(0x214));
    NTR_LOG("[dump] BG0-3CNT A %04X %04X %04X %04X B %04X %04X %04X %04X\n", h(0x008), h(0x00A), h(0x00C), h(0x00E),
            h(0x1008), h(0x100A), h(0x100C), h(0x100E));
    NTR_LOG("[dump] active overlays: %s\n", overlay_active_list().c_str());

    // NitroSDK OSThreadInfo, pointed to from 0x01FF81AC: +4 the running thread, +8 the head
    // of the thread list (next link at +0x68). A thread's state is the u16 at +0x64:
    // 0 waiting, 1 ready, anything else terminated.
    if (const uint32_t thread_info = rd32(0x01FF81AC)) {
        NTR_LOG("[dump] game task %u, current thread %08X\n", rd32(NTR_TASK_CURRENT), rd32(thread_info + 4));
        std::string list;
        uint32_t t = rd32(thread_info + 8);
        for (int count = 0; t != 0 && count < 32; ++count, t = rd32(t + 0x68)) {
            const uint16_t state = rd16(t + 0x64);
            const char* name = state == 1 ? "ready" : state == 0 ? "waiting" : "ended";
            char item[32];
            std::snprintf(item, sizeof item, " %08X:%s", t, name);
            list += item;
        }
        NTR_LOG("[dump] threads:%s\n", list.c_str());
    }
#ifdef NTR_OS_HEAP_INFO
    // NitroSDK OSHeapInfo of the main arena: +0 current heap, +4 heap count, +8/+0xC arena
    // start/end, +0x10 pointer to the heap descriptors (12 bytes: size, negative when unused;
    // free list; allocated list). Each cell: +0 prev, +4 next, +8 size including its header.
    if (const uint32_t heap_info = rd32(NTR_OS_HEAP_INFO)) {
        std::string summary;
        const int32_t heap_count = int32_t(rd32(heap_info + 4));
        for (int32_t heap = 0; heap < heap_count && heap < 16; ++heap) {
            const uint32_t desc = rd32(heap_info + 0x10) + 12 * uint32_t(heap);
            if (int32_t(rd32(desc)) < 0) continue;
            uint32_t free_bytes = 0, biggest = 0, used_bytes = 0;
            uint32_t cell = rd32(desc + 4);
            for (int guard = 0; cell != 0 && guard < 100000; ++guard, cell = rd32(cell + 4)) {
                const uint32_t size = rd32(cell + 8);
                free_bytes += size;
                biggest = std::max(biggest, size);
            }
            cell = rd32(desc + 8);
            for (int guard = 0; cell != 0 && guard < 100000; ++guard, cell = rd32(cell + 4)) used_bytes += rd32(cell + 8);
            char item[96];
            std::snprintf(item, sizeof item, " #%d%s size %u used %u free %u largest %u", heap,
                          uint32_t(heap) == rd32(heap_info) ? "*" : "", rd32(desc), used_bytes, free_bytes, biggest);
            summary += item;
        }
        NTR_LOG("[dump] main arena heaps (arena %08X-%08X):%s\n", rd32(heap_info + 8), rd32(heap_info + 0xC),
                summary.c_str());
    }
#endif
}

}  // namespace ntr
