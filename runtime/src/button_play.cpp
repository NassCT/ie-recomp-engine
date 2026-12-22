// Playing with the buttons, and the dialogue text speed (button_play.h, docs/features/BUTTON-PLAY.md).
//
// IE1 and IE2 run the same Level-5 engine: the screens, the match's memory and the routines are
// the same code; only their addresses differ, in the two tables below (the French cartridges),
// moved on the other European cartridges by the constant shift of game_<game>.h (NTR_BP_SHIFT).
// The addresses were found by comparing the code of the two games (functions matched by their
// instructions, calls and relocations masked), then checked in the game; tools/port_addresses.py
// gives the same shift for every one of them on the English, Italian and Spanish cartridges.
#include "button_play.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>

#include <ntr/guest.h>
#include <ntr/ie_mod_api.h>

#include "game.h"
#include "mod_hooks.h"
#include "runtime.h"

namespace ntr {

#ifdef NTR_BP_GAME

namespace {

// A screen of the match and the game's own routines the buttons call on it, with the screen in r0: its
// update (hooked: our calls run there, where the game reads the pad) and, by state (+8), what a touch
// that ends at (x, y) does.
struct Page {
    uint32_t update;
    struct {
        uint32_t state, press;
    } on[2];
};

struct Table {
    // Scenes: the manager (+0x80 the bottom screen's object, word 0 its class), a pointer to it
    // in main's bss (0: none known), the bottom screen's overlay area.
    uint32_t scenes, scenes_ptr, bottom_area;
    // Screens, each a class in the data of its overlay: the teams, the placement, the statistics, the
    // time-out ("Temps mort, donnez des instructions aux joueurs!").
    uint32_t keyboard_class;
    int keyboard_overlay, stylus_overlay;
    uint32_t intro_class, place_class, stats_class, timeout_class;
    int intro_overlay, place_overlay, stats_overlay, timeout_overlay;
    // The match's play screen (ov001) and the shoot-out's, the same but for its end: +8 the match state.
    uint32_t play_class, shootout_class;
    // The match: the roster (32 entries of 0xFC bytes: +0xE8 place, +0xEC order, +0xF4 slot), the
    // ball (+0x48 the holder, a roster index), the camera of the bottom screen (screen = world - camera).
    uint32_t roster, ball, camera;
    bool camera_x_first;
    // Dialogue: the letter printer (window, page, flag) and the window's count of letters shown.
    const char* printer;
    uint32_t shown;
    // The play screen's press serves all its states (a command, the time-out, "Retour au match"). The kick
    // takes screen x, y, world x, y and 1 for a shot; a penalty's cell takes its area's id,
    // `light` lights the pressed one. `busy` + 4: a dialogue has the screen.
    Page play, place, timeout;
    uint32_t kick, cell, light, busy;
    uint32_t layout;  // the bottom screen's pictures and touch areas (48 of 0x3C bytes at +0x24)
};

#if NTR_BP_GAME == 1
// Inazuma Eleven 1, French cartridge (YEEF): docs/OVERLAYS-IE1.md, docs/modding/MATCH-AI.md ("IE1").
constexpr Table kFrench = {0x02197960u, 0,           0x021662C0u, 0x02169B44u, 40,          66,
                           0x02169354u, 0x0216A600u, 0x021690F8u, 0x02168CD0u, 64, 61, 62, 60,
                           0x02129AF4u, 0x0212A27Cu, 0x020E09E0u, 0x020C4E80u, 0x020C4D98u, false,       "0x02057e80",
                           0x1E85u,
                           {0x02106F64u, {{0, 0x02107A20u}, {}}},
                           {0x021680F8u, {{9, 0x021683C4u}, {0xB, 0x021684E8u}}},
                           {0x02167170u, {{7, 0x0216729Cu}, {9, 0x021674A8u}}},
                           0x0210782Cu, 0x0210D140u, 0x0210D278u, 0x020C4FA0u, 0x020C9BC0u};
#else
// Inazuma Eleven 2, French cartridges (BEEF, BEBF): docs/OVERLAYS.md, docs/modding/MATCH-AI.md.
constexpr Table kFrench = {0x0219B920u, 0x020C44F0u, 0x02169240u, 0x0216CAC4u, 45,          71,
                           0x0216C2D4u, 0x0216D7E0u, 0x0216C0F8u, 0x0216BC90u, 69, 66, 67, 65,
                           0x0212A908u, 0x0212B090u, 0x020E0300u, 0x020C4940u, 0x020C476Cu, true,        "0x020583a8",
                           0x1E81u,
                           {0x021075F8u, {{0, 0x021080B4u}, {}}},
                           {0x0216B214u, {{9, 0x0216B4E0u}, {0xB, 0x0216B604u}}},
                           {0x0216A0F4u, {{7, 0x0216A220u}, {9, 0x0216A42Cu}}},
                           0x02107EC0u, 0x0210D79Cu, 0x0210D8D4u, 0x020C49A0u, 0x020C9300u};
#endif

constexpr uint32_t kShift = NTR_BP_SHIFT;
uint32_t at(uint32_t french) { return french ? french - kShift : 0; }

const int kOwner = 0;  // the hooks' owner in the registry (the runtime)

// DS buttons (KEYINPUT order, as ie_mod_api.h).
constexpr uint16_t kA = IE_BUTTON_A, kB = IE_BUTTON_B, kSelect = IE_BUTTON_SELECT, kRight = IE_BUTTON_RIGHT,
                   kLeft = IE_BUTTON_LEFT, kUp = IE_BUTTON_UP, kDown = IE_BUTTON_DOWN, kR = IE_BUTTON_R,
                   kL = IE_BUTTON_L, kX = IE_BUTTON_X, kY = IE_BUTTON_Y;
constexpr uint16_t kDpad = kRight | kLeft | kUp | kDown;

// States of the play screen (+8) and their steps (+0xC).
constexpr uint32_t kStatePlay = 4, kStatePenalty = 0xF, kStateGoal = 0x3D;
constexpr uint32_t kStatePlaceText = 7;  // the placement screen: a message, any touch goes on
constexpr uint32_t kStepCells = 0x34;  // a penalty: "Choisir la zone où tirer!" / "à protéger!"
// Touch areas (their ids in the layout): "OK" and "back" of a confirmation, a duel's technique list, the
// time-out (the hand) and the shot at the goal ("T") of open play, "Retour au match" and "Revoir" after a
// goal, the five cells of a penalty.
constexpr int kAreaOk = 2, kAreaBack = 3, kAreaTechniques = 4, kAreaTimeout = 0x10, kAreaShoot = 0x11,
              kAreaGoalBack = 0x15, kAreaGoalReplay = 0x16, kCellFirst = 0x1E, kCellLast = 0x22;
constexpr int kSlots = 32, kOurs = 16;
constexpr uint8_t kOrderControlled = 0x0A;  // the game's action for the player the stylus drew a run for

bool valid(uint32_t p) { return p >= 0x02000000u && p < 0x023F0000u; }

// --- State -----------------------------------------------------------------------------------

uint64_t g_frame = 0;
uint16_t g_last_buttons = 0;
uint32_t g_field_menu = 0;  // the field menu (FieldMenu_OnTouch's r0) and the frame it last ran
uint64_t g_field_seen = 0;

// The touches the module plays, one a frame; `follow` keeps the touch on a player (roster index).
struct Step {
    bool touch;
    int x, y, follow;
};
constexpr int kMaxSteps = 48;
Step g_plan[kMaxSteps];
int g_plan_len = 0, g_plan_at = 0;

// The match.
int g_selected = -1;     // the player the buttons move (roster index), -1: the module picks
int g_chase = 0;         // frames left of "go for the ball"
int g_still = 0;         // frames nobody has moved: a set piece waits for its kick (in play somebody always moves)
int64_t g_last_places = 0;
bool g_marker = false;
// The delay of a run: the frame the direction was pressed, the player, his last place (logged once
// he moves that way, for the measures of docs/features/BUTTON-PLAY.md).
int64_t g_run_since = -1;
int g_run_player = -1;
double g_run_x = 0, g_run_y = 0, g_run_dx = 0, g_run_dy = 0;
int g_marker_x = 0, g_marker_y = 0;

// The game's own action asked for by the buttons: run by the hook on the play screen's update. A run
// is written again every frame; the others wait (a few frames) for the next update.
ButtonAct g_act;
uint64_t g_act_frame = 0;
// The penalty cell under the cursor, for the game to light; the fields it replaces meanwhile.
uint32_t g_aim = 0, g_pressed[3] = {};
uint64_t g_aim_frame = 0;
bool g_lit = false;
constexpr uint64_t kActFrames = 6;

// The command chosen with the direction, in the states with touch areas (duels, shots, penalties...).
struct Area {
    int id;
    int x0, y0, x1, y1;
    int cx() const { return (x0 + x1) / 2; }
    int cy() const { return (y0 + y1) / 2; }
};
constexpr int kMaxAreas = 48;
int g_choice = 0;           // the id of the area under the cursor, 0: none
uint32_t g_choices_key = 0;  // which areas it was chosen among
bool g_cursor = false, g_has_back = false, g_has_techniques = false, g_can_stop = false;
Area g_cursor_area{};
bool g_steered = false;     // a direction was held last frame (the cursor moves once a press)

enum class Screen { None, Keyboard, Stylus, Field, Intro, Place, Stats, Play };
Screen g_screen = Screen::None;
uint32_t g_play_state = 0;
bool g_holding = false;  // our team has the ball
bool g_kicking = false;  // or is about to get it

void push(bool touch, int x, int y, int follow) {
    if (g_plan_len < kMaxSteps) g_plan[g_plan_len++] = {touch, x, y, follow};
}

void tap(int x, int y) {
    x = std::clamp(x, 8, 247);
    y = std::clamp(y, 20, 170);
    for (int i = 0; i < 3; i++) push(true, x, y, -1);
    for (int i = 0; i < 6; i++) push(false, 0, 0, -1);
}

void say(const char* text) { NTR_LOG("[buttons] f%llu %s\n", (unsigned long long)g_frame, text); }

uint32_t scenes() {
    if (kFrench.scenes_ptr) {
        const uint32_t p = rd32(at(kFrench.scenes_ptr));
        if (valid(p)) return p;
    }
    return at(kFrench.scenes);
}

// The bottom screen's object when its class is `cls` of `overlay` (loaded now), else 0.
uint32_t screen_of(uint32_t cls, int overlay) {
    const uint32_t obj = rd32(scenes() + 0x80u);
    if (!valid(obj) || rd32(obj) != at(cls)) return 0;
    return overlay < 0 || overlay_at(at(cls)) == overlay ? obj : 0;
}

bool is_play(uint32_t cls) { return cls == at(kFrench.play_class) || cls == at(kFrench.shootout_class); }

// --- The match's memory ----------------------------------------------------------------------

struct Player {
    bool on = false;
    double x = 0, y = 0;  // world pixels
    uint32_t order = 0;
    int slot = -1;
    bool keeper = false;  // flag 0x80 of +0xF0 (slot 0 is the captain, not always the keeper)
};

struct Field {
    Player p[kSlots];
    double bx = 0, by = 0;
    int holder = -1;    // roster index
    int receiver = -1;  // the player a kicked ball goes to
    int cx = 0, cy = 0;
};

void read_field(Field& f) {
    const uint32_t roster = at(kFrench.roster);
    for (int i = 0; i < kSlots; i++) {
        const uint32_t e = roster + 0xFCu * uint32_t(i);
        Player& p = f.p[i];
        const uint32_t place = rd32(e + 0xE8u);
        p.order = rd32(e + 0xECu);
        p.slot = rd16(e + 0xF4u);
        p.keeper = rd32(e + 0xF0u) & 0x80u;
        p.on = valid(place) && valid(p.order) && p.slot < kSlots;
        if (p.on) {
            p.x = int32_t(rd32(place)) / 4096.0;
            p.y = int32_t(rd32(place + 4)) / 4096.0;
            p.on = p.x != 0 || p.y != 0;  // a player of the roster who is not on the field
        }
    }
    const uint32_t ball = at(kFrench.ball);
    f.bx = int32_t(rd32(ball)) / 4096.0;
    f.by = int32_t(rd32(ball + 4)) / 4096.0;
    f.holder = int32_t(rd32(ball + 0x48u));
    if (f.holder < 0 || f.holder >= kSlots || !f.p[f.holder].on) f.holder = -1;
    f.receiver = int32_t(rd32(ball + 0x4Cu));
    if (f.holder >= 0 || f.receiver < 0 || f.receiver >= kSlots || !f.p[f.receiver].on) f.receiver = -1;
    const uint32_t cam = at(kFrench.camera);
    const int a = int32_t(rd32(cam)), b = int32_t(rd32(cam + 4));
    f.cx = kFrench.camera_x_first ? a : b;
    f.cy = kFrench.camera_x_first ? b : a;
}

bool ours(const Field& f, int i) { return i >= 0 && f.p[i].on && f.p[i].slot < kOurs; }
bool keeper(const Field& f, int i) { return f.p[i].keeper; }
double dist(double ax, double ay, double bx, double by) { return std::hypot(ax - bx, ay - by); }

// Our keeper, and the goal we attack: in front of their keeper (the rival farthest from ours).
bool goal(const Field& f, double& gx, double& gy) {
    int mine = -1, far = -1;
    double best = -1;
    for (int i = 0; i < kSlots; i++)
        if (ours(f, i) && keeper(f, i)) mine = i;
    if (mine < 0) return false;
    for (int i = 0; i < kSlots; i++) {
        if (!f.p[i].on || f.p[i].slot < kOurs) continue;
        const double d = std::fabs(f.p[i].y - f.p[mine].y) + (keeper(f, i) ? 1000 : 0);  // their keeper first
        if (d > best) best = d, far = i;
    }
    if (far < 0) return false;
    gx = f.p[far].x;
    gy = f.p[far].y + (f.p[far].y < f.p[mine].y ? -14 : 14);
    return true;
}

int nearest_ours(const Field& f, double x, double y, int skip) {
    int best = -1;
    double d = 1e9;
    for (int i = 0; i < kSlots; i++) {
        if (i == skip || !ours(f, i) || keeper(f, i)) continue;
        const double e = dist(f.p[i].x, f.p[i].y, x, y);
        if (e < d) d = e, best = i;
    }
    return best;
}

// The direction asked: the stick when pushed, else the D-pad (eight ways).
bool direction(uint16_t buttons, float sx, float sy, double& dx, double& dy) {
    if (sx * sx + sy * sy > 0.04f) {
        const double n = std::hypot(sx, sy);
        dx = sx / n;
        dy = sy / n;
        return true;
    }
    dx = (buttons & kRight ? 1 : 0) - (buttons & kLeft ? 1 : 0);
    dy = (buttons & kDown ? 1 : 0) - (buttons & kUp ? 1 : 0);
    if (dx && dy) dx *= 0.70710678, dy *= 0.70710678;
    return dx || dy;
}

void act(ButtonAct::Kind kind, int32_t a = 0, int32_t b = 0, int32_t c = 0, int32_t d = 0, int32_t e = 0) {
    g_act = {kind, {a, b, c, d, e}};
    g_act_frame = g_frame;
}

// The game's own order for a run: where to (world pixels), and the action of a stylus-drawn run.
void order_run(const Field&, int i, double tx, double ty) {
    act(ButtonAct::Run, i, int32_t(tx * 4096), int32_t(ty * 4096));
}

// The kick of the player who has the ball or is about to get it, to a place of the field.
void order_kick(const Field& f, double tx, double ty, bool shot) {
    act(ButtonAct::Kick, int32_t(tx - f.cx), int32_t(ty - f.cy), int32_t(tx * 4096), int32_t(ty * 4096), shot);
}

// The touch areas shown now, as the game's hit test sees them: one entry an id (a button is drawn as
// a frame and a text with the same id: the largest is the one touched).
int read_areas(Area* out) {
    int n = 0;
    for (uint32_t i = 0, e = at(kFrench.layout) + 0x24u; i < 48; i++, e += 0x3C) {
        const int id = rd8(e + 1);
        if (!id || rd8(e) != 0 || rd8(e + 3) >= 3 || int32_t(rd32(e + 0x2Cu)) > 0) continue;
        const int px = int32_t(rd32(e + 0xCu)) * 8, py = int32_t(rd32(e + 0x10u)) * 8;
        const int x1 = int32_t(rd32(e + 0x24u));
        if (x1 <= 0) continue;
        const Area a{id, int32_t(rd32(e + 0x1Cu)) + px, int32_t(rd32(e + 0x20u)) + py, x1 + px, int32_t(rd32(e + 0x28u)) + py};
        if (a.x1 - a.x0 < 7 || a.y1 - a.y0 < 7 || a.cx() < 0 || a.cx() > 255 || a.cy() < 0 || a.cy() > 191) continue;
        int k = 0;
        while (k < n && out[k].id != id) k++;
        if (k == n) out[n++] = a;
        else if ((a.x1 - a.x0) * (a.y1 - a.y0) > (out[k].x1 - out[k].x0) * (out[k].y1 - out[k].y0)) out[k] = a;
    }
    return n;
}

const Area* find_area(const Area* list, int n, int id) {
    for (int i = 0; i < n; i++)
        if (list[i].id == id) return &list[i];
    return nullptr;
}

void pass(const Field& f, int h, double dx, double dy, bool aimed) {
    double gx = 0, gy = 0, best = -1e9;
    int to = -1;
    const bool has_goal = goal(f, gx, gy);
    for (int i = 0; i < kSlots; i++) {
        if (i == h || !ours(f, i)) continue;
        const double vx = f.p[i].x - f.p[h].x, vy = f.p[i].y - f.p[h].y, d = std::hypot(vx, vy);
        if (d < 16) continue;
        double score;
        if (aimed) {
            const double cosine = (vx * dx + vy * dy) / d;
            if (cosine < 0.5) continue;
            score = cosine * 400 - d;
        } else if (has_goal) {
            score = (dist(f.p[h].x, f.p[h].y, gx, gy) - dist(f.p[i].x, f.p[i].y, gx, gy)) * 2 - d;
        } else {
            score = -d;
        }
        if (score > best) best = score, to = i;
    }
    if (to < 0) return;
    order_kick(f, f.p[to].x, f.p[to].y, false);
    char text[64];
    std::snprintf(text, sizeof text, "A: pass %d->%d", f.p[h].slot, f.p[to].slot);
    say(text);
}

void shoot(const Field& f, int h) {
    double gx, gy;
    if (!goal(f, gx, gy)) return;
    order_kick(f, gx, gy, false);
    char text[48];
    std::snprintf(text, sizeof text, "B: shot by %d", f.p[h].slot);
    say(text);
}

// The placement: X brings our player nearest to the ball next to it ("Placez un joueur près du
// ballon"), Y takes him 56 pixels away ("trop près du ballon"). A drag, as the stylus does.
void place(const Field& f, bool away) {
    const int me = nearest_ours(f, f.bx, f.by, -1);
    if (me < 0) return;
    const Player& p = f.p[me];
    const double d = std::max(1.0, dist(p.x, p.y, f.bx, f.by));
    double tx = f.bx, ty = f.by + 10;
    if (away) {
        tx = p.x + (p.x - f.bx) / d * 56;
        ty = p.y + (p.y - f.by) / d * 56;
    }
    for (int k = 0; k < 4; k++) push(true, 0, 0, me);
    for (int k = 1; k <= 15; k++)
        push(true, std::clamp(int(p.x + (tx - p.x) * k / 15 - f.cx), 2, 253),
             std::clamp(int(p.y - 6 + (ty - p.y) * k / 15 - f.cy), 2, 189), -1);
    for (int k = 0; k < 6; k++) push(false, 0, 0, -1);
    say(away ? "Y: placed away from the ball" : "X: placed next to the ball");
}

// --- Screens outside a match ------------------------------------------------------------------

bool key_position(uint32_t i, int& x, int& y) {
    if (i < 12) x = 42 + 16 * int(i), y = 71;
    else if (i < 24) x = 50 + 16 * int(i - 12), y = 87;
    else if (i == 24) x = 38, y = 103;  // caps lock
    else if (i < 36) x = 58 + 16 * int(i - 25), y = 103;
    else if (i == 36) x = 42, y = 119;  // shift
    else if (i < 46) x = 66 + 16 * int(i - 37), y = 119;
    else if (i == 46) x = 222, y = 119;  // erase
    else if (i == 47) x = 54, y = 135;   // accents
    else if (i == 48) x = 142, y = 135;  // space
    else if (i == 49) x = 222, y = 135;
    else return false;
    return true;
}

uint32_t keyboard() {
    if (overlay_at(at(kFrench.bottom_area)) != kFrench.keyboard_overlay) return 0;
    return screen_of(kFrench.keyboard_class, -1);
}

int field_menu_before(IeHookCall* call, void*) {
    g_field_menu = call->args[0];
    g_field_seen = g_frame;
    return IE_HOOK_CONTINUE;
}

// --- The text speed ----------------------------------------------------------------------------

int g_text_speed = 0;
int32_t g_text_hook = -1;

bool printing(uint32_t window) {
    const uint32_t flags = rd32(window + 0x10u);
    return (flags & 0x2u) && !(flags & 0x54u);  // printing, not full (0x4) nor closed (0x50)
}

// The printer shows a letter after a short wait and sets the page-full flag at the end: it is run
// again within the frame until the page is full (instant) or three more letters show (fast). A
// pause written in the text (the count stays put for a few calls) ends the loop: the game waits.
int printer_instead(IeHookCall* call, void*) {
    Cpu& c = *reinterpret_cast<Cpu*>(call->cpu);
    modhooks::call_original(call);
    if (g_text_speed == 0) return IE_HOOK_CONTINUE;
    const uint32_t window = call->args[0], counter = window + kFrench.shown;
    const uint8_t first = rd8(counter);
    uint8_t shown = first;
    const int letters = g_text_speed == 1 ? 3 : 1024;
    for (int steps = 0, idle = 0; steps < 1024 && idle < 8 && printing(window) && uint8_t(shown - first) < letters; steps++) {
        for (int r = 0; r < 4; r++) c.r[r] = call->args[r];
        modhooks::call_original(call);
        const uint8_t now = rd8(counter);
        idle = now == shown ? idle + 1 : 0;
        shown = now;
    }
    return IE_HOOK_CONTINUE;
}

// A routine of the game called from a hook, up to four arguments in registers and two on the stack.
uint32_t call_game(IeHookCall* call, uint32_t address, const uint32_t (&args)[6]) {
    Cpu& c = *reinterpret_cast<Cpu*>(call->cpu);
    const Cpu saved = c;
    c.r[13] -= 8;
    wr32(c.r[13], args[4]);
    wr32(c.r[13] + 4, args[5]);
    for (int i = 0; i < 4; i++) c.r[i] = args[i];
    c.r[14] = 0;
    call_address(c, address);
    const uint32_t result = c.r[0];
    c = saved;
    return result;
}

// Around the routine that lights the penalty cell under the stylus: it reads the pressed area from the
// screen, which its touch handler clears on every frame without a touch.
int light_before(IeHookCall* call, void*) {
    g_lit = g_aim && g_frame - g_aim_frame <= 1 && valid(call->args[0]);
    if (!g_lit) return IE_HOOK_CONTINUE;
    for (int i = 0; i < 3; i++) g_pressed[i] = rd32(call->args[0] + 0x28u + 4 * i);
    wr32(call->args[0] + 0x28u, 4);
    wr32(call->args[0] + 0x2Cu, g_aim);
    wr32(call->args[0] + 0x30u, g_aim);
    return IE_HOOK_CONTINUE;
}

int light_after(IeHookCall* call, void*) {
    for (int i = 0; g_lit && i < 3; i++) wr32(call->args[0] + 0x28u + 4 * i, g_pressed[i]);
    g_lit = false;
    return IE_HOOK_CONTINUE;
}

// What a touch that ends does on that screen in its state now, 0: nothing the buttons call.
uint32_t press_routine(uint32_t screen) {
    const uint32_t cls = rd32(screen), state = rd32(screen + 8);
    if (is_play(cls)) return at(kFrench.play.on[0].press);
    const Page* page = cls == at(kFrench.place_class) ? &kFrench.place : cls == at(kFrench.timeout_class) ? &kFrench.timeout : nullptr;
    if (page)
        for (const auto& on : page->on)
            if (on.press && on.state == state) return at(on.press);
    return 0;
}

// Before the update of a screen of the match: the action the buttons asked for, unless a dialogue
// has the screen (as the game's own touch handlers check).
int update_before(IeHookCall* call, void*) {
    if (g_act.kind == ButtonAct::None) return IE_HOOK_CONTINUE;
    const uint32_t play = call->args[0];
    const ButtonAct a = g_act;
    g_act = {};
    if (g_frame - g_act_frame > kActFrames || !valid(play) || rd32(at(kFrench.busy) + 4)) return IE_HOOK_CONTINUE;
    if (a.kind != ButtonAct::Press && !is_play(rd32(play))) return IE_HOOK_CONTINUE;
    const auto v = [&](int i) { return uint32_t(a.v[i]); };
    switch (a.kind) {
        case ButtonAct::Run: {
            const uint32_t order = rd32(at(kFrench.roster) + 0xFCu * v(0) + 0xECu);
            if (v(0) >= uint32_t(kSlots) || !valid(order)) break;
            wr32(order, v(1));
            wr32(order + 4, v(2));
            wr8(order + 0x1Cu, kOrderControlled);
            break;
        }
        case ButtonAct::Kick: {
            const uint32_t done = call_game(call, at(kFrench.kick), {play, v(0), v(1), v(2), v(3), v(4)});
            if (!done) NTR_LOG("[buttons] f%llu kick refused by the game\n", (unsigned long long)g_frame);
            break;
        }
        case ButtonAct::Press:
            if (const uint32_t press = press_routine(play)) call_game(call, press, {play, v(0), v(1), 0, 0, 0});
            break;
        case ButtonAct::Aim:
            g_aim = v(0);
            g_aim_frame = g_frame;
            break;
        case ButtonAct::Cell: call_game(call, at(kFrench.cell), {play, v(0), 0, 0, 0, 0}); break;
        default: break;
    }
    return IE_HOOK_CONTINUE;
}

void add(const char* where, int32_t kind, IeHookFn fn, int32_t* id = nullptr) {
    modhooks::Target target;
    std::string error;
    if (!modhooks::resolve(where, target, error)) {
        NTR_LOG("[buttons] no hook on %s: %s\n", where, error.c_str());
        return;
    }
    const int32_t got = modhooks::add(&kOwner, target, kind, fn, nullptr);
    if (got < 0) NTR_LOG("[buttons] no hook on %s\n", where);
    if (id) *id = got;
}

}  // namespace

void button_play_install_hooks() {
    static bool done = false;
    if (done || modhooks::locked()) return;
    done = true;
    add("FieldMenu_OnTouch", IE_HOOK_PRE, field_menu_before);
    add(kFrench.printer, IE_HOOK_REPLACE, printer_instead, &g_text_hook);
    if (g_text_hook >= 0) modhooks::set_enabled(g_text_hook, g_text_speed != 0);
    const struct {
        int overlay;
        uint32_t update;
    } screens[] = {{1, kFrench.play.update},
                   {kFrench.place_overlay, kFrench.place.update},
                   {kFrench.timeout_overlay, kFrench.timeout.update}};
    for (const auto& screen : screens) {
        char where[32];
        std::snprintf(where, sizeof where, "ov%03d:0x%08x", screen.overlay, unsigned(at(screen.update)));
        add(where, IE_HOOK_PRE, update_before);
    }
    char light[32];
    std::snprintf(light, sizeof light, "ov001:0x%08x", unsigned(at(kFrench.light)));
    add(light, IE_HOOK_PRE, light_before);
    add(light, IE_HOOK_POST, light_after);
}

void text_speed_set(int speed) {
    speed = std::clamp(speed, 0, 2);
    if (speed == g_text_speed) return;
    g_text_speed = speed;
    if (g_text_hook >= 0) modhooks::set_enabled(g_text_hook, speed != 0);
}

namespace {

// A screen of the match with touch areas (the placement, the time-out, a duel's commands and
// techniques, a shot, a block, a confirmation, a penalty's cells, after a goal): the direction moves a cursor over them, A takes the
// one under it, B goes back, X opens or closes the techniques. False when nothing is shown.
bool choose(uint16_t pressed, bool aimed, double dx, double dy, uint32_t play) {
    const uint32_t state = rd32(play + 8);
    const bool match = is_play(rd32(play)), penalty = match && state == kStatePenalty;
    Area all[kMaxAreas], list[kMaxAreas];
    const int count = read_areas(all);
    const bool cells = penalty && rd32(play + 0xCu) == kStepCells;
    int n = 0;
    uint32_t key = state + (match ? 0 : 0x100);
    int min_y = 255, max_y = 0;
    for (int i = 0; i < count; i++) {
        const bool cell = all[i].id >= kCellFirst && all[i].id <= kCellLast;
        const bool play_icon = all[i].id == 1 || all[i].id == kAreaTimeout || all[i].id == kAreaShoot;
        if (cells ? !cell : ((match && play_icon) || (penalty && all[i].id > kAreaBack))) continue;
        list[n++] = all[i];
        key = key * 31 + uint32_t(all[i].id);
        min_y = std::min(min_y, all[i].cy());
        max_y = std::max(max_y, all[i].cy());
    }
    if (n == 0) return false;
    const Area* techniques = match ? find_area(list, n, kAreaTechniques) : nullptr;
    const Area* back = match ? find_area(list, n, kAreaBack) : nullptr;
    const Area* ok = match ? find_area(list, n, kAreaOk) : nullptr;
    const Area* chosen = key == g_choices_key ? find_area(list, n, g_choice) : nullptr;
    if (!chosen) {  // new areas: OK, the first command, the middle cell
        chosen = ok;
        double best = 1e9;
        for (int i = 0; !ok && i < n; i++) {
            const Area& a = list[i];
            const double d = cells ? dist(a.cx(), a.cy(), 128, (min_y + max_y) / 2.0)
                                   : a.cx() + 4.0 * a.cy() + (&a == techniques || &a == back ? 2000 : 0);
            if (d < best) best = d, chosen = &a;
        }
    }
    g_choices_key = key;
    if (aimed && !g_steered) {
        const Area* next = nullptr;
        double best = 1e9;
        for (int i = 0; i < n; i++) {
            const double vx = list[i].cx() - chosen->cx(), vy = list[i].cy() - chosen->cy();
            const double along = vx * dx + vy * dy, across = std::fabs(vx * dy - vy * dx);
            if (list[i].id == chosen->id || along < 4 || across > along * 2.5) continue;
            if (along + 2 * across < best) best = along + 2 * across, next = &list[i];
        }
        if (next) chosen = next;
    }
    g_choice = chosen->id;
    g_cursor_area = *chosen;
    g_cursor = !cells;  // a cell is lit by the game itself
    g_has_back = back != nullptr;
    g_has_techniques = techniques != nullptr;
    const Area* take = pressed & kA   ? chosen
                       : pressed & kB ? back
                       : pressed & kX ? techniques
                       : match && (pressed & kY) ? find_area(list, n, kAreaGoalReplay)
                                                 : nullptr;
    if (take) {
        if (cells) act(ButtonAct::Cell, take->id);
        else act(ButtonAct::Press, take->cx(), take->cy());
        if (take == techniques) g_choices_key = 0;
        char text[64];
        std::snprintf(text, sizeof text, "%s %02x (state %x)", cells ? "penalty cell" : "command", unsigned(take->id),
                      unsigned(state));
        say(text);
    } else if (cells && (g_act.kind == ButtonAct::None || g_act.kind == ButtonAct::Aim)) {
        act(ButtonAct::Aim, chosen->id);
    }
    return true;
}

void match_input(uint16_t& buttons, uint16_t pressed, float sx, float sy, uint32_t play) {
    Field f;
    read_field(f);
    const uint32_t state = rd32(play + 8);
    g_play_state = state;
    g_holding = ours(f, f.holder);
    // Our player with the ball, or about to get it: the game takes his next kick before the ball is there.
    const int kicker = g_holding ? f.holder : ours(f, f.receiver) ? f.receiver : -1;
    g_kicking = kicker >= 0;
    int64_t places = int64_t(f.bx * 16) * 31 + int64_t(f.by * 16);
    for (const Player& p : f.p)
        if (p.on) places = places * 1000003 + int64_t(p.x * 16) * 31 + int64_t(p.y * 16);
    g_still = places == g_last_places ? g_still + 1 : 0;
    g_last_places = places;
    // The player the buttons move: ours with the ball, else the one chosen (X), else our field
    // player nearest to the ball.
    if (g_holding) g_selected = f.holder;
    if (!ours(f, g_selected) || (keeper(f, g_selected) && !g_holding)) g_selected = nearest_ours(f, f.bx, f.by, -1);
    const int me = g_selected;
    g_marker = false;
    // The bottom screen fades to black around the actions shown in 3D: no marker then.
    const uint16_t bright = rd16(rd16(0x04000304u) & 0x8000u ? 0x0400106Cu : 0x0400006Cu);
    const bool dark = bright >> 14 == 2 && (bright & 31) >= 8;
    if (me >= 0 && state == kStatePlay && !dark) {
        g_marker = true;
        g_marker_x = int(f.p[me].x - f.cx);
        g_marker_y = int(f.p[me].y - f.cy);
    }
    double dx = 0, dy = 0;
    const bool aimed = direction(buttons, sx, sy, dx, dy);
    static const bool trace = std::getenv("NTR_BUTTON_LOG") != nullptr;  // every frame of a match (measures)
    if (trace && me >= 0) {
        NTR_LOG("[buttons] f%llu state %u holder %d me %d at %.1f,%.1f dir %+.2f,%+.2f order %u\n",
                (unsigned long long)g_frame, unsigned(state), f.holder, me, f.p[me].x, f.p[me].y, dx, dy,
                unsigned(rd8(f.p[me].order + 0x1Cu)));
    }
    if (g_plan_at >= g_plan_len) {
        g_plan_len = g_plan_at = 0;
        if (state == kStatePlay) {
            const bool set_piece = g_still >= 4;  // the game waits for the kick's target: no run order then
            const bool look = buttons & kY;       // Y held: the D-pad moves the view, as on a DS
            Area areas[kMaxAreas];
            const int count = read_areas(areas);
            const Area* timeout = find_area(areas, count, kAreaTimeout);
            g_can_stop = timeout != nullptr;
            if (kicker >= 0 && (pressed & kA)) {
                pass(f, kicker, dx, dy, aimed);
                g_chase = 0;
            } else if (kicker >= 0 && (pressed & kB)) {
                if (const Area* t = find_area(areas, count, kAreaShoot)) {  // the game's own button ("T")
                    act(ButtonAct::Press, t->cx(), t->cy());
                    say("B: shot (the game's button)");
                } else {
                    shoot(f, kicker);
                }
            } else if (timeout && (pressed & kSelect)) {
                act(ButtonAct::Press, timeout->cx(), timeout->cy());
                say("Select: time-out");
            } else if (!g_holding && (pressed & kX)) {
                g_selected = nearest_ours(f, f.bx, f.by, me);  // the next one nearest to the ball
                g_chase = 0;
                char text[48];
                std::snprintf(text, sizeof text, "X: player %d", g_selected >= 0 ? f.p[g_selected].slot : -1);
                say(text);
            } else if (!g_holding && (pressed & kA) && me >= 0) {
                g_chase = 45;
                char text[48];
                std::snprintf(text, sizeof text, "A: %d goes for the ball", f.p[me].slot);
                say(text);
            }
            // The run: the game's own order, every frame the direction is held (not while a set
            // piece waits: the stick then only aims the kick).
            const bool free_act = g_act.kind == ButtonAct::None || g_act.kind == ButtonAct::Run;
            if (me >= 0 && !set_piece && !look && free_act) {
                if (aimed) {
                    if (g_run_since < 0 || g_run_player != me || dx * g_run_dx + dy * g_run_dy < 0.7) {
                        g_run_since = int64_t(g_frame);  // a new press, or a turn of more than 45 degrees
                        g_run_player = me;
                        g_run_dx = dx;
                        g_run_dy = dy;
                    } else if (g_run_since > 0) {
                        const double vx = f.p[me].x - g_run_x, vy = f.p[me].y - g_run_y, v = std::hypot(vx, vy);
                        if (v > 0.2 && (vx * dx + vy * dy) / v > 0.8) {
                            char text[64];
                            std::snprintf(text, sizeof text, "run answered after %lld frames",
                                          (long long)(g_frame - uint64_t(g_run_since)));
                            say(text);
                            g_run_since = 0;  // once per press
                        }
                    }
                    g_run_x = f.p[me].x;
                    g_run_y = f.p[me].y;
                    order_run(f, me, f.p[me].x + dx * 48, f.p[me].y + dy * 48);
                    g_chase = 0;
                    if ((g_frame & 31) == 0) {
                        char text[64];
                        std::snprintf(text, sizeof text, "run %d %+.2f,%+.2f", f.p[me].slot, dx, dy);
                        say(text);
                    }
                } else if (g_chase > 0) {
                    g_run_since = -1;
                    order_run(f, me, f.bx, f.by);
                    g_chase--;
                } else {
                    g_run_since = -1;
                }
            }
        } else if (!choose(pressed, aimed, dx, dy, play) && (pressed & kA)) {
            // a line of text over the field outside play ("Tir adverse! Que faire?") waits for a touch
            tap(128, 96);
            char text[48];
            std::snprintf(text, sizeof text, "A: touch the field (state %u)", unsigned(state));
            say(text);
        }
    }
    g_steered = aimed;
    // The buttons are the module's during a match (there the game uses the D-pad and A B X Y to move the
    // view: Y held gives it the D-pad). Start, L and R stay the game's: L or R held for a second starts
    // the burning phase ("Frénésie").
    const bool look = buttons & kY;
    buttons &= uint16_t(~(kA | kB | kX | kY | (look ? 0 : kDpad)));
    if (g_can_stop) buttons &= uint16_t(~kSelect);
}

}  // namespace

bool button_play_input(uint16_t& buttons, bool& touching, int& x, int& y, float stick_x, float stick_y) {
    g_frame++;
    const uint16_t pressed = uint16_t(buttons & ~g_last_buttons);
    g_last_buttons = buttons;
    const uint16_t before = buttons;
    g_screen = Screen::None;
    g_marker = g_cursor = g_has_back = g_has_techniques = g_can_stop = false;
    if (g_act.kind != ButtonAct::None && g_frame - g_act_frame > kActFrames) g_act = {};
    if (touching) {  // the player's own stylus wins
        g_plan_len = g_plan_at = 0;
        g_act = {};
        g_chase = 0;
        return false;
    }
    uint32_t obj;
    if ((obj = screen_of(kFrench.play_class, 1)) != 0 || (obj = screen_of(kFrench.shootout_class, 1)) != 0) {
        g_screen = Screen::Play;
        match_input(buttons, pressed, stick_x, stick_y, obj);
    } else {
        g_chase = 0;
        g_selected = -1;
        if (g_act.kind != ButtonAct::Press) g_act = {};
        const bool idle = g_plan_at >= g_plan_len;
        if (idle) g_plan_len = g_plan_at = 0;
        uint16_t used = 0;
        if ((obj = keyboard()) != 0) {
            g_screen = Screen::Keyboard;
            used = kA;
            int kx, ky;
            const uint32_t index = rd32(obj + 0x68u);
            if (idle && (pressed & kA) && key_position(index, kx, ky)) {
                tap(kx, ky);
                char text[64];
                std::snprintf(text, sizeof text, "A: key %u of the keyboard at %d,%d", unsigned(index), kx, ky);
                say(text);
            }
        } else if (overlay_at(at(kFrench.bottom_area)) == kFrench.stylus_overlay) {
            g_screen = Screen::Stylus;
            used = kA;
            if (idle && (pressed & kA)) {
                tap(128, 96);
                say("A: the stylus screen");
            }
        } else if (screen_of(kFrench.intro_class, kFrench.intro_overlay)) {
            g_screen = Screen::Intro;
            used = kA;
            if (idle && (pressed & kA)) {
                tap(228, 178);
                say("A: Suite (the teams)");
            }
        } else if (screen_of(kFrench.stats_class, kFrench.stats_overlay)) {
            g_screen = Screen::Stats;
            used = kA;
            if (idle && (pressed & kA)) {
                tap(128, 170);
                say("A: Continuer (statistics)");
            }
        } else if ((obj = screen_of(kFrench.place_class, kFrench.place_overlay)) != 0 ||
                   (obj = screen_of(kFrench.timeout_class, kFrench.timeout_overlay)) != 0) {
            // The placement and the time-out ("Temps mort"): the cursor on their buttons.
            g_screen = Screen::Place;
            used = kX | kY;
            double dx, dy;
            const bool look = buttons & kL, aimed = direction(buttons, stick_x, stick_y, dx, dy) && !look;
            if (press_routine(obj) && !rd32(at(kFrench.busy) + 4) && choose(pressed, aimed, dx, dy, obj)) {
                buttons &= uint16_t(~(kA | kB | kL | (look ? 0 : kDpad)));
            } else if (idle && rd32(obj + 8) == kStatePlaceText && (pressed & kA)) {
                tap(128, 96);
                say("A: goes on (placement)");
            }
            g_steered = aimed;
            if (idle && (pressed & (kX | kY))) {
                Field f;
                read_field(f);
                place(f, pressed & kY);
            }
        } else if (g_field_menu && g_frame - g_field_seen <= 2) {
            g_screen = Screen::Field;
            used = kSelect;
            if (idle && (pressed & kSelect)) {
                const int bx = int16_t(rd16(g_field_menu + 0x104u)), by = int16_t(rd16(g_field_menu + 0x106u));
                tap(bx + 16, by + 16);  // the icon is 32x32
                char text[64];
                std::snprintf(text, sizeof text, "Select: the bag at %d,%d", bx + 16, by + 16);
                say(text);
            }
        }
        if (g_plan_len > 0) buttons &= uint16_t(~used);
        if (g_screen != Screen::Place) g_choices_key = 0;
    }
    if (g_plan_at < g_plan_len) {
        const Step& s = g_plan[g_plan_at++];
        if (s.touch) {
            touching = true;
            if (s.follow >= 0) {
                Field f;
                read_field(f);
                x = std::clamp(int(f.p[s.follow].x - f.cx), 2, 253);
                y = std::clamp(int(f.p[s.follow].y - 6 - f.cy), 2, 189);
            } else {
                x = s.x;
                y = s.y;
            }
        }
    }
    return touching || buttons != before;
}

// The hints' texts, listed for tools/ui_lang.py: the interface translates them (L()) when it draws them.
[[maybe_unused]] constexpr const char* kHintTexts[][2] = {  // ui_lang: en=2
    {"keyboard", "Type"},        {"continue", "Continue"},  {"intro", "Next"},
    {"near", "Next to the ball"}, {"away", "Away from the ball"}, {"pass", "Pass"},
    {"shoot", "Shoot"},          {"chase", "Go for the ball"}, {"switch", "Switch player"},
    {"timeout", "Time-out"},      {"choose", "Choose"},     {"back", "Back"},
    {"techniques", "Techniques"}, {"replay", "Replay"},
};

int button_play_hints(ButtonHint* out, int max) {
    int n = 0;
    auto hint = [&](const char* b, const char* t) {
        if (n < max) out[n++] = {b, t};
    };
    switch (g_screen) {
        case Screen::Keyboard: hint("A", "Type"); break;
        case Screen::Stylus: hint("A", "Continue"); break;
        case Screen::Intro: hint("A", "Next"); break;
        case Screen::Stats: hint("A", "Continue"); break;
        case Screen::Place:
            hint("A", g_choices_key ? "Choose" : "Continue");
            hint("X", "Next to the ball");
            hint("Y", "Away from the ball");
            break;
        case Screen::Play:
            if (g_play_state == kStatePlay) {
                if (g_kicking) {
                    hint("A", "Pass");
                    hint("B", "Shoot");
                } else {
                    hint("A", "Go for the ball");
                    hint("X", "Switch player");
                }
                if (g_can_stop) hint("SELECT", "Time-out");
            } else if (g_choices_key) {
                hint("A", "Choose");
                if (g_has_back) hint("B", "Back");
                if (g_has_techniques) hint("X", "Techniques");
                if (g_play_state == kStateGoal) hint("Y", "Replay");
            }
            break;
        default: break;
    }
    return n;
}

bool button_play_marker(int& x, int& y) {
    if (!g_marker) return false;
    x = g_marker_x;
    y = g_marker_y;
    return x >= -8 && x < 264 && y >= -8 && y < 200;
}

bool button_play_cursor(int& x, int& y, int& w, int& h) {
    if (!g_cursor) return false;
    const Area& a = g_cursor_area;
    x = std::max(a.x0, 0);
    y = std::max(a.y0, 0);
    w = std::min(a.x1, 255) + 1 - x;
    h = std::min(a.y1, 191) + 1 - y;
    return true;
}

ButtonAct button_play_act() { return g_act_frame == g_frame ? g_act : ButtonAct{}; }

void button_play_replay(ButtonAct a) {
    g_frame++;
    if (a.kind == ButtonAct::None) return;
    g_act = a;
    g_act_frame = g_frame;
}

#else  // a game without the tables (IE1 Japanese)

void button_play_install_hooks() {}
bool button_play_input(uint16_t&, bool&, int&, int&, float, float) { return false; }
int button_play_hints(ButtonHint*, int) { return 0; }
bool button_play_marker(int&, int&) { return false; }
bool button_play_cursor(int&, int&, int&, int&) { return false; }
ButtonAct button_play_act() { return {}; }
void button_play_replay(ButtonAct) {}
void text_speed_set(int) {}

#endif

int text_speed_from_text(const char* text) {
    if (!text) return 0;
    if (std::strcmp(text, "fast") == 0) return 1;
    if (std::strcmp(text, "instant") == 0) return 2;
    return 0;
}

}  // namespace ntr
