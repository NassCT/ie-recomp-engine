// Session log file size ceiling in runtime/src/diag.cpp (roadmap 1.7.c-23), compiled and
// run by tools/tests/test_memory_log.py with NTR_LOG_FILE and NTR_LOG_MAX_BYTES set.
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <string>

#include <ntr/runtime.h>

#include "runtime.h"

// diag.cpp reads its variables with SDL_getenv when SDL3's headers are installed; the test is
// linked without SDL, so it gets the C library's getenv under that name.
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

int main() {
    ntr::diag_frame(42);
    ntr::log_detail("[test] first ");
    ntr::log_detail("continued\n\n[test] third\n");
    for (int i = 0; i < 5000; ++i) {
        ntr::log_detail("[fs] open /data_iz/test/file_%04d.dat (not opened)\n", i);
    }
    for (int i = 0; i < 5000; ++i) {
        NTR_LOG("[test] status message %04d\n", i);
    }
    ntr::log_close();
    std::printf("ok\n");
    return 0;
}
