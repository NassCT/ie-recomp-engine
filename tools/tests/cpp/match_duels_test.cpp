// The rivals' commands in the duels (roadmap 4.6, runtime/src/match_ai_hooks.cpp): the hooks run around fake game
// routines, which pick the weak command and answer the powers from the commands' real points. Checked: the roles
// (attack, defence, shot, save) and their formulas, our side and Normal left alone, a command the story imposes
// kept even when the routine clears its mark, no TP spent without the game's own list, the registers given back,
// no dice rolled. Compiled and run by tools/tests/test_match_ai.py.
#include <cstdarg>
#include <cstdio>
#include <cstring>
#include <functional>
#include <string>
#include <vector>

#include "game.h"
#include "match_roster.h"
#include "mod_hooks.h"
#include "pxi.h"
#include "match_brain.h"
#include "runtime.h"

namespace ntr {

namespace {
Cpu g_cpu{};
struct Added { std::string where; int32_t kind; IeHookFn fn; };
std::vector<Added> g_hooks;
std::vector<std::string> g_names;
int g_failures = 0, g_rolls = 0, g_calls = 0;
uint32_t g_techniques = 0;  // the technique our or their player may take now: 0 none
uint32_t g_technique_of = 0;
uint32_t g_attacker = 0, g_defender = 0;  // of the duel asked for (the keeper for a shot)
bool g_field = true;

constexpr uint32_t kMatch = 0x02300000, kDuel = 0x02380000, kCommands = 0x02390000, kTypes = 0x023A0000;
constexpr uint32_t kOut = 0x023B0000, kStack = 0x023C0000, kPlaces = 0x023D0000, kOrders = 0x023E0000;
constexpr uint32_t kTechnique = 0x40;

void expect(bool ok, const char* what) {
    if (!ok) std::printf("FAIL: %s\n", what), ++g_failures;
}
// The rivals (12, 13) come after those of earlier matches: past the 32nd entry.
uint32_t entry(int i) { return NTR_MATCH_ROSTER + uint32_t(i < 12 ? i : i + 58) * NTR_MATCH_ROSTER_SIZE; }
uint32_t order(int i) { return kOrders + uint32_t(i) * 0x90; }
}  // namespace

void log_printf(const char*, ...) {}
int match_rules_luck() { return 100; }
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
void call_original(IeHookCall*) {}
uint32_t& memo(IeHookCall* call) { return *static_cast<uint32_t*>(call->internal); }
}  // namespace modhooks

// The game's routines the hooks ask.
void call_address(Cpu& c, uint32_t target) {
    ++g_calls;
    const uint32_t sp = c.r[13], a1 = c.r[1], id_record = c.r[2], type = c.r[3];
    uint32_t result = 0;
    if (target == NTR_MATCH_FN_DUEL) {
        result = kDuel;
    } else if (target == NTR_MATCH_FN_KEEPER_OF) {
        result = entry(a1 == 0 ? 0 : 12);
    } else if (target == NTR_MATCH_FN_TECHNIQUES) {
        // (match, player, opponent, shot or save, list side, list, 4)
        expect(a1 != c.r[2] && rd32(sp + 8) == 4, "the techniques of one player against the other, four at most");
        expect(c.r[3] == (g_field ? 0u : 1u), "field duel, or shot and save");
        expect(rd32(sp) == (a1 == g_attacker ? 0u : 1u), "the attacker's list or the defender's");
        if (g_techniques && a1 == g_technique_of) wr32(rd32(sp + 4), g_techniques), result = 1;
    } else if (target == NTR_MATCH_FN_POWER) {
        const uint32_t id = (id_record - kCommands) / 0x1C;
        if (rd32(sp + 4) != 1) ++g_rolls;
        const uint32_t him = rd32(sp + 8);
        const bool attacks = id >= kTechnique ? type == 0x19 || type == 9 : id <= 3 || (id >= 0x14 && id <= 0x17);
        expect(attacks ? a1 == g_attacker && him == g_defender : a1 == g_defender && him == g_attacker,
               "each command is weighed for the one who takes it, against the other");
        // The formula goes with the command.
        const bool technique = id >= kTechnique;
        const bool right = technique ? type == 0x19 || type == 0x1B || type == 9 || type == 0x0A
                           : id <= 3 ? type == 1 : id <= 0x0C ? type == 3 : id == 0x14 ? type == 4 : id == 0x15 ? type == 5
                           : id <= 0x17 ? type == 6 : type == 8;
        expect(right, "each command is weighed with its own formula");
        const int points = technique ? 60 : id == 0x02 ? 15 : id == 0x0B || id == 0x15 || id == 0x17 || id == 0x1F ? 20 : 0;
        result = uint32_t(100 + points + rd16(rd32(c.r[0] + NTR_MATCH_DUEL_TYPES) + type * 0x20 + 4) / 2);
#ifdef NTR_MATCH_FN_SHOT_RANGE
    } else if (target == NTR_MATCH_FN_SHOT_RANGE) {
        expect(match_ai_level() == 3 && a1 == g_attacker, "legend: how far the shooter may shoot from");
        result = uint32_t(match_brain_distance(a1) / 0.75f) << 12;  // where the distance changes nothing
#endif
    } else {
        expect(false, "an unknown routine is called");
    }
    for (int i = 0; i < 13; i++) c.r[i] = 0xDEAD0000u + uint32_t(i);  // a callee keeps nothing here
    wr32(sp - 4, 0xDEADBEEF);
    c.r[0] = result;
}

namespace {

void player(int i, int slot, float x, float y, uint16_t flags) {
    const uint32_t e = entry(i), place = kPlaces + uint32_t(i) * 0x20;
    wr32(kRosterBySlot + 4 * uint32_t(slot), e);
    wr16(e + NTR_MATCH_ROSTER_SLOT, uint16_t(slot));
    wr16(e + NTR_MATCH_ROSTER_FLAGS, flags);
    wr8(e + NTR_MATCH_ROSTER_TEAM, slot >= 16 ? 1 : 0);
    wr32(e + NTR_MATCH_ROSTER_POS, place);
    wr32(e + NTR_MATCH_ROSTER_ORDER, order(i));
    wr16(e + 0x96, 50);
    wr32(place, uint32_t(int32_t(x * 4096)));
    wr32(place + 4, uint32_t(int32_t(y * 4096)));
}

// Our keeper and holder (indices 0, 1), theirs (12, 13): their slots are not their indices.
void lay_out() {
    std::memset(memory().main_ram.data(), 0, memory().main_ram.size());
    player(0, 0, 308, 680, 0xC0);
    player(1, 1, 300, 300, 0x40);
    player(12, 21, 308, 40, 0xC0);
    player(13, 17, 300, 290, 0x40);
    wr32(kMatch + NTR_MATCH_COMMANDS, kCommands);
    wr32(kMatch + NTR_MATCH_DUEL_TYPES, kTypes);
    for (uint32_t t = 0; t < 0x20; t++) wr16(kTypes + t * 0x20 + 4, 40);
    const auto foul = [](uint32_t id, uint8_t percent) { wr8(kCommands + id * 0x1C + 1, percent); };
    foul(0x02, 5), foul(0x03, 0), foul(0x0A, 5), foul(0x0B, 15), foul(0x0C, 5);
    wr8(kCommands + kTechnique * 0x1C, 5);
    wr16(kCommands + kTechnique * 0x1C + 4, 20);
    g_techniques = g_technique_of = 0;
    g_calls = g_rolls = 0;
}

void duel(int holder_slot, int defender_slot) {
    wr8(kDuel + 4, uint8_t(holder_slot));
    wr8(kDuel + 7, uint8_t(defender_slot));
    wr32(NTR_MATCH_BALL + NTR_MATCH_BALL_HOLDER, uint32_t(holder_slot));
}

// The routine `where` as the game runs it, for `side`: it picks `picks`; `body` is what else it does.
uint32_t run(const char* where, uint32_t side, uint32_t picks, const std::function<void()>& body = {}) {
    Cpu& c = g_cpu;
    for (int i = 0; i < 16; i++) c.r[i] = 0x1000u + uint32_t(i);
    c.r[13] = kStack;
    // Who meets whom: the players of the duel, or the shooter and the other team's keeper.
    const auto of_slot = [](int slot) { return slot == 17 ? entry(13) : slot == 21 ? entry(12) : entry(slot); };
    g_field = std::string(where) == NTR_MATCH_FN_DUEL_COMMAND;
    g_attacker = of_slot(rd8(kDuel + 4));
    g_defender = g_field ? of_slot(rd8(kDuel + 7)) : rd8(kDuel + 4) >= 16 ? entry(0) : entry(12);
    IeHookCall call{};
    call.cpu = reinterpret_cast<IeCpu*>(&c);
    call.args[0] = kMatch, call.args[1] = side, call.args[2] = kOut, call.args[3] = 0x1003;
    uint32_t memo = 0;
    call.internal = &memo;
    for (const Added& h : g_hooks) if (h.where == where && h.kind == IE_HOOK_PRE) h.fn(&call, nullptr);
    wr32(kOut, picks);
    wr32(kStack, 0x11223344);
    if (body) body();
    const Cpu before = c;
    for (const Added& h : g_hooks) if (h.where == where && h.kind == IE_HOOK_POST) h.fn(&call, nullptr);
    expect(std::memcmp(before.r, c.r, sizeof c.r) == 0 && rd32(kStack) == 0x11223344, "the registers and the stack are the game's");
    expect(call.args[0] == kMatch && call.args[1] == side && call.args[2] == kOut && call.args[3] == 0x1003, "the arguments mods read stay");
    return rd32(kOut);
}

}  // namespace
}  // namespace ntr

int main() {
    using namespace ntr;
    memory_init();
    match_ai_install_hooks();
    const char* const field = NTR_MATCH_FN_DUEL_COMMAND;
    const char* const shot = NTR_MATCH_FN_SHOT_COMMAND;
    const char* const keeper = NTR_MATCH_FN_KEEPER_COMMAND;

    match_ai_set_level(0);
    lay_out(), duel(17, 1);
    expect(run(field, 1, 0x03) == 0x03 && g_calls == 0, "normal: the game's command, nothing asked");

    for (int level = 1; level <= 3; level++) {
        match_ai_set_level(level);
        lay_out(), duel(17, 1);
        expect(run(field, 1, 0x03) == 0x02, "a rival attacks with the stronger command");
        expect(run(field, 0, 0x0A) == 0x0A, "our defender's command is ours");
        lay_out(), duel(1, 17);
        expect(run(field, 1, 0x0A) == 0x0B, "a rival defends with the stronger command");
        expect(run(field, 0, 0x03) == 0x03, "our attacker's command is ours");
        lay_out(), duel(17, 1);
        expect(run(shot, 1, 0x14) == 0x15, "a rival shoots with the stronger command");
        lay_out(), duel(1, 17);
        expect(run(shot, 1, 0x1E) == 0x1F, "their keeper saves with the stronger command");
        expect(run(keeper, 1, 0x1E) == 0x1F, "also when he alone chooses");
        expect(run(shot, 0, 0x14) == 0x14, "our shot is ours");
        expect(run(field, 1, 0x1FF) == 0x1FF, "a command that is not of this duel stays");
        expect(g_rolls == 0, "no dice are rolled");
    }

    // In the air, the weak commands are others.
    lay_out(), duel(1, 17);
    wr8(kDuel + 0x12, 8);
    expect(run(field, 1, 0x0C) == 0x0B, "a ball in the air");

    // A technique: only from the game's own list, for the player it is given to.
    lay_out(), duel(17, 1);
    g_techniques = kTechnique, g_technique_of = entry(13);
    expect(run(field, 1, 0x03) == kTechnique, "a technique that wins far more is worth its TP");

    lay_out(), duel(1, 17);
    g_techniques = kTechnique, g_technique_of = entry(13);
    expect(run(field, 1, 0x0A) == kTechnique, "a technique in defence");
    lay_out(), duel(17, 1);
    g_techniques = kTechnique, g_technique_of = entry(13);
    expect(run(shot, 1, 0x14) == kTechnique, "a technique for a shot");
    lay_out(), duel(1, 17);
    g_techniques = kTechnique, g_technique_of = entry(12);
    expect(run(keeper, 1, 0x1E) == kTechnique, "a technique for a save");

    // A shot in the air, by the last holder: the ball has left him.
    lay_out(), duel(17, 1);
    wr32(NTR_MATCH_BALL + NTR_MATCH_BALL_HOLDER, 0xFFFFFFFFu);
    wr32(NTR_MATCH_BALL + NTR_MATCH_BALL_HOLDER + 4, 17);
    wr8(NTR_MATCH_BALL + 0x59, 0x80);
    expect(run(shot, 1, 0x16) == 0x17, "a shot in the air");

    // Fouls: worth it in the middle of the field, not where they give a penalty.
    lay_out(), duel(1, 17);
    wr8(kCommands + 0x0B * 0x1C + 1, 28);
    expect(run(field, 1, 0x0A) == 0x0B, "the strong defence and its fouls, far from the goal");
    player(13, 17, 330, 90, 0x40);
    expect(run(field, 1, 0x0A) == 0x0A, "not near their own goal");

    // The story's commands, whose mark the routine may clear. Below Legend, 0x1FF (always a technique) is one of them.
    match_ai_set_level(2);
    lay_out(), duel(17, 1);
    wr16(order(13) + NTR_MATCH_ORDER_COMMAND, 0x1FF);
    expect(run(field, 1, 0x03, [] { wr16(order(13) + NTR_MATCH_ORDER_COMMAND, 0); }) == 0x03, "a command of the story stays");
    lay_out(), duel(17, 1);
    wr16(order(1) + NTR_MATCH_ORDER_COMMAND, 0x1FF);
    expect(run(field, 1, 0x03) == 0x02, "the story's command of another player changes nothing for him");
    lay_out(), duel(17, 1);
    wr8(kMatch + NTR_MATCH_STORY_SHOT, 1);
    expect(run(shot, 1, 0x14, [] { wr8(kMatch + NTR_MATCH_STORY_SHOT, 0); }) == 0x14, "a shot of the story stays");
    lay_out(), duel(1, 17);
    wr16(order(12) + NTR_MATCH_ORDER_COMMAND, 0x1FF);
    expect(run(keeper, 1, 0x1E, [] { wr16(order(12) + NTR_MATCH_ORDER_COMMAND, 0); }) == 0x1E, "a save of the story stays");

    // Legend plays the star, whom the game makes take a technique each time he can; any other imposed move stays.
    match_ai_set_level(3);
    lay_out(), duel(17, 1);
    wr16(order(13) + NTR_MATCH_ORDER_COMMAND, 0x1FF);
    expect(run(field, 1, 0x03) == 0x02, "legend chooses the star's command");
    lay_out(), duel(17, 1);
    wr16(order(13) + NTR_MATCH_ORDER_COMMAND, 0x03);
    expect(run(field, 1, 0x03) == 0x03, "legend leaves a move of the story");

    // A rival somebody plays (flag 0x40 off) chooses himself.
    lay_out(), duel(17, 1);
    wr16(entry(13) + NTR_MATCH_ROSTER_FLAGS, 0);
    expect(run(field, 1, 0x03) == 0x03, "a rival the game does not play is left alone");

    // Their own area: the goal line their keeper stands near, wherever he is; he counts too.
    lay_out();
    expect(!match_in_own_area(entry(13)), "the middle of the field is not their area");
    player(13, 17, 330, 90, 0x40);
    expect(match_in_own_area(entry(13)) && match_in_own_area(entry(12)), "in front of their goal, and their keeper");
    player(12, 21, 200, 200, 0xC0);
    expect(match_in_own_area(entry(13)), "the area does not follow the keeper who comes out");
    expect(!match_in_own_area(entry(1)), "not our players' one");

    if (g_failures) return 1;
    std::puts("ok");
    return 0;
}
