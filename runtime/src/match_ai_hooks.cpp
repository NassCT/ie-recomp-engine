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
//  - The commands of the duels (after the routine): the game's choice for a rival in a field duel,
//    for a shot or a save is replaced by the command that wins most often (match_choose_command),
//    each command's power being asked to the game's own formula, dice at their mean. Only what the
//    screen shows is used: the two players, never the command the player is choosing. A command the
//    story imposes is left alone.
#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <string>

#include <ntr/guest.h>

#include "game.h"
#include "match_brain.h"
#include "match_roster.h"
#include "match_rules.h"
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

// --- The commands of the duels ---------------------------------------------------------------
// Not on the Japanese IE1: the addresses of its 2008 build are not known yet.
#ifdef NTR_MATCH_FN_DUEL_COMMAND

// Not one command: the game makes this man take a technique each time he can (the star of a rival team, in most of IE1's
// story matches). Legend plays him as the others; below it he is left alone, as any move the story imposes.
constexpr uint16_t kAlwaysTechnique = 0x1FF;
bool imposes(uint32_t order, int level) {
    const uint16_t command = rd16(order + NTR_MATCH_ORDER_COMMAND);
    return command != 0 && !(command == kAlwaysTechnique && level == 3);
}

enum Role { kAttack = 0, kDefend = 1, kShoot = 2, kSave = 3 };

// A guest routine called from a hook: four registers, the rest on the stack, below what the hooked
// routine uses.
uint32_t ask(Cpu& c, uint32_t address, uint32_t r0, uint32_t r1, uint32_t r2 = 0, uint32_t r3 = 0,
             uint32_t s0 = 0, uint32_t s1 = 0, uint32_t s2 = 0) {
    const Cpu saved = c;
    c.r[13] -= 0x40;
    c.r[0] = r0;
    c.r[1] = r1;
    c.r[2] = r2;
    c.r[3] = r3;
    wr32(c.r[13], s0);
    wr32(c.r[13] + 4, s1);
    wr32(c.r[13] + 8, s2);
    c.r[14] = 0;
    call_address(c, address);
    const uint32_t result = c.r[0];
    c = saved;
    return result;
}

uint32_t entry_of_slot(int slot) {
    const uint32_t e = slot >= 0 && slot < int(NTR_MATCH_ROSTER_COUNT) ? roster_entry(uint32_t(slot)) : 0;
    return e && rd32(e + NTR_MATCH_ROSTER_ORDER) ? e : 0;
}

uint32_t command_record(uint32_t match, uint32_t id) { return rd32(match + NTR_MATCH_COMMANDS) + id * 0x1C; }

// The power formula of a command (Match_DuelPower's type), as the duels use them: 0x0217DA60 (shots) and
// 0x02076280 (field duels) on the French IE2 cartridge.
uint32_t power_type(uint32_t match, uint32_t id, Role role) {
    const uint32_t record = command_record(match, id);
    const uint8_t category = rd8(record);
    const bool technique = category >= 5 && category <= 8;
    switch (role) {
        case kAttack: return technique ? 0x19 : 1;
        case kDefend: return technique ? 0x1B : 3;
        case kSave: return technique ? 0x0A : 8;
        default: return technique ? 9 : id == 0x15 ? 5 : id == 0x16 || id == 0x17 ? 6 : 4;
    }
}

// `dice` 1: at their mean (nothing is rolled), 0: rolled, as in the duel.
int power(Cpu& c, uint32_t match, uint32_t player, uint32_t id, Role role, uint32_t opponent, uint32_t dice) {
    return int32_t(ask(c, NTR_MATCH_FN_POWER, match, player, command_record(match, id), power_type(match, id, role), 0,
                       dice, opponent));
}

MatchPower power_of(Cpu& c, uint32_t match, uint32_t player, uint32_t id, Role role, uint32_t opponent) {
    MatchPower p;
    p.range = rd16(rd32(match + NTR_MATCH_DUEL_TYPES) + power_type(match, id, role) * 0x20 + 4) * match_rules_luck() / 100;
    p.low = float(power(c, match, player, id, role, opponent, 1)) - 0.5f * p.range;
    return p;
}

// The techniques `player` can take now against `opponent` (TP, the partners near enough, ...).
int techniques(Cpu& c, uint32_t match, uint32_t player, uint32_t opponent, Role role, uint32_t out[4]) {
    const uint32_t list = c.r[13] - 0x20;
    const Cpu saved = c;
    c.r[13] -= 0x40;  // `list` stays above the called routine's stack
    const int n = int(ask(c, NTR_MATCH_FN_TECHNIQUES, match, player, opponent, role >= kShoot ? 1 : 0,
                          role == kDefend || role == kSave ? 1 : 0, list, 4));
    c = saved;
    const int count = std::clamp(n, 0, 4);
    for (int i = 0; i < count; i++) out[i] = rd32(list + uint32_t(i) * 4);
    return count;
}

// The two basic commands of a role, `air`: for a ball in the air. The second is the stronger one
// (+15 or +20), with more fouls in a field duel; a keeper who takes it (0x1F) lets the ball go.
const uint32_t* basics(Role role, bool air) {
    static constexpr uint32_t kGround[4][2] = {{0x03, 0x02}, {0x0A, 0x0B}, {0x14, 0x15}, {0x1E, 0x1F}};
    static constexpr uint32_t kAir[4][2] = {{0x01, 0x02}, {0x0C, 0x0B}, {0x16, 0x17}, {0x1E, 0x1F}};
    return air ? kAir[role] : kGround[role];
}

Role other(Role role) { return Role(role ^ 1); }

// A technique made for long shots loses less with the distance.
bool far_shot(uint32_t match, uint32_t id) {
    const uint32_t record = command_record(match, id);
    return rd8(record) == 7 && (rd8(record + 0xF) & 1) != 0;
}

// A shot's power from this far (match_shot_bonus). `range`: the one the game gives the shooter, pixels.
MatchPower shot_from(const MatchPower& p, float distance, int range, bool far) {
    const float part = 1.0f + 0.01f * float(match_shot_bonus(int(distance), range, far));
    return {p.low * part, p.range * part};
}

int game_shot_range(Cpu& c, uint32_t match, uint32_t player) {
#ifdef NTR_MATCH_FN_SHOT_RANGE
    return int32_t(ask(c, NTR_MATCH_FN_SHOT_RANGE, match, player)) >> 12;
#else
    return 0;
#endif
}

// The command `me` should take against `opponent`; `picked`: the game's own choice.
uint32_t best_command(Cpu& c, uint32_t match, int level, uint32_t me, uint32_t opponent, Role role, uint32_t picked,
                      bool air, bool own_area) {
    // What the opponent may answer: one of his basic commands, or his strongest technique if he has one.
    MatchPower answers[3];
    float weights[3] = {0.5f, 0.5f, 0.0f};
    const Role theirs = other(role);
    // Legend knows what the distance does to a shot; the other levels weigh it as if it were nothing.
    const uint32_t shooter = role == kShoot ? me : opponent;
    const float distance = level == 3 && role >= kShoot ? match_brain_distance(shooter) : 0;
    const int range = distance > 0 && distance < 4000 ? game_shot_range(c, match, shooter) : 0;
    auto weigh = [&](uint32_t man, uint32_t id, Role as, uint32_t other_man) {
        const MatchPower p = power_of(c, match, man, id, as, other_man);
        return as == kShoot && range > 0 ? shot_from(p, distance, range, far_shot(match, id)) : p;
    };
    for (int i = 0; i < 2; i++) answers[i] = weigh(opponent, basics(theirs, air)[i], theirs, me);
    uint32_t list[4];
    for (int i = 0, n = techniques(c, match, opponent, me, theirs, list); i < n; i++) {
        const MatchPower p = weigh(opponent, list[i], theirs, me);
        if (weights[2] == 0 || p.low + 0.5f * p.range > answers[2].low + 0.5f * answers[2].range) answers[2] = p;
        weights[0] = weights[1] = 0.3f;
        weights[2] = 0.4f;
    }
    if (level == 3) match_brain_answers(int16_t(rd16(opponent + NTR_MATCH_ROSTER_SLOT)) >= 16, theirs, weights);
    DuelChoice commands[8];
    uint32_t ids[8];
    int n = 0, index = -1;
    const float tp = std::max(1.0f, float(int16_t(rd16(me + 0x96))));
    auto consider = [&](uint32_t id, bool technique) {
        const uint32_t record = command_record(match, id);
        DuelChoice& m = commands[n];
        m = DuelChoice{};
        m.technique = technique;
        if (role == kAttack || role == kDefend) m.risk = float(rd8(record + 1)) / 100.0f;
        if (role == kSave && (id == 0x1F || rd8(record + 0xE) != 0)) m.risk = 0.1f;  // the ball is not held
        m.cost = technique ? std::min(1.0f, float(rd16(record + 4)) / tp) : 0.0f;
        const MatchPower mine = weigh(me, id, role, opponent);
        for (int i = 0; i < 3; i++) {
            if (weights[i] > 0) m.win += weights[i] * match_power_beats(mine, answers[i]);
        }
        if (id == picked) index = n;
        ids[n++] = id;
    };
    for (int i = 0; i < 2; i++) consider(basics(role, air)[i], false);
    for (int i = 0, k = techniques(c, match, me, opponent, role, list); i < k; i++) consider(list[i], true);
    if (index < 0) return picked;  // not a command of this duel
    float cost = 0;
    for (int i = 0; i < n; i++) cost = std::max(cost, commands[i].cost);
    const float price = level == 3 ? match_brain_price(me, cost, true) : 1;
    const int best = match_choose_command(level, commands, n, index, role >= kShoot, own_area, price);
    return best < 0 ? picked : ids[best];
}

#ifdef NTR_MATCH_FN_HOLDER
// --- The brain's holder (match_brain.cpp) ------------------------------------------------------

// The game settles some shots before it compares the powers (Match_ResolveDuel, 0x0217DA60 on the French IE2): a man
// it plays, more than 6 levels above the other, is given the shot or the save with this chance.
float settled(uint32_t man, uint32_t other, int from) {
    static constexpr int kSteps[8][2] = {{20, 90}, {18, 50}, {16, 40}, {14, 30}, {12, 20}, {10, 10}, {8, 8}, {6, 5}};
    if ((rd16(man + NTR_MATCH_ROSTER_FLAGS) & 0x40) == 0) return 0;
    const int above = int(rd8(man + NTR_MATCH_ROSTER_LEVEL)) - int(rd8(other + NTR_MATCH_ROSTER_LEVEL));
    for (const auto& step : kSteps) {
        if (above >= step[0] + from) return float(step[1]) / 100.0f;
    }
    return 0;
}

// A shot of `shooter` against the other team's keeper: what each of his commands is worth, and the keeper's answers.
struct ShotOdds {
    MatchPower shot[6], save[3];
    bool far[6] = {};
    float weights[3] = {0.5f, 0.5f, 0.0f};
    int n = 0, range = 0;  // the range the game gives him, pixels
    float given = 0, saved = 0;
    float drain = 0;  // BrainShot::drain
    // The chance (0-1) of a goal from this far, with his best command.
    float at(float distance) const {
        float best = 0;
        for (int i = 0; i < n; i++) {
            const MatchPower p = shot_from(shot[i], distance, range, far[i]);
            float win = 0;
            for (int k = 0; k < 3; k++) {
                if (weights[k] > 0) win += weights[k] * match_power_beats(p, save[k]);
            }
            best = std::max(best, win);
        }
        return (1 - saved) * (given + (1 - given) * best);
    }
};

ShotOdds shot_odds(Cpu& c, uint32_t match, uint32_t shooter) {
    ShotOdds s;
    const uint32_t keeper = ask(c, NTR_MATCH_FN_KEEPER_OF, match, rd8(shooter + NTR_MATCH_ROSTER_TEAM) ^ 1u);
    if (!keeper) return s;
    s.range = game_shot_range(c, match, shooter);
    uint32_t list[4];
    float cost = 0;
    for (int i = 0; i < 2; i++) s.save[i] = power_of(c, match, keeper, basics(kSave, false)[i], kSave, shooter);
    for (int i = 0, n = techniques(c, match, keeper, shooter, kSave, list); i < n; i++) {
        const MatchPower p = power_of(c, match, keeper, list[i], kSave, shooter);
        if (i == 0 || p.low + 0.5f * p.range > s.save[2].low + 0.5f * s.save[2].range) s.save[2] = p, cost = float(rd16(command_record(match, list[i]) + 4));
        s.weights[0] = s.weights[1] = 0.3f;
        s.weights[2] = 0.4f;
    }
    match_brain_answers(int16_t(rd16(keeper + NTR_MATCH_ROSTER_SLOT)) >= 16, kSave, s.weights);
    s.drain = s.weights[2] * std::min(1.0f, cost / std::max(1.0f, float(int16_t(rd16(keeper + 0x96)))));
    auto consider = [&](uint32_t id) {
        s.far[s.n] = far_shot(match, id);
        s.shot[s.n++] = power_of(c, match, shooter, id, kShoot, keeper);
    };
    consider(basics(kShoot, false)[0]);
    consider(basics(kShoot, false)[1]);
    for (int i = 0, n = techniques(c, match, shooter, keeper, kShoot, list); i < n; i++) consider(list[i]);
    s.given = settled(shooter, keeper, 0);
    s.saved = settled(keeper, shooter, 1);
    return s;
}

// SetAction with a kick target (1/4096 of a pixel).
void kick(Cpu& c, uint32_t match, uint32_t player, uint32_t action, int receiver, uint32_t x, uint32_t y) {
    const Cpu saved = c;
    const uint32_t target = c.r[13] - 0x20;
    c.r[13] -= 0x40;  // `target` stays above the called routine's stack
    wr32(target, x);
    wr32(target + 4, y);
    ask(c, NTR_MATCH_FN_SET_ACTION, match, player, action, uint32_t(receiver), 0, target, 0);
    c = saved;
}

float shot_range(Cpu& c, uint32_t match, uint32_t player) {
    return float(int32_t(ask(c, NTR_MATCH_FN_SHOT_RANGE, match, player))) / 4096.0f / 0.8f;
}

// What `me` and his team mates could do with a shot, for those who may be in range when a pass reaches them.
void shots_of_team(Cpu& c, uint32_t match, uint32_t me, BrainShot shots[32]) {
    const bool rivals = int16_t(rd16(me + NTR_MATCH_ROSTER_SLOT)) >= 16;
    for (uint32_t i = 0; i < NTR_MATCH_ROSTER_COUNT; i++) {
        const uint32_t e = roster_entry(i);
        if (!e || (rd16(e + NTR_MATCH_ROSTER_FLAGS) & NTR_MATCH_KEEPER_FLAG) != 0) continue;
        const int slot = int16_t(rd16(e + NTR_MATCH_ROSTER_SLOT));
        if (slot < 0 || slot >= 32 || (slot >= 16) != rivals || !match_in_ram(rd32(e + NTR_MATCH_ROSTER_ORDER))) continue;
        const float range = shot_range(c, match, e);
        if (!match_brain_in_range(e, range + 60)) continue;
        const ShotOdds odds = shot_odds(c, match, e);
        BrainShot& s = shots[slot];
        s.range = range;
        s.drain = odds.drain;
        for (int k = 0; k < BrainShot::kSteps; k++) s.chance[k] = odds.at(range * float(k + 1) / float(BrainShot::kSteps));
    }
}

bool brain_plays(uint32_t player) {
    // A move the story imposes is left alone.
    const uint32_t order = rd32(player + NTR_MATCH_ROSTER_ORDER);
    if (!match_in_ram(order) || imposes(order, 3)) return false;
    return match_ai_side_level(int16_t(rd16(player + NTR_MATCH_ROSTER_SLOT)) >= 16) == 3 && match_open_play();
}

int holder_instead(IeHookCall* call, void*) {
    const uint32_t match = call->args[0], me = call->args[1];
    Cpu& c = cpu_of(call);
    BrainMove move;
    float chance = 0;
    if (rd8(match + NTR_MATCH_STORY_SHOT) == 0 && brain_plays(me)) {
        BrainShot shots[32];
        shots_of_team(c, match, me, shots);
        move = match_brain_decide(me, shots);
        chance = shots[int16_t(rd16(me + NTR_MATCH_ROSTER_SLOT)) & 31].at(match_brain_distance(me));
    }
    if (!move.known) {
        modhooks::call_original(call);
        return IE_HOOK_CONTINUE;
    }
    if (match_ai_decision_log()) {
        NTR_LOG("[brain] %d %s to %d chance %.2f\n", int(rd16(me + NTR_MATCH_ROSTER_SLOT)),
                move.kind == BrainMove::kShoot ? "shoots" : move.kind == BrainMove::kPass ? "passes" : "keeps",
                move.receiver, double(chance));
    }
    if (move.kind == BrainMove::kShoot) {
        const Cpu saved = c;
        const uint32_t target = c.r[13] - 0x20;
        c.r[13] -= 0x40;
        const bool aims = ask(c, NTR_MATCH_FN_SHOT_TARGET, match, me, 2 | 0x200, target) != 0;
        c = saved;
        const uint32_t x = rd32(target), y = rd32(target + 4);
        if (aims) {
            ask(c, NTR_MATCH_FN_SHOT_KIND, match, 0);
            kick(c, match, me, 0x1B, -1, x, y);
            c.r[0] = 1;
            return IE_HOOK_CONTINUE;
        }
    }
    if (move.kind == BrainMove::kPass) {
        kick(c, match, me, 0x1A, move.receiver, uint32_t(int32_t(move.x * 4096.0f)), uint32_t(int32_t(move.y * 4096.0f)));
        ask(c, NTR_MATCH_FN_PASS_PAUSE, match, 3);
    }
    c.r[0] = move.kind == BrainMove::kPass ? 1 : 0;
    return IE_HOOK_CONTINUE;
}

// Where the holder runs when he keeps the ball: the game's place, then the brain's.
int dribble_after(IeHookCall* call, void*) {
    float x = 0, y = 0;
    if (!brain_plays(call->args[1]) || !match_brain_dribble(call->args[1], x, y)) return IE_HOOK_CONTINUE;
    wr32(call->args[2], uint32_t(int32_t(x * 4096.0f)));
    wr32(call->args[2] + 4, uint32_t(int32_t(y * 4096.0f)));
    return IE_HOOK_CONTINUE;
}
#endif

// Before the routines, which may clear what they read: the players whose command the story imposes, a bit for
// each slot, kept with the call (modhooks::memo) rather than in a variable of ours: a savestate keeps the
// call with the game's stacks.
constexpr uint32_t kAllImposed = 0xFFFFFFFFu;
static_assert(NTR_MATCH_ROSTER_COUNT <= 32);

uint32_t imposed_players() {
    uint32_t mask = 0;
    for (uint32_t i = 0; i < NTR_MATCH_ROSTER_COUNT; i++) {
        const uint32_t e = roster_entry(i);
        if (!e) continue;
        const uint32_t order = rd32(e + NTR_MATCH_ROSTER_ORDER);
        if (order >= 0x02000000u && order < 0x023FFF00u && imposes(order, match_ai_level())) mask |= 1u << i;
    }
    return mask;
}

int command_before(IeHookCall* call, void*) {
    modhooks::memo(call) = imposed_players();
    return IE_HOOK_CONTINUE;
}

int shot_command_before(IeHookCall* call, void*) {
    modhooks::memo(call) = rd8(call->args[0] + NTR_MATCH_STORY_SHOT) != 0 ? kAllImposed : imposed_players();
    return IE_HOOK_CONTINUE;
}

// A rival the game plays, whose command the story does not impose.
bool free_rival(uint32_t entry, uint32_t imposed) {
    if (!entry) return false;
    const int slot = int16_t(rd16(entry + NTR_MATCH_ROSTER_SLOT));
    const uint32_t order = rd32(entry + NTR_MATCH_ROSTER_ORDER);
    return slot >= 16 && slot < 32 && !(imposed >> slot & 1) && (rd16(entry + NTR_MATCH_ROSTER_FLAGS) & 0x40) != 0 && order != 0 &&
           !imposes(order, match_ai_level());
}

void replace_command(IeHookCall* call, uint32_t me, uint32_t opponent, Role role, bool air) {
    if (!free_rival(me, modhooks::memo(call)) || !opponent) return;
    const uint32_t match = call->args[0], out = call->args[2], picked = rd32(out);
    if (picked == 0 || picked >= 0x200) return;
    Cpu& c = cpu_of(call);
    const bool area = role == kDefend && match_in_own_area(me);
    const uint32_t best = best_command(c, match, match_ai_level(), me, opponent, role, picked, air, area);
    if (best == picked) return;
    note(role == kAttack ? "duel, attack" : role == kDefend ? "duel, defence" : role == kShoot ? "shot command" : "save",
         me, picked, best);
    wr32(out, best);
}

// Measurements only (NTR_MATCH_OURS): our player's command too, taken as the rivals take theirs.
void choose_ours([[maybe_unused]] IeHookCall* call, [[maybe_unused]] uint32_t me, [[maybe_unused]] uint32_t opponent,
                 [[maybe_unused]] Role role, [[maybe_unused]] bool air) {
#ifdef NTR_MATCH_CHOICES
    const int level = match_ai_side_level(false);
    if (level == 0 || !me || !opponent || int16_t(rd16(me + NTR_MATCH_ROSTER_SLOT)) >= 16) return;
    Cpu& c = cpu_of(call);
    const uint32_t best = best_command(c, call->args[0], level, me, opponent, role, basics(role, air)[0], air,
                                       role == kDefend && match_in_own_area(me));
    wr16(NTR_MATCH_CHOICES, uint16_t(best));
#endif
}

int duel_command_after(IeHookCall* call, void*) {
    if (!match_ai_duels()) return IE_HOOK_CONTINUE;
    Cpu& c = cpu_of(call);
    const uint32_t match = call->args[0];
    const uint32_t duel = ask(c, NTR_MATCH_FN_DUEL, match, 0);
    if (!duel) return IE_HOOK_CONTINUE;
    const uint32_t holder = entry_of_slot(int8_t(rd8(duel + 4))), defender = entry_of_slot(int8_t(rd8(duel + 7)));
    if (!holder || !defender) return IE_HOOK_CONTINUE;
    const bool attacks = rd8(holder + NTR_MATCH_ROSTER_TEAM) == uint8_t(call->args[1]);
    replace_command(call, attacks ? holder : defender, attacks ? defender : holder, attacks ? kAttack : kDefend,
                    (rd8(duel + 0x12) & 8) != 0);
    choose_ours(call, attacks ? defender : holder, attacks ? holder : defender, attacks ? kDefend : kAttack,
                (rd8(duel + 0x12) & 8) != 0);
    return IE_HOOK_CONTINUE;
}

// The player who shoots: the ball's holder, else the last one.
uint32_t shooter_of() {
    const uint32_t holder = entry_of_slot(int32_t(rd32(NTR_MATCH_BALL + NTR_MATCH_BALL_HOLDER)));
    return holder ? holder : entry_of_slot(int32_t(rd32(NTR_MATCH_BALL + NTR_MATCH_BALL_HOLDER + 4)));
}

void shot_or_save(IeHookCall* call, bool shot) {
    Cpu& c = cpu_of(call);
    const uint32_t match = call->args[0], side = call->args[1], shooter = shooter_of();
    if (!shooter) return;
    const uint32_t team = rd8(shooter + NTR_MATCH_ROSTER_TEAM);
    const uint32_t keeper = ask(c, NTR_MATCH_FN_KEEPER_OF, match, team ^ 1);
    if (!keeper) return;
    const bool air = (rd8(NTR_MATCH_BALL + 0x59) & 0x80) != 0;
    if (match_ai_level() == 3) match_brain_shot(int16_t(rd16(shooter + NTR_MATCH_ROSTER_SLOT)));
#ifdef NTR_MATCH_FN_HOLDER
    if (match_ai_decision_log()) {
        NTR_LOG("[xg] %d %.3f from %d\n", int(rd16(shooter + NTR_MATCH_ROSTER_SLOT)), double(shot_odds(c, match, shooter).at(match_brain_distance(shooter))),
                int(match_brain_distance(shooter)));
    }
#endif
    if (team != side) choose_ours(call, shooter, keeper, kShoot, air);
    else choose_ours(call, keeper, shooter, kSave, air);
    if (team != side) replace_command(call, keeper, shooter, kSave, air);
    else if (shot) replace_command(call, shooter, keeper, kShoot, air);
}

int shot_command_after(IeHookCall* call, void*) {
    if (match_ai_duels()) shot_or_save(call, true);
    return IE_HOOK_CONTINUE;
}

int keeper_command_after(IeHookCall* call, void*) {
    if (match_ai_duels()) shot_or_save(call, false);
    return IE_HOOK_CONTINUE;
}

#ifdef NTR_MATCH_TRIAL
// A build for measurements only (-DNTR_MATCH_TRIAL, docs/modding/MATCH-AI.md "Trials of duels"): at the first
// field duel of a match, NTR_MATCH_TRIAL=n plays n duels of each kind between every rival and every one of
// our players at each level. The game's own routines pick the rival's command and roll the powers.
struct TrialSum {
    int duels = 0, won = 0, techniques = 0, fouls = 0;
};

int trial_roll(int n) {
    static uint32_t seed = 12345;
    seed = seed * 1664525u + 1013904223u;
    return int((seed >> 16) % uint32_t(n));
}

uint32_t trial_address(const char* where) {
    modhooks::Target target;
    std::string error;
    return modhooks::resolve(where, target, error) ? target.address : 0;
}

void trial_duel(Cpu& c, uint32_t match, int level, uint32_t routine, uint32_t me, uint32_t opponent, Role role, bool good,
                TrialSum& sum) {
    const uint32_t out = c.r[13] - 0x10;
    const Cpu saved = c;
    c.r[13] -= 0x40;
    wr32(out, 0);
    match_ai_set_level(level);  // the host sets it again every frame
    ask(c, routine, match, rd8(me + NTR_MATCH_ROSTER_TEAM), out);
    const uint32_t id = rd32(out);
    const Role theirs = other(role);
    uint32_t answer = basics(theirs, false)[trial_roll(2)];
    if (good) answer = best_command(c, match, 2, opponent, me, theirs, answer, false, false);
    const int mine = power(c, match, me, id, role, opponent, 0);
    const int his = power(c, match, opponent, answer, theirs, me, 0);
    c = saved;
    const uint8_t category = rd8(command_record(match, id));
    sum.duels++;
    if (category >= 5 && category <= 8) sum.techniques++;
    const bool field = role == kAttack || role == kDefend;
    const bool foul = field && trial_roll(100) < rd8(command_record(match, id) + 1);
    const bool his_foul = field && trial_roll(100) < rd8(command_record(match, answer) + 1);
    if (foul) sum.fouls++;
    if (foul ? false : his_foul ? true : mine > his) sum.won++;
}

void trial(Cpu& c, uint32_t match) {
    static bool done = false;
    const char* text = std::getenv("NTR_MATCH_TRIAL");
    if (done || !text) return;
    done = true;
    const int rounds = std::atoi(text), level = match_ai_level();
    const uint32_t field = trial_address(NTR_MATCH_FN_DUEL_COMMAND), shot = trial_address(NTR_MATCH_FN_SHOT_COMMAND);
    const uint32_t duel = ask(c, NTR_MATCH_FN_DUEL, match, 0);
    const uint8_t holder = rd8(duel + 4), defender = rd8(duel + 7);
    const uint32_t ball = rd32(NTR_MATCH_BALL + NTR_MATCH_BALL_HOLDER);
    static const char* const kNames[4] = {"attack", "defence", "shot", "save"};
    for (int l = 0; l < 3; l++) {
        match_ai_set_level(l);
        for (uint32_t i = 16; i < 32; i++) {  // each level with its own stats
            const uint32_t e = roster_entry(i);
            if (!e) continue;
            const uint32_t stats = e + NTR_MATCH_ROSTER_STATS;
            for (uint32_t k = 0; k < 7; k++) wr8(stats + 8 + k, rd8(stats + 15 + k));
            match_stats_after_reset(stats);
        }
        for (int good = 0; good < 2; good++) {
            TrialSum sums[4];
            for (uint32_t i = 0; i < NTR_MATCH_ROSTER_COUNT * NTR_MATCH_ROSTER_COUNT; i++) {
                const uint32_t me = roster_entry(i / NTR_MATCH_ROSTER_COUNT);
                const uint32_t him = roster_entry(i % NTR_MATCH_ROSTER_COUNT);
                if (!me || !him) continue;
                const int mine = int16_t(rd16(me + NTR_MATCH_ROSTER_SLOT)), his = int16_t(rd16(him + NTR_MATCH_ROSTER_SLOT));
                if (mine < 16 || mine >= 32 || his < 0 || his >= 16) continue;
                if (!rd32(me + NTR_MATCH_ROSTER_ORDER) || !rd32(him + NTR_MATCH_ROSTER_ORDER)) continue;
                const bool my_goal = (rd16(me + NTR_MATCH_ROSTER_FLAGS) & 0x80) != 0;
                const bool his_goal = (rd16(him + NTR_MATCH_ROSTER_FLAGS) & 0x80) != 0;
                if (my_goal && his_goal) continue;
                for (int k = 0; k < rounds; k++) {
                    if (!my_goal && !his_goal) {
                        wr8(duel + 4, uint8_t(mine));
                        wr8(duel + 7, uint8_t(his));
                        trial_duel(c, match, l, field, me, him, kAttack, good, sums[kAttack]);
                        wr8(duel + 4, uint8_t(his));
                        wr8(duel + 7, uint8_t(mine));
                        trial_duel(c, match, l, field, me, him, kDefend, good, sums[kDefend]);
                    } else {
                        wr32(NTR_MATCH_BALL + NTR_MATCH_BALL_HOLDER, uint32_t(my_goal ? his : mine));
                        const Role role = my_goal ? kSave : kShoot;
                        trial_duel(c, match, l, shot, me, him, role, good, sums[role]);
                    }
                }
            }
            for (int r = 0; r < 4; r++) {
                NTR_LOG("[trial] level %d %s %s: %d duels, %d won, %d techniques, %d fouls\n", l,
                        good ? "good" : "random", kNames[r], sums[r].duels, sums[r].won, sums[r].techniques, sums[r].fouls);
            }
        }
    }
    match_ai_set_level(level);
    wr8(duel + 4, holder);
    wr8(duel + 7, defender);
    wr32(NTR_MATCH_BALL + NTR_MATCH_BALL_HOLDER, ball);
}

int trial_before(IeHookCall* call, void*) {
    trial(cpu_of(call), call->args[0]);
    return IE_HOOK_CONTINUE;
}
#endif

#endif  // NTR_MATCH_FN_DUEL_COMMAND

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
#ifdef NTR_MATCH_FN_DUEL_COMMAND
    add(NTR_MATCH_FN_DUEL_COMMAND, IE_HOOK_PRE, command_before);
    add(NTR_MATCH_FN_DUEL_COMMAND, IE_HOOK_POST, duel_command_after);
    add(NTR_MATCH_FN_SHOT_COMMAND, IE_HOOK_PRE, shot_command_before);
    add(NTR_MATCH_FN_SHOT_COMMAND, IE_HOOK_POST, shot_command_after);
    add(NTR_MATCH_FN_KEEPER_COMMAND, IE_HOOK_PRE, command_before);
    add(NTR_MATCH_FN_KEEPER_COMMAND, IE_HOOK_POST, keeper_command_after);
#ifdef NTR_MATCH_FN_HOLDER
    add(NTR_MATCH_FN_HOLDER, IE_HOOK_REPLACE, holder_instead);
    add(NTR_MATCH_FN_DRIBBLE, IE_HOOK_POST, dribble_after);
#endif
#ifdef NTR_MATCH_TRIAL
    add(NTR_MATCH_FN_DUEL_COMMAND, IE_HOOK_PRE, trial_before);
#endif
#endif
}

#else

void match_ai_install_hooks() {}

#endif

}  // namespace ntr
