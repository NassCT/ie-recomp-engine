// The rules of a match that can be changed (roadmap 4.9, runtime/src/match_rules.cpp), around fake game routines: what each rule
// changes, that the game's memory is given back after each call, and that nothing is hooked without the setting.
// Compiled and run by tools/tests/test_match_ai.py.
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <functional>
#include <string>
#include <vector>

#include "game.h"
#include "match_roster.h"
#include "match_rules.h"
#include "mod_hooks.h"
#include "pxi.h"
#include "runtime.h"
#include "versus.h"
#include "wm_link.h"

namespace ntr {

namespace {
Cpu g_cpu{};
struct Added { std::string where; int32_t kind; IeHookFn fn; };
std::vector<Added> g_hooks;
std::vector<std::string> g_names;
int g_failures = 0;
bool g_tired = false, g_online = false, g_versus = false;
Config g_config;
constexpr uint32_t kMatch = 0x02300000, kDuel = 0x02380000, kTypes = 0x023A0000, kStack = 0x023C0000;
constexpr uint32_t kMe = NTR_MATCH_ROSTER, kOther = NTR_MATCH_ROSTER + 40 * NTR_MATCH_ROSTER_SIZE;

void expect(bool ok, const char* what) {
    if (!ok) std::printf("FAIL: %s\n", what), ++g_failures;
}
}  // namespace

void log_printf(const char*, ...) {}
Cpu& cpu() { return g_cpu; }
uint32_t trace_last() { return 0; }
void trace_dump_ring() {}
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
bool versus_on() { return g_versus; }
WmLink* wm_link() { return nullptr; }
const Config& host_config() { return g_config; }
std::string Config::get(const std::string&, const std::string&) const { return ""; }

namespace modhooks {
bool resolve(const std::string& text, Target& out, std::string&) {
    g_names.push_back(text);
    out.slot = uint32_t(g_names.size() - 1);
    return true;
}
int32_t add(const void*, const Target& target, int32_t kind, IeHookFn fn, void*) {
    g_hooks.push_back({g_names[target.slot], kind, fn});
    return int32_t(g_hooks.size());
}
bool locked() { return false; }
uint32_t& memo(IeHookCall* call) { return *static_cast<uint32_t*>(call->internal); }
}  // namespace modhooks

void call_address(Cpu& c, uint32_t target) {
    expect(target == NTR_MATCH_FN_TIRED && c.r[0] == kMatch && c.r[1] == kMe, "only asked whether he is tired");
    for (int i = 1; i < 13; i++) c.r[i] = 0xDEAD0000u;
    c.r[0] = g_tired ? 1 : 0;
}

namespace {
// The routine `where` as the game runs it: `body` is the routine, its answer comes back through the hooks.
int run(const char* where, uint32_t a1, uint32_t a3, const std::function<int()>& body) {
    Cpu& c = g_cpu;
    for (int i = 0; i < 16; i++) c.r[i] = 0x1000u + uint32_t(i);
    c.r[13] = kStack;
    IeHookCall call{};
    uint32_t memo = 0;
    call.cpu = reinterpret_cast<IeCpu*>(&c), call.internal = &memo;
    call.args[0] = kMatch, call.args[1] = a1, call.args[2] = 0, call.args[3] = a3;
    for (const Added& h : g_hooks) if (h.where == where && h.kind == IE_HOOK_PRE) expect(h.fn(&call, nullptr) == IE_HOOK_CONTINUE, "runs");
    c.r[0] = uint32_t(body());
    const Cpu before = c;
    for (const Added& h : g_hooks) if (h.where == where && h.kind == IE_HOOK_POST) h.fn(&call, nullptr);
    expect(std::memcmp(before.r + 1, c.r + 1, sizeof c.r - sizeof c.r[0]) == 0, "only the answer may change");
    return int32_t(c.r[0]);
}
int dice() { return rd16(kTypes + 7 * 0x20 + 4); }
int power(int answer) { return run(NTR_MATCH_FN_POWER_HOOK, kMe, 7, [&] { return answer < 0 ? dice() : answer; }); }
int bonus(uint32_t n) { return run(NTR_MATCH_FN_BONUS, n, 0, [] { return 10; }); }
int gap() { return run(NTR_MATCH_FN_RESOLVE, kMe, kDuel, [] { return int(rd8(kMe + NTR_MATCH_ROSTER_LEVEL)) - int(rd8(kOther + NTR_MATCH_ROSTER_LEVEL)); }); }
int range() { return run(NTR_MATCH_FN_RANGE_HOOK, kMe, 0, [] { return 0xC0000; }); }

void rules(const char* text) {  // as the settings file would have them from the start
    std::string error;
    const MatchRules r = match_rules_parse(text, error);
    expect(error.empty(), text);
    match_rules_set_for_test(r);
}
}  // namespace
}  // namespace ntr

int main(int argc, char**) {
    using namespace ntr;
    memory_init();
    match_rules_install_hooks();
    if (argc > 1) {  // without the setting
        expect(g_hooks.empty() && match_rules_luck() == 100, "no hook without the setting");
        std::puts(g_failures ? "bad" : "ok");
        return g_failures != 0;
    }
    expect(g_hooks.size() == 6, "the hooks");
    expect(match_rules_luck() == 50, "the setting is read");

    std::string error;
    const MatchRules some = match_rules_parse(" luck 0 ,, elements 300", error);
    expect(some.luck == 0 && some.elements == 300 && some.tired == 100 && error.empty(), "two rules");
    expect(match_rules_parse("luck 301, foo 3, levels, tired -1, elements 20 30", error) == MatchRules{}, "nothing from what is not understood");
    expect(error == "luck 301, foo 3, levels, tired -1, elements 20", error.c_str());

    wr32(kMatch + NTR_MATCH_DUEL_TYPES, kTypes);
    wr16(kTypes + 7 * 0x20 + 4, 40);
    wr32(kRosterBySlot + 4 * 17, kOther);
    wr8(kDuel + 0x0C, 17);
    wr8(kMe + NTR_MATCH_ROSTER_LEVEL, 50);
    wr8(kOther + NTR_MATCH_ROSTER_LEVEL, 42);

    rules("luck 100");
    expect(power(-1) == 40 && power(123) == 123 && bonus(5) == 10 && gap() == 8 && range() == 0xC0000, "all at 100: the game's");
    rules("luck 0");
    expect(power(-1) == 0 && dice() == 40, "no dice, and the table given back");
    rules("luck 300");
    expect(power(-1) == 120 && dice() == 40, "three times the dice");
    wr16(kTypes + 7 * 0x20 + 4, 0xFFFF);
    expect(power(-1) == 0xFFFF && dice() == 0xFFFF, "no wider than the word");
    wr16(kTypes + 7 * 0x20 + 4, 40);

    rules("elements 200");
    expect(bonus(5) == 20 && bonus(6) == 20 && bonus(1) == 10 && bonus(7) == 10, "the elements alone");
    rules("tired 0");
    expect(power(70) == 70, "not tired: nothing to give back");
    g_tired = true;
    expect(power(70) == 100, "a tired player keeps all his power");
    rules("tired 200");
    expect(power(70) == 40, "a tired player loses twice as much");
    rules("tired 300");
    expect(power(70) == 10, "and three times");
    g_tired = false;

    for (const auto& [percent, want] : {std::pair{"levels 0", 0}, {"levels 50", 4}, {"levels 200", 16}, {"levels 300", 24}}) {
        rules(percent);
        expect(gap() == want, percent);
        expect(rd8(kMe + NTR_MATCH_ROSTER_LEVEL) == 50 && rd8(kOther + NTR_MATCH_ROSTER_LEVEL) == 42, "the levels are given back");
    }
    wr8(kMe + NTR_MATCH_ROSTER_LEVEL, 1);
    expect(gap() == -30 && rd8(kMe + NTR_MATCH_ROSTER_LEVEL) == 1, "the other one stronger");
    wr8(kDuel + 0x0C, 0xFF);
    expect(gap() == 1 - 42, "nobody to compare with: left alone");
    wr8(kDuel + 0x0C, 17);

    rules("shot_range 50");
    expect(range() == 0x60000, "half the range");

    rules("luck 0, elements 0, tired 0, levels 0, shot_range 0");
    g_tired = true;
    for (bool* off : {&g_online, &g_versus}) {
        *off = true;
        expect(power(-1) == 40 && bonus(5) == 10 && gap() == 1 - 42 && range() == 0xC0000 && match_rules_luck() == 100, "never with another player");
        *off = false;
    }
    std::puts(g_failures ? "bad" : "ok");
    return g_failures != 0;
}
