// The measuring of a dialogue's words in the game's own font (runtime/src/control_words.cpp): no savestate can be
// taken in the middle of it (runtime/src/timing.cpp, poll), because the words wait in our strings then.
#include "../../../runtime/src/control_words.cpp"

#include <cstdio>

namespace {
int g_polls = 0, g_letters = 0;
}

namespace ntr {
uint8_t* g_read_pages[1u << 20];
uint8_t* g_write_pages[1u << 20];
uint32_t slow_read32(uint32_t) { return 0; }
uint16_t slow_read16(uint32_t) { return 0; }
uint8_t slow_read8(uint32_t) { return 0; }
void slow_write32(uint32_t, uint32_t) {}
void slow_write16(uint32_t, uint16_t) {}
void slow_write8(uint32_t, uint8_t) {}
void log_printf(const char*, ...) {}
// The game's routine looks for the letter in the font's blocks, a loop (recompiler: a poll below zero).
void call_address(Cpu& c, uint32_t) {
    g_letters++;
    for (int block = 0; block < 100; block++) {
        if (--c.budget < 0) g_polls++, c.budget = 64;
    }
    c.r[0] = 7;
}
namespace modhooks {
bool resolve(const std::string&, Target&, std::string&) { return false; }
int add(const void*, const Target&, int, IeHookFn, void*) { return -1; }
bool locked() { return false; }
}  // namespace modhooks
}  // namespace ntr

int main() {
    ntr::Cpu cpu{};
    cpu.r[13] = 0x02300000;
    cpu.budget = 12;
    IeHookCall call{};
    call.cpu = reinterpret_cast<IeCpu*>(&cpu);
    const std::string shown = ntr::cut_rows(&call, "one two three four", 60);
    const bool right = shown == "one two\nthree\nfour" && g_letters == 18 && g_polls == 0 && cpu.budget == 12;
    std::printf(right ? "ok\n" : "FAIL: '%s', %d letters, %d polls, budget %d\n", shown.c_str(), g_letters, g_polls, int(cpu.budget));
    return right ? 0 : 1;
}
