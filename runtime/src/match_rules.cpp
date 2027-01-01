// The rules of a match, changed (roadmap 4.9, docs/modding/MATCH-AI.md "Rules that can be changed").
//
// `[game] match_rules = luck 0, elements 200` in the settings file, or NTR_MATCH_RULES. In no menu. Hooks (mod_hooks.h) around
// the game's own routines, which keep doing all the work: nothing is kept from one call to the next, and without the setting no hook
// is there. Never online nor with a second player. Both teams follow the same rules.
//
//  - Match_DuelPower: the width of its dice is scaled for the time of the call; the loss of a tired player is put right after.
//  - The match's list of bonuses: its entries 5 (the stronger element) and 6 (a technique of the player's element).
//  - Match_ResolveDuel: the two levels are changed for the time of the call (it only compares them).
//  - The range of the shots: its answer is scaled.
#include "match_rules.h"

#include <algorithm>
#include <cstdlib>
#include <sstream>

#include <ntr/guest.h>

#include "game.h"
#include "match_roster.h"
#include "mod_hooks.h"
#include "runtime.h"
#include "versus.h"
#include "wm_link.h"

namespace ntr {

MatchRules match_rules_parse(const std::string& text, std::string& error) {
    MatchRules rules;
    const struct { const char* name; int MatchRules::*value; } kNames[] = {
        {"luck", &MatchRules::luck}, {"elements", &MatchRules::elements}, {"tired", &MatchRules::tired},
        {"levels", &MatchRules::levels}, {"shot_range", &MatchRules::shot_range}};
    std::istringstream parts(text);
    for (std::string part; std::getline(parts, part, ',');) {
        std::istringstream words(part);
        std::string name, number, more;
        if (!(words >> name)) continue;
        words >> number;
        const auto* rule = std::find_if(std::begin(kNames), std::end(kNames), [&](const auto& k) { return name == k.name; });
        const bool digits = !number.empty() && number.size() <= 3 && number.find_first_not_of("0123456789") == std::string::npos;
        if (rule == std::end(kNames) || !digits || std::atoi(number.c_str()) > 300 || words >> more) {
            error += (error.empty() ? "" : ", ") + name + (number.empty() ? "" : " " + number);
            continue;
        }
        rules.*rule->value = std::atoi(number.c_str());
    }
    return rules;
}

DuelLevels match_rules_levels(int first, int second, int percent) {
    const int gap = std::clamp((first - second) * percent / 100, -30, 30);
    return {std::max(gap, 0), std::max(-gap, 0)};
}

namespace {
MatchRules g_rules;
bool playing() { return !host_online_session() && !versus_on() && wm_link() == nullptr; }
}  // namespace

int match_rules_luck() { return g_rules.luck != 100 && playing() ? g_rules.luck : 100; }

void match_rules_set_for_test(const MatchRules& rules) { g_rules = rules; }

#ifdef NTR_MATCH_FN_RESOLVE

namespace {

const int kOwner = 0;  // the hooks' owner in the registry (the runtime, not a mod)

// The word of a formula that the dice go up to.
uint32_t dice_of(const IeHookCall* call) { return rd32(call->args[0] + NTR_MATCH_DUEL_TYPES) + call->args[3] * 0x20 + 4; }

int power_before(IeHookCall* call, void*) {
    if (g_rules.luck == 100 || !call->args[1] || !playing()) return IE_HOOK_CONTINUE;
    const uint16_t dice = rd16(dice_of(call));
    modhooks::memo(call) = 0x10000u | dice;
    wr16(dice_of(call), uint16_t(std::min(dice * g_rules.luck / 100, 0xFFFF)));
    return IE_HOOK_CONTINUE;
}

int power_after(IeHookCall* call, void*) {
    if (const uint32_t kept = modhooks::memo(call)) wr16(dice_of(call), uint16_t(kept));
    if (g_rules.tired == 100 || !call->args[1] || !playing()) return IE_HOOK_CONTINUE;
    Cpu& c = *reinterpret_cast<Cpu*>(call->cpu);
    const int power = int32_t(c.r[0]);
    const Cpu saved = c;
    c.r[0] = call->args[0];
    c.r[1] = call->args[1];
    call_address(c, NTR_MATCH_FN_TIRED);
    const bool tired = c.r[0] != 0;
    c = saved;
    if (tired) c.r[0] = uint32_t(std::max(power * (1000 - 3 * g_rules.tired) / 700, 0));
    return IE_HOOK_CONTINUE;
}

int bonus_after(IeHookCall* call, void*) {
    if ((call->args[1] != 5 && call->args[1] != 6) || g_rules.elements == 100 || !playing()) return IE_HOOK_CONTINUE;
    Cpu& c = *reinterpret_cast<Cpu*>(call->cpu);
    c.r[0] = uint32_t(int32_t(c.r[0]) * g_rules.elements / 100);
    return IE_HOOK_CONTINUE;
}

// (match, player, -, duel, distance): the other player's slot is in the duel.
int other_slot(const IeHookCall* call) { return int8_t(rd8(call->args[3] + 0x0C)); }

int resolve_before(IeHookCall* call, void*) {
    const int slot = other_slot(call);
    const uint32_t me = call->args[1], other = slot >= 0 ? roster_entry(uint32_t(slot)) : 0;
    if (g_rules.levels == 100 || !me || !other || !playing()) return IE_HOOK_CONTINUE;
    const int mine = rd8(me + NTR_MATCH_ROSTER_LEVEL), his = rd8(other + NTR_MATCH_ROSTER_LEVEL);
    const DuelLevels seen = match_rules_levels(mine, his, g_rules.levels);
    modhooks::memo(call) = 0x1000000u | uint32_t(slot) << 16 | uint32_t(mine) << 8 | uint32_t(his);
    wr8(me + NTR_MATCH_ROSTER_LEVEL, uint8_t(seen.first));
    wr8(other + NTR_MATCH_ROSTER_LEVEL, uint8_t(seen.second));
    return IE_HOOK_CONTINUE;
}

int resolve_after(IeHookCall* call, void*) {
    const uint32_t kept = modhooks::memo(call);
    if (!kept) return IE_HOOK_CONTINUE;
    wr8(call->args[1] + NTR_MATCH_ROSTER_LEVEL, uint8_t(kept >> 8));
    wr8(roster_entry(kept >> 16 & 0xFF) + NTR_MATCH_ROSTER_LEVEL, uint8_t(kept));
    return IE_HOOK_CONTINUE;
}

int range_after(IeHookCall* call, void*) {
    if (g_rules.shot_range == 100 || !playing()) return IE_HOOK_CONTINUE;
    Cpu& c = *reinterpret_cast<Cpu*>(call->cpu);
    c.r[0] = uint32_t(int64_t(int32_t(c.r[0])) * g_rules.shot_range / 100);
    return IE_HOOK_CONTINUE;
}

void add(const char* where, int32_t kind, IeHookFn fn) {
    modhooks::Target target;
    std::string error;
    if (!modhooks::resolve(where, target, error)) NTR_LOG("[match] no rule on %s: %s\n", where, error.c_str());
    else if (modhooks::add(&kOwner, target, kind, fn, nullptr) < 0) NTR_LOG("[match] no rule on %s\n", where);
}

}  // namespace

#endif

void match_rules_install_hooks() {
    static bool done = false;
    if (done || modhooks::locked()) return;
    done = true;
    const char* asked = std::getenv("NTR_MATCH_RULES");
    const std::string text = asked ? asked : host_config().get("game", "match_rules");
    std::string error;
    g_rules = match_rules_parse(text, error);
    if (!error.empty()) NTR_LOG("[match] match_rules not understood: %s\n", error.c_str());
    if (g_rules == MatchRules{}) return;
#ifdef NTR_MATCH_FN_RESOLVE
    NTR_LOG("[match] rules changed: luck %d, elements %d, tired %d, levels %d, shot_range %d\n", g_rules.luck, g_rules.elements,
            g_rules.tired, g_rules.levels, g_rules.shot_range);
    add(NTR_MATCH_FN_POWER_HOOK, IE_HOOK_PRE, power_before);
    add(NTR_MATCH_FN_POWER_HOOK, IE_HOOK_POST, power_after);
    add(NTR_MATCH_FN_BONUS, IE_HOOK_POST, bonus_after);
    add(NTR_MATCH_FN_RESOLVE, IE_HOOK_PRE, resolve_before);
    add(NTR_MATCH_FN_RESOLVE, IE_HOOK_POST, resolve_after);
    add(NTR_MATCH_FN_RANGE_HOOK, IE_HOOK_POST, range_after);
#else
    g_rules = {};
    NTR_LOG("[match] match_rules: not known in this game\n");
#endif
}

}  // namespace ntr
