// The crash report of runtime/src/diag.cpp from inside a fiber (runtime/src/fiber.cpp), where the game's
// code runs: compiled and run by tools/tests/test_crash_report.py (Linux; by hand under Wine for Windows).
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <string>

#include <ntr/registry.h>
#include <ntr/runtime.h>

#include "fiber.h"
#include "runtime.h"

#if __has_include(<SDL3/SDL_stdinc.h>)
extern "C" const char* SDL_getenv(const char* name) { return std::getenv(name); }
#endif

namespace ntr {

uint8_t* g_read_pages[1u << 20];
Memory g_mem;
Memory& memory() { return g_mem; }
uint64_t now_cycles() { return 0; }
uint32_t slow_read32(uint32_t) { return 0; }
uint16_t slow_read16(uint32_t) { return 0; }
std::string overlay_active_list() { return "none"; }
std::string screen_now() { return "test"; }
std::string host_base_path() { return "."; }
std::string host_data_path() { return "."; }
std::filesystem::path fs_path(const std::string& utf8) { return std::filesystem::path(utf8); }
std::string utf8_string(const std::filesystem::path& path) { return path.string(); }
std::filesystem::path logs_dir(const std::string& root) { return std::filesystem::path(root) / "logs"; }
FILE* open_file(const std::filesystem::path& path, const char* mode) { return std::fopen(path.string().c_str(), mode); }

}  // namespace ntr

namespace {

volatile int g_zero = 0;

[[gnu::noinline]] void routine(ntr::Cpu&) {
    if (g_zero == 0) *reinterpret_cast<volatile int*>(uintptr_t(0x10)) = 1;
    g_zero = g_zero + 1;
}
[[gnu::noinline]] void caller(ntr::Cpu& c) {
    routine(c);
    g_zero = g_zero + 1;  // no tail call
}

const ntr::FuncEntry kFuncs[] = {{0x02001000, 0, routine}, {0x02002000, 0, caller}};
const ntr::ModuleEntry kModules[] = {{"main", 0x02000000, 0x10000, kFuncs, 2, nullptr, 0}};

void game(void*) {
    alignas(16) static unsigned char cpu[sizeof(ntr::Cpu)];
    caller(*reinterpret_cast<ntr::Cpu*>(cpu));
    std::puts("still here");
    std::exit(9);
}

}  // namespace

int main(int argc, char**) {
    ntr::diag_describe_code({kModules, 1, ntr::fiber_stack_top});
    ntr::session_track();
    ntr::diag_init(false);
    ntr::diag_frame(42);
    if (argc > 1) std::abort();
    ntr::fiber_init_main();
    ntr::fiber_switch(ntr::fiber_create(game, nullptr, ntr::kFiberStackSize));
    return 0;
}
