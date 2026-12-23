// Match difficulty, the rivals' decisions (roadmap 4.6, docs/modding/MATCH-AI.md "Who decides
// what"): hooks on the routines the game's AI asks before a rival holder shoots or passes, and on
// MatchStats_Reset (the rivals' stats, match_stats_after_reset). They
// use the native mods' hook registry (mod_hooks.h), installed by the runtime before any mod, and
// only change something in hard and expert (match_ai_decisions(): never online, never in normal).
//
//  - ShotZone and ShotChance (after the routine): a rival in a good place (match_shot_verdict:
//    near our goal, not from a closed angle) is told yes; in expert, a long shot from a closed
//    angle is told no. The routine still runs first, so the game's dice are rolled as usual.
//  - PassScore (after the routine): the points the game gives each receiver of an ordinary pass
//    (PassChoose takes the best) get a bonus for an open receiver ahead (match_pass_bonus).
//  - PassTarget (instead, then the routine itself): the game tries the holder's teammates in
//    their team order and passes to the first one its checks accept (in reach, lane clear). The
//    hook gives TeamMember a new order for that call (match_pass_order: the most open teammate
//    ahead first), so the game's own checks pick the receiver and compute the kick.
#include <cstdio>
#include <string>

#include <ntr/guest.h>

#include "game.h"
#include "mod_hooks.h"
#include "runtime.h"

namespace ntr {

#if defined(NTR_MATCH_ROSTER) && defined(NTR_MATCH_FN_PASS_TARGET)

namespace {

const int kOwner = 0;  // the hooks' owner in the registry (the runtime, not a mod)

// The pass being decided: TeamMember's new order for this team, -1: none.
int64_t g_order_team = -1;
uint8_t g_order[11];

Cpu& cpu_of(IeHookCall* call) { return *reinterpret_cast<Cpu*>(call->cpu); }

void note(const char* what, uint32_t entry, uint32_t from, uint32_t to) {
    if (!match_ai_decision_log()) return;
    const int index = int((entry - NTR_MATCH_ROSTER) / NTR_MATCH_ROSTER_SIZE);
    NTR_LOG("[match] %s: player %d, %u -> %u\n", what, index, from, to);
}

int stats_reset_after(IeHookCall* call, void*) {
    match_stats_after_reset(call->args[0]);
    return IE_HOOK_CONTINUE;
}

int shot_zone_after(IeHookCall* call, void*) {
    if (!match_ai_decisions()) return IE_HOOK_CONTINUE;
    Cpu& c = cpu_of(call);
    if (match_shot_decision(call->args[1]) == 1 && c.r[0] == 0) {
        note("shot zone", call->args[1], 0, 1);
        c.r[0] = 1;
    }
    return IE_HOOK_CONTINUE;
}

[[maybe_unused]] int shot_chance_after(IeHookCall* call, void*) {
    if (!match_ai_decisions()) return IE_HOOK_CONTINUE;
    Cpu& c = cpu_of(call);
    const int verdict = match_shot_decision(call->args[1]);
    if (verdict >= 0 && c.r[0] != uint32_t(verdict)) {
        note("shot", call->args[1], c.r[0], uint32_t(verdict));
        c.r[0] = uint32_t(verdict);
    }
    return IE_HOOK_CONTINUE;
}

// TeamMember(match, team, i): the game's own routine, called from here.
uint32_t team_member(Cpu& c, uint32_t match, uint32_t team, uint32_t i) {
    const Cpu saved = c;
    c.r[0] = match;
    c.r[1] = team;
    c.r[2] = i;
    c.r[14] = 0;  // the generated code returns to its C++ caller
    call_address(c, NTR_MATCH_FN_TEAM_MEMBER);
    const uint32_t member = c.r[0];
    c = saved;
    return member;
}

// PassScore(match, holder, flags, receiver, ...): the points of one receiver for PassChoose.
int pass_score_after(IeHookCall* call, void*) {
    if (!match_ai_decisions()) return IE_HOOK_CONTINUE;
    const int bonus = match_pass_receiver_bonus(call->args[1], call->args[3]);
    if (bonus != 0) {
        Cpu& c = cpu_of(call);
        note("pass score", call->args[3], c.r[0], uint32_t(int32_t(c.r[0]) + bonus));
        c.r[0] = uint32_t(int32_t(c.r[0]) + bonus);
    }
    return IE_HOOK_CONTINUE;
}

int pass_target_instead(IeHookCall* call, void*) {
    if (match_ai_decisions() && g_order_team < 0) {
        Cpu& c = cpu_of(call);
        const uint32_t match = call->args[0], holder = call->args[1];
        const uint32_t team = rd8(holder + NTR_MATCH_ROSTER_TEAM);
        uint32_t members[11];
        for (uint32_t i = 0; i < 11; i++) members[i] = team_member(c, match, team, i);
        if (match_pass_order(holder, members, g_order)) g_order_team = team;
    }
    modhooks::call_original(call);
    if (g_order_team >= 0 && match_ai_decision_log() && cpu_of(call).r[0]) {
        note("pass, first receiver tried", call->args[1], 0, g_order[0]);
    }
    g_order_team = -1;
    return IE_HOOK_CONTINUE;
}

int team_member_instead(IeHookCall* call, void*) {
    if (g_order_team >= 0 && call->args[1] == uint32_t(g_order_team) && call->args[2] < 11) {
        cpu_of(call).r[2] = g_order[call->args[2]];
    }
    modhooks::call_original(call);
    return IE_HOOK_CONTINUE;
}

void add(const char* where, int32_t kind, IeHookFn fn) {
    modhooks::Target target;
    std::string error;
    if (!modhooks::resolve(where, target, error)) {
        NTR_LOG("[match] no hook on %s: %s\n", where, error.c_str());
        return;
    }
    if (modhooks::add(&kOwner, target, kind, fn, nullptr) < 0) NTR_LOG("[match] no hook on %s\n", where);
}

}  // namespace

void match_ai_install_hooks() {
    static bool done = false;
    if (done || modhooks::locked()) return;
    done = true;
    char member[16];
    std::snprintf(member, sizeof member, "0x%08x", unsigned(NTR_MATCH_FN_TEAM_MEMBER));
    add(NTR_MATCH_FN_STATS_RESET, IE_HOOK_POST, stats_reset_after);
    add(NTR_MATCH_FN_SHOT_ZONE, IE_HOOK_POST, shot_zone_after);
#ifdef NTR_MATCH_FN_SHOT_CHANCE  // the 2008 build of IE1 has not this second roll
    add(NTR_MATCH_FN_SHOT_CHANCE, IE_HOOK_POST, shot_chance_after);
#endif
    add(NTR_MATCH_FN_PASS_SCORE, IE_HOOK_POST, pass_score_after);
    add(NTR_MATCH_FN_PASS_TARGET, IE_HOOK_REPLACE, pass_target_instead);
    add(member, IE_HOOK_REPLACE, team_member_instead);
}

#else

void match_ai_install_hooks() {}

#endif

}  // namespace ntr
