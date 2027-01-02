// The "legend" level (docs/modding/MATCH-AI.md, "The brain"): a team that thinks about the whole match.
//
// The players keep the game's own speed, stats, duels and dice. What changes is where those without the ball run
// (match_brain_frame, every frame of open play) and what the one who has it does (match_brain_decide, asked where
// the game asks its own AI): shoot, pass to somebody, or go on.
//
// What the engine's play rests on, as measured (MATCH-AI.md):
//  - A player with the ball runs at 0.57 pixel a frame, the others at 0.72: he is always caught, and a duel starts
//    15 pixels away from him. The defender wins most of them.
//  - A pass flies at 2 pixels a frame and is caught 10 to 15 pixels away by the first player it meets.
// So a team keeps the ball by passing before the duel, and takes it by reaching the holder with its best tackler,
// by standing in the lanes, and by running to where a pass is going instead of after it.
//
// Everything is read again from the game's memory each time, for both teams alike: what is on the screen, never the
// keys, never the command being chosen.
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>

#include <ntr/guest.h>

#include "game.h"
#include "match_brain.h"
#include "match_roster.h"
#include "runtime.h"

namespace ntr {

#if defined(NTR_MATCH_ROSTER) && defined(NTR_MATCH_FN_HOLDER)

namespace {

constexpr float kRun = 0.70f;      // pixels a frame, without the ball
constexpr float kDribble = 0.57f;  // with it
constexpr float kBall = 1.98f;     // a pass
constexpr float kReach = 11.0f;    // a player takes a ball that passes this near
constexpr float kHalf = 54000.0f;  // a half on the match's clock
constexpr float kDuel = 15.0f;     // a duel starts there

// NTR_MATCH_BRAIN="name=value,...": one number changed, to measure a variant without rebuilding.
float knob(const char* name, float value) {
    static const char* const text = std::getenv("NTR_MATCH_BRAIN");
    if (!text) return value;
    const size_t n = std::strlen(name);
    for (const char* p = text; p && *p; p = std::strchr(p, ','), p = p ? p + 1 : p) {
        if (std::strncmp(p, name, n) == 0 && p[n] == '=') return float(std::atof(p + n + 1));
    }
    return value;
}
#define KNOB(name, value) ([] { static const float v = knob(#name, value); return v; }())

// What a team learned of the other one during this match (index 1: the rivals of us). Kept in the savestates.
struct Learned {
    int32_t clock = 0;           // of the last frame seen, to notice the second half and another match
    int32_t half = 1;
    int32_t holder = -1;         // the ball's last holder
    int32_t choices[2] = {};     // the commands of the duel on now, once both are chosen
    int32_t duels[32] = {};      // by slot: field duels, shots and saves so far
    struct Team {
        float answers[4][3] = {};   // by role: his plain command, his strong one, a technique
        float received[32] = {};    // the passes each of his players got
        float shots[32] = {};       // the shots each took
    } seen[2];                      // of our team, of the rivals
};
Learned g_learned;

struct Man {
    int slot = 0;
    uint32_t entry = 0, order = 0;
    float x = 0, y = 0;
    float vx = 0, vy = 0;  // where his order sends him, pixels a frame
    bool mine = false, keeper = false, free = false;
    int stat[7] = {};      // kick, body, control, guard, speed, stamina, guts
};

struct Field {
    Man men[32];
    int n = 0;
    const Man* holder = nullptr;
    const Man* my_keeper = nullptr;
    const Man* his_keeper = nullptr;
    float ball_x = 0, ball_y = 0;
    bool flying = false;      // a kick with a known end
    float end_x = 0, end_y = 0;
    MatchPitch pitch{};
    float my_goal = 0, his_goal = 0;  // the goal lines, y
    float ahead = 1;                  // the sign of y towards the goal my team attacks
};

float dist(float ax, float ay, float bx, float by) { return std::hypot(ax - bx, ay - by); }
float word(uint32_t address) { return float(int32_t(rd32(address))) / 4096.0f; }

bool read_field(bool rivals, Field& f) {
    f.pitch = match_pitch();
    for (uint32_t i = 0; i < NTR_MATCH_ROSTER_COUNT; i++) {
        const uint32_t e = roster_entry(i);
        if (!e) continue;
        const uint32_t pos = rd32(e + NTR_MATCH_ROSTER_POS), order = rd32(e + NTR_MATCH_ROSTER_ORDER);
        const int slot = int16_t(rd16(e + NTR_MATCH_ROSTER_SLOT));
        if (!match_in_ram(pos) || !match_in_ram(order) || slot < 0 || slot >= 32) continue;
        Man m;
        m.slot = slot;
        m.entry = e;
        m.order = order;
        m.x = word(pos);
        m.y = word(pos + 4);
        if (m.x == 0 && m.y == 0) continue;
        m.mine = (slot >= 16) == rivals;
        m.keeper = (rd16(e + NTR_MATCH_ROSTER_FLAGS) & NTR_MATCH_KEEPER_FLAG) != 0;
        m.free = match_order_is_free(order);
        for (uint32_t k = 0; k < 7; k++) m.stat[k] = rd8(e + NTR_MATCH_ROSTER_STATS + 8 + k);
        const float ox = word(order), oy = word(order + 4), d = dist(ox, oy, m.x, m.y);
        if (d > 4 && d < 2000) m.vx = (ox - m.x) / d, m.vy = (oy - m.y) / d;
        f.men[f.n++] = m;
    }
    const int holder = int32_t(rd32(NTR_MATCH_BALL + NTR_MATCH_BALL_HOLDER));
    for (int i = 0; i < f.n; i++) {
        const Man& m = f.men[i];
        if (m.slot == holder) f.holder = &m;
        if (m.keeper) (m.mine ? f.my_keeper : f.his_keeper) = &m;
    }
    if (!f.my_keeper || !f.his_keeper) return false;
    const bool near = f.pitch.near_half(f.my_keeper->y);
    f.my_goal = near ? f.pitch.near_y : f.pitch.far_y;
    f.his_goal = near ? f.pitch.far_y : f.pitch.near_y;
    f.ahead = near ? 1.0f : -1.0f;
    f.ball_x = word(NTR_MATCH_BALL);
    f.ball_y = word(NTR_MATCH_BALL + 4);
    f.flying = !f.holder && rd32(NTR_MATCH_BALL + 0x18) != 0x80000000u;
    f.end_x = word(NTR_MATCH_BALL + 0x18);
    f.end_y = word(NTR_MATCH_BALL + 0x1C);
    return true;
}

// How many frames early a player reaches the path of a ball kicked from (ax, ay) to (bx, by) after `wait` frames, at
// the best point of it (`px`, `py`); negative: too late everywhere.
float lead(const Man& m, float ax, float ay, float bx, float by, float wait, float* px = nullptr, float* py = nullptr) {
    const float d = dist(ax, ay, bx, by);
    const int steps = std::max(2, int(d / 8));
    float best = -1e9f;
    for (int i = 1; i <= steps; i++) {
        const float t = float(i) / float(steps), x = ax + (bx - ax) * t, y = ay + (by - ay) * t;
        const float v = wait + d * t / kBall - std::max(0.0f, dist(m.x, m.y, x, y) - kReach) / kRun;
        if (v > best) {
            best = v;
            if (px) *px = x, *py = y;
        }
    }
    return best;
}

// The worth of having the ball at (x, y): near the goal and in front of it.
float ground(const Field& f, float x, float y) {
    const float length = std::fabs(f.his_goal - f.my_goal);
    const float to_goal = dist(x, y, f.pitch.goal_x, f.his_goal);
    return 1.0f - std::fabs(f.his_goal - y) / length + KNOB(box, 1.0f) * std::max(0.0f, 1.0f - to_goal / 230.0f);
}

// The frames before an opponent of `m`'s team starts a duel with him if he stays at (x, y), counted from `after`.
float pressure(const Field& f, const Man& m, float x, float y, float after = 0) {
    float t = 1e9f;
    for (int i = 0; i < f.n; i++) {
        const Man& o = f.men[i];
        if (o.mine == m.mine || o.keeper) continue;
        t = std::min(t, std::max(0.0f, dist(o.x, o.y, x, y) - kDuel) / kRun - after);
    }
    return t;
}

// The worth of `time` frames before a duel: enough of them to pass again.
float ease(float time) { return KNOB(time, 0.18f) * std::clamp(time / KNOB(calm, 50), -0.4f, 1.0f); }

// What a player's stats give in each duel (the weights of the game's own formulas, MATCH-AI.md).
float tackle(const Man& m) { return 0.75f * float(m.stat[3]) + 0.25f * float(m.stat[1]); }
float keep_ball(const Man& m) { return 0.75f * float(m.stat[1]) + 0.25f * float(m.stat[2]); }
float shot(const Man& m) { return 0.8f * float(m.stat[0]) + 0.2f * float(m.stat[6]); }

// How much better than his team mates' mean he is at something, about -1 to 1.
template <class Skill>
float better(const Field& f, const Man& m, Skill skill) {
    float sum = 0;
    int n = 0;
    for (int i = 0; i < f.n; i++) {
        if (f.men[i].mine == m.mine && !f.men[i].keeper) sum += skill(f.men[i]), n++;
    }
    const float mean = std::max(1.0f, sum / float(std::max(1, n)));
    return std::clamp((skill(m) - mean) / (0.35f * mean), -1.0f, 1.0f);
}

struct Pass {
    const Man* to = nullptr;
    float x = 0, y = 0;    // where the ball goes
    float margin = 0;      // frames: how late the nearest opponent is on its path
    float time = 0;        // the frames the receiver has before a duel
    float value = -1e9f;
    bool playable() const { return value > -1e8f; }
};

Pass weigh_pass(const Field& f, const Man& from, const Man& to) {
    Pass p;
    p.to = &to;
    // Where he will be: he goes on running while the ball comes, a little.
    float fly = dist(from.x, from.y, to.x, to.y) / kBall;
    p.x = std::clamp(to.x + to.vx * kRun * fly * 0.5f, f.pitch.left + 6, f.pitch.right - 6);
    p.y = std::clamp(to.y + to.vy * kRun * fly * 0.5f, f.pitch.near_y + 20, f.pitch.far_y - 20);
    const float d = dist(from.x, from.y, p.x, p.y);
    if (d < 34 || d > KNOB(reach, 190)) return p;
    fly = d / kBall;
    float early = -1e9f;
    for (int i = 0; i < f.n; i++) {
        if (f.men[i].mine != from.mine) early = std::max(early, lead(f.men[i], from.x, from.y, p.x, p.y, 0));
    }
    p.margin = -early;
    p.time = pressure(f, to, p.x, p.y, fly);
    if (p.margin < KNOB(margin, 4)) return p;
    // The best shooters near the goal; elsewhere those who do not lose the ball.
    const float to_goal = dist(p.x, p.y, f.pitch.goal_x, f.his_goal);
    p.value = ground(f, p.x, p.y) + ease(p.time) + (to_goal < 230 ? KNOB(shooter, 0.15f) * better(f, to, shot) : 0) +
              KNOB(keeper, 0.05f) * better(f, to, keep_ball) +
              0.05f * std::min(1.0f, p.margin / 25.0f);
    return p;
}

// The chance of a goal if the receiver shoots where he gets it (0: out of his range, or tackled before).
float finish(const Field& f, const Pass& p, const BrainShot* shots) {
    if (p.time < KNOB(ready, 6)) return 0;
    return shots[p.to->slot].at(dist(p.x, p.y, f.pitch.goal_x, f.his_goal));
}

// What the best pass after this one adds to it, the others where they are now.
float next_pass(const Field& f, const Man& from, const Pass& p, const BrainShot* shots) {
    Man there = *p.to;
    there.x = p.x;
    there.y = p.y;
    float best = 0;
    if (p.time < 0) return 0;
    for (int i = 0; i < f.n; i++) {
        const Man& m = f.men[i];
        if (!m.mine || m.keeper || &m == p.to || &m == &from) continue;
        const Pass then = weigh_pass(f, there, m);
        if (then.playable()) best = std::max(best, then.value + KNOB(finish, 0.6f) * finish(f, then, shots) - p.value);
    }
    return best;
}

void send(const Man& m, const Field& f, float x, float y) {
    x = std::clamp(x, f.pitch.left, f.pitch.right);
    y = std::clamp(y, f.pitch.near_y + 18, f.pitch.far_y - 18);
    wr32(m.order, uint32_t(int32_t(x * 4096.0f)));
    wr32(m.order + 4, uint32_t(int32_t(y * 4096.0f)));
}

// The part of the match left (1: the kick-off, 0: the last whistle).
float time_left() {
    const float half = std::clamp(float(rd32(NTR_MATCH_CLOCK)) / kHalf, 0.0f, 1.0f);
    return g_learned.half == 1 ? 1.0f - 0.5f * half : 0.5f - 0.5f * half;
}

int goals_ahead(bool rivals) {
    const int d = int(rd8(NTR_MATCH_GOALS_REAL)) - int(rd8(NTR_MATCH_GOALS_REAL + 1));
    return rivals ? -d : d;
}

// How much the team has to attack: 1 all of it (behind, little time left), -1 it keeps what it has.
float urge(bool rivals) {
    const float late = 1.0f - time_left();
    const int d = goals_ahead(rivals);
    if (d < 0) return std::min(1.0f, float(-d) * (0.25f + 0.9f * late * late));
    if (d > 0) return -std::min(1.0f, float(d) * late * late);
    return late > 0.85f ? 0.4f : 0.0f;
}

float share(const float (&counts)[32], int slot, float prior) {
    float sum = prior;
    for (const float c : counts) sum += c;
    return slot >= 0 && slot < 32 ? counts[slot] / sum : 0;
}

struct Plan {
    bool used[32] = {};
};

// The free man of mine for a task: the least `cost(man)`.
template <class Cost>
const Man* pick(const Field& f, Plan& plan, Cost cost, float limit) {
    const Man* best = nullptr;
    for (int i = 0; i < f.n; i++) {
        const Man& m = f.men[i];
        if (!m.mine || m.keeper || !m.free || plan.used[i]) continue;
        const float c = cost(m);
        if (c < limit) limit = c, best = &m;
    }
    if (best) plan.used[best - f.men] = true;
    return best;
}

// Somebody else's ball: reach the holder, shut the lanes, stay between the free men and the goal.
void defend(const Field& f, bool rivals) {
    const Man& h = *f.holder;
    const Learned::Team& seen = g_learned.seen[rivals ? 0 : 1];
    const float push = urge(rivals);
    Plan plan;
    float mean = 0;
    int count = 0;
    for (int i = 0; i < f.n; i++) {
        if (f.men[i].mine && !f.men[i].keeper) mean += tackle(f.men[i]), count++;
    }
    mean /= float(std::max(1, count));
    // Where he will be when a man running from (x, y) meets him.
    auto meet = [&](const Man& m, float& x, float& y) {
        float t = 0;
        for (int k = 0; k < 4; k++) {
            x = h.x + h.vx * kDribble * t;
            y = h.y + h.vy * kDribble * t;
            t = std::min(60.0f, std::max(0.0f, dist(m.x, m.y, x, y) - kDuel) / kRun);
        }
        return t;
    };
    const int pressers = int(KNOB(press, 2)) + (push > 0.5f ? 1 : 0);
    for (int k = 0; k < pressers; k++) {
        const Man* m = pick(f, plan, [&](const Man& p) {
            float x, y;
            return meet(p, x, y) - KNOB(tackler, 0.6f) * (tackle(p) - mean);
        }, 320.0f);
        if (!m) break;
        float x, y;
        meet(*m, x, y);
        // The first one between him and my goal, so that he cannot run nor shoot straight; the second behind him.
        const float gx = f.pitch.goal_x - x, gy = f.my_goal - y, g = std::max(1.0f, std::hypot(gx, gy));
        const float side = k == 0 ? KNOB(goalside, 8) : -4.0f;
        send(*m, f, x + gx / g * side, y + gy / g * side);
    }
    // Near my goal, one more on the way of the shot.
    const float gx = f.pitch.goal_x - h.x, gy = f.my_goal - h.y, g = std::hypot(gx, gy);
    if (g < KNOB(cover, 250)) {
        const float d = std::max(26.0f, g * 0.35f), x = h.x + gx / g * d, y = h.y + gy / g * d;
        const Man* m = pick(f, plan, [&](const Man& p) { return dist(p.x, p.y, x, y); }, 150.0f);
        if (m) send(*m, f, x, y);
    }
    // The others: the men he may pass to, the most dangerous first.
    struct Threat {
        const Man* man;
        float value;
    } threats[16];
    int n = 0;
    for (int i = 0; i < f.n; i++) {
        const Man& o = f.men[i];
        if (o.mine || o.keeper || &o == &h) continue;
        const float d = dist(h.x, h.y, o.x, o.y);
        const float near_goal = 1.0f - std::fabs(o.y - f.my_goal) / std::fabs(f.his_goal - f.my_goal);
        threats[n++] = {&o, near_goal + (d < 170 ? 0.35f : d < 230 ? 0.15f : 0.0f) +
                               KNOB(star, 0.12f) * better(f, o, shot) + KNOB(habit, 0.8f) * share(seen.received, o.slot, 4) +
                               KNOB(habit, 0.8f) * share(seen.shots, o.slot, 2)};
    }
    std::sort(threats, threats + n, [](const Threat& a, const Threat& b) { return a.value > b.value; });
    const int markers = std::min(n, int(KNOB(mark, 7)));
    for (int k = 0; k < markers; k++) {
        const Man& o = *threats[k].man;
        // In front of him on the ball's way, a little on the goal's side.
        const float dx = h.x - o.x, dy = h.y - o.y, d = std::max(1.0f, std::hypot(dx, dy));
        const float gx = f.pitch.goal_x - o.x, gy = f.my_goal - o.y, g = std::max(1.0f, std::hypot(gx, gy));
        const float front = KNOB(front, 16), side = KNOB(goal, 8);
        const float x = o.x + dx / d * front + gx / g * side, y = o.y + dy / d * front + gy / g * side;
        const Man* m = pick(f, plan, [&](const Man& p) { return dist(p.x, p.y, x, y); }, KNOB(markreach, 170));
        if (m) send(*m, f, x, y);
    }
}

// Nobody has it: run to where the ball can be caught, not after it.
void chase(const Field& f, bool ours) {
    Plan plan;
    const int chasers = ours ? int(KNOB(chaseours, 1)) : int(KNOB(chase, 3));
    for (int k = 0; k < chasers; k++) {
        float bx = f.ball_x, by = f.ball_y;
        const Man* m = pick(f, plan, [&](const Man& p) {
            return f.flying ? -lead(p, f.ball_x, f.ball_y, f.end_x, f.end_y, 0) : dist(p.x, p.y, f.ball_x, f.ball_y);
        }, f.flying ? 60.0f : 300.0f);
        if (!m) break;
        if (f.flying) lead(*m, f.ball_x, f.ball_y, f.end_x, f.end_y, 0, &bx, &by);
        send(*m, f, bx, by);
    }
}

// My team has it (or will have it at (x, y)): give the holder open men.
void support(const Field& f, float hx, float hy, const Man* holder, bool rivals) {
    const float push = urge(rivals);
    Plan plan;
    if (holder) plan.used[holder - f.men] = true;
    // Two men stay behind the ball.
    for (int k = 0; k < int(KNOB(stay, 2)) + (push > 0.5f ? -1 : push < -0.5f ? 1 : 0); k++) {
        const Man* m = pick(f, plan, [&](const Man& p) { return std::fabs(p.y - f.my_goal); }, 1e9f);
        if (!m) break;
        (void)m;  // the game's own place
    }
    float taken[8][2];
    int spots = 0;
    for (int k = 0; k < int(KNOB(runners, 4)) + (push > 0.5f ? 1 : 0); k++) {
        float best = -1e9f, bx = 0, by = 0;
        const Man* who = nullptr;
        for (int a = -3; a <= 3; a++) {
            for (int b = -1; b <= 3; b++) {
                const float x = hx + 45.0f * float(a), y = hy + f.ahead * 45.0f * float(b);
                if (x < f.pitch.left + 10 || x > f.pitch.right - 10 || y < f.pitch.near_y + 24 || y > f.pitch.far_y - 24) continue;
                const float d = dist(hx, hy, x, y);
                if (d < 50 || d > 165) continue;
                bool near = false;
                for (int s = 0; s < spots; s++) near = near || dist(taken[s][0], taken[s][1], x, y) < 70;
                if (near) continue;
                float open = 1e9f, early = -1e9f;
                for (int i = 0; i < f.n; i++) {
                    const Man& o = f.men[i];
                    if (o.mine) continue;
                    open = std::min(open, dist(o.x, o.y, x, y));
                    early = std::max(early, lead(o, hx, hy, x, y, 0));
                }
                const float place = ground(f, x, y) + 0.5f * std::min(open, 90.0f) / 90.0f - (early > -4 ? 0.4f : 0.0f);
                for (int i = 0; i < f.n; i++) {
                    const Man& m = f.men[i];
                    if (!m.mine || m.keeper || !m.free || plan.used[i]) continue;
                    const float v = place - dist(m.x, m.y, x, y) / KNOB(far, 200);
                    if (v > best) best = v, bx = x, by = y, who = &m;
                }
            }
        }
        if (!who) break;
        plan.used[who - f.men] = true;
        taken[spots][0] = bx;
        taken[spots++][1] = by;
        send(*who, f, bx, by);
    }
}

const Man* man_of(const Field& f, uint32_t entry) {
    for (int i = 0; i < f.n; i++) {
        if (f.men[i].entry == entry) return &f.men[i];
    }
    return nullptr;
}

bool rival(uint32_t entry) { return int16_t(rd16(entry + NTR_MATCH_ROSTER_SLOT)) >= 16; }

}  // namespace

float match_brain_distance(uint32_t entry) {
    Field f;
    const Man* m = read_field(rival(entry), f) ? man_of(f, entry) : nullptr;
    return m ? dist(m->x, m->y, f.pitch.goal_x, f.his_goal) : 1e9f;
}

bool match_brain_in_range(uint32_t entry, float range) { return match_brain_distance(entry) <= range; }

bool match_brain_dribble(uint32_t entry, float& x, float& y) {
    Field f;
    const Man* h = KNOB(dribble, 1) != 0 && read_field(rival(entry), f) ? man_of(f, entry) : nullptr;
    if (!h || h->keeper) return false;
    float best = -1e9f;
    for (int i = 0; i < 16; i++) {
        const float a = float(i) * 6.2831853f / 16, step = KNOB(step, 30);
        const float px = h->x + step * std::cos(a), py = h->y + step * std::sin(a);
        if (px < f.pitch.left + 4 || px > f.pitch.right - 4 || py < f.pitch.near_y + 22 || py > f.pitch.far_y - 22) continue;
        const float v = KNOB(drive, 3.0f) * ground(f, px, py) + ease(pressure(f, *h, px, py, step / kDribble * 0.5f));
        if (v > best) best = v, x = px, y = py;
    }
    return best > -1e8f;
}

void match_brain_frame(bool rivals) {
    Field f;
    if (!read_field(rivals, f)) return;
    if (f.holder) {
        if (f.holder->mine) support(f, f.holder->x, f.holder->y, f.holder, rivals);
        else defend(f, rivals);
        return;
    }
    // The ball's last holder tells whose pass it is.
    const int last = int32_t(rd32(NTR_MATCH_BALL + NTR_MATCH_BALL_HOLDER + 4));
    const bool ours = f.flying && last >= 0 && last < 32 && (last >= 16) == rivals;
    chase(f, ours);
}

void match_brain_watch(bool open_play) {
    Learned& m = g_learned;
    const int32_t clock = int32_t(rd32(NTR_MATCH_CLOCK));
    // The clock went back: the second half when the first was at its end, else another match.
    if (const int32_t was = m.clock; clock < was - 30) {
        if (m.half == 1 && m.clock > 0.95f * kHalf) m.half = 2;
        else m = Learned{};
        if (std::getenv("NTR_MATCH_LOG")) std::fprintf(stderr, "[brain] clock back from %d: half %d\n", int(was), int(m.half));
    }
    m.clock = clock;
    const int ours = rd16(NTR_MATCH_CHOICES), theirs = rd16(NTR_MATCH_CHOICES + 2);
    if (!open_play) {
        // Both commands chosen: the duel is played, they are on the screen. Counted when the play goes on.
        if (ours && theirs && ours < 0x200 && theirs < 0x200) m.choices[0] = ours, m.choices[1] = theirs;
        return;
    }
    if (m.choices[0]) {
        const auto role_of = [](int id) {
            return id >= 1 && id <= 3 ? 0 : id >= 0x0A && id <= 0x0C ? 1 : id >= 0x14 && id <= 0x17 ? 2 : id == 0x1E || id == 0x1F ? 3 : -1;
        };
        const auto strong = [](int id) { return id == 2 || id == 0x0B || id == 0x15 || id == 0x17 || id == 0x1F; };
        int role[2] = {role_of(m.choices[0]), role_of(m.choices[1])};
        for (int s = 0; s < 2; s++) {
            if (role[s] < 0) role[s] = role[s ^ 1] >= 0 ? role[s ^ 1] ^ 1 : -1;
        }
        for (int s = 0; s < 2; s++) {
            if (role[s] < 0) continue;  // two techniques: which is which is not known here
            float(&a)[3] = m.seen[s].answers[role[s]];
            for (float& v : a) v *= 0.85f;
            a[role_of(m.choices[s]) < 0 ? 2 : strong(m.choices[s]) ? 1 : 0] += 1;
        }
        m.choices[0] = m.choices[1] = 0;
    }
    const int holder = int32_t(rd32(NTR_MATCH_BALL + NTR_MATCH_BALL_HOLDER));
    if (holder < 0 || holder >= 32 || holder == m.holder) return;
    if (m.holder >= 0 && (holder >= 16) == (m.holder >= 16)) {
        float(&got)[32] = m.seen[holder >= 16].received;
        for (float& v : got) v *= 0.95f;
        got[holder] += 1;
    }
    m.holder = holder;
}

// What the other team's player answers in a duel: `weights` of his plain command, his strong one and a technique,
// as he did so far in this match.
void match_brain_answers(bool theirs, int role, float weights[3]) {
    const float(&a)[3] = g_learned.seen[theirs ? 1 : 0].answers[role];
    const float sum = a[0] + a[1] + a[2] + 3.0f;
    const bool technique = weights[2] > 0;
    // A keeper takes his technique nearly each time he has one.
    if (technique && role == 3) weights[2] = KNOB(technique, 0.85f), weights[0] = weights[1] = (1 - weights[2]) / 2;
    float total = 0;
    for (int i = 0; i < 3; i++) {
        weights[i] = i == 2 && !technique ? 0 : (a[i] + 3.0f * weights[i]) / sum;
        total += weights[i];
    }
    for (int i = 0; i < 3; i++) weights[i] /= total;
}

// The price of TP now (about 0 to 2): what a player will still need, against what he has.
float match_brain_price(uint32_t entry, float cost, bool counts) {
    const int slot = int16_t(rd16(entry + NTR_MATCH_ROSTER_SLOT));
    if (slot < 0 || slot >= 32) return 1;
    int32_t& duels = g_learned.duels[slot];
    if (counts) duels++;
    const float left = time_left(), played = 1.0f - left;
    const float more = (float(duels) + 1.0f) / (played + 0.25f) * left;  // duels to come at this rate
    return std::clamp(more * std::min(1.0f, cost), 0.0f, 2.0f);
}

void match_brain_shot(int slot) {
    if (slot < 0 || slot >= 32) return;
    float(&shots)[32] = g_learned.seen[slot >= 16].shots;
    for (float& v : shots) v *= 0.95f;
    shots[slot] += 1;
}

void match_brain_state(StateIo& io) { io.value(g_learned); }

// The chance of a goal, and what the shot leaves behind: TP the keeper will miss for those still to come.
float BrainShot::at(float distance) const {
    if (range <= 0 || distance > range) return 0;
    const float step = std::max(0.0f, distance / range * float(kSteps) - 1.0f);
    const int i = std::min(int(step), kSteps - 2);
    return chance[i] + (chance[i + 1] - chance[i]) * std::min(1.0f, step - float(i)) + KNOB(drain, 0.5f) * drain * time_left();
}

BrainMove match_brain_decide(uint32_t entry, const BrainShot* shots) {
    BrainMove move;
    Field f;
    if (!read_field(rival(entry), f)) return move;
    const Man* h = man_of(f, entry);
    if (!h || h->keeper) return move;
    move.known = true;
    const float here = ground(f, h->x, h->y), press = pressure(f, *h, h->x, h->y);
    // A shot gives the ball away: worth it sooner when goals are needed, later when the lead is to be kept.
    const float push = urge(rival(entry));
    const BrainShot& mine = shots[h->slot];
    const float to_goal = dist(h->x, h->y, f.pitch.goal_x, f.his_goal), now = mine.at(to_goal);
    // The same shot from nearer, if nobody stops him on the way: a shot is much stronger near the goal.
    float later = 0;
    if (const float t = std::min(press, 60.0f) - KNOB(ready, 6); t > 0) {
        later = KNOB(later, 0.6f) * mine.at(std::max(30.0f, to_goal - kDribble * t));
    }
    Pass best;
    for (int i = 0; i < f.n; i++) {
        const Man& m = f.men[i];
        if (!m.mine || m.keeper || &m == h) continue;
        Pass p = weigh_pass(f, *h, m);
        if (!p.playable()) continue;
        // What he can do with it: shoot from there if he has the time, or give it on.
        const float shot_there = finish(f, p, shots);
        later = std::max(later, KNOB(later, 0.6f) * shot_there);
        p.value += KNOB(finish, 0.6f) * shot_there + KNOB(next, 0.5f) * next_pass(f, *h, p, shots);
        if (p.value > best.value) best = p;
    }
    if (now >= KNOB(shoot, 0.12f) * (push > 0 ? 1 - 0.6f * push : 1 - 2.0f * push) && now >= later) {
        move.kind = BrainMove::kShoot;
        return move;
    }
    const float stay = here + ease(press);
    // A duel is near: any safe pass; else one that gains ground.
    const bool hurry = press < KNOB(hurry, 28);
    if (best.to && best.value > -1e8f && best.value > stay + (hurry ? KNOB(gainhurry, -0.05f) : KNOB(gain, 0.0f))) {
        move.kind = BrainMove::kPass;
        move.receiver = best.to->slot;
        move.x = best.x;
        move.y = best.y;
        return move;
    }
    move.kind = BrainMove::kKeep;
    return move;
}

#else

void match_brain_frame(bool) {}
void match_brain_watch(bool) {}
void match_brain_answers(bool, int, float[3]) {}
float match_brain_price(uint32_t, float, bool) { return 1; }
void match_brain_shot(int) {}
void match_brain_state(StateIo&) {}
float BrainShot::at(float) const { return 0; }
BrainMove match_brain_decide(uint32_t, const BrainShot*) { return {}; }
bool match_brain_dribble(uint32_t, float&, float&) { return false; }
bool match_brain_in_range(uint32_t, float) { return false; }
float match_brain_distance(uint32_t) { return 0; }

#endif

}  // namespace ntr
