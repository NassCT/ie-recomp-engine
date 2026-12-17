// Debugging aids around guest function entries. The generated code calls trace_enter()
// on every function entry only when it was built with NTR_TRACE; the rest of the runtime
// can always ask for the history (trace_dump_ring, trace_last).
//
// Environment variables:
//   NTR_TRACE_AT=hex        the first entry of that function prints the recent history,
//                           the registers and 64 words of the stack
//   NTR_TRACE_LOG=hex,...   one line per entry of these functions: frame, caller (lr), r0-r3
//   NTR_TRACE_FROM=frame    both of the above stay silent before that frame
//   NTR_PROFILE=first-last  counts entries per function over frames [first, last) and prints
//                           the table, most frequent first, when frame `last` starts
//   NTR_COVERAGE=path       at exit, every function entered, one per line: the overlay
//                           mapped at its address (-1 for the main program) and the address,
//                           so overlays sharing addresses stay apart (tools/coverage.py)
//
// SIGINT and SIGTERM set an async-signal-safe termination flag (diag.cpp) so the main loop
// can flush saves and shut down cleanly without calling non-signal-safe routines in a handler.
#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>

#if __has_include(<SDL3/SDL_stdinc.h>)
#include <SDL3/SDL_stdinc.h>
#define NTR_TRACE_GETENV(name) SDL_getenv(name)
#else
#define NTR_TRACE_GETENV(name) std::getenv(name)
#endif

#include "runtime.h"

namespace ntr {

namespace {

// --- history of entered functions ---------------------------------------------------------

constexpr uint32_t kHistorySize = 256;
uint32_t g_history[kHistorySize];
uint64_t g_entries = 0;  // total entries since boot; entry n lives in slot n % kHistorySize

uint64_t history_length() { return std::min<uint64_t>(g_entries, kHistorySize); }

void print_history_lines() {
    for (uint64_t n = g_entries - history_length(); n < g_entries; ++n) NTR_LOG("  %08X\n", g_history[n % kHistorySize]);
}

void print_registers() {
    const Cpu& state = cpu();
    for (int reg = 0; reg < 16; ++reg) {
        const char* end = (reg & 3) == 3 ? "\n" : "";
        NTR_LOG("  r%-2d %08X%s", reg, state.r[reg], end);
    }
}

// --- NTR_TRACE_AT / NTR_TRACE_LOG ---------------------------------------------------------

uint32_t g_break_addr = 0;     // cleared once reported
uint64_t g_quiet_until = 0;    // NTR_TRACE_FROM
uint64_t g_current_frame = 0;  // as given to trace_frame
std::vector<uint32_t> g_watched;

void report_break(uint32_t addr) {
    g_break_addr = 0;
    NTR_LOG("[trace] %08X entered (NTR_TRACE_AT)\n", addr);
    trace_dump_ring();
    print_registers();
    const uint32_t sp = cpu().r[13];
    NTR_LOG("[trace] stack from %08X:\n", sp);
    for (uint32_t word = 0; word < 64; ++word) {
        const char* end = (word & 7) == 7 ? "\n" : "";
        NTR_LOG("  %08X%s", rd32(sp + word * 4), end);
    }
}

void report_watched(uint32_t addr) {
    const Cpu& state = cpu();
    NTR_LOG("[trace] frame %llu %08X from %08X r0 %08X r1 %08X r2 %08X r3 %08X\n",
            (unsigned long long)g_current_frame, addr, state.r[14], state.r[0], state.r[1], state.r[2], state.r[3]);
}

// Hex addresses separated by commas; parsing stops at the first thing that is not one.
void parse_watch_list(const char* text) {
    const char* cursor = text;
    while (*cursor) {
        char* after = nullptr;
        const unsigned long value = std::strtoul(cursor, &after, 16);
        if (after == cursor) break;
        g_watched.push_back(uint32_t(value));
        cursor = (*after == ',') ? after + 1 : after;
    }
}

// --- NTR_PROFILE --------------------------------------------------------------------------

unsigned long long g_window_begin = 0, g_window_end = 0;  // g_window_end 0: off
bool g_counting = false;
std::unordered_map<uint32_t, uint64_t> g_calls;

void print_call_counts() {
    std::vector<std::pair<uint32_t, uint64_t>> table(g_calls.begin(), g_calls.end());
    std::sort(table.begin(), table.end(),
              [](const std::pair<uint32_t, uint64_t>& x, const std::pair<uint32_t, uint64_t>& y) {
                  return x.second > y.second;
              });
    NTR_LOG("[profile] frames %llu-%llu, %zu functions:\n", g_window_begin, g_window_end, table.size());
    // The whole table: the functions called a handful of times are often the interesting ones.
    for (const auto& [addr, calls] : table) NTR_LOG("  %08X %llu\n", addr, (unsigned long long)calls);
}

// --- NTR_COVERAGE -------------------------------------------------------------------------

std::string g_coverage_file;
std::unordered_set<uint64_t> g_seen;  // (overlay + 1) << 32 | address

uint64_t coverage_key(uint32_t addr) { return uint64_t(overlay_at(addr) + 1) << 32 | addr; }

void save_coverage() {
    if (g_coverage_file.empty()) return;
    FILE* out = open_file(fs_path(g_coverage_file), "w");
    if (!out) return;
    std::vector<uint64_t> sorted(g_seen.begin(), g_seen.end());
    std::sort(sorted.begin(), sorted.end());
    for (const uint64_t key : sorted) std::fprintf(out, "%d %08X\n", int(key >> 32) - 1, uint32_t(key));
    std::fclose(out);
    NTR_LOG("[coverage] %zu functions written to %s\n", sorted.size(), g_coverage_file.c_str());
}

bool g_dumped_on_termination = false;

}  // namespace

void trace_enter(uint32_t addr) {
    g_history[g_entries % kHistorySize] = addr;
    ++g_entries;
    const bool past_start = g_current_frame >= g_quiet_until;
    if (addr == g_break_addr && past_start) report_break(addr);
    if (!g_watched.empty() && past_start && std::find(g_watched.begin(), g_watched.end(), addr) != g_watched.end())
        report_watched(addr);
    if (g_counting) ++g_calls[addr];
    if (!g_coverage_file.empty()) g_seen.insert(coverage_key(addr));
}

void trace_dump_ring() {
    NTR_LOG("[trace] the %llu functions entered last, most recent last:\n", (unsigned long long)history_length());
    print_history_lines();
}

uint32_t trace_last() {
    if (g_entries == 0) return 0;
    return g_history[(g_entries - 1) % kHistorySize];
}

void trace_frame(uint64_t frame) {
    g_current_frame = frame;
    if (diag_termination_requested() && !g_dumped_on_termination && g_entries > 0) {
        g_dumped_on_termination = true;
        NTR_LOG("\n[trace] %llu function entries; most recent last:\n", (unsigned long long)g_entries);
        print_history_lines();
        print_registers();
    }
    if (g_window_end == 0) return;
    g_counting = frame >= g_window_begin && frame < g_window_end;
    if (frame == g_window_end) print_call_counts();
}

void trace_install() {
    diag_install_termination_handlers();
    if (const char* v = std::getenv("NTR_TRACE_AT")) g_break_addr = uint32_t(std::strtoul(v, nullptr, 16));
    if (const char* v = std::getenv("NTR_TRACE_FROM")) g_quiet_until = std::strtoull(v, nullptr, 10);
    if (const char* v = std::getenv("NTR_TRACE_LOG")) parse_watch_list(v);
    if (const char* v = std::getenv("NTR_PROFILE")) std::sscanf(v, "%llu-%llu", &g_window_begin, &g_window_end);
    const char* coverage = NTR_TRACE_GETENV("NTR_COVERAGE");
    if (coverage && *coverage) {
        g_coverage_file = coverage;
        std::atexit(save_coverage);
    }
}

}  // namespace ntr
