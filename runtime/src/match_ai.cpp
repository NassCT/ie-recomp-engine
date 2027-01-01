// Match difficulty (roadmap 4.1.d, docs/modding/MATCH-AI.md): the rival team plays smarter in
// "hard" and "expert", the original game in "normal".
//
// Two layers, both off in normal and online (fair play):
//  - orders: every frame of open play, some rival players get a new place to run to in their
//    order (the game's own movement, at their own speed: nobody teleports). Our ball holder is
//    pressed, our forwards are marked goal-side, a loose ball is chased, and when the rivals have
//    the ball their forwards make runs into the space ahead. The game's AI keeps every decision
//    it makes (passes, shots, duels, techniques); only where its players stand changes.
//  - stats: MatchStats_Reset (the game recomputing a player's match stats from his base ones,
//    before the bonuses) gives the rival players a percentage more of each base stat.
//  - decisions: hooks on the routines the game's AI asks before a rival holder shoots or passes
//    (mod_hooks.h, the native mods' mechanism, installed by the runtime itself): a rival shoots
//    when he stands in a good place (near our goal, not from a closed angle), and a pass goes to
//    the most open teammate ahead rather than to the first one the game finds. The game still
//    rolls its dice, checks the pass lane and kicks the ball itself.
//
// Stateless: everything is read again from the game's memory every frame, so savestates,
// rewind and replays (NTR_INPUT, the bot) see the same thing every time.
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>

#include <ntr/guest.h>

#include "match_choice.h"
#include "game.h"
#include "match_brain.h"
#include "match_roster.h"
#include "mod_hooks.h"
#include "runtime.h"

namespace ntr {

namespace {

int g_level = 0;  // 0 normal, 1 hard, 2 expert, 3 legend

// NTR_MATCH_OURS=hard|expert|legend: our team is played by that level too, without its stats (measurements only:
// two levels against each other at even strength). The game must play our team (roster flag 0x40).
int ours_level() {
    static const int level = [] {
        const char* v = std::getenv("NTR_MATCH_OURS");
        return v ? match_difficulty_from_text(v) : 0;
    }();
    return level;
}

// NTR_MATCH_DECISIONS=1 turns on the rivals' decisions in hard and expert. Off by default: in the
// measurements of MATCH-AI.md no variant beat the orders and stats alone (a forward pass bonus and
// long shots made the rivals weaker, the rest changed nothing). NTR_MATCH_LOG=1 logs every
// decision changed.
bool decisions_on() {
    static const bool on = [] {
        const char* v = std::getenv("NTR_MATCH_DECISIONS");
        return v && v[0] == '1';
    }();
    return on;
}

bool decision_log() {
    static const bool on = [] {
        const char* v = std::getenv("NTR_MATCH_LOG");
        return v && v[0] == '1';
    }();
    return on;
}

}  // namespace

int match_difficulty_from_text(const std::string& text) {
    if (text == "hard") return 1;
    if (text == "expert") return 2;
    if (text == "legend") return 3;
    return 0;
}

const char* match_difficulty_name(int level) {
    return level == 3 ? "legend" : level == 2 ? "expert" : level == 1 ? "hard" : "normal";
}

void match_ai_set_level(int level) {
    level = std::clamp(level, 0, 3);
    if (level != g_level) NTR_LOG("[match] difficulty %s\n", match_difficulty_name(level));
    g_level = level;
}

int match_ai_level() { return g_level; }
int match_ai_side_level(bool rivals) { return rivals ? g_level : g_level > 0 ? ours_level() : 0; }

bool match_ai_decisions() { return g_level > 0 && decisions_on(); }
bool match_ai_decision_log() { return decision_log(); }

// --- The commands of a duel ------------------------------------------------------------------
// The game picks a technique at random among those the player can use (when its dice say so), else
// one of the two basic commands at even odds, though one of them is 15 or 20 points stronger.
// In hard and expert a rival takes the command that wins most often, by the game's own formulas.

bool match_ai_duels() {
    static const bool on = [] {
        const char* v = std::getenv("NTR_MATCH_DUELS");  // 0: the game's own choice (measurements)
        return !(v && v[0] == '0');
    }();
    return g_level > 0 && on;
}

// The game's own routine, 0x02070BE4 on the French IE2 and 0x0206FBD0 on IE1, with its integers.
int match_shot_bonus(int distance, int range, bool far) {
    if (range <= 0 || distance > 4000) return 0;  // 4000: more than any field, the place is not known
    const int part = distance * 100 / range, ranges = std::max(0, (distance - 1) / range);
    if (ranges == 0) return (75 - part) * 20 / 25;
    if (far) return ranges <= 3 ? -20 - (part - 100) * 10 / 100 : -50;
    if (ranges <= 2) return -part * 20 / 100;
    return ranges == 3 ? -80 - (part - 300) * 20 / 100 : 0;
}

float match_power_beats(const MatchPower& a, const MatchPower& b) {
    // Both dice are even: the mean, over a's, of the part of b's below it.
    if (b.range <= 0 && a.range <= 0) return a.low > b.low ? 1.0f : a.low < b.low ? 0.0f : 0.5f;
    constexpr int kSteps = 64;
    float sum = 0;
    for (int i = 0; i < kSteps; i++) {
        const float v = a.low + a.range * (float(i) + 0.5f) / float(kSteps);
        sum += b.range > 0 ? std::clamp((v - b.low) / b.range, 0.0f, 1.0f) : v > b.low ? 1.0f : 0.0f;
    }
    return sum / float(kSteps);
}

int match_choose_command(int level, const DuelChoice* commands, int count, int picked, bool decisive,
                         bool own_area, float price) {
    if (level <= 0 || count <= 0) return picked;
    auto value = [&](const DuelChoice& c) {
        return c.win * (1.0f - std::min(1.0f, own_area ? 3.0f * c.risk : c.risk));
    };
    int basic = -1, technique = -1;
    float technique_value = 0;
    for (int i = 0; i < count; i++) {
        const DuelChoice& c = commands[i];
        if (!c.technique) {
            if (basic < 0 || value(c) > value(commands[basic])) basic = i;
            continue;
        }
        // Between two techniques that win as often, the cheaper one.
        const float v = value(c) - 0.1f * c.cost;
        if (technique < 0 || v > technique_value) {
            technique = i;
            technique_value = v;
        }
    }
    if (technique < 0) return basic < 0 ? picked : basic;
    if (basic < 0) return technique;
    // A technique has to be worth its TP: what it must add to the chance to win. Where the game's
    // dice asked for one, any gain is enough.
    const bool asked = picked >= 0 && picked < count && commands[picked].technique;
    const float worth = level == 3 ? 0.02f + (decisive ? 0.10f : 0.15f) * price : asked ? 0.02f : level >= 2 ? (decisive ? 0.05f : 0.10f) : (decisive ? 0.15f : 0.30f);
    return value(commands[technique]) - value(commands[basic]) >= worth ? technique : basic;
}

// The tuning of each level (index 1 hard, 2 expert; 0 is the original game).
struct MatchTuning {
    int pressers;        // rivals sent onto our ball holder
    int markers;         // our forwards marked goal-side when we have the ball
    float mark_gap;      // how far goal-side of the forward a marker stands (pixels)
    int chasers;         // rivals sent to a loose ball
    int runners;         // rival forwards running into space when they have the ball
    int stat_percent;    // the rivals' base stats, in percent
    int share;           // what they are worth at least against our team's own, in percent (0: no matter ours)
    int goal;            // the same for their best shot against our keeper, and their keeper against our best shot
};

const MatchTuning& match_tuning(int level) {
    static const MatchTuning kTuning[4] = {
        {0, 0, 0.0f, 0, 0, 100, 0, 0},
        {1, 3, 26.0f, 1, 1, 110, 90, 0},
        {2, 4, 18.0f, 2, 2, 180, 150, 130},
        {2, 4, 18.0f, 2, 2, 180, 150, 130},  // its orders are the brain's (match_brain.cpp)
    };
    level = std::clamp(level, 0, 3);
    // NTR_MATCH_TUNING="pressers,markers,gap,chasers,runners,percent,share[,goal]" replaces hard's and
    // expert's tuning (a developer knob, to measure variants without rebuilding).
    static MatchTuning custom;
    static const bool has_custom = [] {
        const char* text = std::getenv("NTR_MATCH_TUNING");
        return text && std::sscanf(text, "%d,%d,%f,%d,%d,%d,%d,%d", &custom.pressers, &custom.markers, &custom.mark_gap,
                                   &custom.chasers, &custom.runners, &custom.stat_percent, &custom.share, &custom.goal) >= 7;
    }();
    return level > 0 && has_custom ? custom : kTuning[level];
}

// The decisions' tuning: NTR_MATCH_SHOTS="hard range,expert range,veto" (pixels; veto 1: expert
// refuses long shots from a closed angle) replaces it, to measure variants without rebuilding.
struct ShotTuning {
    float range[3] = {0.0f, 100.0f, 120.0f};  // 150 and 190 px measured weaker (MATCH-AI.md)
    int veto = 0;
};

const ShotTuning& shot_tuning() {
    static const ShotTuning tuning = [] {
        ShotTuning t;
        if (const char* v = std::getenv("NTR_MATCH_SHOTS")) {
            float hard = 0, expert = 0;
            int veto = 0;
            if (std::sscanf(v, "%f,%f,%d", &hard, &expert, &veto) == 3) {
                t.range[1] = hard;
                t.range[2] = expert;
                t.veto = veto;
            }
        }
        return t;
    }();
    return tuning;
}

// Where a rival holder may shoot from, by level (pixels from the middle of our goal line).
float match_shot_range(int level) { return shot_tuning().range[std::clamp(level, 0, 2)]; }

int match_shot_verdict(int level, float dx, float dy) {
    if (level <= 0) return -1;
    dx = std::fabs(dx);
    dy = std::fabs(dy);
    const float d = std::hypot(dx, dy);
    // Open enough: not from beside the post (a narrow angle the keeper covers alone).
    if (d <= match_shot_range(level) && dx <= 0.9f * dy + 50.0f) return 1;
    // With the veto (off by default: it cost goals, see MATCH-AI.md), expert refuses a long shot
    // from a closed angle; the holder dribbles or passes instead.
    if (shot_tuning().veto && level >= 2 && d > 60.0f && dx > 1.4f * dy + 40.0f) return 0;
    return -1;
}

float match_pass_score(float forward, float open) {
    float score = forward + 1.5f * std::min(open, 90.0f);
    if (forward < -30.0f) score -= 1000.0f;  // behind the holder: only when nothing else works
    return score;
}

// Points added to the game's PassScore (a few points, plus rand(3)) for a receiver `forward`
// pixels nearer our goal than the holder, with our nearest player `open` pixels away.
int match_pass_bonus(int level, float forward, float open) {
    if (level <= 0) return 0;
    int bonus = (open >= 90.0f ? 2 : open >= 55.0f ? 1 : 0) + (forward >= 100.0f ? 2 : forward >= 40.0f ? 1 : 0);
    if (forward < -30.0f) bonus -= 2;
    if (level >= 2 && open >= 55.0f && forward >= 40.0f) bonus += 1;
    return bonus;
}

// The stat a rival plays with: his base stat by `percent`, and with a `share`, at least what brings his team's
// mean (`theirs`) to that percentage of ours: a team of level 9 is no harder with 40 % more against players of
// level 99. The differences between the rivals stay; at most 255.
uint8_t match_rival_stat(uint8_t base, int percent, int share, int ours, int theirs) {
    int v = (int(base) * percent + 50) / 100;
    if (share > 0 && ours > 0 && theirs > 0) v = std::max(v, (int(base) * ours * share + 50 * theirs) / (100 * theirs));
    return uint8_t(std::clamp(v, 0, 255));
}

#ifdef NTR_MATCH_ROSTER

#ifndef NTR_MATCH_STATS_USED
#define NTR_MATCH_STATS_USED 8u
#endif
#ifndef NTR_MATCH_PLAYING  // in the play screen: 1 once the ball is in play
#define NTR_MATCH_PLAYING 0x20u
#endif

namespace {

constexpr float kUnit = 4096.0f;  // positions are in 1/4096 of a pixel

struct Player {
    int slot = 0;       // 0-15 our team, 16-31 the rivals; 32 and more: the bench
    int ball_name = 0;  // what the ball calls him when he holds it
    uint32_t order = 0; // where to run (x, y) and the state of the player's order
    float x = 0, y = 0;
    bool rival = false, keeper = false;
};

bool in_ram(uint32_t a) { return a >= 0x02000000u && a < 0x023FFF00u; }

// A keeper: the game marks him in the roster's flags (not always slot 0 or 16: Shuriken's is slot 26,
// and our own keeper is any slot once the player moved his team around).
bool keeper_of(uint32_t entry, int slot) {
#ifdef NTR_MATCH_KEEPER_FLAG
    (void)slot;
    return (rd16(entry + NTR_MATCH_ROSTER_FLAGS) & NTR_MATCH_KEEPER_FLAG) != 0;
#else
    (void)entry;
    return slot == 0 || slot == 16;
#endif
}

// A player's place on the field, his order (where he runs and his action) and his slot. IE1 Japan keeps the
// first two in the player himself, and marks the players of the match and of our team instead of numbering them.
#ifdef NTR_MATCH_ROSTER_OURS
uint32_t place_of(uint32_t entry) { return entry + NTR_MATCH_ROSTER_POS; }
uint32_t order_of(uint32_t entry) { return entry + NTR_MATCH_ROSTER_ORDER; }
int slot_of(uint32_t entry) {
    const uint16_t flags = rd16(entry + NTR_MATCH_ROSTER_FLAGS);
    if (!(flags & 1)) return -1;
    return int((entry - NTR_MATCH_ROSTER) / NTR_MATCH_ROSTER_SIZE % 16) + (flags & NTR_MATCH_ROSTER_OURS ? 0 : 16);
}
#else
uint32_t place_of(uint32_t entry) { return rd32(entry + NTR_MATCH_ROSTER_POS); }
uint32_t order_of(uint32_t entry) { return rd32(entry + NTR_MATCH_ROSTER_ORDER); }
int slot_of(uint32_t entry) { return int16_t(rd16(entry + NTR_MATCH_ROSTER_SLOT)); }
#endif

// What the ball calls its holder: his slot (our bench sits between the two teams in the roster, so a rival's
// slot is his index only when that bench is full). IE1 Japan has no slots: his index.
#ifdef NTR_MATCH_ROSTER_OURS
int ball_name_of(int index, int) { return index; }
#else
int ball_name_of(int, int slot) { return slot; }
#endif

// The field's length runs between the two goal lines; places sent stay a little inside them
// (IE2: y 40 to 680, IE1's longer field: 48 to 715).
constexpr float kInsideY = 18.0f;

uint32_t play_manager() {
#ifdef NTR_MATCH_PLAY_MANAGER_PTR
    const uint32_t mgr = rd32(NTR_MATCH_PLAY_MANAGER_PTR);
    if (in_ram(mgr)) return mgr;
#endif
#ifdef NTR_MATCH_PLAY_MANAGER
    return NTR_MATCH_PLAY_MANAGER;
#else
    return 0;
#endif
}

using Pitch = MatchPitch;

Pitch pitch() {
#ifdef NTR_MATCH_FIELD  // the game's own record: the field of the school is smaller than a stadium's
    const auto line = [](uint32_t i) { return float(int32_t(rd32(NTR_MATCH_FIELD + 4 * i))) / kUnit; };
    const float left = line(0), top = line(1), right = line(2), bottom = line(3);
    if (right - left > 100 && bottom - top > 100)
        return {left + 10, right - 10, 0.5f * (left + right), top, bottom};
#endif
    return {40.0f, 576.0f, NTR_MATCH_GOAL_X, NTR_MATCH_GOAL_NEAR_Y, NTR_MATCH_GOAL_FAR_Y};
}

// The screen a match is played on, 0 when it is not the one shown.
uint32_t play_screen() {
    const uint32_t mgr = play_manager();
    if (!in_ram(mgr)) return 0;
    const uint32_t obj = rd32(mgr + 0x80);
    return in_ram(obj) && rd32(obj) == NTR_MATCH_PLAY_CLASS && rd32(obj + 4) == mgr ? obj : 0;
}

bool in_play() {
    const uint32_t obj = play_screen();
    return obj && rd32(obj + 8) == 4 && rd8(obj + NTR_MATCH_PLAYING) == 1;
}

bool order_is_free(uint32_t order) {
    // The states of an ordinary run (to a place of the formation, to the ball, back): a duel,
    // a technique, a kick or a set piece is another state and is never touched.
    const uint8_t state = rd8(order + NTR_MATCH_ORDER_STATE);
    return state == 0x0E || state == 0x2D || state == 0x2F || state == 0x02;
}

void send(const Player& p, float x, float y) {
    const Pitch f = pitch();
    x = std::clamp(x, f.left, f.right);
    y = std::clamp(y, f.near_y + kInsideY, f.far_y - kInsideY);
    wr32(p.order, uint32_t(int32_t(x * kUnit)));
    wr32(p.order + 4, uint32_t(int32_t(y * kUnit)));
}

float dist(float ax, float ay, float bx, float by) { return std::hypot(ax - bx, ay - by); }

void follow_level();  // the rivals' stats, below

}  // namespace

MatchPitch match_pitch() { return pitch(); }
bool match_in_ram(uint32_t address) { return in_ram(address); }
bool match_order_is_free(uint32_t order) { return order_is_free(order); }

bool match_open_play() { return in_play(); }

bool match_duel_asked() {
    const uint32_t obj = play_screen();
    return obj && rd32(obj + 8) == match_choice::kDuel;
}

int match_on_field(MatchOnField* out, int room) {
    int n = 0;
#ifdef NTR_MATCH_ROSTER_TP
    const int holder = int32_t(rd32(NTR_MATCH_BALL + NTR_MATCH_BALL_HOLDER));
    for (int i = 0; i < int(NTR_MATCH_ROSTER_COUNT) && n < room; i++) {
        const uint32_t e = roster_entry(uint32_t(i));
        if (!e) continue;
        const uint32_t pos = place_of(e);
        const int slot = slot_of(e);
        if (!in_ram(pos) || slot < 0 || slot >= 32) continue;  // the bench, an empty entry
        if (rd32(pos) == 0 && rd32(pos + 4) == 0) continue;      // not on the field
        MatchOnField& p = out[n++];
        p.index = i;
        p.rank = int((e - NTR_MATCH_ROSTER) / NTR_MATCH_ROSTER_SIZE);
        p.rival = slot >= 16;
        p.keeper = keeper_of(e, slot);
        p.holder = ball_name_of(i, slot) == holder;
        p.x = float(int32_t(rd32(pos))) / kUnit;
        p.y = float(int32_t(rd32(pos + 4))) / kUnit;
        p.tp = rd16(e + NTR_MATCH_ROSTER_TP);
    }
#else
    (void)out;
    (void)room;
#endif
    return n;
}

static void orders_of(bool rivals, int level) {
    const MatchTuning& t = match_tuning(level);
    Player all[NTR_MATCH_ROSTER_COUNT];
    int n = 0;
    for (int i = 0; i < int(NTR_MATCH_ROSTER_COUNT); i++) {
        const uint32_t e = roster_entry(uint32_t(i));
        if (!e) continue;
        const uint32_t pos = place_of(e), order = order_of(e);
        const int slot = slot_of(e);
        if (!in_ram(pos) || !in_ram(order) || slot < 0 || slot >= 32) continue;
        Player p;
        p.slot = slot;
        p.ball_name = ball_name_of(i, slot);
        p.order = order;
        p.x = float(int32_t(rd32(pos))) / kUnit;
        p.y = float(int32_t(rd32(pos + 4))) / kUnit;
        if (p.x == 0 && p.y == 0) continue;  // not on the field
        p.rival = (slot >= 16) == rivals;
        p.keeper = keeper_of(e, slot);
        all[n++] = p;
    }
    const Player* our_keeper = nullptr;
    const Player* their_keeper = nullptr;
    for (int i = 0; i < n; i++) {
        if (all[i].keeper) (all[i].rival ? their_keeper : our_keeper) = &all[i];
    }
    if (!our_keeper || !their_keeper) return;
    // The goal each team defends: the one its keeper stands nearer to.
    const Pitch field = pitch();
    const bool at_near = field.near_half(their_keeper->y);
    const float their_goal_y = at_near ? field.near_y : field.far_y;
    const float our_goal_y = at_near ? field.far_y : field.near_y;
    const float goal_x = field.goal_x;
    const float ball_x = float(int32_t(rd32(NTR_MATCH_BALL))) / kUnit;
    const float ball_y = float(int32_t(rd32(NTR_MATCH_BALL + 4))) / kUnit;
    const int holder_name = int32_t(rd32(NTR_MATCH_BALL + NTR_MATCH_BALL_HOLDER));
    const Player* holder = nullptr;
    for (int i = 0; i < n; i++) {
        if (all[i].ball_name == holder_name) holder = &all[i];
    }
    bool used[NTR_MATCH_ROSTER_COUNT] = {};
    // The free rival field players nearest to (x, y), not used yet.
    auto nearest_rival = [&](float x, float y, float within) -> const Player* {
        const Player* best = nullptr;
        float best_d = within;
        for (int i = 0; i < n; i++) {
            const Player& p = all[i];
            if (!p.rival || p.keeper || used[i] || !order_is_free(p.order)) continue;
            const float d = dist(p.x, p.y, x, y);
            if (d < best_d) {
                best_d = d;
                best = &p;
            }
        }
        if (best) used[best - all] = true;
        return best;
    };
    if (holder && !holder->rival) {
        // Pressing: onto the holder, a little goal-side so that he has to go round.
        const float gy = their_goal_y > holder->y ? 6.0f : -6.0f;
        for (int k = 0; k < t.pressers; k++) {
            if (const Player* p = nearest_rival(holder->x, holder->y, 220.0f)) send(*p, holder->x, holder->y + gy);
        }
        // Marking: our forwards nearest their goal, each by the rival nearest to him.
        const Player* forwards[NTR_MATCH_ROSTER_COUNT];
        int f = 0;
        for (int i = 0; i < n; i++) {
            if (!all[i].rival && !all[i].keeper && &all[i] != holder) forwards[f++] = &all[i];
        }
        std::sort(forwards, forwards + f, [&](const Player* a, const Player* b) {
            return std::fabs(a->y - their_goal_y) < std::fabs(b->y - their_goal_y);
        });
        for (int k = 0; k < std::min(f, t.markers); k++) {
            const Player& fw = *forwards[k];
            const float dx = goal_x - fw.x, dy = their_goal_y - fw.y;
            const float len = std::max(1.0f, std::hypot(dx, dy));
            if (const Player* p = nearest_rival(fw.x, fw.y, 180.0f)) {
                send(*p, fw.x + dx / len * t.mark_gap, fw.y + dy / len * t.mark_gap);
            }
        }
        return;
    }
    if (!holder) {
        // A loose ball: the nearest rivals go for it.
        for (int k = 0; k < t.chasers; k++) {
            if (const Player* p = nearest_rival(ball_x, ball_y, 260.0f)) send(*p, ball_x, ball_y);
        }
        return;
    }
    // The rivals have the ball: their forwards run into the space ahead of it, away from us.
    const float ahead = our_goal_y > holder->y ? 1.0f : -1.0f;
    auto openness = [&](float x, float y) {
        float nearest = 1e9f;
        for (int i = 0; i < n; i++) {
            if (!all[i].rival) nearest = std::min(nearest, dist(all[i].x, all[i].y, x, y));
        }
        return nearest;
    };
    used[holder - all] = true;
    for (int k = 0; k < t.runners; k++) {
        // The rival furthest forward, not the holder.
        const Player* runner = nullptr;
        for (int i = 0; i < n; i++) {
            const Player& p = all[i];
            if (!p.rival || p.keeper || used[i] || !order_is_free(p.order)) continue;
            if (!runner || (p.y - runner->y) * ahead > 0) runner = &p;
        }
        if (!runner) break;
        used[runner - all] = true;
        float best_x = runner->x, best_y = runner->y, best = -1e9f;
        for (int a = -2; a <= 2; a++) {
            for (int b = 1; b <= 3; b++) {
                const float x = std::clamp(holder->x + 60.0f * float(a), 60.0f, 556.0f);
                const float y = std::clamp(holder->y + ahead * 50.0f * float(b), field.near_y + 28.0f,
                                           field.far_y - 28.0f);
                const float score = std::min(openness(x, y), 90.0f) + 0.4f * 50.0f * float(b) -
                                    0.2f * dist(runner->x, runner->y, x, y);
                if (score > best) {
                    best = score;
                    best_x = x;
                    best_y = y;
                }
            }
        }
        send(*runner, best_x, best_y);
    }
}

void match_ai_frame() {
    if (play_screen() && (match_ai_side_level(true) == 3 || match_ai_side_level(false) == 3)) match_brain_watch(in_play());
    if (!in_play()) return;
    follow_level();
    for (const bool rivals : {true, false}) {
        const int level = match_ai_side_level(rivals);
#ifdef NTR_MATCH_FN_HOLDER
        if (level == 3) {
            match_brain_frame(rivals);
            continue;
        }
#endif
        if (level > 0) orders_of(rivals, level);  // legend is expert on a cartridge without the brain's addresses
    }
}

// --- The rivals' decisions (match_ai_hooks.cpp hooks the routines, these decide) -------------

namespace {

struct Spot {
    bool ok = false;
    float x = 0, y = 0;
    int slot = -1;
    bool keeper = false;
};

Spot spot_of(uint32_t entry) {
    Spot s;
    const uint32_t first = NTR_MATCH_ROSTER;
    const uint32_t end = first + kRosterEntries * NTR_MATCH_ROSTER_SIZE;
    if (entry < first || entry >= end || (entry - first) % NTR_MATCH_ROSTER_SIZE) return s;
    const uint32_t pos = place_of(entry);
    s.slot = slot_of(entry);
    if (!in_ram(pos) || s.slot < 0 || s.slot >= 32) return s;
    s.x = float(int32_t(rd32(pos))) / kUnit;
    s.y = float(int32_t(rd32(pos + 4))) / kUnit;
    s.ok = s.x != 0 || s.y != 0;
    s.keeper = keeper_of(entry, s.slot);
    return s;
}

bool rival_field(const Spot& s) { return s.ok && s.slot >= 16 && s.slot < 32 && !s.keeper; }

// The y of the goal line our team defends: the one our keeper stands nearer to.
bool our_goal(float& y) {
    for (uint32_t i = 0; i < NTR_MATCH_ROSTER_COUNT; i++) {
        const Spot s = spot_of(roster_entry(i));
        if (!s.ok || s.slot >= 16 || !s.keeper) continue;
        const Pitch f = pitch();
        y = f.near_half(s.y) ? f.near_y : f.far_y;
        return true;
    }
    return false;
}

}  // namespace

// Near the goal his team defends (a foul there is a penalty): his keeper tells which one it is.
bool match_in_own_area(uint32_t entry) {
    const Spot s = spot_of(entry);
    if (!s.ok) return false;
    for (uint32_t i = 0; i < NTR_MATCH_ROSTER_COUNT; i++) {
        const Spot k = spot_of(roster_entry(i));
        if (!k.ok || !k.keeper || (k.slot >= 16) != (s.slot >= 16)) continue;
        const Pitch f = pitch();
        const float line = f.near_half(k.y) ? f.near_y : f.far_y;
        return std::fabs(s.x - f.goal_x) < 110.0f && std::fabs(s.y - line) < 105.0f;
    }
    return false;
}

int match_shot_decision(uint32_t entry) {
    if (g_level == 0 || !decisions_on()) return -1;
    const Spot s = spot_of(entry);
    float gy = 0;
    if (!rival_field(s) || !our_goal(gy)) return -1;
    return match_shot_verdict(g_level, s.x - pitch().goal_x, s.y - gy);
}

// NTR_MATCH_PASSES: 2 (default) the PassTarget order only, 1 also the PassScore bonus of
// match_pass_bonus (measured weaker), 3 and 4 other PassScore bonuses (marked receivers lose points;
// openness alone), 0 nothing (to measure each part).
int passes_mode() {
    static const int mode = [] {
        const char* v = std::getenv("NTR_MATCH_PASSES");
        return v && *v ? std::atoi(v) : 2;
    }();
    return mode;
}

int match_pass_receiver_bonus(uint32_t holder, uint32_t receiver) {
    const int mode = passes_mode();
    if (g_level == 0 || !decisions_on() || (mode != 1 && mode != 3 && mode != 4)) return 0;
    const Spot h = spot_of(holder), t = spot_of(receiver);
    float gy = 0;
    if (!rival_field(h) || !rival_field(t) || !our_goal(gy)) return 0;
    float open = 1e9f;
    for (uint32_t i = 0; i < NTR_MATCH_ROSTER_COUNT; i++) {
        const Spot s = spot_of(roster_entry(i));
        if (s.ok && s.slot < 16) open = std::min(open, dist(s.x, s.y, t.x, t.y));
    }
    const float gx = pitch().goal_x;
    const float forward = dist(h.x, h.y, gx, gy) - dist(t.x, t.y, gx, gy);
    if (mode == 3) return open < 20.0f ? -3 : open < 35.0f ? -2 : 0;  // experiment: avoid marked receivers
    if (mode == 4) return open >= 90.0f ? 2 : open >= 55.0f ? 1 : 0;  // experiment: openness alone
    return match_pass_bonus(g_level, forward, open);
}

bool match_pass_order(uint32_t holder, const uint32_t members[11], uint8_t order[11]) {
    if (g_level == 0 || !decisions_on() || passes_mode() == 0) return false;
    const Spot h = spot_of(holder);
    float gy = 0;
    if (!rival_field(h) || !our_goal(gy)) return false;
    // Our players (keeper included), to know how open each rival is.
    Spot ours[NTR_MATCH_ROSTER_COUNT];
    int n = 0;
    for (uint32_t i = 0; i < NTR_MATCH_ROSTER_COUNT; i++) {
        const Spot s = spot_of(roster_entry(i));
        if (s.ok && s.slot < 16) ours[n++] = s;
    }
    const float gx = pitch().goal_x;
    const float holder_d = dist(h.x, h.y, gx, gy);
    float score[11];
    for (int i = 0; i < 11; i++) {
        order[i] = uint8_t(i);
        const Spot t = spot_of(members[i]);
        if (!rival_field(t) || members[i] == holder) {
            score[i] = -1e9f;  // the keeper, the holder, an empty place: where the game put them
            continue;
        }
        float open = 1e9f;
        for (int k = 0; k < n; k++) open = std::min(open, dist(ours[k].x, ours[k].y, t.x, t.y));
        score[i] = match_pass_score(holder_d - dist(t.x, t.y, gx, gy), open);
    }
    std::stable_sort(order, order + 11, [&](uint8_t a, uint8_t b) { return score[a] > score[b]; });
    return true;
}

// --- The rivals' stats -----------------------------------------------------------------------
// A player's match stats: the 7 the match uses (+0x08, or NTR_MATCH_STATS_USED), then his 7 base ones. The game
// copies the base ones over (MatchStats_Reset) and adds the bonuses later. IE1 does it only while a match is set
// up, IE2 also during it.

namespace {

struct TeamStats {
    int ours[7] = {}, theirs[7] = {};  // the means of the base stats, of the eleven who start
    int shot[2] = {}, save[2] = {};    // ours, theirs: the best shot of the field players, the keeper's save
};

TeamStats team_stats() {
    TeamStats t;
#ifndef NTR_MATCH_ROSTER_OURS  // IE1 Japan: by rank, and never measured
    for (int side = 0; side < 2; side++) {
        int* const sum = side ? t.theirs : t.ours;
        int n = 0;
        for (uint32_t i = 0; i < 11; i++) {
            const uint32_t e = roster_entry(uint32_t(side) * 16 + i);
            if (!e) continue;
            const uint32_t base = e + NTR_MATCH_ROSTER_STATS + NTR_MATCH_STATS_USED + 7;
            for (uint32_t k = 0; k < 7; k++) sum[k] += rd8(base + k);
            n++;
            // What the game's formulas make of them in a shot (kick, guts) and in a save (guard, body), MATCH-AI.md.
            if (keeper_of(e, slot_of(e))) t.save[side] = (8 * rd8(base + 3) + 2 * rd8(base + 1)) / 10;
            else t.shot[side] = std::max(t.shot[side], (8 * rd8(base) + 2 * rd8(base + 6)) / 10);
        }
        for (int k = 0; n && k < 7; k++) sum[k] /= n;
    }
#endif
    return t;
}

// How the stats a rival plays with were made: his base ones, by a level (1 to 3), or by its percentage alone (5 to
// 7) while the match is being set up: his team is not all there yet.
int rival_stat(int made, const TeamStats& t, uint32_t base, uint32_t k, bool keeper) {
    if (made == 0) return rd8(base + k);
    const MatchTuning& m = match_tuning(made > 4 ? made - 4 : made);
    const int v = match_rival_stat(rd8(base + k), m.stat_percent, made > 4 ? 0 : m.share, t.ours[k], t.theirs[k]);
    // The means say nothing of a keeper or a striker far above his team: the shots are measured against them.
    if (made > 4 || m.goal == 0) return v;
    if (k == 0 && !keeper) return std::max<int>(v, match_rival_stat(rd8(base), 100, m.goal, t.save[0], t.shot[1]));
    if (k == 3 && keeper) return std::max<int>(v, match_rival_stat(rd8(base + 3), 100, m.goal, t.shot[0], t.save[1]));
    return v;
}

#ifndef NTR_MATCH_ROSTER_OURS
#define NTR_MATCH_STATS_MARK 0x16u  // a byte the game leaves at 0: how they were made (rival_stat)
#endif

// A level chosen during a match (or a savestate of another level): the stats follow, the bonuses stay.
void follow_level() {
#ifdef NTR_MATCH_STATS_MARK
    bool read = false;
    TeamStats t;
    for (uint32_t i = 16; i < 32; i++) {
        const uint32_t e = roster_entry(i);
        if (!e) continue;
        const uint32_t stats = e + NTR_MATCH_ROSTER_STATS, used = stats + NTR_MATCH_STATS_USED;
        const int made = rd8(stats + NTR_MATCH_STATS_MARK);
        if (made == g_level || made > 7) continue;
        if (!read) t = team_stats(), read = true;
        const bool keeper = keeper_of(e, slot_of(e));
        for (uint32_t k = 0; k < 7; k++) {
            const int bonus = int(rd8(used + k)) - rival_stat(made, t, used + 7, k, keeper);
            wr8(used + k, uint8_t(std::clamp(rival_stat(g_level, t, used + 7, k, keeper) + bonus, 0, 255)));
        }
        wr8(stats + NTR_MATCH_STATS_MARK, uint8_t(g_level));
    }
    if (read) NTR_LOG("[match] the rivals' stats follow the level (%s)\n", match_difficulty_name(g_level));
#endif
}

}  // namespace

// After MatchStats_Reset (match_ai_hooks.cpp): `stats` is a player's match stats.
void match_stats_after_reset(uint32_t stats) {
    const uint32_t first = NTR_MATCH_ROSTER + NTR_MATCH_ROSTER_STATS;
    const uint32_t end = first + kRosterEntries * NTR_MATCH_ROSTER_SIZE;
    if (stats < first || stats >= end || (stats - first) % NTR_MATCH_ROSTER_SIZE) return;
#ifdef NTR_MATCH_STATS_MARK
    if (rd8(stats + NTR_MATCH_STATS_MARK) != 0) wr8(stats + NTR_MATCH_STATS_MARK, 0);  // his base stats now
#endif
    if (g_level == 0) return;
    const uint32_t entry = stats - NTR_MATCH_ROSTER_STATS;
    const int slot = slot_of(entry);
    if (slot < 16 || slot >= 32) return;  // ours, or the bench
    const uint32_t used = stats + NTR_MATCH_STATS_USED;
    const TeamStats t = team_stats();
#ifdef NTR_MATCH_STATS_MARK
    const int made = play_screen() ? g_level : g_level + 4;  // the first frame of play completes them (follow_level)
    wr8(stats + NTR_MATCH_STATS_MARK, uint8_t(made));
#else
    const int made = g_level;
#endif
    for (uint32_t k = 0; k < 7; k++) wr8(used + k, uint8_t(rival_stat(made, t, used + 7, k, keeper_of(entry, slot))));
}

#else

void match_ai_frame() {}
void match_stats_after_reset(uint32_t) {}
int match_shot_decision(uint32_t) { return -1; }
bool match_in_own_area(uint32_t) { return false; }
int match_pass_receiver_bonus(uint32_t, uint32_t) { return 0; }
bool match_pass_order(uint32_t, const uint32_t[11], uint8_t[11]) { return false; }

#endif

bool match_ai_duels_supported() {
#ifdef NTR_MATCH_FN_DUEL_COMMAND
    return true;
#else
    return false;
#endif
}

bool match_ai_supported() {
#ifdef NTR_MATCH_ROSTER
    return true;
#else
    return false;
#endif
}

}  // namespace ntr
