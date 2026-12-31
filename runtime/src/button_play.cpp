// Playing with the buttons, and the dialogue text speed (button_play.h, docs/features/BUTTON-PLAY.md).
//
// IE1 and IE2 run the same Level-5 engine: the screens, the match's memory and the routines are
// the same code; only their addresses differ, in the two tables below (the French cartridges),
// moved on the other European cartridges by the constant shift of game_<game>.h (NTR_BP_SHIFT).
// The addresses were found by comparing the code of the two games (functions matched by their
// instructions, calls and relocations masked), then checked in the game; tools/port_addresses.py
// gives the same shift for every one of them on the English, Italian and Spanish cartridges.
// IE1 Japan (YEEJ) is the first version of the game, of 2008: the same screens and the same routines, in
// a table of their own, with a few numbers and places that Europe changed (kSlots to kPressedAt below).
#include "button_play.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <iterator>
#include <random>
#include <string>

#include <ntr/guest.h>
#include <ntr/ie_mod_api.h>
#include <ntr/native_prematch.h>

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
    int intro_overlay, place_overlay, stats_overlay, timeout_overlay, order_overlay;  // the last: the order of the shoot-out
    // The match's play screen (ov001) and the shoot-out's, the same but for its end: +8 the match state.
    uint32_t play_class, shootout_class;
    // The match: the roster (0xFC bytes an entry: +0xE8 place, +0xEC order, +0xF4 slot; kPlayersAt after it, its
    // entries by slot), the ball (+0x48 the holder, a slot), the camera of the bottom screen (screen = world - camera).
    uint32_t roster, ball, camera;
    bool camera_x_first;
    // Dialogue: the letter printer (window, page, flag) and the window's count of letters shown.
    const char* printer;
    uint32_t shown;
    // The buttons pressed, given to the story's script once a frame (script, pressed, repeated): the end of a
    // touch is one more bit of them (kTouched), which "Sortez votre stylet !" waits for.
    const char* script_buttons;
    // The play screen's press serves all its states (a command, the time-out, "Retour au match"). The kick
    // takes screen x, y, world x, y and 1 for a shot; a penalty's cell takes its area's id,
    // `light` lights the pressed one. `busy` + 4: a dialogue has the screen.
    Page play, place, timeout;
    // The placement: its change of state (screen, state), and what a player held by the stylus does at screen
    // x, y (screen, x, y): the game's own limits of the field and distances to the others and to the ball.
    uint32_t place_state, place_move;
    // The teams: the update, and what the end of a touch does (screen; +0x2C the area it began on).
    uint32_t intro_update, intro_press;
    uint32_t kick, cell, light, busy;
    uint32_t layout;  // the bottom screen's pictures and touch areas (48 of 0x3C bytes at +0x24)
    // The match between two consoles: a byte that is not 0 in one, a byte that is not 0 for
    // the console of the second team, whose players have the slots 16 to 31, and what each console says of itself
    // (0xF0 bytes each: +2 its bottom scene, +3 its state). `order`: (play, 1, away, slot) forgets a player's path,
    // `order_at`: (play, 2, away, x, y, slot) adds a place to it.
    uint32_t wireless, away, said, order, order_at;
    // The orders with the match stopped (0: not mapped, YEEJ). `stops`: asked by the play screen before each step of
    // the match, not 0 stops everybody as a dialogue does (main, before what the languages move: no shift). `path`: what the stylus does at screen x, y while it
    // draws a player's run (screen, x, y).
    uint32_t stops, path;
};

#if NTR_BP_GAME == 1
// Inazuma Eleven 1, French cartridge (YEEF): docs/OVERLAYS-IE1.md, docs/modding/MATCH-AI.md ("IE1").
constexpr Table kFrench = {0x02197960u, 0x020C4B30u, 0x021662C0u, 0x02169B44u, 40,          66,
                           0x02169354u, 0x0216A600u, 0x021690F8u, 0x02168CD0u, 64, 61, 62, 60, 63,
                           0x02129AF4u, 0x0212A27Cu, 0x020E09E0u, 0x020C4E80u, 0x020C4D98u, false,       "0x02057e80",
                           0x1E85u,     "0x02054858",
                           {0x02106F64u, {{0, 0x02107A20u}, {}}},
                           {0x021680F8u, {{9, 0x021683C4u}, {0xB, 0x021684E8u}}},
                           {0x02167170u, {{7, 0x0216729Cu}, {9, 0x021674A8u}}},
                           0x02167814u, 0x02168294u, 0x02167194u, 0x021671FCu,
                           0x0210782Cu, 0x0210D140u, 0x0210D278u, 0x020C4FA0u, 0x020C9BC0u,
                           0x020CAC5Au, 0x020CACC4u, 0x020C7DC0u, 0x0210DA2Cu, 0x0210DAE0u,
                           0x0203F86Cu, 0x02107BC0u};
#elif NTR_BP_GAME == 3
// Inazuma Eleven 1, Japanese cartridge (YEEJ): docs/OVERLAYS-IE1.md ("The Japanese cartridge"). It has no kick
// routine apart from the play screen's press (0).
constexpr Table kFrench = {0u,          0x020FB630u, 0x02158100u, 0x0215A15Cu, 29,          51,
                           0x0215AC20u, 0x0215B2E8u, 0x0215A1C8u, 0x02159BF8u, 50, 47, 48, 46, -2,
                           0x0212DBB8u, 0x0212E12Cu, 0x020F5400u, 0x020F0920u, 0x020F0850u, true,        "0x020418d0",
                           0x1315u,     "0x0203e3e0",
                           {0x021083DCu, {{0, 0x02108CA4u}, {}}},
                           {0x02159808u, {{8, 0x02159AA4u}, {}}},
                           {0x02158818u, {{7, 0x02158938u}, {}}},
                           0x021591B0u, 0x0215999Cu, 0x02158DB4u, 0x02158E20u,
                           0u,          0x02109AD8u, 0x02109C20u, 0x020C8540u, 0x020CA0C4u,
                           0, 0, 0, 0, 0, 0, 0};
#else
// Inazuma Eleven 2, French cartridges (BEEF, BEBF): docs/OVERLAYS.md, docs/modding/MATCH-AI.md.
constexpr Table kFrench = {0x0219B920u, 0x020C44F0u, 0x02169240u, 0x0216CAC4u, 45,          71,
                           0x0216C2D4u, 0x0216D7E0u, 0x0216C0F8u, 0x0216BC90u, 69, 66, 67, 65, 68,
                           0x0212A908u, 0x0212B090u, 0x020E0300u, 0x020C4940u, 0x020C476Cu, true,        "0x020583a8",
                           0x1E81u,     "0x02054b90",
                           {0x021075F8u, {{0, 0x021080B4u}, {}}},
                           {0x0216B214u, {{9, 0x0216B4E0u}, {0xB, 0x0216B604u}}},
                           {0x0216A0F4u, {{7, 0x0216A220u}, {9, 0x0216A42Cu}}},
                           0x0216A924u, 0x0216B3B0u, 0x0216A118u, 0x0216A180u,
                           0x02107EC0u, 0x0210D79Cu, 0x0210D8D4u, 0x020C49A0u, 0x020C9300u,
                           0x020CA39Au, 0x020CA406u, 0x020C7500u, 0x0210E094u, 0x0210E148u,
                           0x0203FA38u, 0x02108218u};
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
constexpr uint32_t kStatePlay = 4, kStateLeaving = 5, kStatePenalty = 0xF, kStateGoal = 0x3D;
constexpr uint32_t kStepCells = 0x34;  // a penalty: "Choisir la zone où tirer!" / "à protéger!"
// Touch areas (their ids in the layout): "OK" and "back" of a confirmation, a duel's technique list, the
// time-out (the hand) and the shot at the goal ("T") of open play, "Retour au match" and "Revoir" after a
// goal, the five cells of a penalty.
constexpr int kAreaOk = 2, kAreaBack = 3, kAreaTechniques = 4;
constexpr int kAreaGo = 1, kAreaMenu = 2, kAreaFlee = 3;  // the placement and the time-out: « Début » or « Continuer », « Menu »
constexpr int kIntroInfo = 8, kIntroNext = 9;  // the teams: "Infos" and "Suite"
constexpr uint32_t kIntroShown = 4;            // their state once the players are in place
constexpr uint32_t kTouched = 0x4000;
constexpr int kOurs = 16;
#if NTR_BP_GAME == 3
constexpr uint32_t kPlaceFree = 8, kPlaceText = 6, kPlaceTextDone = 7,  // the placement: free, a message to read,
                   kPlaceReady = 0xFF;  // the match between two consoles: not mapped
constexpr int kAreaTimeout = 0xA, kAreaShoot = -1, kAreaGoalBack = 0xF, kAreaGoalReplay = 0xE, kCellFirst = 0x17,
              kCellLast = 0x1B;  // no "T"
constexpr int kSlots = 64;                  // of the roster
constexpr uint32_t kPlayerSize = 0x188;     // one of them
constexpr uint32_t kActionAt = 0x14;        // in a player's order: the action
constexpr uint32_t kCameraStep = 0xC;       // from one of the camera's two numbers to the other
constexpr uint32_t kPressedAt = 0x24, kPressedNow = 3;  // the play screen's touch: its state, the area it began on, the one under it
#else
constexpr uint32_t kPlaceFree = 9, kPlaceText = 7, kPlaceTextDone = 8,
                   kPlaceReady = 0xB;  // « Début » pressed, waiting for the other console
constexpr int kAreaTimeout = 0x10, kAreaShoot = 0x11, kAreaGoalReplay = 0x15, kAreaGoalBack = 0x16, kCellFirst = 0x1E, kCellLast = 0x22;
constexpr int kSlots = 32;
constexpr uint32_t kPlayersAt = 0x81F0, kActionAt = 0x1C, kCameraStep = 4, kPressedAt = 0x28, kPressedNow = 4;
#endif
constexpr uint8_t kOrderControlled = 0x0A;  // the game's action for the player the stylus drew a run for
constexpr uint8_t kOrderPenalty = 0x24;     // its action for the player who takes a penalty: he goes to the ball and shoots by himself

bool valid(uint32_t p) { return p >= 0x02000000u && p < 0x023F0000u; }

// --- State -----------------------------------------------------------------------------------

uint64_t g_frame = 0;
uint16_t g_last_buttons = 0;
uint32_t g_field_menu = 0;  // the field menu (FieldMenu_OnTouch's r0) and the frame it last ran
uint64_t g_field_seen = 0;

// The placement: the player being moved (his slot) and where to (world pixels), `left` frames to go.
struct Move {
    int player = -1, left = 0;
    double x = 0, y = 0;
};
Move g_move;
int g_placed = -1;  // R held: the player the direction moves
bool g_moving = false, g_placing = false;  // `g_placing`: our players can be moved now

// The match.
int g_selected = -1;     // the player the buttons move (his slot), -1: the module picks
int g_chase = 0;         // frames left of "go for the ball"
int g_still = 0;         // frames nobody has moved: a set piece waits for its kick (in play somebody always moves)
uint64_t g_last_places = 0;
uint32_t g_first_key = 0, g_first_state = 0;  // a duel's first page (its areas): on the others B goes back, as X does
uint64_t g_first_until = 0;                    // until then its areas are still being laid out, unless one is taken
bool g_marker = false;
bool g_marker_game = false;  // the game's own arrow is there already: over who has the ball
// The second way to play a match (button_play_second_way): the player is picked by himself, stops with the stick, the
// teammate a pass goes to is shown, and L stops the match to give everybody a run.
bool g_second = true;
int g_hand = 0;            // frames left of a choice made with X
uint32_t g_tried = 0;      // the players X has picked during it (bits)
int g_ran = -1;            // the player running where the stick points: he stops with it
int g_target = -1;         // the teammate a pass goes to
int g_target_x = 0, g_target_y = 0;
bool g_orders = false;     // L: the match waits for the orders
bool g_l_down = false;
uint64_t g_l_since = 0, g_steer_since = 0;
bool g_drawing = false;    // A held there: the run being drawn, its end, the last place given to the game
uint32_t g_drawn = 0;      // the players given a run during the orders (bits)
bool g_keep_runs = false;  // the orders just ended with something still held
double g_pen_x = 0, g_pen_y = 0, g_point_x = 0, g_point_y = 0;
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
uint64_t g_updated = 0;               // the last update of a screen of the match
constexpr uint64_t kStoppedFrames = 8;  // without one: « Quitter ? » (Start) is over the match, with its own keys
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
bool g_choosing = false;  // commands are up now: the last ones are remembered in g_choices_key
bool g_cursor = false, g_has_back = false, g_has_techniques = false, g_can_stop = false;
Area g_cursor_area{};
bool g_steered = false;     // a direction was held last frame (the cursor moves once a press)

// The commands the port's own display shows (button_play_show), all at once where a DS shows two a page: the
// commands and the techniques have the ids 0x27 to 0x2E. `g_want`: the one taken, until the game has its page up.
constexpr int kCommandFirst = 0x27, kCommandLast = 0x2E;
constexpr int kAreaKindFirst = 0x23, kAreaKindLast = 0x26;  // the power of a shot, 1 to 4
int g_shown[9] = {}, g_shown_count = 0;  // eight commands, and back when a block offers it
int g_focus = 0, g_want = 0, g_want_rest = 0;
int g_power = -1;  // the display also shows the confirmation: the power of the shot, 1 to 4, 0 when there is none; -1: not now
uint32_t g_want_state = 0;  // the choice it was taken in: never pressed in another one
uint64_t g_want_until = 0;

enum class Screen { None, Keyboard, Stylus, Field, Intro, Place, Stats, Play };
Screen g_screen = Screen::None;
uint32_t g_play_state = 0;
bool g_open_play = false;  // the ball in play: in the shoot-out the same number is the wait before a kick, and a kick there blocks the game
bool g_holding = false;  // our team has the ball
bool g_kicking = false;  // or is about to get it

void say(const char* text) { NTR_LOG("[buttons] f%llu %s\n", (unsigned long long)g_frame, text); }

uint32_t scenes() {
    if (!kFrench.scenes && !kFrench.scenes_ptr) return 0;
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
    int holder = -1;
    int receiver = -1;  // the player a kicked ball goes to
    int cx = 0, cy = 0;
};

// A match between two consoles, and this one plays its second team.
bool wireless() { return kFrench.wireless && rd8(at(kFrench.wireless)) != 0; }
bool second_team() { return wireless() && rd8(at(kFrench.away)) != 0; }

// The players by slot (0-15 one team, 16-31 the other; YEEJ: by index, the only number it knows). The ranks in the
// roster itself are not these: match_roster.h.
#if NTR_BP_GAME == 3
uint32_t player_at(int i) { return at(kFrench.roster) + kPlayerSize * uint32_t(i); }
uint32_t order_of(int i) { return player_at(i) + 0xE8u; }
#else
uint32_t player_at(int i) { return rd32(at(kFrench.roster) + kPlayersAt + 4 * uint32_t(i)); }
uint32_t order_of(int i) {
    const uint32_t e = player_at(i);
    return valid(e) ? rd32(e + 0xECu) : 0;
}
#endif

void read_field(Field& f) {
    for (int i = 0; i < kSlots; i++) {
        const uint32_t e = player_at(i);
        Player& p = f.p[i];
        if (!valid(e)) continue;
        p.order = order_of(i);
#if NTR_BP_GAME == 3
        // The place in the player itself; flags: 1 in the match, 0x20 our team, 0x80 the keeper.
        const uint32_t place = e + 0xC0u, flags = rd16(e + 0x17Cu);
        p.slot = !(flags & 1) ? kSlots : flags & 0x20 ? i % kOurs : kOurs + i % kOurs;
        p.keeper = flags & 0x80u;
#else
        const uint32_t place = rd32(e + 0xE8u);
        p.slot = rd16(e + 0xF4u);
        p.keeper = rd32(e + 0xF0u) & 0x80u;
#endif
        p.on = valid(place) && valid(p.order) && p.slot < kSlots;
        if (p.on) {
            p.x = int32_t(rd32(place)) / 4096.0;
            p.y = int32_t(rd32(place + 4)) / 4096.0;
            p.on = p.x != 0 || p.y != 0;  // a player of the roster who is not on the field
        }
    }
    // The ball names a slot.
    const auto player = [&](int slot) { return slot >= 0 && slot < kSlots && f.p[slot].on ? slot : -1; };
    const uint32_t ball = at(kFrench.ball);
    f.bx = int32_t(rd32(ball)) / 4096.0;
    f.by = int32_t(rd32(ball + 4)) / 4096.0;
    f.holder = player(int32_t(rd32(ball + 0x48u)));
    f.receiver = f.holder >= 0 ? -1 : player(int32_t(rd32(ball + 0x4Cu)));
    const uint32_t cam = at(kFrench.camera);
    const int a = int32_t(rd32(cam)), b = int32_t(rd32(cam + kCameraStep));
    f.cx = kFrench.camera_x_first ? a : b;
    f.cy = kFrench.camera_x_first ? b : a;
}

bool ours(const Field& f, int i) { return i >= 0 && f.p[i].on && (f.p[i].slot >= kOurs) == second_team(); }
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
        if (!f.p[i].on || ours(f, i)) continue;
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

// The teammate a pass of `h` goes to, -1: nobody that way. `before`: the one shown, kept when another is hardly better.
int pass_target(const Field& f, int h, double dx, double dy, bool aimed, int before) {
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
        if (i == before) score += 24;
        if (score > best) best = score, to = i;
    }
    return to;
}

void pass(const Field& f, int h, double dx, double dy, bool aimed) {
    const int to = pass_target(f, h, dx, dy, aimed, g_second ? g_target : -1);
    if (to < 0) {
        // Nobody that way. The ball in play, nothing happens; a set piece waits for this kick alone (up held at a
        // kick-off, where everybody is behind the ball): it goes to the teammate A alone gives.
        if (aimed && g_still >= 4) pass(f, h, 0, 0, false);
        return;
    }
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

// The placement: X brings our player nearest to the ball next to it ("Placez un joueur près du ballon"), Y takes
// him 56 pixels away ("trop près du ballon"). He goes there in a few steps, as when the stylus drags him: the game
// checks each of them, so he stops where it would stop him.
void place(const Field& f, bool away) {
    const int me = nearest_ours(f, f.bx, f.by, -1);
    if (me < 0) return;
    const Player& p = f.p[me];
    const double d = std::max(1.0, dist(p.x, p.y, f.bx, f.by));
    g_move = {me, 15, f.bx, f.by + 4};  // (16 was too far for a small match of IE2)
    if (away) {
        g_move.x = p.x + (p.x - f.bx) / d * 56;
        g_move.y = p.y + (p.y - f.by) / d * 56;
    }
    say(away ? "Y: placed away from the ball" : "X: placed next to the ball");
}

// R held at the placement: X picks our next player from left to right, then down the field.
void next_placed(const Field& f) {
    int next = -1, first = -1;
    const auto after = [&](int a, int b) {  // a comes after b
        const int ya = int(f.p[a].y) / 16, yb = int(f.p[b].y) / 16;
        return ya != yb ? ya > yb : f.p[a].x != f.p[b].x ? f.p[a].x > f.p[b].x : a > b;
    };
    for (int i = 0; i < kSlots; i++) {
        if (!ours(f, i) || keeper(f, i)) continue;
        if (first < 0 || after(first, i)) first = i;
        if (g_placed >= 0 && i != g_placed && after(i, g_placed) && (next < 0 || after(next, i))) next = i;
    }
    g_placed = next >= 0 ? next : first;
}

// A place of the field (world pixels) for a player held at the placement: the game puts his feet 12 pixels under
// the stylus.
void order_move(const Field& f, int player, double x, double y) {
    act(ButtonAct::Move, player, int32_t(std::lround(x)) - f.cx, int32_t(std::lround(y)) - 12 - f.cy);
}

// One step of him, through the game's routine for a player held by the stylus.
void step_move(const Field& f) {
    const Player& p = f.p[g_move.player];
    if (!p.on) {
        g_move = {};
        return;
    }
    const double x = p.x + (g_move.x - p.x) / g_move.left, y = p.y + (g_move.y - p.y) / g_move.left;
    order_move(f, g_move.player, x, y);
    if (--g_move.left == 0) g_move = {};
}

// --- Screens outside a match ------------------------------------------------------------------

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
    const uint32_t touch = call->args[0] + kPressedAt;
    for (uint32_t i = 0; i < 3; i++) g_pressed[i] = rd32(touch + 4 * i);
    wr32(touch, kPressedNow);
    wr32(touch + 4, g_aim);
    wr32(touch + 8, g_aim);
    return IE_HOOK_CONTINUE;
}

int light_after(IeHookCall* call, void*) {
    for (uint32_t i = 0; g_lit && i < 3; i++) wr32(call->args[0] + kPressedAt + 4 * i, g_pressed[i]);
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

// "Sortez votre stylet !": A counts as the end of a touch for the story's script.
int script_buttons_before(IeHookCall* call, void*) {
    if (g_screen == Screen::Stylus && (native_announce_clicked() || (call->args[1] & kA))) reinterpret_cast<Cpu*>(call->cpu)->r[1] |= kTouched;
    return IE_HOOK_CONTINUE;
}

// Before the update of a screen of the match: the action the buttons asked for, unless a dialogue
// has the screen (as the game's own touch handlers check).
int update_before(IeHookCall* call, void*) {
    g_updated = g_frame;
    if (g_act.kind == ButtonAct::None) return IE_HOOK_CONTINUE;
    const uint32_t play = call->args[0];
    const ButtonAct a = g_act;
    g_act = {};
    if (g_frame - g_act_frame > kActFrames || !valid(play) || rd32(at(kFrench.busy) + 4)) return IE_HOOK_CONTINUE;
    if (rd32(play) == at(kFrench.intro_class)) {
        if (a.kind != ButtonAct::Press || rd32(play + 8) != kIntroShown || rd32(play + 0x18u) || rd8(play + 0x23u)) return IE_HOOK_CONTINUE;
        const uint32_t area = rd32(play + 0x2Cu);
        wr32(play + 0x2Cu, uint32_t(a.v[0]));
        call_game(call, at(kFrench.intro_press), {play, 0, 0, 0, 0, 0});
        wr32(play + 0x2Cu, area);
        return IE_HOOK_CONTINUE;
    }
    const bool placing = rd32(play) == at(kFrench.place_class);
    if (a.kind != ButtonAct::Press && !(a.kind == ButtonAct::Move ? placing : is_play(rd32(play)))) return IE_HOOK_CONTINUE;
    const auto v = [&](int i) { return uint32_t(a.v[i]); };
    switch (a.kind) {
        case ButtonAct::Run: {
            if (v(0) >= uint32_t(kSlots)) break;
            const uint32_t order = order_of(a.v[0]);
            if (!valid(order)) break;
            // A run instead of it, and nobody ever takes the penalty: the match stays there for good.
            if (NTR_BP_GAME != 3 && rd8(order + kActionAt) == kOrderPenalty) break;  // (YEEJ: that action not read)
            if (wireless()) {
                // The host's game moves everybody: the run is asked for as the stylus does, a path of one place.
                // It goes with the packets, so not every frame.
                static uint64_t sent = 0;
                if (g_frame - sent < 6) break;
                sent = g_frame;
                const uint32_t slot = rd16(player_at(a.v[0]) + 0xF4u) & 0xFF, away = second_team();
                call_game(call, at(kFrench.order), {play, 1, away, slot, 0, 0});
                call_game(call, at(kFrench.order_at), {play, 2, away, v(1), v(2), slot});
                break;
            }
            wr32(order, v(1));
            wr32(order + 4, v(2));
            wr8(order + kActionAt, kOrderControlled);
            break;
        }
        case ButtonAct::Kick: {
            if (!kFrench.kick) {  // YEEJ: what a touch of the field does while the ball is ours
                call_game(call, at(kFrench.play.on[0].press), {play, v(0), v(1), 0, 0, 0});
                break;
            }
            const uint32_t done = call_game(call, at(kFrench.kick), {play, v(0), v(1), v(2), v(3), v(4)});
            if (!done) NTR_LOG("[buttons] f%llu kick refused by the game\n", (unsigned long long)g_frame);
            break;
        }
        case ButtonAct::Press:
            if (placing && a.v[2]) {  // the time is up and the game refuses the places: it starts with them
                call_game(call, at(kFrench.place_state), {play, kPlaceReady, 0, 0, 0, 0});
                break;
            }
            if (placing && rd32(play + 8) == kPlaceText) {
                call_game(call, at(kFrench.place_state), {play, kPlaceTextDone, 0, 0, 0, 0});
                break;
            }
            if (const uint32_t press = press_routine(play)) call_game(call, press, {play, v(0), v(1), 0, 0, 0});
            break;
        case ButtonAct::Aim:
            g_aim = v(0);
            g_aim_frame = g_frame;
            break;
        case ButtonAct::Move: {
            // +0x14: the player held, +0x10: the stylus is down (its handler sets both, and clears them after).
            if (v(0) >= uint32_t(kSlots) || rd32(play + 8) != kPlaceFree || rd8(play + 0x10u)) break;
            const uint32_t held = rd32(play + 0x14u);
            wr32(play + 0x14u, NTR_BP_GAME == 3 ? rd16(player_at(a.v[0]) + 0xF4u) : v(0));  // by his slot
            call_game(call, at(kFrench.place_move), {play, v(1), v(2), 0, 0, 0});
            wr32(play + 0x14u, held);
            break;
        }
        case ButtonAct::Path: {
            // +0x2C: the player whose run is drawn, -1 before its first place; +0x30 the one touched, +0x3C the stylus.
            // Without a place the game forgets his run.
            if (!kFrench.path || v(0) >= uint32_t(kSlots)) break;
            if (rd8(order_of(a.v[0]) + kActionAt) == kOrderPenalty) break;  // as for a run
            uint32_t kept[4];
            static constexpr uint32_t fields[4] = {0x2C, 0x30, 0x3C, 0x40};
            for (int i = 0; i < 4; i++) kept[i] = rd32(play + fields[i]);
            wr32(play + 0x2Cu, a.v[3] ? v(0) : ~0u);
            wr32(play + 0x30u, v(0));
            call_game(call, at(kFrench.path), {play, v(1), v(2), 0, 0, 0});
            for (int i = 0; i < 4; i++) wr32(play + fields[i], kept[i]);
            break;
        }
        case ButtonAct::Cell: call_game(call, at(kFrench.cell), {play, v(0), 0, 0, 0, 0}); break;
        default: break;
    }
    return IE_HOOK_CONTINUE;
}

// L held: the match waits, as it does for a dialogue.
int stops_after(IeHookCall* call, void*) {
    if (g_orders && !wireless() && g_screen == Screen::Play && call->args[0] == screen_of(kFrench.play_class, 1))
        reinterpret_cast<Cpu*>(call->cpu)->r[0] = 1;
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
    add(kFrench.script_buttons, IE_HOOK_PRE, script_buttons_before);
    add(kFrench.printer, IE_HOOK_REPLACE, printer_instead, &g_text_hook);
    if (g_text_hook >= 0) modhooks::set_enabled(g_text_hook, g_text_speed != 0);
    const struct {
        int overlay;
        uint32_t update;
    } screens[] = {{1, kFrench.play.update},
                   {kFrench.intro_overlay, kFrench.intro_update},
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
    if (kFrench.stops) {
        std::snprintf(light, sizeof light, "0x%08x", unsigned(kFrench.stops));
        add(light, IE_HOOK_POST, stops_after);
    }
}

void text_speed_set(int speed) {
    speed = std::clamp(speed, 0, 2);
    if (speed == g_text_speed) return;
    g_text_speed = speed;
    if (g_text_hook >= 0) modhooks::set_enabled(g_text_hook, speed != 0);
}

namespace {

// The choice made on the port's own display. The direction moves over its two columns, A or a click takes the
// command; the game's own button is pressed once it is there, after its list of techniques has turned to that page.
bool take_shown(const Area* all, int count, uint32_t state, uint16_t pressed, bool aimed, double dx, double dy) {
    if (g_want) {
        if (state != g_want_state || g_frame > g_want_until) g_want = 0;
        if (g_want_rest > 0) g_want_rest--;
        if (!g_want || g_want_rest > 0 || g_act.kind != ButtonAct::None) return g_shown_count > 0 || g_power >= 0;
        const Area* a = find_area(all, count, g_want);
        const Area* turn = !a && g_want >= kCommandFirst && g_want <= kCommandLast ? find_area(all, count, kAreaTechniques) : nullptr;
        if (const Area* now = a ? a : turn) act(ButtonAct::Press, now->cx(), now->cy());
        if (a) {
            char text[64];
            std::snprintf(text, sizeof text, "command %02x (the display)", unsigned(g_want));
            say(text);
            g_want = 0;
        } else {
            g_want_rest = 3;  // the areas of the new page are laid out in the next frames
        }
        return true;
    }
    if (g_power >= 0 && find_area(all, count, kAreaOk)) {  // left and right for the power, OK, back to the list
        if (aimed && !g_steered && g_power > 0 && std::fabs(dx) > 0.5) {
            const int next = std::clamp(g_power + (dx > 0 ? 1 : -1), 1, kAreaKindLast - kAreaKindFirst + 1);
            if (next != g_power) button_play_take(kAreaKindFirst + next - 1);
        }
        if (pressed & kA) button_play_take(kAreaOk);
        else if ((pressed & kB) && find_area(all, count, kAreaBack)) button_play_take(kAreaBack);
        return true;
    }
    // The game is already past the list the display last showed (pictures are skipped when it runs fast): its own buttons.
    for (int i = 0; i < count; i++)
        if (all[i].id == kAreaOk || (all[i].id >= kAreaKindFirst && all[i].id <= kAreaKindLast)) return false;
    if (!g_shown_count) return false;
    int at = 0;
    while (at < g_shown_count && g_shown[at] != g_focus) at++;
    if (at == g_shown_count) at = 0;
    if (aimed && !g_steered) {
        const int column = std::fabs(dx) > 0.5 ? (dx > 0 ? 1 : 0) : at % 2;
        const int row = at / 2 + (std::fabs(dy) > 0.5 ? (dy > 0 ? 1 : -1) : 0);
        const int next = row * 2 + column;
        if (row >= 0 && next < g_shown_count) at = next;
        else if (row >= 0 && row * 2 < g_shown_count) at = row * 2;  // a last row of one
    }
    if ((pressed & kX) && g_shown_count > 2) at = at < 2 ? 2 : 0;
    g_focus = g_shown[at];
    if (pressed & kA) button_play_take(g_focus);
    else if ((pressed & kB) && find_area(all, count, kAreaBack)) button_play_take(kAreaBack);
    return true;
}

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
    if (n == 0) return match && button_play_taking();  // between two pages of the display's choice: nothing else to press
    const Area* techniques = match ? find_area(list, n, kAreaTechniques) : nullptr;
    const Area* back = match ? find_area(list, n, kAreaBack) : nullptr;
    if (techniques && !g_first_key) g_first_state = state, g_first_until = g_frame + 10;
    if (techniques && g_frame < g_first_until) g_first_key = key;
    if (techniques && !back && key != g_first_key) back = techniques;  // the game's own arrow back is the same button
    // At the placement, « Début »: a small match has « Fuite » (kAreaFlee) before it.
    const Area* ok = find_area(list, n, match ? kAreaOk : kAreaGo);
    // After a goal: back to the match first, though the game lists the replay above it.
    if (match && state == kStateGoal) ok = find_area(list, n, kAreaGoalBack);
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
    if (match && take_shown(all, count, state, pressed, aimed, dx, dy)) {
        g_choices_key = key;
        g_choosing = true;
        g_has_back = back != nullptr;
        g_has_techniques = false;
        return true;
    }
    g_choices_key = key;
    g_choosing = true;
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
    g_has_techniques = techniques != nullptr && techniques != back;
    const Area* take = pressed & kA   ? chosen
                       : pressed & kB ? back
                       : pressed & kX ? techniques
                       : match && (pressed & kY) ? find_area(list, n, kAreaGoalReplay)
                                                 : nullptr;
    if (take) {
        g_first_until = 0;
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

// --- The second way: open play -----------------------------------------------------------------------

// Our player in the direction pushed, seen from `from` (-1: nobody).
int player_towards(const Field& f, int from, double dx, double dy) {
    int next = -1;
    double best = 1e9;
    for (int i = 0; i < kSlots; i++) {
        if (i == from || !ours(f, i) || keeper(f, i)) continue;
        const double vx = f.p[i].x - f.p[from].x, vy = f.p[i].y - f.p[from].y;
        const double along = vx * dx + vy * dy, across = std::fabs(vx * dy - vy * dx);
        if (along < 4 || across > along * 1.5) continue;
        if (along + 1.5 * across < best) best = along + 1.5 * across, next = i;
    }
    return next;
}

// Without the ball: our player who gets the first to the ball, a little ahead of a rival who runs with it. The one we
// have stays unless another is clearly better placed, much better while the stick moves him, and after X.
void pick_defender(const Field& f, bool aimed) {
    if (ours(f, f.receiver)) {  // the ball flies to him
        g_selected = f.receiver;
        g_hand = 0;
        return;
    }
    if (g_hand > 0) g_hand--;
    else g_tried = 0;
    double x = f.bx, y = f.by, gx, gy;
    if (f.holder >= 0 && goal(f, gx, gy)) y += gy > y ? -20 : 20;  // towards our goal
    const int best = nearest_ours(f, x, y, -1), me = g_selected;
    if (best < 0 || best == me) return;
    if (ours(f, me) && !keeper(f, me)) {
        const double gain = dist(f.p[me].x, f.p[me].y, x, y) - dist(f.p[best].x, f.p[best].y, x, y);
        if (g_hand > 0 || gain < (aimed ? 110 : 24)) return;
    }
    g_selected = best;
}

// L held (or tapped, then tapped again): the match waits. The direction goes from one of our players to another; with A
// held it draws the run of that one, as the stylus does, and the game shows it; B forgets it.
void orders_input(const Field& f, uint16_t buttons, uint16_t pressed, bool aimed, double dx, double dy, uint16_t& view) {
    int& me = g_selected;
    if (!ours(f, me) || keeper(f, me)) me = nearest_ours(f, f.bx, f.by, -1);
    if (me < 0) return;
    const bool ready = g_act.kind == ButtonAct::None;
    const auto place = [&](double x, double y, bool first) {
        act(ButtonAct::Path, me, int32_t(std::lround(x)) - f.cx, int32_t(std::lround(y)) - f.cy, !first);
        g_point_x = x, g_point_y = y;
    };
    if ((pressed & kA) && !g_drawing) {
        g_drawing = true;
        g_drawn |= 1u << (me & 31);
        g_pen_x = f.p[me].x, g_pen_y = f.p[me].y;
        place(g_pen_x, g_pen_y, true);
    } else if (g_drawing) {
        const double step = dist(g_pen_x, g_pen_y, g_point_x, g_point_y);
        if (!(buttons & kA)) {
            if (!ready) return;  // the last place waits for the one before it
            if (step >= 6) {
                place(g_pen_x, g_pen_y, false);
                return;  // counted once the game has it
            }
            g_drawing = false;
#if NTR_BP_GAME != 3
            char text[48];
            std::snprintf(text, sizeof text, "run of %d drawn: %d places", f.p[me].slot, rd8(order_of(me) + 0x85u));
            say(text);
#endif
        } else if (aimed) {
            g_pen_x += dx * 3, g_pen_y += dy * 3;
            if (step >= 22 && ready) place(g_pen_x, g_pen_y, false);
        }
    } else if (pressed & kB) {
        place(f.p[me].x, f.p[me].y, true);
    } else if (aimed) {
        // One player a push, then one every 12 frames.
        if (!g_steered) g_steer_since = g_frame;
        const uint64_t held = g_frame - g_steer_since;
        if (held == 0 || (held >= 24 && held % 12 == 0))
            if (const int next = player_towards(f, me, dx, dy); next >= 0) me = next;
    }
    // The view follows: the game moves it with the D-pad.
    const double x = (g_drawing ? g_pen_x : f.p[me].x) - f.cx, y = (g_drawing ? g_pen_y : f.p[me].y) - f.cy;
    if (x < 40) view |= kLeft;
    if (x > 216) view |= kRight;
    if (y < 48) view |= kUp;
    if (y > 152) view |= kDown;
}

void open_play(const Field& f, uint16_t& buttons, uint16_t pressed, int kicker, bool aimed, double dx, double dy) {
    Area areas[kMaxAreas];
    const int count = read_areas(areas);
    const Area* timeout = find_area(areas, count, kAreaTimeout);
    g_can_stop = timeout != nullptr;
    const uint16_t held = buttons;
    const bool look = held & kY, l = held & kL;
    buttons &= uint16_t(~(kA | kB | kX | kY | (kFrench.path ? kL : 0) | (look ? 0 : kDpad)));
    if (g_can_stop) buttons &= uint16_t(~kSelect);

    // L: held as long as the orders last, or a tap to begin and a tap to end.
    const bool was = g_orders;
    if (kFrench.path && l && !g_l_down) {
        g_orders = !g_orders;
        g_l_since = g_frame;
    } else if (g_orders && !l && g_l_down && g_frame - g_l_since > 15) {
        g_orders = false;
    }
    g_l_down = l;
    if (g_orders != was) {
        say(g_orders ? "L: orders, the match waits" : "L: the match goes on");
        const bool unfinished = !g_orders && g_drawing && ours(f, g_selected) && g_act.kind == ButtonAct::None &&
                                dist(g_pen_x, g_pen_y, g_point_x, g_point_y) >= 6;
        g_drawing = false;
        if (g_orders) g_drawn = 0;
        else g_keep_runs = g_drawn != 0;
        if (unfinished)  // L let go before A: the end of the run
            act(ButtonAct::Path, g_selected, int32_t(std::lround(g_pen_x)) - f.cx, int32_t(std::lround(g_pen_y)) - f.cy, true);
        g_ran = -1;
        g_hand = 0;
        if (g_orders && (g_act.kind == ButtonAct::Run)) g_act = {};
    }
    if (g_orders) {
        uint16_t view = 0;
        orders_input(f, held, pressed, aimed, dx, dy, view);
        buttons = uint16_t((buttons & ~kDpad) | view);
        return;
    }

    if (g_holding) g_selected = f.holder;
    else pick_defender(f, aimed);
    const int me = g_selected;
    const bool set_piece = g_still >= 4;  // the game waits for the kick's target: no run order then
    if (kicker >= 0) {
        g_target = pass_target(f, kicker, dx, dy, aimed && !look, g_target);
        if (g_target < 0 && set_piece) g_target = pass_target(f, kicker, 0, 0, false, -1);
    }
    if (kicker >= 0 && (pressed & kA)) {
        pass(f, kicker, dx, dy, aimed && !look);
        g_ran = -1;
        return;
    }
    if (kicker >= 0 && (pressed & kB)) {
        if (const Area* t = find_area(areas, count, kAreaShoot)) {  // the game's own button ("T")
            act(ButtonAct::Press, t->cx(), t->cy());
            say("B: shot (the game's button)");
        } else {
            shoot(f, kicker);
        }
        g_ran = -1;
        return;
    }
    if (timeout && (pressed & kSelect)) {
        act(ButtonAct::Press, timeout->cx(), timeout->cy());
        say("Select: time-out");
        return;
    }
    if (kicker < 0 && (pressed & kX) && me >= 0) {
        int next = aimed ? player_towards(f, me, dx, dy) : -1;
        if (next < 0) {  // the next one nearest to the ball, four of them in turn
            g_tried |= 1u << (me & 31);
            double best = 1e9;
            int n = 0;
            for (uint32_t bits = g_tried; bits; bits &= bits - 1) n++;
            if (n >= 4) g_tried = 1u << (me & 31);
            for (int i = 0; i < kSlots; i++) {
                if (!ours(f, i) || keeper(f, i) || (g_tried >> (i & 31) & 1)) continue;
                const double d = dist(f.p[i].x, f.p[i].y, f.bx, f.by);
                if (d < best) best = d, next = i;
            }
        }
        if (next >= 0) g_selected = next;
        g_hand = 150;
        g_ran = -1;
        return;
    }
    const bool free_act = g_act.kind == ButtonAct::None || g_act.kind == ButtonAct::Run;
    // What was held to draw a run does not replace it as the match goes on: let go first.
    if (!aimed && !(held & kA)) g_keep_runs = false;
    if (me < 0 || set_piece || look || !free_act || (g_keep_runs && (g_drawn >> (me & 31) & 1))) return;
    // A ball in the air comes to him: he goes for it by himself, the stick only aims his pass.
    if (!g_holding && me == f.receiver) return;
    if (aimed) {
        order_run(f, me, f.p[me].x + dx * 48, f.p[me].y + dy * 48);
        g_ran = me;
    } else if (!g_holding && (held & kA)) {  // as long as A is held
        order_run(f, me, f.bx, f.by);
        g_ran = me;
    } else if (g_ran == me) {
        order_run(f, me, f.p[me].x, f.p[me].y);  // he stops with the stick
        g_ran = -1;
    }
}

// Where everybody is, in one number: the same twice in a row when nobody moves.
uint64_t places_of(const Field& f) {
    auto sixteenths = [](double v) { return uint64_t(int64_t(v * 16)); };
    uint64_t places = sixteenths(f.bx) * 31 + sixteenths(f.by);
    for (const Player& p : f.p)
        if (p.on) places = places * 1000003 + sixteenths(p.x) * 31 + sixteenths(p.y);
    return places;
}

void match_input(uint16_t& buttons, uint16_t pressed, float sx, float sy, uint32_t play) {
    Field f;
    read_field(f);
    const uint32_t state = rd32(play + 8);
    g_play_state = state;
    if (state != g_first_state) g_first_key = 0;
    g_open_play = state == kStatePlay && rd32(play) == at(kFrench.play_class);
    g_holding = ours(f, f.holder);
    // Our player with the ball, or about to get it: the game takes his next kick before the ball is there.
    const int kicker = g_holding ? f.holder : ours(f, f.receiver) ? f.receiver : -1;
    g_kicking = kicker >= 0;
    const uint64_t places = places_of(f);
    g_still = places == g_last_places ? g_still + 1 : 0;
    g_last_places = places;
    g_target = g_second && g_open_play && g_kicking ? g_target : -1;
    if (!g_open_play) g_orders = g_drawing = false, g_ran = -1, g_l_down = buttons & kL;
    const bool second = g_second && g_open_play;
    double dx = 0, dy = 0;
    const bool aimed = direction(buttons, sx, sy, dx, dy);
    if (second) open_play(f, buttons, pressed, kicker, aimed, dx, dy);
    // The player the buttons move: ours with the ball, else the one chosen (X), else our field
    // player nearest to the ball.
    if (g_holding && !second) g_selected = f.holder;
    if (!ours(f, g_selected) || (keeper(f, g_selected) && !g_holding && g_selected != f.receiver)) g_selected = nearest_ours(f, f.bx, f.by, -1);
    const int me = g_selected;
    g_marker = false;
    // The bottom screen fades to black around the actions shown in 3D: no marker then.
    const uint16_t bright = rd16(rd16(0x04000304u) & 0x8000u ? 0x0400106Cu : 0x0400006Cu);
    const bool dark = bright >> 14 == 2 && (bright & 31) >= 8;
    if (me >= 0 && g_open_play && !dark) {
        g_marker = true;
        g_marker_game = me == f.holder;
        g_marker_x = int(f.p[me].x - f.cx);
        g_marker_y = int(f.p[me].y - f.cy);
        if (g_target >= 0) {
            g_target_x = int(f.p[g_target].x - f.cx);
            g_target_y = int(f.p[g_target].y - f.cy);
        }
    } else {
        g_target = -1;
    }
    static const bool trace = std::getenv("NTR_BUTTON_LOG") != nullptr;  // every frame of a match (measures)
    if (trace && me >= 0) {
        NTR_LOG("[buttons] f%llu state %u holder %d me %d at %.1f,%.1f dir %+.2f,%+.2f order %u\n",
                (unsigned long long)g_frame, unsigned(state), f.holder, me, f.p[me].x, f.p[me].y, dx, dy,
                unsigned(rd8(f.p[me].order + kActionAt)));
    }
    if (second) {
        g_steered = aimed;
        return;
    }
    bool a_goes_on = false;  // A is for the game too: a dialogue of the story over the match (half time)
    {
        if (g_open_play) {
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
        } else if (state != kStatePlay && !choose(pressed, aimed, dx, dy, play)) {
            // a line of text over the field outside play ("Tir adverse! Que faire?") waits for a press anywhere
            a_goes_on = true;
            if (pressed & kA) {
                act(ButtonAct::Press, 128, 96);
                char text[48];
                std::snprintf(text, sizeof text, "A: goes on (state %u)", unsigned(state));
                say(text);
            }
        }
    }
    g_steered = aimed;
    // The buttons are the module's during a match (there the game uses the D-pad and A B X Y to move the
    // view: Y held gives it the D-pad). Start, L and R stay the game's: L or R held for a second starts
    // the burning phase ("Frénésie").
    const bool look = buttons & kY;
    buttons &= uint16_t(~((a_goes_on ? 0 : kA) | kB | kX | kY | (look ? 0 : kDpad)));
    if (g_can_stop) buttons &= uint16_t(~kSelect);
}

// The placement and the time-out ("Temps mort"): the cursor on their buttons, and our players moved.
void place_input(uint16_t& buttons, uint16_t pressed, float sx, float sy, uint32_t obj) {
    double dx, dy;
    const bool placing = rd32(obj) == at(kFrench.place_class), free = placing && rd32(obj + 8) == kPlaceFree;
    const bool quiet = !rd32(at(kFrench.busy) + 4);  // no dialogue has the screen
    const bool aimed = direction(buttons, sx, sy, dx, dy), look = buttons & kL;
    g_placing = free && quiet;
    if (free && quiet && (buttons & kR)) {
        // R held: the direction moves one of our players, X picks another one.
        Field f;
        read_field(f);
        if (!ours(f, g_placed)) g_placed = nearest_ours(f, f.bx, f.by, -1);
        if (pressed & kX) next_placed(f);
        g_moving = g_placed >= 0;
        if (g_moving) {
            const Player& p = f.p[g_placed];
            g_marker = true, g_marker_game = false;
            g_marker_x = int(p.x - f.cx);
            g_marker_y = int(p.y - f.cy);
            if (aimed) order_move(f, g_placed, p.x + dx * 2, p.y + dy * 2);
        }
        g_move = {};
        g_choices_key = 0;
        buttons &= uint16_t(~(kA | kB | kX | kY | kR | kDpad));
        if (g_moving) {  // the view follows him: the game moves it with the D-pad
            if (g_marker_x < 48) buttons |= kLeft;
            if (g_marker_x > 208) buttons |= kRight;
            if (g_marker_y < 48) buttons |= kUp;
            if (g_marker_y > 144) buttons |= kDown;
        }
        g_steered = aimed;
        return;
    }
    if (press_routine(obj) && quiet && choose(pressed, aimed && !look, dx, dy, obj)) {
        buttons &= uint16_t(~(kA | kB | kL | (look ? 0 : kDpad)));
    } else if (placing && quiet && rd32(obj + 8) == kPlaceText && (pressed & kA)) {
        act(ButtonAct::Press, 128, 96);
        say("A: goes on (placement)");
    }
    g_steered = aimed && !look;
    if (free && quiet && (pressed & (kX | kY))) {
        Field f;
        read_field(f);
        place(f, pressed & kY);
    }
    if (!free) g_move = {};
    if (g_move.left > 0 && g_act.kind == ButtonAct::None) {
        Field f;
        read_field(f);
        step_move(f);
    }
    if (free) buttons &= uint16_t(~(kX | kY));  // the game's own: they move the view, as the D-pad
}

}  // namespace

void button_play_stop() {
    uint16_t none = 0;
    g_orders = false;
    button_play_input(none, true, 0, 0);  // as when the stylus takes over: nothing of ours goes on
    g_aim = 0;
    g_selected = g_placed = -1;
    g_last_buttons = 0;
    g_first_key = 0;
}

bool button_play_input(uint16_t& buttons, bool touching, float stick_x, float stick_y) {
    g_frame++;
    const uint16_t pressed = uint16_t(buttons & ~g_last_buttons);
    g_last_buttons = buttons;
    const uint16_t before = buttons;
    g_screen = Screen::None;
    g_marker = g_cursor = g_choosing = g_has_back = g_has_techniques = g_can_stop = g_moving = false;
    if (g_act.kind != ButtonAct::None && g_frame - g_act_frame > kActFrames) g_act = {};
    if (touching) {  // the player's own stylus wins
        g_act = {};
        g_move = {};
        g_chase = 0;
        g_want = 0;
        g_drawing = false;
        g_ran = g_target = -1;
        if (!g_orders) return false;
        g_screen = Screen::Play;  // the orders go on: the stylus draws the runs
        const bool l = buttons & kL;
        if ((l && !g_l_down) || (!l && g_l_down && g_frame - g_l_since > 15)) g_orders = false;
        g_l_down = l;
        buttons &= uint16_t(~kL);
        return buttons != before;
    }
    uint32_t obj;
    if ((obj = screen_of(kFrench.play_class, 1)) != 0 || (obj = screen_of(kFrench.shootout_class, 1)) != 0) {
        g_move = {};
        if (rd32(obj) == at(kFrench.play_class) && g_frame - g_updated > kStoppedFrames) {
            g_act = {};
            return false;
        }
        g_screen = Screen::Play;
        match_input(buttons, pressed, stick_x, stick_y, obj);
        return buttons != before;
    }
    g_chase = 0;
    g_orders = g_drawing = false;
    g_l_down = buttons & kL;  // held since before the match: not a tap
    g_selected = g_ran = g_target = -1;
    if (g_act.kind != ButtonAct::Press && g_act.kind != ButtonAct::Move) g_act = {};
    if (keyboard()) {
        g_screen = Screen::Keyboard;  // the game's own: the D-pad picks the key, A types it, B erases, Start ends
    } else if (overlay_at(at(kFrench.bottom_area)) == kFrench.stylus_overlay) {
        g_screen = Screen::Stylus;
        if (pressed & kA) say("A: the stylus screen");
    } else if ((obj = screen_of(kFrench.intro_class, kFrench.intro_overlay)) != 0) {
        // While the players come in (+0xC: the page shown, 0 then) the game takes A itself; not after.
        g_screen = Screen::Intro;
        if ((pressed & (kA | kX)) && rd32(obj + 0xCu) && !native_prematch_open()) {
            act(ButtonAct::Press, pressed & kA ? kIntroNext : kIntroInfo);
            say(pressed & kA ? "A: Suite (the teams)" : "X: Infos (the teams)");
        }
    } else if (screen_of(kFrench.stats_class, kFrench.stats_overlay)) {
        // The game goes on with B, which nothing on the screen says: A does it too. (YEEJ takes A itself, with
        // the D-pad for the scorers' lists.)
        g_screen = Screen::Stats;
        if (NTR_BP_GAME != 3 && (buttons & kA)) buttons = uint16_t((buttons & ~kA) | kB);
        if (pressed & kA) say("A: Continuer (statistics)");
    } else if ((obj = screen_of(kFrench.place_class, kFrench.place_overlay)) != 0 ||
               (obj = screen_of(kFrench.timeout_class, kFrench.timeout_overlay)) != 0) {
        g_screen = Screen::Place;
        place_input(buttons, pressed, stick_x, stick_y, obj);
    } else if (g_field_menu && g_frame - g_field_seen <= 2) {
        // The game opens the bag with X (its icon gives the same key when it is touched): Select does it too.
        g_screen = Screen::Field;
        if (buttons & kSelect) buttons = uint16_t((buttons & ~kSelect) | kX);
        if (pressed & kSelect) say("Select: the bag");
    }
    if (g_screen != Screen::Place) {
        g_choices_key = 0;
        g_move = {};
        g_placed = -1;
    }
    return buttons != before;
}

// --- A match between two consoles: who the match waits for -----------------------------------------
//
// The cartridge waits without limit for each player's answer. versus.cpp counts the time of each, with what
// follows: what the match waits for on this console, and the answer given when the time is up.

namespace {

uint64_t g_wait_places = 0;
int g_wait_still = 0;

// What this console has said last, and what the other one has.
uint32_t said(bool other) {
    const uint32_t console = second_team() != other ? 1 : 0;  // the host plays the first team
    return at(kFrench.said) + 0xF0u * console;
}

// The steps of a choice once it is made, the player may still take it back; the step after it shows « OK ».
bool choice_made(uint32_t state, uint32_t step) {
    return (state == 0xB && step == 0xD) || (state == 0xD && step == 0x25) || (state == kStatePenalty && step == 0x35) ||
           (state == 0x11 && step == 0x3C) || (state == 0x13 && step == 0x4A);
}

// The commands a player could take now (a duel, a shot, after a goal), the best first.
int commands(uint32_t play, Area (&out)[kMaxAreas]) {
    Area all[kMaxAreas];
    const int count = read_areas(all);
    const bool cells = rd32(play + 8) == kStatePenalty && rd32(play + 0xCu) == kStepCells;
    int n = 0;
    for (int i = 0; i < count; i++) {
        const int id = all[i].id;
        const bool cell = id >= kCellFirst && id <= kCellLast;
        if (cells ? cell : !cell && id != 1 && id != kAreaTimeout && id != kAreaShoot) out[n++] = all[i];
    }
    const auto rank = [](const Area& a) {
        return a.id == kAreaOk || a.id == kAreaGoalBack ? -1 : a.cx() + 4 * a.cy() + (a.id == kAreaTechniques || a.id == kAreaBack ? 2000 : 0);
    };
    std::sort(out, out + n, [&](const Area& a, const Area& b) { return rank(a) < rank(b); });
    return n;
}

}  // namespace

MatchWait button_play_wait(MatchWait before) {
    if (!wireless()) return MatchWait::None;
    const bool stopped = before == MatchWait::Place || before == MatchWait::PlaceReady || before == MatchWait::Timeout ||
                         before == MatchWait::TimeoutReady || before == MatchWait::Menu;
    uint32_t obj;
    if ((obj = screen_of(kFrench.place_class, kFrench.place_overlay)) != 0) {
        const uint32_t state = rd32(obj + 8);
        return state == kPlaceFree || state == kPlaceText ? MatchWait::Place : state < kPlaceFree ? before : MatchWait::PlaceReady;
    }
    if ((obj = screen_of(kFrench.timeout_class, kFrench.timeout_overlay)) != 0) {
        const uint32_t state = rd32(obj + 8);
        return state == 7 ? MatchWait::Timeout : state < 7 ? before : MatchWait::TimeoutReady;
    }
    if ((obj = screen_of(kFrench.stats_class, kFrench.stats_overlay)) != 0)
        return rd32(obj + 8) >= 7 ? MatchWait::PauseReady : MatchWait::Pause;
    const uint32_t bottom = rd32(scenes() + 0x80u);  // the overlay of the order stays loaded during the shots
    if (valid(bottom) && overlay_at(rd32(bottom)) == kFrench.order_overlay) return MatchWait::Order;
    if ((obj = screen_of(kFrench.play_class, 1)) != 0 || (obj = screen_of(kFrench.shootout_class, 1)) != 0) {
        const uint32_t state = rd32(obj + 8), step = rd32(obj + 0xCu);
        if (rd32(at(kFrench.busy) + 4)) return MatchWait::None;
        if (state == kStatePlay) {
            if (rd32(obj) != at(kFrench.play_class)) return MatchWait::None;  // before a kick of the shoot-out
            Field f;
            read_field(f);
            const uint64_t places = places_of(f);
            g_wait_still = places == g_wait_places ? g_wait_still + 1 : 0;
            g_wait_places = places;
            if (g_wait_still < 60) return MatchWait::None;
            return ours(f, f.holder) || ours(f, f.receiver) ? MatchWait::Kick : MatchWait::KickTheirs;
        }
        if (choice_made(state, step)) return MatchWait::ChoiceMade;
        Area list[kMaxAreas];
        return commands(obj, list) ? MatchWait::Choice : MatchWait::Text;
    }
    return stopped && valid(bottom) && overlay_at(rd32(bottom)) != 1 ? MatchWait::Menu : MatchWait::None;
}

bool button_play_other_ready(MatchWait wait) {
    const uint32_t me = said(false), them = said(true);
    if (rd8(me + 2) != rd8(them + 2)) return false;
    const uint8_t state = rd8(them + 3);
    switch (wait) {
        case MatchWait::Place: case MatchWait::PlaceReady: return state >= 0xA;
        case MatchWait::Timeout: case MatchWait::TimeoutReady: return state >= 9;
        case MatchWait::Pause: case MatchWait::PauseReady: return state >= 7;
        default: return false;
    }
}

uint16_t button_play_answer(MatchWait wait, int tries) {
    uint32_t obj;
    Field f;
    char text[64];
    std::snprintf(text, sizeof text, "the time is up: wait %d, try %d", int(wait), tries);
    say(text);
    switch (wait) {
        case MatchWait::Place: {
            obj = screen_of(kFrench.place_class, kFrench.place_overlay);
            if (!obj) break;
            if (rd32(obj + 8) == kPlaceText || tries >= 5) {
                act(ButtonAct::Press, 128, 96, tries >= 5);
                break;
            }
            read_field(f);
            if (tries == 1 || tries == 3) {
                place(f, tries == 3);
                break;
            }
            [[fallthrough]];
        }
        case MatchWait::Timeout: {
            Area all[kMaxAreas];
            const int count = read_areas(all);
            if (const Area* go = find_area(all, count, 1)) act(ButtonAct::Press, go->cx(), go->cy());
            break;
        }
        case MatchWait::Kick: {
            read_field(f);
            const int kicker = ours(f, f.holder) ? f.holder : f.receiver;
            if (!ours(f, kicker)) break;
            if (tries % 2 == 0) {
                pass(f, kicker, 0, 0, false);
                break;
            }
            int mates[kSlots], n = 0;  // refused: someone else, the nearest first
            for (int i = 0; i < kSlots; i++)
                if (i != kicker && ours(f, i)) mates[n++] = i;
            const auto far = [&](int i) { return dist(f.p[i].x, f.p[i].y, f.p[kicker].x, f.p[kicker].y); };
            std::sort(mates, mates + n, [&](int a, int b) { return far(a) < far(b); });
            if (n) order_kick(f, f.p[mates[tries / 2 % n]].x, f.p[mates[tries / 2 % n]].y, false);
            break;
        }
        case MatchWait::Choice: {
            if (!(obj = screen_of(kFrench.play_class, 1)) && !(obj = screen_of(kFrench.shootout_class, 1))) break;
            Area list[kMaxAreas];
            const int n = commands(obj, list);
            if (!n) break;
            if (list[0].id >= kCellFirst && list[0].id <= kCellLast) {
                static std::minstd_rand rand{std::random_device{}()};
                act(ButtonAct::Cell, list[rand() % unsigned(n)].id);
            } else {
                act(ButtonAct::Press, list[tries % n].cx(), list[tries % n].cy());
            }
            break;
        }
        case MatchWait::Text: act(ButtonAct::Press, 128, 96); break;
        case MatchWait::Pause: case MatchWait::Menu: return kB;
        case MatchWait::Order: return tries % 2 ? uint16_t(IE_BUTTON_START) : kA;
        default: break;
    }
    return 0;
}

void button_play_show(const int* areas, int n) {
    n = std::clamp(n, 0, int(std::size(g_shown)));
    if (n != g_shown_count || !std::equal(areas, areas + n, g_shown)) g_focus = 0;
    std::copy(areas, areas + n, g_shown);
    g_shown_count = n;
}

int button_play_focus() { return g_shown_count ? (g_focus ? g_focus : g_shown[0]) : 0; }

void button_play_confirm(int power) { g_power = power; }

void button_play_take(int area) {
    if (std::find(g_shown, g_shown + g_shown_count, area) != g_shown + g_shown_count) g_focus = area;
    g_want = area;
    g_want_state = g_play_state;
    g_want_until = g_frame + 60;
    g_want_rest = 0;
    g_first_until = 0;
    if (!area) g_first_key = 0;  // a state was loaded: its page is not the one before
}

bool button_play_taking() { return g_want != 0 && g_play_state == g_want_state && g_frame <= g_want_until; }

int button_play_match_areas(int* out, int max) {
    Area all[kMaxAreas];
    const int count = read_areas(all);
    int n = 0;
    for (int i = 0; i < count && n < max; i++) out[n++] = all[i].id;
    return n;
}

bool button_play_field_button(int which, int out[4]) {
    Area all[kMaxAreas];
    static constexpr int ids[] = {kAreaTimeout, kAreaShoot, kAreaGo, kAreaMenu, kAreaGoalReplay, kAreaGoalBack, kAreaFlee};
    const Area* a = which >= 0 && which < int(std::size(ids)) ? find_area(all, read_areas(all), ids[which]) : nullptr;
    if (!a) return false;
    out[0] = a->x0, out[1] = a->y0, out[2] = a->x1, out[3] = a->y1;
    return true;
}

int button_play_placed() { return g_moving ? g_placed : -1; }

void button_play_wait_tick() {  // a player on his way to the ball (button_play_answer), when the buttons are not on
    if (g_move.left <= 0 || g_act.kind != ButtonAct::None || !screen_of(kFrench.place_class, kFrench.place_overlay)) return;
    Field f;
    read_field(f);
    step_move(f);
}

// The hints' texts, listed for tools/ui_lang.py: the interface translates them (L()) when it draws them.
[[maybe_unused]] constexpr const char* kHintTexts[][2] = {  // ui_lang: en=2
    {"keyboard", "Type"},        {"continue", "Continue"},  {"intro", "Next"},
    {"near", "Next to the ball"}, {"away", "Away from the ball"}, {"pass", "Pass"},
    {"shoot", "Shoot"},          {"chase", "Go for the ball"}, {"switch", "Switch player"},
    {"timeout", "Time-out"},      {"choose", "Choose"},     {"back", "Back"},
    {"techniques", "Techniques"}, {"replay", "Replay"},     {"move", "Move a player"},
    {"info", "Team info"},       {"orders", "Orders"},      {"draw", "Path"},
    {"erase", "Erase"},          {"match", "Play"},
};

int button_play_hints(ButtonHint* out, int max) {
    int n = 0;
    auto hint = [&](const char* b, const char* t) {
        if (n < max) out[n++] = {b, t};
    };
    switch (g_screen) {
        case Screen::Keyboard: hint("A", "Type"); break;
        case Screen::Stylus:
            if (!native_announce_waits()) hint("A", "Continue");
            break;
        case Screen::Intro: hint("A", "Next"); hint("X", "Team info"); break;
        case Screen::Stats: hint("A", "Continue"); break;
        case Screen::Place:
            if (g_moving) {
                hint("X", "Switch player");
                break;
            }
            hint("A", g_choices_key ? "Choose" : "Continue");
            if (!g_placing) break;
            hint("X", "Next to the ball");
            hint("Y", "Away from the ball");
            hint("R", "Move a player");
            break;
        case Screen::Play:
            if (g_orders) {
                hint("A", "Path");
                hint("B", "Erase");
                hint("L", "Play");
            } else if (g_open_play) {
                if (g_kicking) {
                    hint("A", "Pass");
                    hint("B", "Shoot");
                } else {
                    hint("A", "Go for the ball");
                    hint("X", "Switch player");
                }
                if (g_second && kFrench.path) hint("L", "Orders");
                if (g_can_stop) hint("SELECT", "Time-out");
            } else if (g_choosing && g_play_state != kStateLeaving) {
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
    if (!g_marker || g_marker_game) return false;
    x = g_marker_x;
    y = g_marker_y;
    return x >= -8 && x < 264 && y >= -8 && y < 200;
}

bool button_play_target(int& x, int& y) {
    if (g_target < 0 || !g_marker) return false;
    x = g_target_x;
    y = g_target_y;
    return x >= -8 && x < 264 && y >= -8 && y < 200;
}

void button_play_second_way(bool on) {
    if (on != g_second) g_orders = g_drawing = false, g_ran = g_target = -1;
    g_second = on;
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

bool button_play_commands(int& x0, int& y0, int& x1, int& y1) {
    const uint32_t play = screen_of(kFrench.play_class, 1);
    // The placement and the time-out: « Fuite », « Début » or « Continuer », « Menu ».
    const bool place = !play && (screen_of(kFrench.place_class, kFrench.place_overlay) || screen_of(kFrench.timeout_class, kFrench.timeout_overlay));
    if (!place && (!play || rd32(play + 8) == kStatePlay)) return false;
    Area all[kMaxAreas];
    const int count = read_areas(all);
    x0 = 256, y0 = 192, x1 = y1 = 0;
    for (int i = 0; i < count; i++) {
        const Area& a = all[i];
        if (place ? a.id < kAreaGo || a.id > kAreaFlee
                  : a.id == 1 || a.id == kAreaTimeout || a.id == kAreaShoot || (a.id >= kCellFirst && a.id <= kCellLast)) continue;
        x0 = std::min(x0, std::max(a.x0, 0));
        y0 = std::min(y0, std::max(a.y0, 0));
        x1 = std::max(x1, std::min(a.x1, 255) + 1);
        y1 = std::max(y1, std::min(a.y1, 191) + 1);
    }
    return x1 > x0 && y1 > y0;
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
bool button_play_input(uint16_t&, bool, float, float) { return false; }
void button_play_stop() {}
int button_play_hints(ButtonHint*, int) { return 0; }
bool button_play_marker(int&, int&) { return false; }
bool button_play_cursor(int&, int&, int&, int&) { return false; }
bool button_play_target(int&, int&) { return false; }
void button_play_second_way(bool) {}
bool button_play_commands(int&, int&, int&, int&) { return false; }
ButtonAct button_play_act() { return {}; }
MatchWait button_play_wait(MatchWait) { return MatchWait::None; }
bool button_play_other_ready(MatchWait) { return false; }
uint16_t button_play_answer(MatchWait, int) { return 0; }
void button_play_wait_tick() {}
void button_play_show(const int*, int) {}
int button_play_focus() { return 0; }
void button_play_confirm(int) {}
void button_play_take(int) {}
bool button_play_taking() { return false; }
int button_play_match_areas(int*, int) { return 0; }
bool button_play_field_button(int, int*) { return false; }
int button_play_placed() { return -1; }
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
