// Match difficulty (roadmap 4.1.d, runtime/src/match_ai.cpp): in a fake match laid out like IE2's
// (game_ie2fr.h) or IE1's (game_ie1.h: a longer field, the keepers marked by a flag), normal changes nothing; hard and expert give the rivals' orders new places
// (pressing our holder, marking our forwards goal-side, chasing a loose ball, runs ahead when they
// have the ball) and never touch our players, the keepers, a player in another state or a match
// outside open play; MatchStats_Reset scales only the rivals' base stats, capped at 255; the
// rivals' decisions (where to shoot from, which receiver first) follow the level.
// Compiled and run by tools/tests/test_match_ai.py with memory.cpp, io.cpp and match_ai.cpp.
#include <cmath>
#include <cstdarg>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

#include "game.h"
#include "match_roster.h"
#include "pxi.h"
#include "runtime.h"

namespace ntr {

namespace {

Cpu g_cpu{};
std::vector<std::string> g_logs;
int g_ring_dumps = 0;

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

constexpr uint32_t kPlay = 0x02300000;    // the play screen object
#ifdef NTR_MATCH_PLAY_MANAGER
constexpr uint32_t kManager = NTR_MATCH_PLAY_MANAGER;
#else
constexpr uint32_t kManager = 0x02320000;
#endif
[[maybe_unused]] constexpr uint32_t kPlaces = 0x0212BEA8;  // 0x20 bytes a player
[[maybe_unused]] constexpr uint32_t kOrders = 0x0212CF28;  // 0x90 bytes a player

#ifdef NTR_MATCH_ROSTER_OURS
uint32_t entry(int i) { return NTR_MATCH_ROSTER + uint32_t(i) * NTR_MATCH_ROSTER_SIZE; }
#else  // after some matches: from index 5 on, the players are past the 32nd entry
uint32_t entry(int i) { return NTR_MATCH_ROSTER + uint32_t(i < 5 ? i : i + 58) * NTR_MATCH_ROSTER_SIZE; }
#endif
int32_t px(float v) { return int32_t(v * 4096.0f); }
#ifdef NTR_MATCH_ROSTER_OURS  // IE1 Japan: the place and the order are in the player
uint32_t place_of(int i) { return entry(i) + NTR_MATCH_ROSTER_POS; }
uint32_t order_of(int i) { return entry(i) + NTR_MATCH_ROSTER_ORDER; }
#else
uint32_t place_of(int i) { return kPlaces + uint32_t(i) * 0x20; }
uint32_t order_of(int i) { return kOrders + uint32_t(i) * 0x90; }
#endif
#ifndef NTR_MATCH_STATS_USED
#define NTR_MATCH_STATS_USED 8
#endif
constexpr uint32_t kUsed = NTR_MATCH_ROSTER_STATS + NTR_MATCH_STATS_USED, kBase = kUsed + 7;  // in a player
float tx(int i) { return float(int32_t(rd32(order_of(i)))) / 4096.0f; }
float ty(int i) { return float(int32_t(rd32(order_of(i) + 4))) / 4096.0f; }

// Roster index i: slot, place and order (its target left at the place, state 0x0E). Slots 0 and 16
// are the keepers unless `keeper` says otherwise (IE1 flags them in the roster).
void player(int i, int slot, float x, float y, uint8_t state = 0x0E, int keeper = -1) {
    const uint32_t e = entry(i), place = place_of(i), order = order_of(i);
#ifdef NTR_MATCH_KEEPER_FLAG
    const bool flagged = keeper < 0 ? slot == 0 || slot == 16 : keeper == 1;
#endif
#ifdef NTR_MATCH_ROSTER_OURS
    wr16(e + NTR_MATCH_ROSTER_FLAGS, uint16_t(slot >= 32 ? 0 : 1 | (slot < 16 ? NTR_MATCH_ROSTER_OURS : 0) | (flagged ? NTR_MATCH_KEEPER_FLAG : 0)));
#elif defined NTR_MATCH_KEEPER_FLAG
    wr16(e + NTR_MATCH_ROSTER_FLAGS, uint16_t(flagged ? NTR_MATCH_KEEPER_FLAG | 0x5F : 0x5F));
#else
    (void)keeper;
#endif
#ifndef NTR_MATCH_ROSTER_OURS
    for (uint32_t k = 0; k < kRosterEntries; k++) {
        const uint32_t at = kRosterBySlot + 4 * k;
        if (rd32(at) == e) wr32(at, 0);
    }
    wr32(kRosterBySlot + 4 * uint32_t(slot), e);
    wr16(e + NTR_MATCH_ROSTER_SLOT, uint16_t(slot));
    wr32(e + NTR_MATCH_ROSTER_POS, place);
    wr32(e + NTR_MATCH_ROSTER_ORDER, order);
#endif
    wr32(place, uint32_t(px(x)));
    wr32(place + 4, uint32_t(px(y)));
    wr32(order, uint32_t(px(x)));
    wr32(order + 4, uint32_t(px(y)));
    wr8(order + NTR_MATCH_ORDER_STATE, state);
}

// What the ball calls its holder: his slot; IE1 Japan, which has no slots, his index in the roster.
#ifdef NTR_MATCH_ROSTER_OURS
int named(int index, int) { return index; }
#else
int named(int, int slot) { return slot; }
#endif

void ball(float x, float y, int holder) {
    wr32(NTR_MATCH_BALL, uint32_t(px(x)));
    wr32(NTR_MATCH_BALL + 4, uint32_t(px(y)));
    wr32(NTR_MATCH_BALL + NTR_MATCH_BALL_HOLDER, uint32_t(holder));
}

// Our team defends the far goal (keeper slot 0 at y 680), the rivals the near one (slot 16, y 40).
void lay_out() {
    std::memset(memory().main_ram.data(), 0, memory().main_ram.size());
#ifndef NTR_MATCH_PLAY_MANAGER
    wr32(NTR_MATCH_PLAY_MANAGER_PTR, kManager);
#endif
    wr32(kManager + 0x80, kPlay);
    wr32(kPlay, NTR_MATCH_PLAY_CLASS);
    wr32(kPlay + 4, kManager);
    wr32(kPlay + 8, 4);
#ifdef NTR_MATCH_PLAYING
    wr8(kPlay + NTR_MATCH_PLAYING, 1);
#else
    wr8(kPlay + 0x20, 1);
#endif
    player(0, 0, 308, 680);      // our keeper
    player(1, 1, 300, 300);      // our holder
    player(2, 2, 200, 150);      // our forward, nearest their goal
    player(3, 3, 420, 200);      // our second forward
    player(4, 32, 500, 500);     // our bench (slot 32): never counted
    player(5, 16, 308, 40);      // their keeper
    player(6, 17, 320, 260);     // the rival nearest our holder
    player(7, 18, 230, 120);     // a defender near our forward
    player(8, 19, 400, 160);     // another defender
    player(9, 20, 100, 400, 0x11);  // a rival in a duel state: never moved
    ball(300, 300, 1);
}

bool near(float a, float b) { return std::fabs(a - b) < 0.5f; }

}  // namespace

int main() {
    // The decisions are off by default; on here, with the PassScore bonus too.
#ifdef _WIN32
    _putenv_s("NTR_MATCH_DECISIONS", "1");
    _putenv_s("NTR_MATCH_PASSES", "1");
#else
    setenv("NTR_MATCH_DECISIONS", "1", 1);
    setenv("NTR_MATCH_PASSES", "1", 1);
#endif
    memory_init();
    expect(match_difficulty_from_text("hard") == 1 && match_difficulty_from_text("expert") == 2 &&
               match_difficulty_from_text("normal") == 0 && match_difficulty_from_text("") == 0 &&
               match_difficulty_from_text("legendary") == 0,
           "the setting's words");
    expect(match_ai_supported(), "the cartridge has the match addresses");
    expect(match_rival_stat(100, 120, 0, 0, 0) == 120 && match_rival_stat(250, 120, 0, 0, 0) == 255 &&
               match_rival_stat(7, 100, 0, 0, 0) == 7,
           "stats scale and stop at 255");
    expect(match_rival_stat(18, 120, 115, 66, 18) == 76 && match_rival_stat(9, 120, 115, 66, 18) == 38,
           "a weak team is brought to ours, its best players first");
    expect(match_rival_stat(64, 120, 115, 35, 64) == 77, "a team stronger than ours gets its percentage alone");

    // Normal: nothing moves.
    lay_out();
    match_ai_set_level(0);
    match_ai_frame();
    expect(near(tx(6), 320) && near(ty(6), 260), "normal: the original orders");

    // Hard, our player has the ball: the nearest rival presses him, defenders mark goal-side.
    lay_out();
    match_ai_set_level(1);
    match_ai_frame();
    expect(near(tx(6), 300) && ty(6) < 300 && ty(6) > 290, "hard: the nearest rival presses the holder, goal-side");
    expect(ty(7) < 150 && std::hypot(tx(7) - 200, ty(7) - 150) < 30, "hard: our first forward is marked between him and the goal");
    expect(near(tx(1), 300) && near(ty(1), 300) && near(tx(2), 200) && near(tx(0), 308), "our players are never touched");
    expect(near(tx(5), 308) && near(ty(5), 40), "their keeper is never touched");
    expect(near(tx(9), 100) && near(ty(9), 400), "a rival in another state (a duel) is never touched");

    // Outside open play (a set piece, the state is not 4): nothing.
    lay_out();
    wr32(kPlay + 8, 0x3C);
    match_ai_frame();
    expect(near(tx(6), 320) && near(ty(6), 260), "outside open play nothing changes");

    // A loose ball: expert sends the two nearest rivals.
    lay_out();
    match_ai_set_level(2);
    ball(330, 230, -1);
    match_ai_frame();
    expect(near(tx(6), 330) && near(ty(6), 230), "expert: the nearest rival goes for a loose ball");
    expect(near(tx(7), 330) || near(tx(8), 330), "expert: a second rival goes for it");

    // The rivals have the ball: their forwards run ahead (towards our goal, y up); the holder keeps
    // the game's own order.
    lay_out();
    ball(320, 260, named(6, 17));
    match_ai_frame();
    expect(ty(7) > 120 || ty(8) > 160, "expert: a rival runs into the space ahead");
    expect(near(tx(6), 320) && near(ty(6), 260), "expert: the rival holder's order is the game's");

    // Europe: the holder is a slot, not a roster index (one bench player here: the rivals' slots are 11 above).
    // Slot 6 is nobody: had it been read as an index, the rival of index 6 would hold the ball.
    lay_out();
    match_ai_set_level(1);
    player(10, 7, 330, 250);  // our holder: index 10, slot 7
    ball(330, 250, named(10, 7));
    match_ai_frame();
    expect(near(tx(6), 330) && ty(6) < 250 && ty(6) > 240, "the rival presses the player the ball names");

#ifdef NTR_MATCH_ROSTER_TP
    // The statistics read the same players: the holder by his slot, the keepers by their flag, no bench.
    lay_out();
    player(10, 26, 310, 40, 0x0E, 1);   // their keeper, slot 26
    player(5, 16, 308, 200, 0x0E, 0);   // slot 16 is a field player
    wr16(entry(6) + NTR_MATCH_ROSTER_TP, 93);
    ball(320, 260, 17);
    MatchOnField field[32];
    const int seen = match_on_field(field, 32);
    expect(seen == 10, "the statistics leave the bench and the empty entries out");
    int holders = 0, keepers = 0;
    for (int i = 0; i < seen; i++) {
        const MatchOnField& p = field[i];
        if (p.holder) {
            holders++;
            expect(p.index == named(6, 17) && p.rival && p.tp == 93 && near(p.x, 320), "the holder is the player of that slot");
        }
        if (p.keeper) {
            keepers++;
            expect(p.index == (p.rival ? named(10, 26) : 0), "a keeper is known by his flag");
        }
    }
    expect(holders == 1 && keepers == 2, "one holder, two keepers");
    expect(match_open_play(), "the ball is in play");
    ball(320, 260, -1);
    match_on_field(field, 32);
    for (int i = 0; i < seen; i++) expect(!field[i].holder, "nobody holds a loose ball");
#endif

    // MatchStats_Reset: the game's copy, then the rivals' base stats scaled; ours untouched.
    lay_out();
    match_ai_set_level(2);
    for (int i : {0, 1, 2, 3, 5, 6, 7, 8, 9}) {
        const uint32_t stats = entry(i) + NTR_MATCH_ROSTER_STATS;
        for (uint32_t k = 0; k < 7; k++) wr8(stats + NTR_MATCH_STATS_USED + 7 + k, uint8_t(100 + k * 25));
    }
    // The game's MatchStats_Reset copies the base stats over, then the hook runs.
    auto reset = [](uint32_t stats) {
        for (uint32_t k = 0; k < 7; k++) wr8(stats + NTR_MATCH_STATS_USED + k, rd8(stats + NTR_MATCH_STATS_USED + 7 + k));
        match_stats_after_reset(stats);
    };
    reset(entry(6) + NTR_MATCH_ROSTER_STATS);
    expect(rd8(entry(6) + kUsed) == 180, "expert: a rival's stat +80 %");
    expect(rd8(entry(6) + kUsed + 6) == 255, "capped at 255");
    expect(rd8(entry(6) + kBase) == 100, "the base stats stay as they are");
    reset(entry(1) + NTR_MATCH_ROSTER_STATS);
    expect(rd8(entry(1) + kUsed) == 100, "our player's stats are the game's");
    match_ai_set_level(0);
    reset(entry(6) + NTR_MATCH_ROSTER_STATS);
    expect(rd8(entry(6) + kUsed) == 100, "normal: the game's stats");

#ifndef NTR_MATCH_ROSTER_OURS
    // Our players of level 99 against a small team: at least a share of our stats. While the match is set up, with
    // the rivals not all there, the percentage alone; the first frame of play completes it.
    lay_out();
    const uint32_t rival = entry(6) + NTR_MATCH_ROSTER_STATS;
    for (int i : {0, 1, 2, 3, 5, 6, 7, 8, 9})
        for (uint32_t k = 0; k < 7; k++) wr8(entry(i) + kBase + k, i < 5 ? 60 : 20);
    match_ai_set_level(2);
    wr32(kPlay, 0);  // another screen
    reset(rival);
    expect(rd8(entry(6) + kUsed) == 36, "being set up: the percentage alone");
    wr8(entry(6) + kUsed, 36 + 5);  // the game adds a bonus
    wr32(kPlay, NTR_MATCH_PLAY_CLASS);
    match_ai_frame();
    expect(rd8(entry(6) + kUsed) == 90 + 5, "in play: brought to our team, the bonus kept");
    match_ai_frame();
    expect(rd8(entry(6) + kUsed) == 90 + 5, "once only");
    // The level changed during the match: the stats follow at once, both ways.
    match_ai_set_level(1);
    match_ai_frame();
    expect(rd8(entry(6) + kUsed) == 54 + 5, "hard, chosen during the match");
    match_ai_set_level(0);
    match_ai_frame();
    expect(rd8(entry(6) + kUsed) == 20 + 5, "back to normal: the game's own stats");
    expect(rd8(rival + 0x16) == 0 && rd8(entry(1) + NTR_MATCH_ROSTER_STATS + 0x16) == 0, "and nothing left behind");
    match_ai_set_level(2);
    reset(rival);
    expect(rd8(entry(6) + kUsed) == 90, "a reset during the match");
    // Our keeper far above our team, and our best striker: expert's shots and its keeper follow them; hard's do not.
    int ours = -1, theirs = -1;
    for (int i : {0, 1, 2, 3, 5, 6, 7, 8, 9}) {
        const bool rival_side = int16_t(rd16(entry(i) + NTR_MATCH_ROSTER_SLOT)) >= 16;
        if (rd16(entry(i) + NTR_MATCH_ROSTER_FLAGS) & NTR_MATCH_KEEPER_FLAG) (rival_side ? theirs : ours) = i;
    }
    expect(ours >= 0 && theirs >= 0, "both keepers");
    wr8(entry(ours) + kBase + 3, 200);
    wr8(entry(1) + kBase, 180);
    reset(rival);
    expect(rd8(entry(6) + kUsed) == 224 && rd8(entry(6) + kUsed + 3) < 224, "his kick answers our keeper, not his guard");
    const uint32_t their_keeper = entry(theirs) + NTR_MATCH_ROSTER_STATS;
    reset(their_keeper);
    expect(rd8(entry(theirs) + kUsed + 3) == 203, "their keeper answers our best striker");
    match_ai_set_level(1);
    reset(rival);
    expect(rd8(entry(6) + kUsed) < 100, "hard: the means alone");
#endif

#ifdef NTR_MATCH_PLAY_MANAGER_PTR
    // The scene manager found through its pointer (the European cartridges' heap differs).
    lay_out();
    match_ai_set_level(1);
    constexpr uint32_t kOtherManager = 0x02310000;
    wr32(NTR_MATCH_PLAY_MANAGER_PTR, kOtherManager);
    wr32(kOtherManager + 0x80, kPlay);
    match_ai_frame();
    expect(near(tx(6), 320) && near(ty(6), 260), "a play screen of another manager is not ours");
    wr32(kPlay + 4, kOtherManager);
    match_ai_frame();
    expect(near(tx(6), 300), "the manager is read through its pointer");
#endif

#ifdef NTR_MATCH_KEEPER_FLAG
    // A rival keeper in another slot (Shuriken's is 26 in IE1) is found by his flag: never moved, and
    // slot 16 is then a field player like the others.
    lay_out();
    match_ai_set_level(1);
    player(5, 16, 308, 200, 0x0E, 0);    // a field player in slot 16, nearest our holder
    player(10, 26, 308, 40, 0x0E, 1);    // their keeper, slot 26
    player(6, 17, 500, 600);                 // the former nearest rival, now far
    match_ai_frame();
    expect(near(tx(5), 300) && ty(5) < 300, "slot 16 presses when he is not the keeper");
    expect(near(tx(10), 308) && near(ty(10), 40), "the flagged keeper is never touched");
    // The places sent stay inside the field.
    lay_out();
    match_ai_set_level(2);
    player(1, 1, 300, 728);   // our holder on our own goal line
    player(6, 17, 300, 620);  // the rival who presses him
    ball(300, 728, 1);
    match_ai_frame();
    expect(near(ty(6), NTR_MATCH_GOAL_FAR_Y - 18.0f), "a presser stays inside the far goal line (IE1 715, IE2 680)");
#endif
#ifdef NTR_MATCH_FIELD
    // The game says how large the field is: the same press on the school's smaller one.
    const uint32_t school[4] = {64, 25, 447, 614};
    lay_out();
    for (uint32_t i = 0; i < 4; i++) wr32(NTR_MATCH_FIELD + 4 * i, school[i] * 4096);
    match_ai_set_level(2);
    player(1, 1, 300, 610);
    player(6, 17, 300, 560);
    ball(300, 610, 1);
    match_ai_frame();
    expect(near(ty(6), 614 - 18.0f), "a presser stays inside the goal line of the match's own field");
#endif

    // Shots (dx, dy from the middle of our goal line): near and open yes, closed angle far out no.
    expect(match_shot_verdict(0, 0, 50) == -1, "normal: the game decides every shot");
    expect(match_shot_verdict(1, 20, 90) == 1 && match_shot_verdict(2, 20, 110) == 1, "a central shot in range");
    expect(match_shot_verdict(1, 20, 110) == -1 && match_shot_verdict(2, 20, 180) == -1,
           "out of range, the game decides");
    expect(match_shot_verdict(1, 150, 20) == -1 && match_shot_verdict(2, 150, 20) == -1,
           "a shot from beside the post: the game decides (no veto by default)");
    expect(match_pass_bonus(0, 200, 200) == 0, "normal: no pass bonus");
    expect(match_pass_bonus(1, 120, 100) == 4 && match_pass_bonus(2, 120, 100) == 5, "an open receiver well ahead");
    expect(match_pass_bonus(1, 10, 20) == 0 && match_pass_bonus(1, -80, 100) == 0, "marked, or behind");
    expect(match_pass_score(100, 80) > match_pass_score(100, 10), "the more open receiver first");
    expect(match_pass_score(10, 40) > match_pass_score(-80, 90), "a teammate behind comes last");

    // A rival holder (6, slot 17) near our goal (y 680): shoot; ours or the keeper: the game's.
    lay_out();
    match_ai_set_level(2);
    player(6, 17, 320, NTR_MATCH_GOAL_FAR_Y - 80.0f);
    expect(match_shot_decision(entry(6)) == 1, "expert: the rival near our goal shoots");
    player(6, 17, 320, 300);
    expect(match_shot_decision(entry(6)) == -1, "far from our goal the game decides");
    expect(match_shot_decision(entry(1)) == -1 && match_shot_decision(entry(5)) == -1,
           "never our player nor their keeper");
    match_ai_set_level(0);
    player(6, 17, 320, NTR_MATCH_GOAL_FAR_Y - 80.0f);
    expect(match_shot_decision(entry(6)) == -1, "normal: never");

    // Pass receivers: holder 6 at (320, 300); 7 ahead and marked, 8 ahead and open, 9 behind.
    lay_out();
    match_ai_set_level(1);
    player(6, 17, 320, 300);
    player(7, 18, 300, 420);
    player(8, 19, 450, 430);
    player(9, 20, 320, 150);
    player(2, 2, 305, 425);  // our player beside 7
    uint32_t members[11] = {entry(5), entry(9), entry(7), entry(6), entry(8)};
    uint8_t order[11];
    expect(match_pass_order(entry(6), members, order), "hard: a rival holder's pass is ordered");
    expect(order[0] == 4 && order[1] == 2 && order[2] == 1, "open teammate ahead, then marked ahead, then behind");
    expect(!match_pass_order(entry(1), members, order), "our holder: the game's order");
    expect(match_pass_receiver_bonus(entry(6), entry(8)) > match_pass_receiver_bonus(entry(6), entry(7)),
           "the open receiver gets more points than the marked one");
    expect(match_pass_receiver_bonus(entry(1), entry(2)) == 0, "our pass: the game's points");
    match_ai_set_level(0);
    expect(!match_pass_order(entry(6), members, order), "normal: the game's order");

    // The chance that one power beats another: IE2's formulas for equal players, attacker -10 + 60,
    // defender 20 + 30 (the strong defence +20).
    const MatchPower attack{-10, 60}, strong_attack{5, 60}, defence{20, 30}, strong_defence{40, 30};
    expect(std::fabs(match_power_beats(attack, defence) - 0.25f) < 0.01f, "a basic attack wins one duel in four");
    expect(match_power_beats(strong_attack, defence) > 0.45f, "the strong one nearly one in two");
    expect(match_power_beats(attack, strong_defence) < 0.05f, "and the strong defence stops nearly all");
    expect(match_power_beats({10, 0}, {5, 0}) == 1 && match_power_beats({5, 0}, {5, 0}) == 0.5f, "no dice at all");
    expect(std::fabs(match_power_beats(attack, defence) + match_power_beats(defence, attack) - 1.0f) < 0.02f,
           "one of the two wins");

    // A shot and the distance (range 140 pixels), the game's own answers read during matches of IE2.
    expect(match_shot_bonus(58, 120, false) == 21 && match_shot_bonus(149, 120, false) == -24 && match_shot_bonus(0, 140, false) == 60, "stronger from near, weaker from far");
    expect(match_shot_bonus(105, 140, false) == 0, "itself at three quarters of the range");
    expect(match_shot_bonus(140, 140, false) == -20 && match_shot_bonus(210, 140, false) == -30, "less from the edge of it and beyond");
    expect(match_shot_bonus(443, 140, false) == -83 && match_shot_bonus(700, 140, false) == 0, "very far, then nothing");
    expect(match_shot_bonus(210, 140, true) == -25 && match_shot_bonus(700, 140, true) == -50, "a long shot loses less");

    // The command of a duel: 0 basic, 1 strong basic, 2 and 3 techniques.
    const DuelChoice duel[4] = {{0.25f, 0.05f, 0, false}, {0.55f, 0.15f, 0, false},
                                  {0.75f, 0.01f, 0.2f, true}, {0.76f, 0.01f, 0.5f, true}};
    expect(match_choose_command(0, duel, 4, 0, false, false) == 0, "normal: the game's own choice");
    expect(match_choose_command(1, duel, 2, 0, false, false) == 1, "hard: the stronger basic command");
    expect(match_choose_command(1, duel, 2, 0, false, true) == 1, "still worth its fouls near the goal");
    const DuelChoice sure[2] = {{0.95f, 0.05f, 0, false}, {1.0f, 0.15f, 0, false}};
    expect(match_choose_command(2, sure, 2, 1, false, false) == 0, "winning anyway: the one with fewer fouls");
    expect(match_choose_command(2, duel, 4, 0, false, false) == 2, "expert: a technique that wins more, the cheaper one");
    const DuelChoice small[2] = {{0.50f, 0, 0, false}, {0.70f, 0, 0.3f, true}};
    expect(match_choose_command(1, small, 2, 0, false, false) == 0, "hard: not for 20 points in a field duel");
    expect(match_choose_command(1, small, 2, 1, false, false) == 1, "unless the game's dice asked for one");
    expect(match_choose_command(1, small, 2, 0, true, false) == 1, "hard: worth it for a shot or a save");
    const DuelChoice waste[2] = {{0.98f, 0, 0, false}, {0.99f, 0, 0.3f, true}};
    expect(match_choose_command(2, waste, 2, 1, true, false) == 0, "a duel won anyway: the TP are kept");
    match_ai_set_level(0);
    expect(!match_ai_duels(), "normal: the duels are the game's");
    match_ai_set_level(1);
    expect(match_ai_duels(), "hard: the rivals choose their commands");

    if (g_failures == 0) std::printf("ok\n");
    return g_failures ? 1 : 0;
}
