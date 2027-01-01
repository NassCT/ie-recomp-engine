// Chained shots, the rule of Inazuma Eleven 3 (docs/modding/MATCH-AI.md "Chained shots").
//
// `[game] chain_shots = 1` in the settings file, or NTR_CHAIN_SHOTS=1. In no menu. Without it no hook is there. Never online nor
// with a second player.
//
// IE1 and IE2 already let one rival on the way of a shot answer it with a technique: they look for him, he steps in, he picks,
// the technique plays. The hooks (mod_hooks.h) put a teammate of the shooter in that place:
//  - the search for who answers: the nearest player on the line, either a rival (the game's own search) or a teammate;
//  - the lists of what he may use: the chain techniques instead of the answers to a rival's shot;
//  - the choice on the screen, which takes the shooter's side for the one that only watches;
//  - the outcome: a chain never fails, he takes the ball. Once his technique is over he shoots at the goal, with that technique
//    alone, and the search starts again from him, so several can follow.
// A chain is told from an answer by the game's own record of it (both players on the same side): nothing is kept here.
#include "match_chain.h"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <iterator>

#include <ntr/guest.h>

#include "game.h"
#include "match_roster.h"
#include "mod_hooks.h"
#include "native_game.h"
#include "runtime.h"
#include "versus.h"
#include "wm_link.h"

namespace ntr {

bool match_chain_allowed(uint32_t technique) {
    static constexpr uint16_t kChain[] = {141, 143, 144, 148, 151, 152, 154, 155, 156, 190, 191, 193,
                                          202, 205, 268, 270, 271, 273, 278, 288, 290, 305, 309};
    return std::binary_search(std::begin(kChain), std::end(kChain), technique);
}

ChainPass match_chain_pass(int32_t from_x, int32_t from_y, int32_t to_x, int32_t to_y, int32_t x, int32_t y) {
    const double dx = double(to_x) - from_x, dy = double(to_y) - from_y, length = std::sqrt(dx * dx + dy * dy);
    ChainPass pass;
    if (length < 1) {
        pass.along = -1;
        return pass;
    }
    const double px = double(x) - from_x, py = double(y) - from_y;
    const double along = (px * dx + py * dy) / length;
    pass.along = int64_t(along);
    pass.aside = int64_t(std::abs(px * dy - py * dx) / length);
    pass.x = int32_t(from_x + along * dx / length);
    pass.y = int32_t(from_y + along * dy / length);
    return pass;
}

#ifdef NTR_EUROPEAN

namespace {

const int kOwner = 0;  // the hooks' owner in the registry (the runtime, not a mod)

// The games' routines: IE1's, IE2's, carried to the other languages' by game_address.h. IE2's were read, IE1 has the same ones.
namespace code {
using native::per_game;
// Hooked. Of the program itself:
constexpr uint32_t kSearch = per_game(0x0206FFE0u, 0x02070FF4u);  // (match, shooter, from x, y, to x, y): who may answer the shot; 1: someone
constexpr uint32_t kCanUse = per_game(0x020733D4u, 0x0207426Cu);  // (match, player, other, technique, situation, ...); situation 2: an answer to a shot
constexpr uint32_t kUsable = per_game(0x02074210u, 0x020750A8u);  // (match, player, ...): what he can use
constexpr uint32_t kList = per_game(0x020725ACu, 0x0207376Cu);  // (match, player, ...): what the screen lists
constexpr uint32_t kAny = per_game(0x020742F0u, 0x02075188u);  // (match, player, ...): has he one
constexpr uint32_t kAnyUsable = per_game(0x02074424u, 0x020752BCu);  // (match, player, ...): can he use one
constexpr uint32_t kShown = per_game(0x020705DCu, 0x02071640u);  // (match): its technique has been shown
constexpr uint32_t kLongShots = per_game(0x0206D9A0u, 0x0206E910u);  // (match): kAllowed, and bit 3 of 0x1E of the match's record in games.dat
// Of overlay 1, the match's screens, and of overlay 15:
constexpr uint32_t kLeft = per_game(0x02103EB0u, 0x02104590u);  // (screen): the choice is over; bit 1 of its outcome: he lets the ball go
constexpr uint32_t kScreen = per_game(0x0210B4F4u, 0x0210BB4Cu);  // the choice of an answer is drawn
constexpr uint32_t kScreenLoad = per_game(0x0210C8A8u, 0x0210CEF8u);  // its pictures are loaded: the names of the techniques
constexpr uint32_t kText = per_game(0x02108EACu, 0x02109500u);  // (screen, which): the line of text above the buttons
constexpr uint32_t kScreenTouch = per_game(0x0210BA38u, 0x0210C090u);
constexpr uint32_t kOutcome = per_game(0x02143F40u, 0x02145758u);  // (match, slot, technique): what the answer does
// Called:
constexpr uint32_t kReplay = per_game(0x0206ACE8u, 0x0206BADCu);
constexpr uint32_t kAllowed = per_game(0x02070760u, 0x02071800u);  // (match): are there long shots and answers to a shot in this match
constexpr uint32_t kAim = per_game(0x0206FED0u, 0x02070EE4u);  // (match, shooter, from x, y, to x, y): the cone of the shot
constexpr uint32_t kInAim = per_game(0x0208F310u, 0x02091B00u);  // (cones, 0, x, y): how far from its middle line, negative: outside
constexpr uint32_t kShot = per_game(0x02143BC4u, 0x021453DCu);  // (match): the record of the shot
constexpr uint32_t kAnswer = per_game(0x02143CB0u, 0x021454C8u);  // (match): the record of who answers it
constexpr uint32_t kAnswerNew = per_game(0x02143C20u, 0x02145438u);
constexpr uint32_t kTeam = per_game(0x02080B90u, 0x02082524u);
constexpr uint32_t kPlayer = per_game(0x02079D2Cu, 0x0207B30Cu);  // (match, 0-21)
constexpr uint32_t kInBox = per_game(0x0207903Cu, 0x0207A45Cu);
constexpr uint32_t kBusy = per_game(0x02080B38u, 0x02082490u);
constexpr uint32_t kFree = per_game(0x02080ABCu, 0x02082414u);
constexpr uint32_t kCost = per_game(0x02074A18u, 0x02075AE0u);  // (technique's record, player)
constexpr uint32_t kSpeed = per_game(0x02081438u, 0x02082DCCu);
constexpr uint32_t kNearGoal = per_game(0x02068434u, 0x020691D0u);  // (match, player, x, y): may he shoot from there
constexpr uint32_t kGamePlays = per_game(0x02132130u, 0x02132F40u);  // (team)
constexpr uint32_t kDecide = per_game(0x02143D0Cu, 0x02145524u);  // (match): the game answers or not
constexpr uint32_t kHasPath = per_game(0x02084870u, 0x0208704Cu);  // (player)
constexpr uint32_t kDropPath = per_game(0x0206BF2Cu, 0x0206CCF8u);  // (match, player)
constexpr uint32_t kHold = per_game(0x02063550u, 0x020642A4u);
constexpr uint32_t kGive = per_game(0x01FF8CA4u, 0x01FF8CA8u);  // (match, slot, ...): the ball is his
constexpr uint32_t kKeepShot = per_game(0x02070548u, 0x020715ACu);  // (match, 0): the shot's record as it was, for after the scene
constexpr uint32_t kScene = per_game(0x0206AD68u, 0x0206BB60u);
constexpr uint32_t kTotalShot = per_game(0x02144980u, 0x02146180u);
constexpr uint32_t kTotalKeeper = per_game(0x021449B8u, 0x021461B8u);
constexpr uint32_t kGoalSide = per_game(0x02083E34u, 0x02086610u);
constexpr uint32_t kGoalLine = per_game(0x0206707Cu, 0x02067E18u);  // (match, side, 0): y of the goal he shoots at
constexpr uint32_t kKick = per_game(0x02140524u, 0x02141D2Cu);  // (match, x, y, kind, ...)
constexpr uint32_t kKickFlags = per_game(0x0206BFA8u, 0x0206CD74u);
}  // namespace code

constexpr uint32_t kPostLeft = native::per_game(0x020C542Cu, 0x020C4E2Cu), kPostRight = kPostLeft + 8;  // x of the goal's posts
constexpr uint32_t kAims = native::per_game(0x020C4D84u, 0x020C4764u);  // a pointer to the cones
constexpr uint32_t kTextBlock = 0x37;  // "block the rival's shot"
constexpr uint32_t kGameFlags = 0x20C;  // in the match's work area: 0x10 of its record in games.dat; 0x100: 4 against 4
constexpr uint32_t kRosterMoves = 0x98;  // in a player: his six techniques
constexpr uint32_t kBallStage = 0x5A, kBallTo = 0x18;  // in the ball: how far the shot is, where it goes
// In the match's work area: which answer record is the current one; what kDecide says, 2: no.
constexpr uint32_t kAnswerLast = native::kIe1 ? 0xB8B : 0xBEB, kDecision = native::kIe1 ? 0x1190C : 0x119D8;

// The record of the shot being played: +8 its technique, +0xC the shooter, +0xD the keeper. The record of who answers it.
constexpr uint32_t kShotMove = 8, kShotWho = 0xC, kShotKeeper = 0xD;
constexpr uint32_t kAnswerWho = 0x1D, kAnswerMove = 0x1E, kAnswerShown = 0x20, kAnswerOutcome = 0x22, kAnswerShooter = 0x23,
                   kAnswerX = 0x24, kAnswerY = 0x26;
constexpr uint32_t kBlock = 2, kBack = 4;       // command.dat 0x0F: a block that stops a shot, a shot that sends one back
constexpr int kShot = 7;                        // command.dat 0: a shooting technique
constexpr int kTechniques = 6;
constexpr int32_t kPixel = 4096;
constexpr int32_t kNowhere = INT32_MIN;
constexpr uint32_t kStepIn = 0xD;               // Match_SetAction: he runs to the ball and answers
constexpr uint32_t kKickShot = 4;
constexpr uint32_t kSuccess = 1;                // what the game calls an answer that sends the ball away

// The technique of the chained shot, for the time of the kick alone: 0 outside of it.
uint32_t g_kicked = 0;
// A search made again when someone let the ball go: only for a team-mate further from the shooter than him. Negative: any.
int64_t g_beyond = -1;

// A call to one of the game's routines; its registers come back as they were.
uint32_t run(Cpu& c, uint32_t where, std::initializer_list<uint32_t> args) {
    const Cpu saved = c;
    const uint32_t extra = args.size() > 4 ? uint32_t(args.size() - 4 + 1) & ~1u : 0;
    c.r[13] -= extra * 4;
    uint32_t i = 0;
    for (const uint32_t value : args) {
        if (i < 4) c.r[i] = value;
        else wr32(c.r[13] + (i - 4) * 4, value);
        i++;
    }
    call_address(c, where);
    const uint32_t result = c.r[0];
    c = saved;
    return result;
}

bool alone() { return !host_online_session() && !versus_on() && wm_link() == nullptr; }
bool playing(Cpu& c) { return alone() && !run(c, code::kReplay, {NTR_MATCH_STATE}); }

uint32_t shot_of(Cpu& c, uint32_t match) { return run(c, code::kShot, {match}); }
uint32_t answer_of(Cpu& c, uint32_t match) { return run(c, code::kAnswer, {match}); }
int slot_at(uint32_t record, uint32_t place) { return int8_t(rd8(record + place)); }
uint32_t player_at(int slot) { return slot >= 0 ? roster_entry(uint32_t(slot)) : 0; }
int team_of(Cpu& c, uint32_t player) { return int(run(c, code::kTeam, {player})); }
uint32_t command(uint32_t match, uint32_t id) { return rd32(match + NTR_MATCH_COMMANDS) + id * 0x1C; }

// Who chains the shot being played, 0: nobody, or a rival who answers it.
uint32_t chainer(Cpu& c, uint32_t match) {
    const uint32_t answer = answer_of(c, match);
    if (!answer) return 0;
    const uint32_t who = player_at(slot_at(answer, kAnswerWho)), from = player_at(slot_at(answer, kAnswerShooter));
    return who && from && who != from && team_of(c, who) == team_of(c, from) ? who : 0;
}

// The first of his techniques that does it and that he has the points for; `chain`: a chain, else an answer to a rival's shot.
uint32_t technique_for(Cpu& c, uint32_t match, uint32_t player, bool chain) {
    for (int i = 0; i < kTechniques; i++) {
        const uint32_t id = rd16(player + kRosterMoves + uint32_t(i) * 2);
        if (!id || id >= 512) continue;
        const uint32_t record = command(match, id);
        const bool good = chain ? match_chain_allowed(id) && rd8(record) == kShot : (rd8(record + 0xF) & (kBlock | kBack)) != 0;
        if (!good) continue;
        if (int16_t(rd16(player + NTR_MATCH_ROSTER_TP)) >= int32_t(run(c, code::kCost, {record, player}))) return id;
        if (!chain) return 0;  // the game looks at the first of an opponent's only
    }
    return 0;
}

struct Found {
    uint32_t player = 0, technique = 0;
    int64_t order = 0;
    ChainPass pass;
};

// Who stands in the cone of the shot, on one side, with the game's own conditions. The game keeps the opponent nearest to its
// middle line; of the team-mates, the nearest to the shooter.
Found nearest(Cpu& c, uint32_t match, uint32_t shooter, const int32_t line[4], int64_t keeper, bool chain) {
    Found best;
    const int64_t length = match_chain_pass(line[0], line[1], line[2], line[3], line[2], line[3]).along;
    const int side = team_of(c, shooter);
    for (uint32_t i = 0; i < 22; i++) {
        const uint32_t player = run(c, code::kPlayer, {match, i});
        if (!player || player == shooter || (team_of(c, player) == side) != chain) continue;
        if ((rd16(player + NTR_MATCH_ROSTER_FLAGS) & NTR_MATCH_KEEPER_FLAG) && run(c, code::kInBox, {match, player})) continue;
        if (run(c, code::kBusy, {player}) || !run(c, code::kFree, {player})) continue;
        const uint32_t place = rd32(player + NTR_MATCH_ROSTER_POS);
        const int32_t x = int32_t(rd32(place)), y = int32_t(rd32(place + 4));
        const ChainPass pass = match_chain_pass(line[0], line[1], line[2], line[3], x, y);
        const int32_t middle = int32_t(run(c, code::kInAim, {rd32(kAims), 0, uint32_t(x), uint32_t(y)}));
        if (middle < 0 || (chain && pass.along <= g_beyond)) continue;
        const int reach = std::min(int32_t(run(c, code::kSpeed, {player})) / 5, 20) + 12;
        if (pass.along < 0 || pass.along >= (keeper >= 0 ? keeper : length + int64_t(reach) * kPixel)) continue;
        const int64_t order = chain ? pass.along : middle;
        if (best.player && order >= best.order) continue;
        if (chain && !run(c, code::kNearGoal, {match, player, uint32_t(x), uint32_t(y)})) continue;
        if (const uint32_t id = technique_for(c, match, player, chain)) best = {player, id, order, pass};
    }
    return best;
}

// (match, shooter, from x, from y, to x, to y): 1 when someone steps in.
int search_before(IeHookCall* call, void*) {
    Cpu& c = *reinterpret_cast<Cpu*>(call->cpu);
    const uint32_t match = call->args[0], shooter = call->args[1];
    if (!shooter || !playing(c) || !run(c, code::kAllowed, {match})) return IE_HOOK_CONTINUE;
    const uint32_t shot = shot_of(c, match);
    if (!shot) return IE_HOOK_CONTINUE;
    if (g_kicked) wr16(shot + kShotMove, uint16_t(g_kicked));
    g_kicked = 0;
    const int32_t line[4] = {int32_t(call->args[2]), int32_t(call->args[3]), int32_t(rd32(c.r[13])), int32_t(rd32(c.r[13] + 4))};
    if (line[2] == kNowhere || line[3] == kNowhere) return IE_HOOK_CONTINUE;
    int64_t keeper = -1;  // nobody
    if (const uint32_t who = player_at(slot_at(shot, kShotKeeper))) {
        const uint32_t place = rd32(who + NTR_MATCH_ROSTER_POS);
        const ChainPass pass = match_chain_pass(line[0], line[1], line[2], line[3], int32_t(rd32(place)), int32_t(rd32(place + 4)));
        if (pass.along >= 0) keeper = pass.along;
    }
    run(c, code::kAim, {match, shooter, uint32_t(line[0]), uint32_t(line[1]), uint32_t(line[2]), uint32_t(line[3])});
    const Found mate = nearest(c, match, shooter, line, keeper, true);
    if (!mate.player) return IE_HOOK_CONTINUE;
    if (const Found rival = nearest(c, match, shooter, line, keeper, false); rival.player && rival.pass.along <= mate.pass.along)
        return IE_HOOK_CONTINUE;
    const uint8_t last = rd8(match + kAnswerLast);
    const uint32_t answer = run(c, code::kAnswerNew, {match});
    wr8(answer + kAnswerWho, rd8(mate.player + NTR_MATCH_ROSTER_SLOT));
    wr8(answer + kAnswerShooter, rd8(shooter + NTR_MATCH_ROSTER_SLOT));
    wr16(answer + kAnswerMove, 0);
    wr16(answer + kAnswerX, uint16_t(mate.pass.x / kPixel));
    wr16(answer + kAnswerY, uint16_t(mate.pass.y / kPixel));
    // Partners, a technique that is out of use: the game's own check. In IE2 it also makes up its mind here for its own side;
    // IE1 does it once he is there.
    bool goes = run(c, code::kAnyUsable, {match, mate.player, shooter, 2, 1}) != 0;
    if (goes && !native::kIe1 && run(c, code::kGamePlays, {uint32_t(team_of(c, mate.player))})) {
        run(c, code::kDecide, {match});
        goes = rd32(match + kDecision) != 2;
    }
    if (!goes) {  // a rival further on may still answer it
        wr8(answer + kAnswerWho, 0xFF);
        wr8(answer + kAnswerShooter, 0xFF);
        wr8(match + kAnswerLast, last);
        return IE_HOOK_CONTINUE;
    }
    NTR_LOG("[match] chained shot: player %d may follow player %d with technique %u\n", int(rd16(mate.player + NTR_MATCH_ROSTER_SLOT)),
            int(rd16(shooter + NTR_MATCH_ROSTER_SLOT)), mate.technique);
    if (run(c, code::kHasPath, {mate.player})) run(c, code::kDropPath, {match, mate.player});
    run(c, NTR_MATCH_FN_SET_ACTION, {match, mate.player, kStepIn, UINT32_MAX, 0, 0, 0});
    c.r[0] = 1;
    return IE_HOOK_SKIP;
}

// For the time of a list, the marks of his techniques are those of a chain: 3 bits each in the word kept until after.
int marks_before(IeHookCall* call, void*) {
    Cpu& c = *reinterpret_cast<Cpu*>(call->cpu);
    const uint32_t match = call->args[0], player = call->args[1];
    if (!player || !playing(c) || chainer(c, match) != player) return IE_HOOK_CONTINUE;
    uint32_t kept = 1u << 31;
    for (uint32_t i = 0; i < kTechniques; i++) {
        const uint32_t id = rd16(player + kRosterMoves + i * 2);
        if (!id || id >= 512) continue;
        const uint32_t flags = command(match, id) + 0xF;
        kept |= uint32_t(rd8(flags) & 7) << (i * 3);
    }
    for (uint32_t i = 0; i < kTechniques; i++) {
        const uint32_t id = rd16(player + kRosterMoves + i * 2);
        if (!id || id >= 512) continue;
        const uint32_t record = command(match, id), flags = record + 0xF;
        const bool chain = match_chain_allowed(id) && rd8(record) == kShot;
        wr8(flags, uint8_t((rd8(flags) & ~(kBlock | kBack)) | (chain ? kBack : 0)));
    }
    modhooks::memo(call) = kept;
    return IE_HOOK_CONTINUE;
}

int marks_after(IeHookCall* call, void*) {
    const uint32_t kept = modhooks::memo(call);
    if (!kept) return IE_HOOK_CONTINUE;
    for (uint32_t i = 0; i < kTechniques; i++) {
        const uint32_t id = rd16(call->args[1] + kRosterMoves + i * 2);
        if (!id || id >= 512) continue;
        const uint32_t flags = command(call->args[0], id) + 0xF;
        wr8(flags, uint8_t((rd8(flags) & ~7u) | (kept >> (i * 3) & 7)));
    }
    return IE_HOOK_CONTINUE;
}

// The choice on the screen: the side of the shooter only watches there, so the keeper stands for him.
int screen_before(IeHookCall* call, void*) {
    Cpu& c = *reinterpret_cast<Cpu*>(call->cpu);
    if (!playing(c) || !chainer(c, NTR_MATCH_STATE)) return IE_HOOK_CONTINUE;
    const uint32_t shot = shot_of(c, NTR_MATCH_STATE);
    if (!shot || slot_at(shot, kShotKeeper) < 0) return IE_HOOK_CONTINUE;
    modhooks::memo(call) = 0x100u | rd8(shot + kShotWho);
    wr8(shot + kShotWho, rd8(shot + kShotKeeper));
    return IE_HOOK_CONTINUE;
}

int screen_after(IeHookCall* call, void*) {
    const uint32_t kept = modhooks::memo(call);
    if (!kept) return IE_HOOK_CONTINUE;
    Cpu& c = *reinterpret_cast<Cpu*>(call->cpu);
    const Cpu saved = c;
    wr8(shot_of(c, NTR_MATCH_STATE) + kShotWho, uint8_t(kept));
    c = saved;
    return IE_HOOK_CONTINUE;
}

// (match): whether long shots (T) and answers to a shot (B) exist in this match. IE2 says so at the start of each match; IE1
// has the same code, pictures and data, and never does.
int allowed_before(IeHookCall* call, void*) {
    Cpu& c = *reinterpret_cast<Cpu*>(call->cpu);
    if (!playing(c)) return IE_HOOK_CONTINUE;
    c.r[0] = 1;
    return IE_HOOK_SKIP;
}

// IE1's matches of 11 get the long shots as IE2's do.
int long_shots_before(IeHookCall* call, void*) {
    Cpu& c = *reinterpret_cast<Cpu*>(call->cpu);
    if ((rd16(call->args[0] + kGameFlags) & 0x100) || !playing(c)) return IE_HOOK_CONTINUE;
    c.r[0] = 1;
    return IE_HOOK_SKIP;
}

// (screen): the choice ends. A team-mate who lets the ball go leaves it to those further on: the search goes on from him.
int left_before(IeHookCall* call, void*) {
    Cpu& c = *reinterpret_cast<Cpu*>(call->cpu);
    if (playing(c) && chainer(c, NTR_MATCH_STATE) && !(rd8(answer_of(c, NTR_MATCH_STATE) + kAnswerOutcome) & 1)) modhooks::memo(call) = 1;
    return IE_HOOK_CONTINUE;
}

int left_after(IeHookCall* call, void*) {
    if (!modhooks::memo(call)) return IE_HOOK_CONTINUE;
    Cpu& c = *reinterpret_cast<Cpu*>(call->cpu);
    const uint32_t match = NTR_MATCH_STATE, answer = answer_of(c, match);
    if (!answer || (rd8(answer + kAnswerOutcome) & 3) != 3) return IE_HOOK_CONTINUE;  // not over yet, or he plays
    const uint32_t who = player_at(slot_at(answer, kAnswerWho)), shooter = player_at(slot_at(answer, kAnswerShooter));
    if (!who || !shooter) return IE_HOOK_CONTINUE;
    const uint32_t here = rd32(who + NTR_MATCH_ROSTER_POS), from = rd32(shooter + NTR_MATCH_ROSTER_POS);
    const uint32_t to_x = rd32(NTR_MATCH_BALL + kBallTo), to_y = rd32(NTR_MATCH_BALL + kBallTo + 4);
    g_beyond = std::max<int64_t>(0, match_chain_pass(int32_t(rd32(from)), int32_t(rd32(from + 4)), int32_t(to_x), int32_t(to_y),
                                                     int32_t(rd32(here)), int32_t(rd32(here + 4))).along);
    run(c, code::kSearch, {match, shooter, rd32(from), rd32(from + 4), to_x, to_y});
    g_beyond = -1;
    return IE_HOOK_CONTINUE;
}

// (screen, text): "block the rival's shot" is not what a team-mate does. The picture of "pick a shot" is not in video
// memory on this screen, so the line stays empty.
int text_before(IeHookCall* call, void*) {
    Cpu& c = *reinterpret_cast<Cpu*>(call->cpu);
    return call->args[1] == kTextBlock && playing(c) && chainer(c, NTR_MATCH_STATE) ? IE_HOOK_SKIP : IE_HOOK_CONTINUE;
}

void write_shot(Cpu& c, uint32_t shot, int who, uint32_t move) {
    wr16(shot + kShotMove, uint16_t(move));
    wr8(shot + kShotWho, uint8_t(who));
    run(c, code::kTotalShot, {shot, 50});  // as IE3 writes them: only shown, the keeper's duel reckons again
    run(c, code::kTotalKeeper, {shot, 40});
}

// (match, player, technique): what the answer does. A chain: the ball is his, nothing is compared.
int outcome_before(IeHookCall* call, void*) {
    Cpu& c = *reinterpret_cast<Cpu*>(call->cpu);
    const uint32_t match = call->args[0], move = call->args[2];
    if (!move || !alone()) return IE_HOOK_CONTINUE;  // in the game's replay of a goal too: it plays the answer again
    const uint32_t who = chainer(c, match);
    if (!who || call->args[1] != uint32_t(slot_at(answer_of(c, match), kAnswerWho))) return IE_HOOK_CONTINUE;
    const uint32_t answer = answer_of(c, match), shot = shot_of(c, match);
    const int slot = slot_at(answer, kAnswerWho);
    wr16(answer + kAnswerMove, uint16_t(move));
    wr16(answer + kAnswerShown, uint16_t(move));  // the scene of the shot: the one made for an answer says "block"
    wr8(answer + kAnswerOutcome, uint8_t((rd8(answer + kAnswerOutcome) & 0x0F) | kSuccess << 4));
    run(c, code::kHold, {match, player_at(slot_at(shot, kShotWho)), 0xF, 1, 0, 1});
    run(c, code::kGive, {match, uint32_t(slot), 0, 1, 0, 0});
    run(c, code::kKeepShot, {match, 0});
    wr8(shot + 0xE, 0);
    wr8(shot + 0x11, 0);
    write_shot(c, shot, slot, move);
    run(c, code::kScene, {match, 1, 1});
    c.r[0] = kSuccess;
    return IE_HOOK_SKIP;
}

// (match): the technique of the answer has been shown.
int shown_before(IeHookCall* call, void*) {
    Cpu& c = *reinterpret_cast<Cpu*>(call->cpu);
    if (!playing(c) || !chainer(c, call->args[0])) return IE_HOOK_CONTINUE;
    const uint32_t answer = answer_of(c, call->args[0]);
    if (rd8(answer + kAnswerOutcome) >> 4 == kSuccess && rd16(answer + kAnswerShown))
        modhooks::memo(call) = 0x1000000u | uint32_t(rd8(answer + kAnswerWho)) << 16 | rd16(answer + kAnswerShown);
    return IE_HOOK_CONTINUE;
}

int shown_after(IeHookCall* call, void*) {
    const uint32_t kept = modhooks::memo(call);
    if (!kept) return IE_HOOK_CONTINUE;
    Cpu& c = *reinterpret_cast<Cpu*>(call->cpu);
    const uint32_t match = call->args[0], move = kept & 0xFFFF;
    const int slot = int8_t(kept >> 16);
    const uint32_t player = player_at(slot);
    if (!player) return IE_HOOK_CONTINUE;
    const uint32_t goal = run(c, code::kGoalLine, {match, run(c, code::kGoalSide, {player}), 0});
    const uint32_t middle = uint32_t((int32_t(rd32(kPostLeft)) + int32_t(rd32(kPostRight))) / 2);
    run(c, code::kGive, {match, uint32_t(slot), 0, 1, 0, 0});
    wr8(NTR_MATCH_BALL + kBallStage, 0);
    g_kicked = move;
    run(c, code::kKick, {match, middle, goal, kKickShot, run(c, code::kKickFlags, {match}), 0, 0, 0});
    g_kicked = 0;
    write_shot(c, shot_of(c, match), slot, move);
    NTR_LOG("[match] chained shot: player %d shoots with technique %u\n", slot, move);
    return IE_HOOK_CONTINUE;
}

void add(int overlay, uint32_t at, IeHookFn before, IeHookFn after = nullptr) {
    modhooks::Target target;
    std::string error;
    const std::string where = hook_place(overlay, at);
    bool good = modhooks::resolve(where, target, error) && modhooks::add(&kOwner, target, IE_HOOK_PRE, before, nullptr) >= 0;
    if (good && after) good = modhooks::add(&kOwner, target, IE_HOOK_POST, after, nullptr) >= 0;
    if (!good) NTR_LOG("[match] no chained shot on %s: %s\n", where.c_str(), error.c_str());
}

}  // namespace

#endif

void match_chain_install_hooks() {
    static bool done = false;
    if (done || modhooks::locked()) return;
    done = true;
    const char* asked = std::getenv("NTR_CHAIN_SHOTS");
    if ((asked ? std::string(asked) : host_config().get("game", "chain_shots")) != "1") return;
#ifdef NTR_EUROPEAN
    NTR_LOG("[match] chained shots are on\n");
    if (native::kIe1) add(-1, code::kAllowed, allowed_before), add(-1, code::kLongShots, long_shots_before);
    add(-1, code::kSearch, search_before);
    for (const uint32_t list : {code::kCanUse, code::kUsable, code::kList, code::kAny, code::kAnyUsable}) add(-1, list, marks_before, marks_after);
    for (const uint32_t screen : {code::kScreenLoad, code::kScreen, code::kScreenTouch}) add(1, screen, screen_before, screen_after);
    add(1, code::kText, text_before);
    add(1, code::kLeft, left_before, left_after);
    add(15, code::kOutcome, outcome_before);
    add(-1, code::kShown, shown_before, shown_after);
#else
    NTR_LOG("[match] chain_shots: not known in this game\n");
#endif
}

}  // namespace ntr
