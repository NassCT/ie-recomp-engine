// NTR_WATCH (roadmap 4.1): accesses to watched RAM still read and write the RAM, the ones inside
// the range are logged once per (access, address, lr) with a count at the end, and the rest of
// the page is untouched. Compiled and run by tools/tests/test_memory_log.py with
// runtime/src/memory.cpp and runtime/src/io.cpp. Prints one line per failed check, exits 1 if any.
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

size_t count_with(const char* text) {
    return size_t(std::count_if(g_logs.begin(), g_logs.end(),
                                [&](const std::string& line) { return line.find(text) != std::string::npos; }));
}

}  // namespace

int main() {
#ifdef _WIN32
    _putenv_s("NTR_WATCH", "020E894C:16,02001000:2");
#else
    setenv("NTR_WATCH", "020E894C:16,02001000:2", 1);
#endif
    memory_init();
    expect(count_with("[watch] 020E894C, 16 bytes") == 1, "the range is announced");

    g_cpu.r[14] = 0x02104000;
    wr16(0x020E8954, 0x0384);  // inside: logged
    wr32(0x020E8950, 0x12345678);  // inside (its first 4 bytes)
    wr8(0x020E8960, 0xAB);     // same page, outside the range: not logged
    expect(rd8(0x020E8960) == 0xAB, "an access outside the range still reaches the RAM");
    expect(rd32(0x020E8950) == 0x12345678, "a watched word reads back");
    for (int i = 0; i < 10; ++i) (void)rd16(0x020E8950);
    g_cpu.r[14] = 0x02105000;
    (void)rd16(0x020E8950);
    expect(count_with("[watch] W16 020E8954 = 0384 lr 02104000") == 1, "a write is logged with its value and lr");
    expect(count_with("[watch] R16 020E8950 = 5678 lr 02104000") == 1, "ten reads from one place: one line");
    expect(count_with("[watch] R16 020E8950 = 5678 lr 02105000") == 1, "another lr: another line");
    expect(count_with("020E8960") == 0, "nothing logged outside the range");

    wr16(0x02001000, 0xBEEF);
    expect(rd8(0x02001001) == 0xBE, "a second range on another page");
    expect(memory().main_ram[0x1000] == 0xEF, "the write landed in main RAM");

    memory_init();  // a savestate load maps the pages again: they stay watched
    (void)rd8(0x020E8954);
    expect(count_with("R8 020E8954 = 84") == 1, "still watched after memory_init");

    memory_log_summary();
    expect(count_with("[watch] read 020E8950 lr 02104000: 10 times") == 1, "the count at the end");
    expect(count_with("[watch] write 020E8954 lr 02104000: 1 times") == 1, "writes counted too");

    if (g_failures == 0) std::printf("ok\n");
    return g_failures ? 1 : 0;
}
