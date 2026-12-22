/* Sans tactile — matchs (no touch, matches): plays Inazuma Eleven's matches with the buttons.
 * Example native mod (docs/mods/NATIVE-MODS.md), MIT.
 *
 * On a DS a match is played with the stylus only: a path drawn from the ball holder makes him run,
 * a touch on a teammate passes to him, a touch on the goal shoots, a touch on the ball sends the
 * nearest player at it, and the duel and shot commands are buttons on the touch screen. This mod
 * turns the buttons into those touches, computed from the game's own memory every frame:
 *
 *  - D-pad (our ball):  the holder runs that way (a short path drawn from him, again while held);
 *  - A (our ball):      pass, to the teammate the D-pad points at (else the best one towards the
 *                       goal); on a set piece (kick-off, corner, free kick) the same picks the target;
 *  - B (our ball):      shot, a touch on the goal we attack;
 *  - A (their ball):    the field player of ours nearest to the ball is sent at it;
 *  - L / X / R:         the left, middle and right command of a duel or a shot choice.
 *
 * The match's play screen is seen by a pre hook on one of its methods (ov001, run on every update
 * of the match; r0 is the screen, whose word 0 is its class and +8 the match state: 4 in play).
 * The players (32 slots of 0x40 bytes, x and y in 1/4096 of a pixel, ours 0-15), the ball and the
 * camera (screen = world - camera) are the addresses the match bot reads (tools/bot/ie1_match.py).
 * A slot keeps the position of an earlier match until a player stands there, so only the slots
 * that have moved since this play screen appeared count. The stylus still works: while the
 * player touches the screen, the mod does nothing.
 */
#include <math.h>
#include <stdio.h>
#include <string.h>

#include "ie_mod_api.h"

static const IeModApi* g_api;
static IeMod* g_mod;

/* French cartridge (YEEF); the others keep the same memory lower (docs/online/IE1-HOOKS.md). */
#define PLAYERS 0x0225E860u
#define BALL 0x020C4E80u
#define CAMERA 0x020C4D98u
#define PLAY_CLASS 0x02129AF4u
#define STATE_PLAY 4u

#define SLOTS 32
#define OURS 16

static uint32_t shift(void) {
    const char* code = g_api->game_code;
    if (strcmp(code, "YEEP") == 0) return 0x560u;
    if (strcmp(code, "YEEI") == 0) return 0x200u;
    if (strcmp(code, "YEES") == 0) return 0x120u;
    return 0;
}

/* The play screen: the object, and the frame its method last ran. */
static uint32_t g_play;
static uint64_t g_play_seen;

/* Slots seen moving since the play screen appeared, and where each was. */
static uint32_t g_watched;
static int g_moved[SLOTS];
static double g_last_x[SLOTS], g_last_y[SLOTS];
static int g_known[SLOTS];

/* The touches the mod plays, one per frame: `follow` keeps the touch on a player (his slot). */
typedef struct Step {
    int touch;
    int x, y;
    int follow;
} Step;
#define MAX_STEPS 48
static Step g_plan[MAX_STEPS];
static int g_plan_len, g_plan_at;

static int pre_play(IeHookCall* call, void* user) {
    (void)user;
    g_play = g_api->reg_get(call->cpu, 0);
    g_play_seen = g_api->frame();
    return IE_HOOK_CONTINUE;
}

static int enabled(void) { return strcmp(g_api->setting(g_mod, "matches", "on"), "on") == 0; }

static void push(int touch, int x, int y, int follow) {
    if (g_plan_len >= MAX_STEPS) return;
    g_plan[g_plan_len].touch = touch;
    g_plan[g_plan_len].x = x;
    g_plan[g_plan_len].y = y;
    g_plan[g_plan_len].follow = follow;
    g_plan_len++;
}

static int clampi(int v, int lo, int hi) { return v < lo ? lo : v > hi ? hi : v; }

static void tap(int x, int y) {
    int i;
    x = clampi(x, 8, 247);
    y = clampi(y, 20, 170);
    for (i = 0; i < 3; i++) push(1, x, y, -1);
    for (i = 0; i < 6; i++) push(0, 0, 0, -1);
}

typedef struct Field {
    double x[SLOTS], y[SLOTS];
    int on[SLOTS];
    double bx, by;
    int cx, cy;
} Field;

static void read_field(Field* f) {
    const uint32_t s = shift();
    uint8_t raw[SLOTS * 0x40];
    int i, moved = 0;
    g_api->read_block(raw, PLAYERS - s, sizeof raw);
    for (i = 0; i < SLOTS; i++) {
        int32_t px, py;
        memcpy(&px, raw + i * 0x40, 4);
        memcpy(&py, raw + i * 0x40 + 4, 4);
        f->x[i] = px / 4096.0;
        f->y[i] = py / 4096.0;
        f->on[i] = (px || py) && g_moved[i];
        moved += g_moved[i];
    }
    /* before the kick-off nobody has moved yet: every slot with a position counts */
    if (moved < 4)
        for (i = 0; i < SLOTS; i++) f->on[i] = f->x[i] != 0 || f->y[i] != 0;
    f->bx = (int32_t)g_api->read32(BALL - s) / 4096.0;
    f->by = (int32_t)g_api->read32(BALL - s + 4) / 4096.0;
    f->cy = (int32_t)g_api->read32(CAMERA - s);  /* y first, then x */
    f->cx = (int32_t)g_api->read32(CAMERA - s + 4);
}

/* Learns which slots this match uses: the ones that move. */
static void watch_slots(const Field* f) {
    int i;
    if (g_watched != g_play) {
        g_watched = g_play;
        memset(g_moved, 0, sizeof g_moved);
        memset(g_known, 0, sizeof g_known);
    }
    for (i = 0; i < SLOTS; i++) {
        if (g_known[i] && (fabs(f->x[i] - g_last_x[i]) > 0.5 || fabs(f->y[i] - g_last_y[i]) > 0.5)) g_moved[i] = 1;
        g_last_x[i] = f->x[i];
        g_last_y[i] = f->y[i];
        g_known[i] = 1;
    }
}

static double dist(double ax, double ay, double bx, double by) { return hypot(ax - bx, ay - by); }

/* The player with the ball (any team), or -1. */
static int holder(const Field* f) {
    int i, best = -1;
    double d = 12;
    for (i = 0; i < SLOTS; i++)
        if (f->on[i] && dist(f->x[i], f->y[i], f->bx, f->by) < d) d = dist(f->x[i], f->y[i], f->bx, f->by), best = i;
    return best;
}

/* The goal we attack: in front of their keeper, the opponent farthest up or down from our keeper. */
static int goal(const Field* f, double* gx, double* gy) {
    int i, k = -1;
    double far = -1;
    if (!f->on[0]) return 0;
    for (i = OURS; i < SLOTS; i++)
        if (f->on[i] && fabs(f->y[i] - f->y[0]) > far) far = fabs(f->y[i] - f->y[0]), k = i;
    if (k < 0) return 0;
    *gx = f->x[k];
    *gy = f->y[k] + (f->y[k] < f->y[0] ? -14 : 14);
    return 1;
}

static void direction(uint16_t buttons, double* dx, double* dy) {
    *dx = (buttons & IE_BUTTON_RIGHT ? 1 : 0) - (buttons & IE_BUTTON_LEFT ? 1 : 0);
    *dy = (buttons & IE_BUTTON_DOWN ? 1 : 0) - (buttons & IE_BUTTON_UP ? 1 : 0);
    if (*dx && *dy) *dx *= 0.70710678, *dy *= 0.70710678;
}

static void say(const char* text) {
    char line[160];
    snprintf(line, sizeof line, "f%llu %s", (unsigned long long)g_api->frame(), text);
    g_api->log(g_mod, line);
}

static void pass(const Field* f, int h, double dx, double dy) {
    double gx = 0, gy = 0, best = -1e9;
    int i, to = -1;
    char text[96];
    const int has_goal = goal(f, &gx, &gy);
    for (i = 0; i < OURS; i++) {
        double vx, vy, d, score;
        if (i == h || !f->on[i]) continue;
        vx = f->x[i] - f->x[h];
        vy = f->y[i] - f->y[h];
        d = hypot(vx, vy);
        if (d < 16) continue;
        if (dx || dy) {
            const double c = (vx * dx + vy * dy) / d;
            if (c < 0.5) continue;
            score = c * 400 - d;
        } else if (has_goal) {
            score = (dist(f->x[h], f->y[h], gx, gy) - dist(f->x[i], f->y[i], gx, gy)) * 2 - d;
        } else {
            score = -d;
        }
        if (score > best) best = score, to = i;
    }
    if (to < 0) return;
    tap((int)(f->x[to] - f->cx), (int)(f->y[to] - 8 - f->cy));
    snprintf(text, sizeof text, "A: pass %d->%d", h, to);
    say(text);
}

static void shoot(const Field* f, int h) {
    double gx, gy;
    char text[64];
    if (!goal(f, &gx, &gy)) return;
    tap((int)(gx - f->cx), (int)(gy - f->cy));
    snprintf(text, sizeof text, "B: shot by %d", h);
    say(text);
}

static void run(const Field* f, int h, double dx, double dy) {
    const int x0 = (int)(f->x[h] - f->cx), y0 = (int)(f->y[h] - 6 - f->cy);
    char text[64];
    int k;
    for (k = 0; k < 3; k++) push(1, 0, 0, h);
    for (k = 1; k <= 10; k++)
        push(1, clampi(x0 + (int)(dx * 48 * k / 10), 2, 253), clampi(y0 + (int)(dy * 48 * k / 10), 2, 189), -1);
    for (k = 0; k < 3; k++) push(0, 0, 0, -1);
    snprintf(text, sizeof text, "D-pad: %d runs %+.0f,%+.0f", h, dx * 48, dy * 48);
    say(text);
}

static void press(const Field* f) {
    int i, me = -1, k;
    double d = 1e9;
    char text[64];
    for (i = 1; i < OURS; i++)
        if (f->on[i] && dist(f->x[i], f->y[i], f->bx, f->by) < d) d = dist(f->x[i], f->y[i], f->bx, f->by), me = i;
    if (me < 0) return;
    for (k = 0; k < 3; k++) push(1, 0, 0, me);
    for (k = 1; k <= 8; k++)
        push(1, clampi((int)(f->x[me] + (f->bx - f->x[me]) * k / 8 - f->cx), 2, 253),
             clampi((int)(f->y[me] - 6 + (f->by - f->y[me]) * k / 8 - f->cy), 2, 189), -1);
    for (k = 0; k < 3; k++) push(0, 0, 0, -1);
    snprintf(text, sizeof text, "A: %d goes for the ball", me);
    say(text);
}

static void on_input(IeInput* in, void* user) {
    const uint64_t now = g_api->frame();
    const uint16_t used = IE_BUTTON_A | IE_BUTTON_B | IE_BUTTON_X | IE_BUTTON_L | IE_BUTTON_R | IE_BUTTON_UP |
                          IE_BUTTON_DOWN | IE_BUTTON_LEFT | IE_BUTTON_RIGHT;
    uint32_t state;
    Field f;
    (void)user;
    if (!g_play || now - g_play_seen > 3 || !enabled()) {
        g_plan_len = g_plan_at = 0;
        return;
    }
    if (g_api->read32(g_play) != PLAY_CLASS - shift()) return;
    read_field(&f);
    watch_slots(&f);
    if (in->touching) {  /* the player's own stylus wins */
        g_plan_len = g_plan_at = 0;
        return;
    }
    state = g_api->read32(g_play + 8);
    if (g_plan_at >= g_plan_len) {
        g_plan_len = g_plan_at = 0;
        if (state == STATE_PLAY) {
            const int h = holder(&f);
            double dx, dy;
            direction(in->buttons, &dx, &dy);
            if (h >= 0 && h < OURS) {
                if (in->pressed & IE_BUTTON_A) pass(&f, h, dx, dy);
                else if (in->pressed & IE_BUTTON_B) shoot(&f, h);
                else if (dx || dy) run(&f, h, dx, dy);
            } else if (in->pressed & IE_BUTTON_A) {
                press(&f);
            }
        } else if (in->pressed & (IE_BUTTON_L | IE_BUTTON_X | IE_BUTTON_R)) {
            const int x = in->pressed & IE_BUTTON_L ? 55 : in->pressed & IE_BUTTON_R ? 200 : 128;
            char text[48];
            tap(x, 176);
            snprintf(text, sizeof text, "command at %d,176 (state %u)", x, (unsigned)state);
            say(text);
        }
    }
    if (g_plan_at < g_plan_len) {
        const Step* s = &g_plan[g_plan_at++];
        if (s->touch) {
            in->touching = 1;
            if (s->follow >= 0) {
                in->touch_x = clampi((int)(f.x[s->follow] - f.cx), 2, 253);
                in->touch_y = clampi((int)(f.y[s->follow] - 6 - f.cy), 2, 189);
            } else {
                in->touch_x = s->x;
                in->touch_y = s->y;
            }
        }
    }
    /* the buttons the mod plays with are not the game's during a match */
    in->buttons &= (uint16_t)~used;
    in->pressed &= (uint16_t)~used;
}

IE_MOD_EXPORT int ie_mod_init(const IeModApi* api, IeMod* mod) {
    char target[40];
    if (api->api_version < 1 || api->struct_size < offsetof(IeModApi, file_size)) return 1;
    g_api = api;
    g_mod = mod;
    snprintf(target, sizeof target, "ov001:0x%08x", (unsigned)(0x02106F64u - shift()));
    if (api->hook(mod, target, IE_HOOK_PRE, pre_play, NULL) < 0) return 2;
    api->on_input(mod, on_input, NULL);
    api->log(mod, "ready: D-pad runs, A passes (or goes for the ball), B shoots, L/X/R pick a command");
    return 0;
}
