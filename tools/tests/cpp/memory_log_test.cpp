// Unmapped memory and unmodeled I/O log capping (roadmap 1.7.c-23), compiled and run by
// tools/tests/test_memory_log.py with runtime/src/memory.cpp and runtime/src/io.cpp.
// Verifies that thousands of unmapped reads/writes or unmodeled register accesses stay
// tightly bounded, emit a single suppression notice and a clean shutdown summary, and never
// emit RecompLauncher Troubleshoot false-positive words.
// Prints one line per failed check and exits with 1 if any failed.
#include <algorithm>
#include <cctype>
#include <cstdarg>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

#include "pxi.h"
#include "runtime.h"

namespace ntr {

namespace {

Cpu g_cpu{};
std::vector<std::string> g_logs;
int g_ring_dumps = 0;

}  // namespace

void log_printf(const char* fmt, ...) {
    char buf[1024];
    va_list args;
    va_start(args, fmt);
    std::vsnprintf(buf, sizeof buf, fmt, args);
    va_end(args);
    g_logs.emplace_back(buf);
}

Cpu& cpu() { return g_cpu; }
uint32_t trace_last() { return 0x02012340; }
void trace_dump_ring() { ++g_ring_dumps; }
void vram_remap() {}

// Stubs required by io.cpp.
uint32_t rom_read32(uint32_t) { return 0; }
uint32_t gpu3d_read(uint32_t, uint32_t stored) { return stored; }
void gpu3d_write(uint32_t, uint32_t) {}
void gpu3d_write_gxstat(uint32_t) {}
void gpu_io_written(uint32_t) {}
void text_tags_copy(uint32_t, uint32_t, uint32_t) {}
void text_tags_clear(uint32_t, uint32_t) {}
void advance_time(uint64_t) {}
uint32_t current_vcount() { return 0; }
bool in_hblank() { return false; }
void raise_irq(uint32_t) {}
uint16_t timer_read_counter(int) { return 0; }
void timer_write(int, uint16_t, uint16_t) {}
uint16_t host_keyinput() { return 0x03FF; }
uint32_t pxi_sync_from_arm7() { return 0; }
void pxi_sync_from_arm9(uint32_t, bool) {}
uint32_t pxi_fifo_status() { return 0; }
void pxi_clear_send_fifo() {}
void pxi_send_word(uint32_t) {}
uint32_t pxi_recv_word() { return 0; }

}  // namespace ntr

namespace {

using namespace ntr;

int g_failures = 0;

void expect(bool ok, const char* what) {
    if (!ok) {
        std::printf("FAIL: %s\n", what);
        ++g_failures;
    }
}

std::string lower_ascii(const std::string& s) {
    std::string out = s;
    for (char& ch : out) ch = char(std::tolower(static_cast<unsigned char>(ch)));
    return out;
}

size_t count_containing(const std::vector<std::string>& lines, const char* needle) {
    size_t n = 0;
    for (const std::string& line : lines) {
        if (line.find(needle) != std::string::npos) ++n;
    }
    return n;
}

void check_no_forbidden_words(const std::vector<std::string>& lines, const char* context) {
    static constexpr const char* kForbidden[] = {"missing", "not found", "error", "failed"};
    for (const std::string& line : lines) {
        const std::string folded = lower_ascii(line);
        for (const char* word : kForbidden) {
            if (folded.find(word) != std::string::npos) {
                std::printf("FAIL: %s emitted forbidden word \"%s\": %s", context, word, line.c_str());
                ++g_failures;
            }
        }
    }
}

void test_silent_regions() {
    g_logs.clear();
    memory_init();
    g_cpu.r[14] = 0x02004000;

    // Mapped main RAM reads and writes work and log nothing.
    wr32(0x02001000, 0x12345678u);
    expect(rd32(0x02001000) == 0x12345678u, "mapped RAM round-trip");

    // Slot-2 open bus reads as all ones and drops writes silently.
    for (uint32_t i = 0; i < 100; ++i) {
        expect(slow_read32(0x08000000u + i * 4) == 0xFFFFFFFFu, "slot-2 reads as 0xFFFFFFFF");
        slow_write32(0x08000000u + i * 4, i);
    }

    // Unbanked VRAM reads as zero and drops writes silently.
    for (uint32_t i = 0; i < 100; ++i) {
        expect(slow_read32(0x06000000u + i * 4) == 0u, "unbanked VRAM reads as 0");
        slow_write32(0x06000000u + i * 4, i);
    }

    expect(g_logs.empty(), "mapped RAM, slot-2 and unbanked VRAM emit no logs");
    memory_log_summary();
    expect(g_logs.empty(), "summary is silent when nothing was suppressed");
}

void test_unmapped_reads_cap() {
    g_logs.clear();
    g_ring_dumps = 0;

    // First 5 unmapped reads: below cap, all logged individually, summary stays silent.
    for (uint32_t i = 0; i < 5; ++i) {
        expect(slow_read32(0x0A000000u + i * 4) == 0u, "unmapped read returns 0");
    }
    expect(g_logs.size() == 5, "first 5 unmapped reads each emit one line");
    expect(g_ring_dumps == 1, "trace ring dumped once on first unmapped read");
    memory_log_summary();
    expect(g_logs.size() == 5, "summary stays silent below cap");

    // 9,995 more reads (10,000 total) mixing widths, repeated and distinct addresses.
    for (uint32_t i = 5; i < 10000; ++i) {
        const uint32_t addr = (i % 2 == 0) ? 0x0A000100u : (0x0A000000u + i * 4);
        if (i % 3 == 0) expect(slow_read32(addr) == 0u, "unmapped read32 returns 0");
        else if (i % 3 == 1) expect(slow_read16(addr) == 0u, "unmapped read16 returns 0");
        else expect(slow_read8(addr) == 0u, "unmapped read8 returns 0");
    }

    expect(g_ring_dumps == 1, "trace ring still dumped only once");
    expect(count_containing(g_logs, "[mem] read from unmapped") == 32, "10,000 unmapped reads emit 32 detail lines");
    expect(count_containing(g_logs, "unmapped read log limit (32) reached; further notices suppressed") == 1,
           "10,000 unmapped reads emit one suppression notice");
    expect(g_logs.size() == 33, "10,000 unmapped reads emit 33 lines total");

    memory_log_summary();
    expect(g_logs.size() == 34, "summary emits one line after read suppression");
    expect(count_containing(g_logs, "10000 reads (9968 suppressed), 0 writes (0 suppressed)") == 1,
           "summary reports exact read totals");
    check_no_forbidden_words(g_logs, "unmapped reads");
}

void test_unmapped_writes_cap() {
    g_logs.clear();

    // 10,000 unmapped writes mixing widths, repeated and distinct addresses.
    for (uint32_t i = 0; i < 10000; ++i) {
        const uint32_t addr = (i % 2 == 0) ? 0x0B000200u : (0x0B000000u + i * 4);
        if (i % 3 == 0) slow_write32(addr, i);
        else if (i % 3 == 1) slow_write16(addr, uint16_t(i));
        else slow_write8(addr, uint8_t(i));
    }

    expect(count_containing(g_logs, "[mem] write ") == 32, "10,000 unmapped writes emit 32 detail lines");
    expect(count_containing(g_logs, "unmapped write log limit (32) reached; further notices suppressed") == 1,
           "10,000 unmapped writes emit one suppression notice");
    expect(g_logs.size() == 33, "10,000 unmapped writes emit 33 lines total");

    memory_log_summary();
    expect(g_logs.size() == 34, "summary emits one line after write suppression");
    expect(count_containing(g_logs, "10000 reads (9968 suppressed), 10000 writes (9968 suppressed)") == 1,
           "summary reports exact read and write totals");
    check_no_forbidden_words(g_logs, "unmapped writes");
}

void test_unmodeled_io_cap() {
    g_logs.clear();

    // Repeated reads of one DSi register (0x04004000) still log only once.
    for (int i = 0; i < 1000; ++i) expect(slow_read32(0x04004000u) == 0u, "unmodeled IO reads 0");
    expect(g_logs.size() == 1, "repeated reads of one unmodeled IO address emit 1 line");

    // Scanning 1,000 distinct unmodeled IO addresses stays bounded at 32 detail lines + 1 notice.
    for (uint32_t i = 1; i < 1000; ++i) {
        expect(slow_read32(0x04004000u + i * 4) == 0u, "distinct unmodeled IO read returns 0");
        slow_write32(0x04004000u + i * 4, i);
    }
    expect(count_containing(g_logs, "(said once)") == 32, "distinct unmodeled IO addresses capped at 32");
    expect(count_containing(g_logs, "[io] unmodeled register log limit (32) reached; further notices suppressed") == 1,
           "distinct unmodeled IO emits one suppression notice");
    expect(g_logs.size() == 33, "distinct unmodeled IO emits 33 lines total");
    check_no_forbidden_words(g_logs, "unmodeled IO");
}

}  // namespace

int main() {
    test_silent_regions();
    test_unmapped_reads_cap();
    test_unmapped_writes_cap();
    test_unmodeled_io_cap();
    if (g_failures) return 1;
    std::printf("ok\n");
    return 0;
}
