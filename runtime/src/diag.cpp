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
#include <cerrno>
#include <chrono>
#include <condition_variable>
#include <csignal>
#include <cstdarg>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <filesystem>
#include <mutex>
#include <thread>
#include <utility>

#ifdef _WIN32
#include <io.h>
#include <windows.h>
#else
#include <signal.h>
#if defined(__linux__)
#include <ucontext.h>
#endif
#include <unistd.h>
#endif

#if __has_include(<SDL3/SDL_stdinc.h>)
#include <SDL3/SDL_stdinc.h>
#endif

#include <ntr/runtime.h>

#include "known_dumps.h"
#include "game.h"
#include "runtime.h"
#if __has_include("build_commit.h")
#include "build_commit.h"  // NTR_BUILD_COMMIT: written into the kit by tools/release.py
#endif

namespace ntr {

namespace {

namespace fs = std::filesystem;

constexpr size_t kKeptSessions = 20;
constexpr uint64_t kStallMs = 5000;            // watchdog threshold
constexpr uint64_t kSaveBurstFrames = 60;      // backup writes closer than this are one save
constexpr uint64_t kDefaultLogFileLimit = 16u << 20;  // 16 MiB safety ceiling per session log

// --- shared state ------------------------------------------------------------------------

// Guards the log file, the session record and the history file. Recursive because a
// session line is logged while the session record is held.
std::recursive_mutex g_lock;

struct LogFile {
    FILE* file = nullptr;
    bool resolved = false;  // the path was decided (or the file disabled)
    bool at_line_start = true;
    bool capped = false;    // size ceiling reached; further file output is paused
    uint64_t bytes_written = 0;
    uint64_t max_bytes = kDefaultLogFileLimit;
    std::time_t stamp_second = -1;
    char stamp[16] = "";  // "HH:MM:SS" of stamp_second
};
LogFile g_logf;

std::atomic<uint64_t> g_frame{0};
std::atomic<uint64_t> g_last_frame_ms{0};  // 0 until the first frame
std::atomic<int> g_log_fd{-1};             // raw log fd for async-signal-safe crash output

// Async-signal-safe termination request set by SIGINT / SIGTERM handlers.
volatile std::sig_atomic_t g_term_requested = 0;
volatile std::sig_atomic_t g_term_signal = 0;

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
    int area = -1;  // clicked on a page of the window (ntr/native_page.h)
    bool operator==(const PadState&) const = default;
};
struct Recorder {
    bool wanted = false;
    FILE* out = nullptr;
    PadState held;
    uint64_t held_from = 0;
    int zoom = 100;  // video.camera_zoom as last written
};
Recorder g_recorder;

// NTR_INPUT key names, by bit of the runtime's key mask.
const char* const kPadNames[12] = {"A", "B", "SELECT", "START", "RIGHT", "LEFT", "UP", "DOWN", "R", "L", "X", "Y"};

// --- helpers -----------------------------------------------------------------------------

uint64_t steady_ms() {
    auto t = std::chrono::steady_clock::now().time_since_epoch();
    return uint64_t(std::chrono::duration_cast<std::chrono::milliseconds>(t).count());
}

bool to_local_time(std::time_t when, std::tm& out) {
#ifdef _WIN32
    return localtime_s(&out, &when) == 0;
#else
    return localtime_r(&when, &out) != nullptr;
#endif
}

std::string local_time(const char* format) {
    const std::time_t now = std::time(nullptr);
    std::tm tm{};
    char text[32] = "";
    if (!to_local_time(now, tm) || std::strftime(text, sizeof text, format, &tm) == 0) return "0000-00-00_00-00-00";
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

// Reads an environment variable in UTF-8 (distinguishing unset from empty).
bool env_utf8(const char* name, std::string& out) {
#if __has_include(<SDL3/SDL_stdinc.h>)
    if (const char* v = SDL_getenv(name)) {
        out = v;
        return true;
    }
    return false;
#elif defined(_WIN32)
    const std::wstring wname(name, name + std::strlen(name));
    SetLastError(0);
    const DWORD needed = GetEnvironmentVariableW(wname.c_str(), nullptr, 0);
    if (needed == 0) {
        if (GetLastError() == ERROR_ENVVAR_NOT_FOUND) return false;
        out.clear();
        return true;
    }
    std::wstring wide(needed, L'\0');
    const DWORD len = GetEnvironmentVariableW(wname.c_str(), wide.data(), needed);
    const int bytes = WideCharToMultiByte(CP_UTF8, 0, wide.data(), int(len), nullptr, 0, nullptr, nullptr);
    out.assign(bytes > 0 ? size_t(bytes) : 0, '\0');
    if (bytes > 0) WideCharToMultiByte(CP_UTF8, 0, wide.data(), int(len), out.data(), bytes, nullptr, nullptr);
    return true;
#else
    if (const char* v = std::getenv(name)) {
        out = v;
        return true;
    }
    return false;
#endif
}

// The log file, opened on first use (null when disabled or unwritable).
FILE* log_stream() {
    if (g_logf.resolved) return g_logf.file;
    g_logf.resolved = true;
    if (const char* limit = std::getenv("NTR_LOG_MAX_BYTES");
        limit && std::isdigit(static_cast<unsigned char>(limit[0]))) {
        char* end = nullptr;
        errno = 0;
        const unsigned long long parsed = std::strtoull(limit, &end, 10);
        if (errno == 0 && end != limit && *end == '\0' && parsed > 0) g_logf.max_bytes = uint64_t(parsed);
    }
    std::string custom;
    if (env_utf8("NTR_LOG_FILE", custom)) {
        if (!custom.empty()) g_logf.file = open_file(fs_path(custom), "w");
        if (g_logf.file) {
#ifdef _WIN32
            g_log_fd.store(_fileno(g_logf.file), std::memory_order_release);
#else
            g_log_fd.store(fileno(g_logf.file), std::memory_order_release);
#endif
        }
        return g_logf.file;
    }
    std::error_code ec;
    fs::create_directories(logs_root() / "sessions", ec);
    g_logf.file = open_file(session_file("sessions", session_id(), ".log"), "w");
    if (g_logf.file) {
#ifdef _WIN32
        g_log_fd.store(_fileno(g_logf.file), std::memory_order_release);
#else
        g_log_fd.store(fileno(g_logf.file), std::memory_order_release);
#endif
    }
    prune_old_sessions();
    return g_logf.file;
}

// Wall-clock "HH:MM:SS", reformatted only when the second changes.
const char* stamp_now() {
    const std::time_t now = std::time(nullptr);
    if (now != g_logf.stamp_second) {
        g_logf.stamp_second = now;
        std::tm tm{};
        if (!to_local_time(now, tm) || std::strftime(g_logf.stamp, sizeof g_logf.stamp, "%H:%M:%S", &tm) == 0) {
            std::snprintf(g_logf.stamp, sizeof g_logf.stamp, "00:00:00");
        }
    }
    return g_logf.stamp;
}

// Writes text to the log file, prefixing each new line with the frame and the time.
void write_to_file(FILE* f, const char* text) {
    // Write each line in one call instead of locking libc's FILE for every
    // byte. The outer log mutex, prefixes, partial lines and per-message
    // flushing are preserved (including immediately before a fatal signal).
    while (*text) {
        if (g_logf.at_line_start) {
            const int n = std::fprintf(f, "%7llu %s| ", (unsigned long long)g_frame.load(), stamp_now());
            if (n > 0) g_logf.bytes_written += uint64_t(n);
        }
        const char* newline = std::strchr(text, '\n');
        const size_t count = newline ? size_t(newline - text + 1) : std::strlen(text);
        g_logf.bytes_written += std::fwrite(text, 1, count, f);
        text += count;
        g_logf.at_line_start = newline != nullptr;
    }
}

// Appends text to the log file until the per-session size limit is reached.
void append_to_file(const char* text) {
    FILE* f = log_stream();
    if (!f || g_logf.capped) return;
    if (g_logf.max_bytes > 0 && g_logf.bytes_written >= g_logf.max_bytes) {
        g_logf.capped = true;
        if (!g_logf.at_line_start) {
            if (std::fputc('\n', f) != EOF) g_logf.bytes_written++;
            g_logf.at_line_start = true;
        }
        char notice[128];
        std::snprintf(notice, sizeof notice,
                      "[log] session log file limit (%llu bytes) reached; further file output paused\n",
                      (unsigned long long)g_logf.max_bytes);
        write_to_file(f, notice);
        std::fflush(f);
        return;
    }
    write_to_file(f, text);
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

// "v<version>" from sdk/version.txt beside the executable, else from the kit it was built from,
// else "dev"; then the engine's commit when the kit gives it: "v0.4.0 (1a2b3c4d)".
std::string build_version() {
    std::string base = host_base_path();
    std::string line;
    if (FILE* in = open_file(fs_path(base.empty() ? "." : base) / "sdk" / "version.txt", "r")) {
        char buf[128] = {};
        if (std::fgets(buf, sizeof buf, in)) line = buf;
        std::fclose(in);
    }
    while (!line.empty() && std::isspace(uint8_t(line.back()))) line.pop_back();
#ifdef NTR_BUILD_COMMIT
#ifdef NTR_ENGINE_VERSION
    if (line.empty()) line = NTR_ENGINE_VERSION;
#endif
    return (line.empty() ? std::string("dev") : "v" + line) + " (" NTR_BUILD_COMMIT ")";
#else
    return line.empty() ? std::string("dev") : "v" + line;
#endif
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
    if (r.held.keys == 0 && !r.held.touching && r.held.area < 0) return;
    std::fprintf(r.out, "%llu-%llu:", (unsigned long long)r.held_from, (unsigned long long)(end_frame - 1));
    const char* sep = "";
    for (int bit = 0; bit < 12; ++bit) {
        if (r.held.keys & (1u << bit)) {
            std::fprintf(r.out, "%s%s", sep, kPadNames[bit]);
            sep = "+";
        }
    }
    if (r.held.touching) {
        std::fprintf(r.out, "%sTOUCH@%d,%d", sep, r.held.tx, r.held.ty);
        sep = "+";
    }
    if (r.held.area >= 0) std::fprintf(r.out, "%sPAGE@%d", sep, r.held.area);
    std::fputc('\n', r.out);
    std::fflush(r.out);
}

// --- crashes, termination signals, and stalls --------------------------------------------

void write_raw_fd(int fd, const char* data, size_t len) {
    size_t off = 0;
    while (off < len) {
#ifdef _WIN32
        const int written = _write(fd, data + off, unsigned(len - off));
        if (written <= 0) break;
        off += size_t(written);
#else
        const ssize_t written = ::write(fd, data + off, len - off);
        if (written < 0) {
            if (errno == EINTR) continue;
            break;
        }
        if (written == 0) break;
        off += size_t(written);
#endif
    }
}

void append_cstr(char* buf, size_t cap, size_t& pos, const char* text) {
    if (!text) return;
    while (*text && pos + 1 < cap) buf[pos++] = *text++;
    buf[pos] = '\0';
}

void append_u64(char* buf, size_t cap, size_t& pos, uint64_t value) {
    char digits[24];
    size_t n = 0;
    do {
        digits[n++] = char('0' + (value % 10));
        value /= 10;
    } while (value != 0 && n < sizeof digits);
    while (n > 0 && pos + 1 < cap) buf[pos++] = digits[--n];
    buf[pos] = '\0';
}

void append_hex(char* buf, size_t cap, size_t& pos, uint64_t value, int min_digits) {
    static const char kHex[] = "0123456789ABCDEF";
    char digits[16];
    int n = 0;
    do {
        digits[n++] = kHex[value & 0xFu];
        value >>= 4;
    } while ((value != 0 || n < min_digits) && n < 16);
    while (n > 0 && pos + 1 < cap) buf[pos++] = digits[--n];
    buf[pos] = '\0';
}

// What the crash report knows of the code and the stacks (diag_describe_code).
CodeMap g_code;

void fatal_write(const char* line, size_t len) {
#ifdef _WIN32
    write_raw_fd(2, line, len);
#else
    write_raw_fd(STDERR_FILENO, line, len);
#endif
    const int fd = g_log_fd.load(std::memory_order_relaxed);
    if (fd >= 0) write_raw_fd(fd, line, len);
}

// The game's routine whose recompiled code holds this host address; false outside of them.
bool describe_code(uintptr_t pc, char* buf, size_t cap, size_t& pos) {
    uintptr_t best = 0, last = 0;
    const ModuleEntry* module = nullptr;
    uint32_t addr = 0;
    for (size_t m = 0; m < g_code.count; ++m) {
        for (uint32_t i = 0; i < g_code.modules[m].count; ++i) {
            const uintptr_t fn = reinterpret_cast<uintptr_t>(g_code.modules[m].funcs[i].fn);
            last = std::max(last, fn);
            if (fn <= pc && fn > best) best = fn, module = &g_code.modules[m], addr = g_code.modules[m].funcs[i].addr;
        }
    }
    // Past the last routine comes the engine's own code; no routine is that long before the others.
    if (!module || pc > last + 0x1000 || pc - best > 0x40000) return false;
    append_cstr(buf, cap, pos, module->name);
    append_cstr(buf, cap, pos, " ");
    append_hex(buf, cap, pos, addr, 8);
    append_cstr(buf, cap, pos, "+0x");
    append_hex(buf, cap, pos, pc - best, 1);
    return true;
}

// Crash notice: no locks, no heap allocations, no stdio. `pc`, `sp`: where it stopped, 0 when unknown.
void report_fatal_async_safe(const char* what, uintptr_t pc = 0, uintptr_t sp = 0) {
    static volatile std::sig_atomic_t reporting = 0;
    if (reporting) return;
    reporting = 1;
    char line[192];
    size_t pos = 0;
    line[0] = '\0';
    append_cstr(line, sizeof line, pos, "\n[fatal] ");
    append_cstr(line, sizeof line, pos, what);
    append_cstr(line, sizeof line, pos, " at frame ");
    append_u64(line, sizeof line, pos, g_frame.load(std::memory_order_relaxed));
    append_cstr(line, sizeof line, pos, "; the game stopped\n");
    fatal_write(line, pos);
    if (pc) {
        pos = 0;
        append_cstr(line, sizeof line, pos, "[fatal]   in ");
        if (!describe_code(pc, line, sizeof line, pos)) {
            append_cstr(line, sizeof line, pos, "the engine or a library, host address 0x");
            append_hex(line, sizeof line, pos, pc, 1);
        }
        append_cstr(line, sizeof line, pos, "\n");
        fatal_write(line, pos);
    }
    // The game's routines whose return addresses are on the stack, the nearest first: who called,
    // among a few left by earlier calls.
    const uintptr_t top = g_code.stack_top ? g_code.stack_top(sp) : 0;
    uintptr_t before = pc;
    int shown = 0;
    for (uintptr_t at = (sp + 7) & ~uintptr_t(7); sp && at + 8 <= top && at < sp + 0x8000 && shown < 16; at += 8) {
        const uintptr_t word = *reinterpret_cast<const uintptr_t*>(at);
        if (word == before) continue;
        pos = 0;
        append_cstr(line, sizeof line, pos, "[fatal]   on the stack: ");
        if (!describe_code(word, line, sizeof line, pos)) continue;
        append_cstr(line, sizeof line, pos, "\n");
        fatal_write(line, pos);
        before = word;
        ++shown;
    }
}

// The closing line of a crashed session, after its report: gives up rather than wait for a lock.
void session_crashed() {
    std::unique_lock lock(g_lock, std::defer_lock);
    for (int i = 0; i < 50 && !lock.try_lock(); ++i) std::this_thread::sleep_for(std::chrono::milliseconds(10));
    if (lock.owns_lock()) session_end("crashed");
}

const char* signal_label(int sig) {
    switch (sig) {
        case SIGSEGV: return "invalid memory access (SIGSEGV)";
#ifndef _WIN32
        case SIGBUS: return "invalid memory access (SIGBUS)";
#endif
        case SIGILL: return "illegal instruction (SIGILL)";
        case SIGFPE: return "arithmetic fault (SIGFPE)";
        default: return "abort (SIGABRT)";
    }
}

#ifdef _WIN32
void fatal_signal(int sig) {
    char here = 0;
    report_fatal_async_safe(signal_label(sig), 0, reinterpret_cast<uintptr_t>(&here));
    session_crashed();
    std::_Exit(128 + sig);
}
#else
void fatal_signal(int sig, siginfo_t*, void* context) {
    uintptr_t pc = 0, sp = 0;
#if defined(__linux__) && defined(__x86_64__)
    const auto& regs = static_cast<ucontext_t*>(context)->uc_mcontext.gregs;
    pc = uintptr_t(regs[REG_RIP]), sp = uintptr_t(regs[REG_RSP]);
#elif defined(__linux__) && defined(__aarch64__)
    const auto& regs = static_cast<ucontext_t*>(context)->uc_mcontext;
    pc = uintptr_t(regs.pc), sp = uintptr_t(regs.sp);
#else
    (void)context;
#endif
    report_fatal_async_safe(signal_label(sig), pc, sp);
    // The closing line is not async-signal-safe: were it to wait for a lock of this thread, the alarm ends the process.
    std::signal(SIGALRM, SIG_DFL);
    alarm(2);
    session_crashed();
    _exit(128 + sig);
}

void install_fatal_signal(int sig) {
    struct sigaction sa{};
    sa.sa_sigaction = fatal_signal;
    sigemptyset(&sa.sa_mask);
    sa.sa_flags = SA_SIGINFO | SA_RESETHAND;
    sigaction(sig, &sa, nullptr);
}
#endif

void termination_signal(int sig) {
    g_term_signal = sig;
    g_term_requested = 1;
}

void install_signal(int sig, void (*handler)(int), bool reset_on_hit) {
#ifdef _WIN32
    (void)reset_on_hit;
    std::signal(sig, handler);
#else
    struct sigaction sa{};
    sa.sa_handler = handler;
    sigemptyset(&sa.sa_mask);
    sa.sa_flags = reset_on_hit ? SA_RESETHAND : 0;
    sigaction(sig, &sa, nullptr);
#endif
}

#ifdef _WIN32
LONG WINAPI fatal_exception(EXCEPTION_POINTERS* info) {
    char what[160];
    size_t pos = 0;
    what[0] = '\0';
    append_cstr(what, sizeof what, pos, "exception ");
    append_hex(what, sizeof what, pos, info->ExceptionRecord->ExceptionCode, 8);
    append_cstr(what, sizeof what, pos, " at host address 0x");
    append_hex(what, sizeof what, pos, reinterpret_cast<uintptr_t>(info->ExceptionRecord->ExceptionAddress), 1);
    if (info->ExceptionRecord->ExceptionCode == EXCEPTION_ACCESS_VIOLATION && info->ExceptionRecord->NumberParameters >= 2) {
        const ULONG_PTR kind = info->ExceptionRecord->ExceptionInformation[0];
        append_cstr(what, sizeof what, pos, kind == 0 ? " reading 0x" : kind == 1 ? " writing 0x" : " executing 0x");
        append_hex(what, sizeof what, pos, info->ExceptionRecord->ExceptionInformation[1], 1);
    }
    const DWORD code = info->ExceptionRecord->ExceptionCode;
    static std::atomic<DWORD> reporter{0};
    DWORD nobody = 0;
    if (!reporter.compare_exchange_strong(nobody, GetCurrentThreadId())) {
        if (nobody == GetCurrentThreadId()) TerminateProcess(GetCurrentProcess(), code);  // the report itself failed
        Sleep(INFINITE);  // another thread's report is being written
    }
#if defined(_M_X64) || defined(__x86_64__)
    report_fatal_async_safe(what, info->ContextRecord->Rip, info->ContextRecord->Rsp);
#else
    report_fatal_async_safe(what);
#endif
    session_crashed();
    TerminateProcess(GetCurrentProcess(), code);  // the launcher reads why in the exit code
    return EXCEPTION_EXECUTE_HANDLER;
}
#endif

// Joinable stall watchdog: wakes immediately on shutdown via condition variable so it never
// outlives static destructors at process exit.
struct Watchdog {
    std::mutex mutex;
    std::condition_variable cv;
    bool stop = false;
    std::thread worker;

    ~Watchdog() { shutdown(); }

    void start() {
        std::lock_guard lock(mutex);
        if (worker.joinable()) return;
        stop = false;
        worker = std::thread([this] { run(); });
    }

    void shutdown() {
        std::thread to_join;
        {
            std::lock_guard lock(mutex);
            stop = true;
            if (worker.joinable() && worker.get_id() != std::this_thread::get_id()) {
                to_join = std::move(worker);
            }
        }
        cv.notify_all();
        if (to_join.joinable()) to_join.join();
    }

    void run() {
        bool stalled_before = false;
        uint64_t looked = steady_ms(), awake = 0;
        std::unique_lock lock(mutex);
        while (!stop) {
            if (cv.wait_for(lock, std::chrono::seconds(1), [this] { return stop; })) break;
            lock.unlock();
            // This thread did not run either: the computer slept. The frames have a full delay to come back.
            const uint64_t now = steady_ms(), away = now - std::exchange(looked, now);
            if (away > kStallMs) {
                awake = now;
                NTR_LOG("[host] the computer slept, or the program was stopped, for %llu s\n", (unsigned long long)(away / 1000));
            }
            const uint64_t last = g_last_frame_ms.load(std::memory_order_acquire);
            if (last != 0) {
                const bool stalled = now > std::max(last, awake) + kStallMs;
                if (stalled && !stalled_before) {
                    NTR_LOG("[watchdog] no frame for 5 s after frame %llu: the game may be stuck\n",
                            (unsigned long long)g_frame.load(std::memory_order_acquire));
                    debug_dump("watchdog");
                    {
                        std::lock_guard rec_guard(g_lock);
                        g_rec.hangs++;
                    }
                } else if (!stalled && stalled_before) {
                    NTR_LOG("[watchdog] frames are coming again\n");
                }
                stalled_before = stalled;
            }
            lock.lock();
        }
    }
};

Watchdog& watchdog() {
    static Watchdog wd;
    return wd;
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
    diag_shutdown();
    std::lock_guard guard(g_lock);
    g_log_fd.store(-1, std::memory_order_release);
    if (g_logf.file) std::fclose(g_logf.file);
    g_logf.file = nullptr;
    g_logf.resolved = true;  // anything logged afterwards goes to the terminal only
}

void diag_install_termination_handlers() {
    install_signal(SIGINT, termination_signal, false);
    install_signal(SIGTERM, termination_signal, false);
}

void diag_request_termination(int sig) {
    g_term_signal = sig;
    g_term_requested = 1;
}

bool diag_termination_requested() { return g_term_requested != 0; }

int diag_termination_signal() { return int(g_term_signal); }

void diag_clear_termination() {
    g_term_requested = 0;
    g_term_signal = 0;
}

void diag_init(bool windowed) {
#ifdef _WIN32
    // The other faults are exceptions there: a signal handler of the C library would hide where they are.
    install_signal(SIGABRT, fatal_signal, true);
#else
    for (int sig : {SIGSEGV, SIGBUS, SIGILL, SIGFPE, SIGABRT}) install_fatal_signal(sig);
#endif
    diag_install_termination_handlers();
#ifdef _WIN32
    SetUnhandledExceptionFilter(fatal_exception);
#endif
    if (windowed) watchdog().start();
}

void diag_describe_code(const CodeMap& code) { g_code = code; }

#ifdef _WIN32
void diag_fatal_exception(void* exception, void* context) {
    EXCEPTION_POINTERS info{static_cast<EXCEPTION_RECORD*>(exception), static_cast<CONTEXT*>(context)};
    fatal_exception(&info);
}
#endif

void diag_shutdown() { watchdog().shutdown(); }

void diag_frame(uint64_t frame) {
    g_frame.store(frame, std::memory_order_release);
    g_last_frame_ms.store(steady_ms(), std::memory_order_release);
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

void replay_zoom(uint64_t frame, int percent) {
    Recorder& r = g_recorder;
    if (!r.out || percent == r.zoom) return;
    r.zoom = percent;
    std::fprintf(r.out, "# zoom %llu %d\n", (unsigned long long)frame, percent);
}

void replay_initial_save(const std::vector<uint8_t>& data, bool existed) {
    Recorder& r = g_recorder;
    if (!r.out) return;
    const std::string what = existed ? session_id() + ".sav" : std::string("none (new game)");
    std::fprintf(r.out, "# save %s\n", what.c_str());
    std::fflush(r.out);
    if (!existed) return;
    if (FILE* copy = open_file(session_file("replays", session_id(), ".sav"), "wb")) {
        if (!data.empty()) std::fwrite(data.data(), 1, data.size(), copy);
        std::fclose(copy);
    }
}

void replay_record(uint64_t frame, uint16_t keys, bool touch, int x, int y, int area) {
    Recorder& r = g_recorder;
    if (!r.out) return;
    PadState now;
    now.keys = keys;
    now.touching = touch;
    now.area = area;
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

    // NitroSDK OSThreadInfo, pointed to from NTR_ITCM_THREAD_INFO_POOL: +4 the running thread,
    // +8 the head of the thread list (next link at +0x68). A thread's state is the u16 at +0x64:
    // 0 waiting, 1 ready, anything else terminated.
#ifndef NTR_ITCM_THREAD_INFO_POOL
#define NTR_ITCM_THREAD_INFO_POOL 0x01FF81ACu
#endif
    if (const uint32_t thread_info = rd32(NTR_ITCM_THREAD_INFO_POOL)) {
        const uint32_t task_id = NTR_TASK_CURRENT != 0u ? rd32(NTR_TASK_CURRENT) : 0u;
        NTR_LOG("[dump] game task %u, current thread %08X\n", task_id, rd32(thread_info + 4));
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
