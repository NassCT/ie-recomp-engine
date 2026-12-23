// The closed services (roadmap 1.7.d, runtime/src/closed_services.cpp): in a fake save and fake screens, the
// download screen that starts connecting shows its result with every gift set, once; the "Secret"
// screen (IE2) is told after two seconds of search that the other version was seen; other states
// are left alone and nothing is done online.
// Compiled and run by tools/tests/test_closed_services.py with memory.cpp, io.cpp and closed_services.cpp.
#include <map>
#include <cstdarg>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

#include "closed_services.h"
#include "game.h"
#include "mod_hooks.h"
#include "pxi.h"
#include "runtime.h"

namespace ntr {

namespace {

Cpu g_cpu{};
std::vector<std::string> g_logs;
int g_ring_dumps = 0;
bool g_online = false;
std::map<std::string, IeHookFn> g_hooks;  // by target
std::string g_resolved;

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
bool host_online_session() { return g_online; }

namespace modhooks {
bool locked() { return false; }
bool resolve(const std::string& text, Target&, std::string&) {
    g_resolved = text;
    return true;
}
int32_t add(const void*, const Target&, int32_t kind, IeHookFn fn, void*) {
    if (kind == IE_HOOK_REPLACE) return -1;
    g_hooks[g_resolved] = fn;
    return 1;
}
}  // namespace modhooks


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

constexpr uint32_t kScreen = 0x02300000;

// Calls the hook on `where` as the game calls the routine: r0 the screen, r1 its second argument.
uint32_t run(const char* where, uint32_t arg) {
    IeHookCall call{};
    Cpu c{};
    c.r[0] = kScreen;
    c.r[1] = arg;
    call.cpu = reinterpret_cast<IeCpu*>(&c);
    call.args[0] = kScreen;
    call.args[1] = arg;
    g_hooks.at(where)(&call, nullptr);
    return c.r[1];
}

uint32_t gifts() { return rd32(NTR_GIFTS); }

#ifdef NTR_GIFTS_2008
constexpr uint32_t kResult = kScreen + 0xE4, kResultLast = kResult, kNew = 4, kNothing = 5;
constexpr uint32_t kEvery = 0x00FF34FF, kPart = 0x00FF05FE;  // no fourth byte
#else
constexpr uint32_t kResult = kScreen + 0x3E0, kResultLast = kScreen + 0x3E4, kNew = 7, kNothing = 8;
constexpr uint32_t kEvery = 0x0FFF34FF, kPart = 0x0FFF05FE;
#endif

void download() {
    wr32(NTR_GIFTS, 0x00000500);  // the byte between the gifts is something else
    expect(run(NTR_FN_DOWNLOAD_STATE, 0) == 0 && gifts() == 0x500, "the question: nothing yet");
    g_online = true;
    expect(run(NTR_FN_DOWNLOAD_STATE, 1) == 1 && gifts() == 0x500, "online: left to the game");
    g_online = false;
    expect(run(NTR_FN_DOWNLOAD_STATE, 1) == 2, "connecting becomes the result");
    expect(gifts() == kEvery, "every gift");
    expect(rd32(kResult) == kNew && rd32(kResultLast) == kNew, "new data");
    expect(run(NTR_FN_DOWNLOAD_STATE, 1) == 2 && rd32(kResult) == kNothing, "the second time: no new data");
    wr32(NTR_GIFTS, kPart);  // all but one item
    expect(run(NTR_FN_DOWNLOAD_STATE, 1) == 2 && rd32(kResult) == kNew && gifts() == kEvery, "the last one");
}

#ifdef NTR_FN_SAVE_LOAD
void loaded() {
    wr32(NTR_GIFTS, 0);
    run(NTR_FN_SAVE_LOAD, 0);
    expect(gifts() == 0, "a save that never asked: left alone");
    wr32(NTR_GIFTS, 0x000034FF);  // what IE1's own save keeps of the download
    g_online = true;
    run(NTR_FN_SAVE_LOAD, 0);
    expect(gifts() == 0x34FF, "online: left alone");
    g_online = false;
    run(NTR_FN_SAVE_LOAD, 0);
    expect(gifts() == kEvery, "the players and items are back");
}
#endif

#ifdef NTR_FN_SECRET_UPDATE
void secret() {
    wr32(kScreen + 0x0C, 1);
    wr32(kScreen + 0x10C, 60);
    run(NTR_FN_SECRET_UPDATE, 0);
    expect(rd8(kScreen + 0x2D) == 0, "one second: still searching");
    wr32(kScreen + 0x10C, 120);
    g_online = true;
    run(NTR_FN_SECRET_UPDATE, 0);
    expect(rd8(kScreen + 0x2D) == 0, "online: nothing");
    g_online = false;
    run(NTR_FN_SECRET_UPDATE, 0);
    expect(rd8(kScreen + 0x2D) == 1 && rd32(kScreen + 0x10C) > 0x708, "two seconds: the other version was seen");
    wr32(kScreen + 0x0C, 3);
    wr32(kScreen + 0x10C, 200);
    wr8(kScreen + 0x2D, 0);
    run(NTR_FN_SECRET_UPDATE, 0);
    expect(rd8(kScreen + 0x2D) == 0, "another state: nothing");
}
#endif

}  // namespace

int main() {
    memory_init();
    closed_services_install_hooks();
    download();
#ifdef NTR_FN_SAVE_LOAD
    loaded();
#endif
#ifdef NTR_FN_SECRET_UPDATE
    secret();
#endif
    if (g_failures == 0) std::printf("closed services: ok\n");
    return g_failures ? 1 : 0;
}
