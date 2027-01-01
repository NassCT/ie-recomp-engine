// The match's display, read from the game (native_match.h). Nothing is written to the game's memory: the few routines asked
// for an answer (the commands of a choice, whether one can be taken, its cost) only read, and run on a stack put back after.
// One hook changes what the game draws: in widescreen, the players beyond the DS's edges (on_screen_before).
//
// Addresses: the French cartridges', carried to the other languages' (game_address.h). IE2's were found by reading
// overlays 1 and 15 (the match), then compared with what the DS screens show over a whole match; IE1 has the same code,
// its functions were matched with IE2's one by one.
// docs/features/NATIVE-SCREENS.md.
#include <ntr/native_match.h>

#include <algorithm>
#include <array>
#include <cstdio>
#include <initializer_list>
#include <utility>
#include <vector>

#include <ntr/common.h>
#include <ntr/dialogue_box.h>
#include <ntr/guest.h>
#include <ntr/ie_mod_api.h>
#include <ntr/native_page.h>

#include "button_play.h"
#include "game.h"
#include "game_text.h"
#include "match_choice.h"
#include "mod_hooks.h"
#include "native_game.h"
#include "runtime.h"
#include "widescreen.h"

namespace ntr {

std::string presence_team_name(int team);  // discord.cpp

#ifdef NTR_NATIVE_SCREENS

namespace {

using native::per_game;
using native::valid;

const int kOwner = 0;  // the hooks' owner in the registry (the runtime)

// The scenes' objects (+0x80 the bottom screen's, +0x84 the top one's), told by their class (word 0). The top screen
// of a match has the players of the moment (duel and play, shot) or the big score board (kick-off, set pieces).
constexpr uint32_t kScenes = per_game(0x02197960u, 0x0219B920u);
constexpr uint32_t kPlayClass = per_game(0x02129AF4u, 0x0212A908u), kPlayersClass = per_game(0x0212ABD8u, 0x0212B9D0u),
                   kShotClass = per_game(0x0212ACB4u, 0x0212BAC8u), kBoardClass = per_game(0x0212A80Cu, 0x0212B620u),
                   kSmallClass = per_game(0x0212A968u, 0x0212B77Cu),
                   kBlockClass = per_game(0x020AFEACu, 0x020B2864u);  // a block's players, the same fields as a shot's
// The placement and the time-out, screens of their own over the same field: +8 the state, +0x14 the player the stylus
// holds. The view goes over the two teams first.
constexpr uint32_t kPlaceClass = per_game(0x0216A600u, 0x0216D7E0u), kTimeoutClass = per_game(0x02168CD0u, 0x0216BC90u);
constexpr int kPlaceOverlay = per_game(61, 66), kTimeoutOverlay = per_game(60, 65);
constexpr uint32_t kPlaceShows = 7, kPlaceFree = 9, kPlaceHeld = 0x14, kTimeoutFree = 7;
// The 3D scene after a choice. The DS's other screen still has the players, or the board after a goal.
constexpr uint32_t kSceneClass = per_game(0x0212A048u, 0x0212AE5Cu);
// The shoot-out: the field under the stylus, another class than the play screen's with the same states, and the board of
// the kicks: +0x10 what each side has scored, +0x1C five bytes for ours then theirs, 0 to come, 1 scored, 2 missed.
constexpr uint32_t kPensClass = per_game(0x0212A27Cu, 0x0212B090u), kKicksClass = per_game(0x02171330u, 0x02174A50u);
constexpr int kKicksOverlay = per_game(85, 92);
constexpr uint32_t kKicksScored = 0x10, kKicksFirst = 0x1C;
constexpr uint32_t kBusy = per_game(0x020C4FA0u, 0x020C49A0u) + 4;      // the story's box has the screen
constexpr uint32_t kLayout = per_game(0x020C9BC0u, 0x020C9300u) + 0x24;  // the bottom screen's pictures: 48 of 0x3C bytes
constexpr int kGoal = 0x1D;      // the goal of a penalty; its five zones follow
constexpr int kKickAsks = 6;     // « Touch where to kick the ball », while a kick-off, a corner or a free kick waits for its target
constexpr int kPlaceWhy = 0x11;  // the first of the three pictures that say why the match cannot start
constexpr uint32_t kChosen = per_game(0x42C, 0x42E), kPower = kChosen + 2;  // in the play screen's object: the command to confirm, the power of the shot (1 to 4)
constexpr uint32_t kPlayUpdate = per_game(0x02106F64u, 0x021075F8u);
// Draws one picture of the 3D layer: r1 its group (+0 the pictures), r2 the picture (+8 its width, +0xA its height).
constexpr uint32_t kDrawPicture = per_game(0x02091634u, 0x02093E24u);
// Whether something at x, y (r0, r1), r2 by r3, shows on the bottom screen: asked before a player, his name or the ball
// is drawn, and nothing else depends on it.
constexpr uint32_t kOnScreen = per_game(0x021313B4u, 0x021321B4u);
// The players' screen: +0x18 a countdown, +0x19 how many players on each side, then 3 entries
// a side, whose first half-word is the player's place.
constexpr uint32_t kShownCountdown = 0x18, kShownCount = 0x19, kShownFirst = 0x1C, kShownSize = per_game(0x1C, 0x24),
                   kShownSide = 3 * kShownSize;

// The match: its clock (+0 frames, +8 where a countdown ends, +0x1A a match between two consoles), the score.
constexpr uint32_t kClock = per_game(0x020CAC40u, 0x020CA380u), kScore = kClock + per_game(0x86, 0x88),
                   kBall = per_game(0x020C4E80u, 0x020C4940u);
constexpr uint32_t kCameraX = per_game(0x020C4D9Cu, 0x020C476Cu), kCameraY = per_game(0x020C4D98u, 0x020C4770u);
constexpr uint32_t kRoster = per_game(0x020E09E0u, 0x020E0300u), kPlaces = kRoster + 0x81F0u, kPlaceCount = 0x84;
constexpr uint32_t kMatch = kRoster + 0x8420u;
// The duels (0x18 bytes: +4 and +7 the places of each side, +0x12 flags, +0x15 and +0x16 the advantages, their high
// bits in +0x17), the shots (0x18: +0xC the shooter's place, +0xD the goalkeeper's, +0xF flags, the same advantages)
// and the blocks (0x28: +0x1D the blocker's place); the ones of now by their numbers, negative for none.
constexpr uint32_t kShots = kMatch + per_game(0x11644, 0x1170C), kDuels = kShots + 0x60u, kBlocks = kShots + 0xC0u;
constexpr uint32_t kDuelNow = kMatch + per_game(0xB86, 0xBE6), kShotNow = kDuelNow + 1, kBlockNow = kDuelNow + 5;
// What a player says in play: +0 the line, 0 for none, +1 his place. The lines are 16 bytes each, read by the game.
constexpr uint32_t kSays = kDuelNow + 3, kLines = kMatch + per_game(0xBF8, 0xC5C), kLineCount = 32;
constexpr uint32_t kPeriod = kClock + per_game(0x7E, 0x7F);        // match_choice.h
constexpr uint32_t kAsks = kMatch + 0x24C;  // how a small match is won: a line of 80 bytes
constexpr uint32_t kParts = kMatch + 0x232;                        // what the match may have, a bit each: 2 the second half, 4 and 8 extra time, 16 the shoot-out
constexpr uint32_t kTechniques = kMatch + per_game(0xBB8, 0xC1C);  // a pointer: 28 bytes each
// The places of the one with the ball, of the other.
constexpr uint32_t kDuelists[2] = {per_game(0x02130BA4u, 0x021319A4u), per_game(0x02130BA0u, 0x021319A0u)};
// The burning phases: +4 what is left of each team's, in frames; +0x16 flags, bit 0:
// it is on.
constexpr uint32_t kBurning = kMatch + per_game(0x117C0, 0x1188C), kTeamFlags = kBurning + 0x16u;
constexpr int kFlame = 3600;  // frames of each of the 7 flames the game counts
constexpr uint32_t kField = kBall + per_game(0x59C, 0x4DC);  // the field's lines: left, top, right, bottom

// The game's routines: the commands of a player for a choice, whether one can be taken and why not, its cost in TP and
// the level it has grown to.
constexpr uint32_t kList = per_game(0x020725ACu, 0x0207376Cu), kCheck = per_game(0x020733D4u, 0x0207426Cu),
                   kCost = per_game(0x02074A18u, 0x02075AE0u), kLevel = native::code::kTechniqueLevel;

int rds8(uint32_t a) { return int8_t(rd8(a)); }

uint32_t object(uint32_t screen) {
    const uint32_t p = rd32(kScenes + 0x80u + 4 * screen);
    return valid(p) ? p : 0;
}

uint32_t play_object() {
    const uint32_t p = object(0);
    return p && rd32(p) == kPlayClass && overlay_at(kPlayClass) == 1 ? p : 0;
}

uint32_t player_at(int place) {
    if (place < 0 || place >= int(kPlaceCount)) return 0;
    const uint32_t e = rd32(kPlaces + 4 * uint32_t(place));
    return valid(e) && (rd16(e + 0xF0u) & 1) ? e : 0;
}

float place(uint32_t a) { return float(int32_t(rd32(a))) / 4096.0f; }

bool ours(uint32_t entry) { return rd16(entry + 0xF0u) & 0x20u; }

uint32_t current(uint32_t table, uint32_t size, uint32_t number) {
    const int n = rds8(number);
    return n >= 0 && n < 8 ? table + size * uint32_t(n) : 0;
}

// --- The commands, asked of the game in the play screen's update ---------------------------------------------------

struct Asked {
    uint32_t state = 0;  // the choice they are for: the play screen's state, 0 for none
    MatchScene scene = MatchScene::Play;
    uint32_t who = 0;  // the roster entry who chooses
    std::vector<MatchCommand> commands;
} g_asked;

bool g_on = false;     // [video] interface = native
bool g_ready = false;  // the hook is in place
bool g_leave = false;  // the choice shown can be left; kept while the DS turns to the page of a command

// Routines that only read, called one after the other from the hook. The guest's registers, its time and the bytes
// their stack uses are as they were once this is gone, so a match goes on as without the display.
class Question {
public:
    explicit Question(Cpu& c) : c_(c), saved_(c), low_(c.r[13] - kBytes) {
        for (uint32_t i = 0; i < kept_.size(); i++) kept_[i] = rd32(low_ + 4 * i);
    }
    ~Question() {
        for (uint32_t i = 0; i < kept_.size(); i++) wr32(low_ + 4 * i, kept_[i]);
        c_ = saved_;
    }
    Question(const Question&) = delete;
    Question& operator=(const Question&) = delete;

    static constexpr uint32_t kOut = 0x40;                        // room for the answers in memory
    uint32_t out() const { return saved_.r[13] - kOut; }

    uint32_t operator()(uint32_t address, std::initializer_list<uint32_t> args) const {
        const uint32_t* a = args.begin();
        const uint32_t n = uint32_t(args.size()), stack = n > 4 ? ((n - 4) * 4 + 7) & ~7u : 0;
        c_ = saved_;
        c_.budget = 1 << 30;  // no time passes and no interrupt comes in between
        c_.r[13] = out() - stack;
        for (uint32_t i = 0; i < n; i++) {
            if (i < 4) c_.r[i] = a[i];
            else wr32(c_.r[13] + 4 * (i - 4), a[i]);
        }
        c_.r[14] = 0;
        call_address(c_, address);
        return c_.r[0];
    }

private:
    static constexpr uint32_t kBytes = 0x600;
    Cpu& c_;
    const Cpu saved_;
    const uint32_t low_;
    std::array<uint32_t, kBytes / 4> kept_;
};

MatchBar bar_of(uint32_t reason) {
    switch (reason) {
        case 4: return MatchBar::Energy;
        case 8: return MatchBar::Partners;
        case 5: return MatchBar::Keeper;
        default: return MatchBar::NotNow;
    }
}

// Who chooses and who faces him.
struct Faced {
    uint32_t me = 0, other = 0;
    bool defending = false, quiet = false, last = false;
};
bool faced(const match_choice::Kind& kind, Faced& f) {
    int mine = -1, theirs = -1;
    const uint32_t shot = current(kShots, 0x18, kShotNow), duel = current(kDuels, 0x18, kDuelNow);
    if (kind.state == match_choice::kDuel) {
        const int with = rds8(kDuelists[0]), without = rds8(kDuelists[1]);
        const uint32_t e = player_at(with);
        if (!e) return false;
        f.defending = !ours(e);
        mine = f.defending ? without : with, theirs = f.defending ? with : without;
        f.quiet = duel && !(rd8(duel + 0x12u) & 8);
    } else {
        if (!shot) return false;
        const uint32_t block = current(kBlocks, 0x28, kBlockNow);
        const int shooter = rds8(shot + 0xCu);
        const int other = kind.type == 2 ? (block ? rds8(block + 0x1Du) : -1) : rds8(shot + 0xDu);
        const uint32_t e = player_at(shooter);
        if (!e) return false;
        f.defending = !ours(e);
        // One of ours before a shot of ours: a chained shot (match_chain.h). He chooses, not the shooter.
        if (const uint32_t stops = kind.type == 2 ? player_at(other) : 0; stops && ours(stops)) f.defending = true;
        mine = f.defending ? other : shooter, theirs = f.defending ? shooter : other;
        f.last = rd8(shot + 0xFu) & 0x20u;
    }
    f.me = player_at(mine), f.other = player_at(theirs);
    return f.me && ours(f.me);
}

void ask(Cpu& c, uint32_t play) {
    g_asked = {};
    const uint32_t state = rd32(play + 8);
    const match_choice::Kind* kind = match_choice::of_state(state);
    if (!kind || rd8(kClock + 0x1Au)) return;
    Faced now;
    if (!faced(*kind, now) || !valid(rd32(now.me + 0xECu))) return;
    const auto [me, other, defending, quiet, last] = now;
    const uint32_t flag = rd8(kTeamFlags + rd8(me + 0xB6u)) & 1;
    const Question q(c);
    const uint32_t list = q.out(), why = q.out() + 0x20u;
    q(kList, {kMatch, me, kind->type, defending, quiet, list});
    uint32_t ids[8];
    for (uint32_t i = 0; i < 8; i++) ids[i] = rd32(list + 4 * i);
    const uint32_t table = rd32(kTechniques);
    for (uint32_t i = 0; i < 8 && valid(table); i++) {
        if (!ids[i] || ids[i] >= 0x200) continue;
        const uint32_t record = table + ids[i] * 28;
        MatchCommand command;
        command.area = match_choice::kFirstArea + int(i), command.id = ids[i];
        command.name = native_text("/data_iz/logic/" NTR_LANGUAGE "/command.STR", size_t(rd16(table + native::technique_named(ids[i]) * 28 + 0x14u)) * 32, 32);
        const int nature = rd8(record);
        command.kind = nature >= 5 && nature <= 8 ? nature - 4 : 0;
        command.element = rd8(record + 8u);
        command.sign = game::technique_sign(command.kind, rd8(record + 0xFu));
        if (command.kind) {
            command.cost = int(q(kCost, {record, me}));
            const int growth = rd8(record + 0x10u);
            if (growth >= 1 && growth <= 3) command.level = int(q(kLevel, {kMatch, me, ids[i]}));
        }
        wr32(why, 0);
        const bool takes = q(kCheck, {kMatch, me, other, ids[i], kind->type, defending, flag, why, last}) != 0;
        if (!takes) command.bar = bar_of(rd32(why));
        g_asked.commands.push_back(std::move(command));
    }
    g_asked.state = state;
    g_asked.who = me;
    g_asked.scene = kind->type == 0 ? (defending ? MatchScene::Take : MatchScene::Keep)
                    : kind->type == 2 ? MatchScene::Block
                    : defending ? MatchScene::Save : MatchScene::Shoot;
}

// What the game's own buttons are at now.
struct Buttons {
    bool list = false, ok = false, back = false, power = false;
    bool choice() const { return (list || button_play_taking()) && !ok && !power; }  // the list, or on its way to a page
};
Buttons buttons() {
    int areas[48];
    const int n = button_play_match_areas(areas, 48);
    Buttons b;
    for (int i = 0; i < n; i++) {
        b.list |= areas[i] >= match_choice::kFirstArea && areas[i] < match_choice::kFirstArea + 8;
        b.ok |= areas[i] == kMatchOk, b.back |= areas[i] == kMatchBack;
        b.power |= areas[i] >= kMatchPower && areas[i] < kMatchPower + 4;
    }
    return b;
}

static_assert(kMatchFirst == match_choice::kFirstArea);
// The layers with the DS's line of text and its command boxes (1 to 3; 0 is the field), left out while the display has
// all of them.
constexpr uint8_t kBoxLayers = 0xE;
constexpr uint8_t kWhistleLayer = 4;  // « Half-time », « Full time », what a kick waits for
// A goal is seen again, or its last picture fades: the DS still writes « Video » over it then.
bool g_replayed = false;
// The band at the top of a choice, in the field's own layer (the crests, the advantages, the elements), left out for
// the whole choice: the players' plates have them.
bool g_no_band = false;
// The DS's banners with the rivals' names at the placement: the display has names of its own.
bool g_no_names = false;
// The DS's box with what a player says, in play: the display draws its own. `y` is where the game puts it, over the head,
// `left` how many updates it is still there after the last time the game drew it.
struct Says {
    bool own = false;
    float y = 0;
    int left = 0;
} g_says;
// What the DS writes over the players' heads, one part of a group each; `left` as for `g_says`.
struct Shouts {
    bool own = false;
    std::vector<MatchShout> list;
    int left = 0;
} g_shouts;
// What the DS writes over a 3D scene, read from its pictures as it draws them, and left out: `left` as for `g_says`, in
// pictures of the window (a scene draws every other one).
struct Scene {
    bool own = false;
    MatchResult result;
    int result_left = 0, goal_left = 0, goal_waits = 0;
    bool replay = false;  // the goal again: the DS's word blinks, ours stays for the scene
    int spent[2] = {}, spent_left = 0;
} g_scene;
// « Victory! », « Defeat » or « Draw » after the last whistle, one picture that the display puts on its own band.
struct End {
    bool own = false, over = false;  // over: the last whistle has gone
    bool lost = false;               // a small match: its condition was not met
    int left = 0;  // as for `g_scene`
} g_end;
// The kick being taken in the shoot-out: whose place, and how many kicks his side had taken and scored before it.
struct Kick {
    int place = -1, side = 0, taken = 0, scored = 0;
    bool goal = false;  // « GOAL » has been written; the board counts it once the scene is over
    bool scene = false;  // it is being shown: once the field is back it is over, the board says nothing of a sixth one missed
} g_kick;
constexpr int kSceneStays = 5, kGoalWaits = 60;  // the game writes down who scored a little after « GOAL »
// How long the display stays between two screens of a match, while the game fades out and loads the next (frames).
constexpr int kBetween = 60;
int g_between = 0;

// The match has four players a side and a condition of its own (« Keep the ball! », against the clock), which the board
// then shows instead of the score. During a duel the players are there in both kinds: what it was before.
bool g_small = false;

// The top screen's object when the display knows it: the players, or the board.
uint32_t top_object(bool& players) {
    const uint32_t top = object(1), cls = top ? rd32(top) : 0;
    players = cls == kPlayersClass || cls == kShotClass || cls == kBlockClass;
    if (cls == kBoardClass) g_small = false;
    if (cls == kSmallClass) g_small = true;
    return players || cls == kBoardClass || cls == kSmallClass ? top : 0;
}

uint32_t kicks_board() {
    const uint32_t top = object(1);
    return top && rd32(top) == kKicksClass && overlay_at(kKicksClass) == kKicksOverlay ? top : 0;
}

// The display shows the commands now: the only time the DS's own are left out of the picture.
bool choosing(uint32_t state) {
    bool players;
    return g_on && match_choice::of_state(state) && g_asked.state == state && !g_asked.commands.empty() && top_object(players) &&
           buttons().choice();
}
// The command the game asks to confirm.
const MatchCommand* chosen() {
    const uint32_t play = play_object();
    for (const MatchCommand& c : g_asked.commands)
        if (play && c.id == rd16(play + kChosen)) return &c;
    return nullptr;
}
// The same for what follows: OK, back, the power of a shot.
bool confirming(uint32_t state) {
    bool players;
    return g_on && match_choice::of_state(state) && g_asked.state == state && chosen() && top_object(players) && buttons().ok;
}
void show_all() {
    g_no_band = g_no_names = g_says.own = g_shouts.own = g_scene.own = g_end.own = false;
    button_play_confirm(-1);
    gpu2d_hide_layers(0);
}
// What the game writes across the field at a whistle, when the display says it.
MatchBanner whistle(uint32_t state) {
    bool players;
    const int period = rd8(kPeriod);
    if (!g_on || !match_choice::whistle(state) || rd8(kClock + 0x1Au) || !top_object(players) || players || period >= match_choice::kShootOut)
        return MatchBanner::None;
    if (state == match_choice::kOver) return MatchBanner::FullTime;
    switch (match_choice::next_part(period, rd16(kParts))) {
        case 3: return MatchBanner::HalfTime;
        case 6: return MatchBanner::NormalTime;
        case 9: return MatchBanner::ExtraHalf;
        case match_choice::kShootOut: return MatchBanner::ShootOut;
    }
    return MatchBanner::None;
}
// The shoot-out's field, updated by the play screen's own routine; whether its goal and its line of text are up.
uint32_t pens_object() {
    const uint32_t o = object(0);
    return o && rd32(o) == kPensClass && overlay_at(kPensClass) == 1 && !rd8(kClock + 0x1Au) ? o : 0;
}
// As `view_pens` and `view_penalty` do: the DS's own is never left out with nothing in its place.
bool aiming(uint32_t pens) {
    bool players;
    if (rd32(pens + 8) != match_choice::kPenalty || !player_at(int32_t(rd32(kBall + 0x4Cu)))) return false;
    if (!kicks_board() && (rd32(kBusy) || !top_object(players))) return false;
    for (uint32_t i = 0, e = kLayout; i < 48; i++, e += 0x3C)
        if (!rd8(e) && rd8(e + 1) == kGoal && rd8(e + 3) < 4) return true;
    return false;
}
bool pens_over(uint32_t pens) { return rd32(pens) == kPensClass && rd32(pens + 8) == match_choice::kOver && kicks_board(); }
void hide_goal(uint32_t pens) {
    gpu2d_hide_layers(pens && pens_over(pens) ? kWhistleLayer : pens && aiming(pens) ? kBoxLayers : 0);
    g_end.own = pens && rd32(pens) == kPensClass && rd32(pens + 8) == match_choice::kTold && kicks_board();  // the winner, once all have shot
}
// The match waits for the target of our kick: the DS says so at the top of the field, where the display has its score.
bool kick_waits(uint32_t state) {
    if (state != match_choice::kPlay) return false;
    for (uint32_t i = 0, e = kLayout; i < 48; i++, e += 0x3C)
        if (!rd8(e) && rd8(e + 1) == kKickAsks && rd8(e + 3) == 2) return true;
    return false;
}
void hide_shown(uint32_t state) {
    bool players;
    g_no_band = false;
    if (state == match_choice::kPenalty) return hide_goal(g_on && !rd8(kClock + 0x1Au) ? play_object() : 0);
    g_no_band = g_on && match_choice::of_state(state) && !rd8(kClock + 0x1Au) && top_object(players);
    g_replayed = match_choice::replay(state) || (g_replayed && state == match_choice::kTold && !rd32(kBusy) && gpu2d_light() > 0);
    const bool known = g_on && !rd8(kClock + 0x1Au) && top_object(players), replay = known && g_replayed;
    const bool line = whistle(state) != MatchBanner::None || (known && kick_waits(state));
    gpu2d_hide_layers(replay || choosing(state) || confirming(state) ? kBoxLayers : line ? kWhistleLayer : 0);
}

// Whether a group is one of those: a side's plate with its three digits (a digit is 24 lines of the picture, the marked ones
// are ten further down), « GOAL », the score under it, « Video », the TP of a technique (the bar as it is now, and the
// one that comes down to it: a width out of 100 at +0x10, both in one frame of their own).
bool scene_picture(uint32_t group, uint32_t first, int w, int h) {
    if (h == 24 && w == 80 && rd8(group + 6u) == 1) return g_scene.replay = true;
    if (h == 24 && w == 64 && rd8(group + 6u) == 3) {
        const int a = rd16(first + 0x10u), b = rd16(first + 0x60u + 0x10u);
        g_scene.spent[0] = std::min(a, b), g_scene.spent[1] = std::max(a, b), g_scene.spent_left = kSceneStays;
        return true;
    }
    if (h != 64 || (w != 80 && w != 128 && w != 32)) return false;
    if (w != 80) {
        g_scene.goal_left = kSceneStays;
        return true;
    }
    const int side = int32_t(rd32(group + 8u)) >> 12 < 128 ? 0 : 1;
    int total = 0;
    bool better = false;
    for (uint32_t i = 0, unit = 1; i < 3; i++, unit *= 10) {
        const uint32_t digit = first + 0x60u * (i + 1);
        if (!(rd8(digit + 2u) & 2)) continue;
        const int n = rd16(digit + 0xEu) / 24;
        total += n % 10 * int(unit), better = n >= 10;
    }
    if (!g_scene.result_left) g_scene.result = {};
    g_scene.result.total[side] = total, g_scene.result.better[side] = better;
    g_scene.result_left = kSceneStays;
    return true;
}

// Whether a group is what is written over the players' heads: 22 parts, each a row of 16 lines of a picture of 32 x 128,
// 32 x 256 in IE2, as their shadows are: those begin with a row as wide as the picture, and « ! » is 16 wide. The rows
// that are only sparks stay the game's, unless another one is a word.
bool shouts_picture(uint32_t group, uint32_t first) {
    constexpr int kRow[] = {0, 2, 3, 4, 6, 8};  // MatchShout::What; the last one in IE2 only
    if (rd8(group + 6u) != 22) return false;
    if (sprite_picture_size(first) != std::pair<int, int>(32, per_game(128, 256))) return false;
    std::vector<MatchShout> list;
    for (uint32_t i = 0; i < 22; i++) {
        const uint32_t part = first + 0x60u * i;
        const int at = rd16(part + 0xEu) / 16, *const row = std::find(std::begin(kRow), std::end(kRow), at);
        if (!at && rd16(part + 8u) == 32) return false;
        if (!(rd8(part + 2u) & 2) || row == std::end(kRow)) continue;
        list.push_back({MatchShout::What(row - kRow), place(part + 0x1Cu) + float(rd16(part + 8u)) / 2, place(part + 0x20u) + 16});
    }
    if (list.empty()) return false;
    g_shouts.list = std::move(list), g_shouts.left = 2;
    return true;
}

// The band's pictures are one group, told by its first one, which is as wide as the screen: no other group of a match
// has one. At the placement there are two groups, a banner's frame and its letters. What a player says is one group too, a
// box and its letters, +0xC where it is on the screen.
int picture_before(IeHookCall* call, void*) {
    if (!(g_no_band || g_no_names || g_says.own || g_shouts.own || g_scene.own || g_end.own) || !valid(call->args[1])) return IE_HOOK_CONTINUE;
    const uint32_t first = rd32(call->args[1]);
    if (!valid(first)) return IE_HOOK_CONTINUE;
    const int w = rd16(first + 8u), h = rd16(first + 0xAu);
    const bool band = g_no_band && w == 256 && h == 32, name = g_no_names && ((w == 64 && h == 8) || (w == 32 && h == 16));
    const bool says = g_says.own && w == 64 && h == 16 && rd8(kSays);
    if (says) g_says.y = place(call->args[1] + 0xCu), g_says.left = 2;
    if (g_shouts.own && shouts_picture(call->args[1], first)) return IE_HOOK_SKIP;
    // A small match has one picture for « Challenge won! » and, 64 lines further, « Challenge lost ».
    const bool small = g_small && w == 256 && h == 32 && rd8(call->args[1] + 6u) == 8;
    if (g_end.own && small) g_end.lost = rd16(first + 0xEu) >= 64;
    const bool end = g_end.own && (small || (w == 192 && h == 64));
    if (end) g_end.left = kSceneStays;
    return band || name || says || end || (g_scene.own && scene_picture(call->args[1], first, w, h)) ? IE_HOOK_SKIP : IE_HOOK_CONTINUE;
}

// In widescreen the columns added beside the DS's picture show the field: whoever stands there is drawn too.
int on_screen_before(IeHookCall* call, void*) {
    const int x = int32_t(call->args[0]), w = int32_t(call->args[2]);
    reinterpret_cast<Cpu*>(call->cpu)->r[0] = uint32_t(wide_match_x(x, w, gpu3d_widescreen()));
    return IE_HOOK_CONTINUE;
}

int play_before(IeHookCall* call, void*) {
    const uint32_t play = call->args[0];
    if (g_says.left > 0) g_says.left--;
    if (g_shouts.left > 0) g_shouts.left--;
    if (g_on && valid(play) && rd32(play) == kPlayClass) {
        ask(*reinterpret_cast<Cpu*>(call->cpu), play);
        hide_shown(rd32(play + 8));
    } else {
        g_asked = {};
        show_all();
        if (const uint32_t pens = g_on ? pens_object() : 0) hide_goal(pens);
    }
    return IE_HOOK_CONTINUE;
}

// The update may have left the choice, or the match: its last picture is drawn whole.
int play_after(IeHookCall*, void*) {
    const uint32_t play = play_object();
    if (g_on && play) return hide_shown(rd32(play + 8)), IE_HOOK_CONTINUE;
    show_all();
    if (const uint32_t pens = g_on ? pens_object() : 0) hide_goal(pens);
    return IE_HOOK_CONTINUE;
}

// --- The display's data --------------------------------------------------------------------------------------------

std::string name_of(uint32_t entry) {
    uint8_t bytes[16];
    for (uint32_t i = 0; i < 16; i++) bytes[i] = rd8(entry + 0x20u + i);
    return game_text(bytes, sizeof bytes);
}

MatchFighter fighter(uint32_t e, int ball) {
    MatchFighter f;
    f.name = name_of(e);
    f.number = rd8(e + 0xB8u);
    f.element = rd8(e + 0x5Au);
    f.fp_max = rd16(e + 0xD0u), f.tp_max = rd16(e + 0xD2u);
    f.fp = std::clamp<int>(int16_t(rd16(e + 0x94u)), 0, f.fp_max);
    f.tp = std::clamp<int>(int16_t(rd16(e + 0x96u)), 0, f.tp_max);
    f.ball = ball >= 0 && player_at(ball) == e;
    native_portrait(e, ours(e) ? PageTeam::Ours : PageTeam::Rivals, f.face);
    return f;
}

void read_totals(uint32_t play, MatchView& v) {
    const bool duel = rd32(play + 8) == match_choice::kDuel;
    const uint32_t at = duel ? current(kDuels, 0x18, kDuelNow) : current(kShots, 0x18, kShotNow);
    if (!at) return;
    const uint32_t first = player_at(rds8(at + (duel ? 4u : 0xCu)));
    if (!first) return;
    const uint32_t high = rd8(at + 0x17u);
    const int a = int(rd8(at + 0x15u) | (high >> 2 & 3) << 8), b = int(rd8(at + 0x16u) | (high & 3) << 8);
    v.advantage = a > 0 && b > 0;
    v.total[0] = ours(first) ? a : b, v.total[1] = ours(first) ? b : a;
}

void read_score(MatchView& v, bool countdown) {
    int real[2] = {rd8(kScore), rd8(kScore + 1)}, shown[2] = {real[0], real[1]};
    match_goals_now(real, shown);  // the one the DS writes: the other tells the end of a shot as it leaves
    for (int i = 0; i < 2; i++) {
        v.team[i] = presence_team_name(i), v.score[i] = shown[i];
        v.burning[i] = rd8(kTeamFlags + uint32_t(i)) & 1;
        v.flames[i] = std::clamp((int32_t(rd32(kBurning + 4 + 4 * uint32_t(i))) + kFlame - 1) / kFlame, 0, 7);
    }
    v.half = match_choice::half(rd8(kPeriod));
    if (g_small) {
        uint8_t bytes[80];
        for (uint32_t i = 0; i < sizeof bytes; i++) bytes[i] = rd8(kAsks + i);
        v.asks = game_text(bytes, sizeof bytes), countdown = true;
        std::replace(v.asks.begin(), v.asks.end(), '\n', ' ');
        match_stats_told();  // as in the DS's, no figures at its end: a scene of the story follows it
    }
    v.countdown = countdown;
    const int64_t frames = countdown ? int64_t(rd32(kClock + 8)) - int64_t(rd32(kClock)) : int64_t(rd32(kClock));
    v.seconds = int(std::clamp<int64_t>(frames / 30, 0, 5999));
}

void read_ball(MatchView& v) {
    v.ball_x = place(kBall) - float(int32_t(rd32(kCameraX))), v.ball_y = place(kBall + 4) - float(int32_t(rd32(kCameraY)));
    v.ball_seen = true;
}

// Everyone on the field and ours who are tired. Weakest first, three at most.
void read_field(MatchView& v) {
    const int ball = int32_t(rd32(kBall + 0x48u));  // who has it now, not who had it last
    const float left = place(kField), top = place(kField + 4), w = place(kField + 8) - left, h = place(kField + 12) - top;
    if (!(w > 100 && h > 100 && w < 4000 && h < 4000)) return;
    std::vector<std::pair<float, uint32_t>> tired;
    for (int i = 0; i < 32; i++) {
        const uint32_t e = player_at(i), at = e ? rd32(e + 0xE8u) : 0;
        if (!valid(at) || (!rd32(at) && !rd32(at + 4))) continue;  // on the bench
        MatchDot dot;
        dot.x = (place(at) - left) / w, dot.y = (place(at + 4) - top) / h;
        dot.side = ours(e) ? 0 : 1, dot.ball = i == ball;
        if (dot.x < -0.2f || dot.x > 1.2f || dot.y < -0.2f || dot.y > 1.2f) continue;
        v.map.push_back(dot);
        const int fp = int16_t(rd16(e + 0x94u)), most = rd16(e + 0xD0u);
        if (dot.side == 0 && !v.burning[0] && most > 0 && fp * 2 < most) tired.push_back({float(fp) / float(most), e});
    }
    if (std::none_of(v.map.begin(), v.map.end(), [](const MatchDot& d) { return d.ball; }))
        v.map.push_back({(place(kBall) - left) / w, (place(kBall + 4) - top) / h, 2, true});
    v.field_w = w, v.field_h = h;
    const float x = float(int32_t(rd32(kCameraX))), y = float(int32_t(rd32(kCameraY)));
    v.seen[0] = (x - left) / w, v.seen[1] = (y - top) / h, v.seen[2] = (x + 256 - left) / w, v.seen[3] = (y + 192 - top) / h;
    std::sort(tired.begin(), tired.end());
    for (size_t i = 0; i < tired.size() && i < 3; i++) v.tired.push_back(fighter(tired[i].second, ball));
}

// The players of the DS's top screen.
void read_shown(MatchView& v, uint32_t top, int ball) {
    for (uint32_t side = 0; side < 2; side++) {
        const uint32_t n = std::min<uint32_t>(rd8(top + kShownCount + side), 3);
        for (uint32_t i = 0; i < n; i++)
            if (const uint32_t e = player_at(int16_t(rd16(top + kShownFirst + side * kShownSide + i * kShownSize))))
                v.side[ours(e) ? 0 : 1].push_back(fighter(e, ball));
    }
}

// What a player says. The DS keeps its box inside its own screen; in widescreen he may stand beside it.
void read_says(MatchView& v) {
    const uint32_t line = rd8(kSays), lines = rd32(kLines), e = player_at(rds8(kSays + 1)), at = e ? rd32(e + 0xE8u) : 0;
    if (!g_says.left || !line || line >= kLineCount || !valid(lines) || !valid(at)) return;
    uint8_t bytes[12];
    for (uint32_t i = 0; i < 12; i++) bytes[i] = rd8(lines + 16 * line + i);
    v.says.name = game_text(bytes, sizeof bytes), v.says.side = ours(e) ? 0 : 1;
    v.says.x = place(at) - float(int32_t(rd32(kCameraX))), v.says.y = g_says.y + 16;
}

void read_shouts(MatchView& v) {
    if (g_shouts.left) v.shouts = g_shouts.list;
}

// Their names, for those on the bottom screen.
void read_tags(MatchView& v, int held) {
    const float cx = float(int32_t(rd32(kCameraX))), cy = float(int32_t(rd32(kCameraY)));
    for (int i = 0; i < 32; i++) {
        const uint32_t e = player_at(i), at = e ? rd32(e + 0xE8u) : 0;
        if (!valid(at) || (!rd32(at) && !rd32(at + 4))) continue;
        MatchTag tag;
        tag.x = place(at) - cx, tag.y = place(at + 4) - cy;
        if (tag.x < -60 || tag.x > 316 || tag.y < -8 || tag.y > 200) continue;
        tag.name = name_of(e), tag.element = rd8(e + 0x5Au), tag.side = ours(e) ? 0 : 1, tag.held = i == held;
        v.tags.push_back(std::move(tag));
    }
}

// The placement and the time-out. Their update is the game's, with nothing asked of it: all of it is in memory.
bool view_around(MatchView& v) {
    const uint32_t o = object(0), cls = o ? rd32(o) : 0;
    const bool placing = cls == kPlaceClass && overlay_at(kPlaceClass) == kPlaceOverlay;
    if (!placing && !(cls == kTimeoutClass && overlay_at(kTimeoutClass) == kTimeoutOverlay)) return false;
    bool players;
    if (!top_object(players) || rd8(kClock + 0x1Au)) return false;
    const uint32_t state = rd32(o + 8);
    button_play_show(nullptr, 0);
    show_all();
    v.scene = placing ? MatchScene::Place : MatchScene::Timeout;
    g_between = kBetween;
    read_score(v, false);
    read_field(v);
    const bool opens = state < (placing ? kPlaceShows : kTimeoutFree) || gpu2d_light() <= 0;  // black: the score and the map alone
    v.told = !rd32(kBusy) && !opens;
    if (rd32(kBusy)) return true;
    g_no_names = placing;
    if (g_says.own = !placing; !placing) read_says(v);  // said as the time-out was asked for: it stays
    if (opens) return true;
    v.shown = placing && state <= kPlaceShows;
    const bool free = state == (placing ? kPlaceFree : kTimeoutFree);
    int held = -1;
    if (placing && free) {
        held = int32_t(rd32(o + kPlaceHeld));
        if (held < 0) held = button_play_placed();
        if (const uint32_t e = player_at(held); e && ours(e)) v.side[0].push_back(fighter(e, -1));
        else held = -1;
    }
    read_tags(v, held);
    for (uint32_t i = 0, e = kLayout; placing && i < 48; i++, e += 0x3C) {
        const int why = rd8(e) == 0 && rd8(e + 3) < 4 ? rd8(e + 1) - kPlaceWhy : -1;
        if (why >= 0 && why < 3) v.placing = MatchPlacing(why + 1);
    }
    ButtonHint hints[4];
    for (int i = 0, n = button_play_hints(hints, 4); i < n; i++)
        if (v.shown || hints[i].button[0] != 'A') v.keys.push_back({hints[i].button, hints[i].text});
    int x = -1, y = -1, w = 0, h = 0;
    button_play_cursor(x, y, w, h);
    for (int i = 0; i < 3; i++) {
        int r[4];
        if (!button_play_field_button(i < 2 ? 2 + i : 6, r)) continue;
        const auto what = i == 2 ? MatchButton::Flee : i ? MatchButton::Menu : placing ? MatchButton::Start : MatchButton::Continue;
        v.buttons.push_back({what, float(r[0]), float(r[1]), float(r[2]), float(r[3]), w > 0 && x == r[0] && y == r[1]});
    }
    read_ball(v);
    gpu2d_hide_layers(kBoxLayers);
    return true;
}

// The kicks so far, and the one being taken until the board has it.
void read_kicks(MatchView& v, uint32_t board) {
    int taken[2] = {};
    v.pens.on = true;
    for (uint32_t side = 0; side < 2; side++) {
        v.pens.scored[side] = std::min<int>(rd8(board + kKicksScored + 4 * side), 99);
        for (uint32_t i = 0; i < 5; i++) {
            v.pens.kicks[side][i] = rd8(board + kKicksFirst + 5 * side + i);
            taken[side] += v.pens.kicks[side][i] != 0;
        }
    }
    const int side = g_kick.side;
    if (g_kick.place >= 0 && g_kick.taken == taken[side] && g_kick.scored == v.pens.scored[side]) {
        if (!g_kick.goal) v.pens.turn = side;
        else if (v.pens.scored[side]++; g_kick.taken < 5) v.pens.kicks[side][g_kick.taken] = 1;
    }
    read_match_score(v.tally);
    for (int i = 0; i < 2; i++) v.tally.score[i] = v.pens.scored[i];
}

void read_kicker(uint32_t board) {
    const int kicker = int32_t(rd32(kBall + 0x4Cu));
    const uint32_t e = player_at(kicker);
    if (!e) return;
    const uint32_t side = ours(e) ? 0 : 1;
    int taken = 0;
    for (uint32_t i = 0; i < 5; i++) taken += rd8(board + kKicksFirst + 5 * side + i) != 0;
    g_kick = {kicker, int(side), taken, rd8(board + kKicksScored + 4 * side)};
}

// Who shoots and who keeps the goal, ours on the left as everywhere.
void read_kick(MatchView& v, int kicker) {
    const uint32_t e = player_at(kicker);
    if (!e) return;
    const bool mine = ours(e);
    v.side[mine ? 0 : 1].push_back(fighter(e, kicker));
    for (int i = 0; i < 32; i++) {
        const uint32_t k = player_at(i), at = k ? rd32(k + 0xE8u) : 0;
        if (!valid(at) || (!rd32(at) && !rd32(at + 4)) || !(rd16(k + 0xF0u) & 0x80u) || ours(k) == mine) continue;
        v.side[mine ? 1 : 0].push_back(fighter(k, -1));
        return;
    }
}

// The goal to aim at or to protect, where the DS draws its own: the stylus still touches the game's zones.
void read_goal(MatchPens& pens, bool protect) {
    for (uint32_t i = 0, e = kLayout; i < 48; i++, e += 0x3C) {
        const int id = rd8(e + 1) - kGoal;
        if (rd8(e) || rd8(e + 3) >= 4 || id < 0 || id > 5) continue;
        const float x = float(int32_t(rd32(e + 0xCu))) * 8, y = float(int32_t(rd32(e + 0x10u))) * 8;
        if (!id) {
            pens.goal = {x, y, x + float(rd32(e + 0x14u)) * 8, y + float(rd32(e + 0x18u)) * 8};
            pens.choosing = true, pens.protect = protect;
            continue;
        }
        const auto at = [&](uint32_t o) { return float(int32_t(rd32(e + o))); };
        pens.zones.push_back({x + at(0x1C), y + at(0x20), x + at(0x24) + 1, y + at(0x28) + 1, rd8(e + 5) != 0});
    }
}

// The shoot-out on the field: the kicks, then the choice of a zone. Its update is the game's, all of it is in memory.
bool view_pens(MatchView& v) {
    const uint32_t o = pens_object();
    if (!o) return false;
    button_play_show(nullptr, 0);
    show_all();
    v.scene = MatchScene::Pens, v.dark = rd32(o + 8) < 2 ? 1 : 1 - gpu2d_light();  // 0 and 1: it opens
    g_between = kBetween;
    const uint32_t board = kicks_board();
    if (!board) return true;  // the first kick: the field opens before it
    const int kicker = int32_t(rd32(kBall + 0x4Cu));
    if (rd32(o + 8) == match_choice::kPenalty && player_at(kicker)) {
        read_goal(v.pens, !ours(player_at(kicker)));
        read_kicker(board);
        hide_goal(o);
    } else if (g_kick.scene) {
        g_kick = {};
    }
    read_kicks(v, board);
    if (v.pens.turn >= 0 && !rd32(kBusy)) read_kick(v, g_kick.place);
    if (pens_over(o)) v.banner = MatchBanner::FullTime, hide_goal(o);
    else if (rd32(o + 8) == match_choice::kTold) hide_goal(o);
    if (!g_end.own) return true;
    const int ours = v.pens.scored[0], theirs = v.pens.scored[1];
    if (g_end.left > 0 && !rd32(kBusy)) v.banner = ours > theirs ? MatchBanner::Won : ours < theirs ? MatchBanner::Lost : MatchBanner::Drawn;
    return true;
}

// A penalty of the match: the same choice under the score.
bool view_penalty(MatchView& v, uint32_t play) {
    const int kicker = int32_t(rd32(kBall + 0x4Cu));
    if (!player_at(kicker)) return false;
    v.scene = MatchScene::Pens, v.dark = 1 - gpu2d_light();
    g_between = kBetween;
    read_score(v, false);
    if (rd32(kBusy)) return true;
    read_goal(v.pens, !ours(player_at(kicker)));
    if (v.pens.choosing) read_kick(v, kicker);
    hide_goal(play);
    return true;
}

// The 3D scene has the whole window: the DS's small screen hid what it shows in the corner, the rival's figures in a duel.
bool view_scene(MatchView& v) {
    const uint32_t o = object(0);
    bool players;
    const uint32_t top = o && rd32(o) == kSceneClass && overlay_at(kSceneClass) == 1 ? top_object(players) : 0;
    const uint32_t board = o && !top && rd32(o) == kSceneClass && overlay_at(kSceneClass) == 1 ? kicks_board() : 0;
    if ((!top && !board) || rd8(kClock + 0x1Au)) return false;
    button_play_show(nullptr, 0);
    show_all();
    g_between = kBetween;
    v.scene = MatchScene::Scene;
    g_scene.own = true, v.dark = 1 - gpu2d_light();
    if (board) {
        if (g_kick.place < 0) read_kicker(board);  // a save state loaded in the scene
        g_kick.scene = true, g_kick.goal |= g_scene.goal_left > 0;
        read_kicks(v, board);
    }
    v.replay = g_scene.replay;
    if (g_scene.spent_left > 0) g_scene.spent_left--, v.spent[0] = g_scene.spent[0], v.spent[1] = g_scene.spent[1];
    if (g_scene.result_left > 0) {
        g_scene.result_left--;
        v.result = g_scene.result, v.result.shown = true;
        if (board) read_kick(v, g_kick.place);
        else if (players) read_shown(v, top, -1);
    }
    if (g_scene.goal_left > 0) {
        g_scene.goal_left--;
        if (const uint32_t e = board ? player_at(g_kick.place) : 0) {
            v.goal.known = true, v.goal.by.side = g_kick.side;
            v.goal.by.who = fighter(e, -1).face, v.goal.by.who.name = name_of(e);
        } else if (board) {
            v.goal.known = false;
        } else {
            v.goal.known = read_last_goal(v.goal.by);
            read_match_score(v.tally);
        }
        v.goal.shown = v.goal.known || ++g_scene.goal_waits > kGoalWaits;
    } else {
        g_scene.goal_waits = 0;
    }
    return true;
}

// From one screen of the match to the next: the score stays while the picture fades, not the DS's small screen for a moment.
bool view_between(MatchView& v) {
    const uint32_t o = object(0);
    if (g_between > 0) g_between--;
    if (g_replayed && play_object() && rd32(o + 8) == match_choice::kTold) return false;
    if (o && !(play_object() && match_choice::passing(rd32(o + 8)))) g_between = 0;  // a screen of the DS: a goal, half time
    if (!g_between) return false;
    bool players;
    const uint32_t board = kicks_board();
    if ((!top_object(players) && !board) || rd8(kClock + 0x1Au)) return false;
    button_play_show(nullptr, 0);
    show_all();
    if (board) {
        v.scene = MatchScene::Pens, v.dark = 1;  // nothing is on the screen
        read_kicks(v, board);
        return true;
    }
    v.scene = MatchScene::Play;
    read_score(v, false);
    read_field(v);
    v.tired.clear();
    return true;
}

// The whistle, then how the match ends: `v` is what the display shows without them.
void read_banner(MatchView& v) {
    if (g_end.left > 0) g_end.left--;
    const uint32_t play = play_object(), state = play ? rd32(play + 8) : 0;
    const int period = rd8(kPeriod);
    if (!play || v.scene != MatchScene::Play || period >= match_choice::kShootOut) return;
    v.banner = whistle(state);
    if (v.banner != MatchBanner::None) hide_shown(state);
    // A friendly match may have one half only: the last whistle tells, not the period.
    g_end.over = state == match_choice::kOver || (g_end.over && state == match_choice::kTold);
    if (state == match_choice::kTold && (period > 2 || g_end.over)) {
        g_end.own = true;
        if (g_end.left && !rd32(kBusy)) v.banner = g_small ? (g_end.lost ? MatchBanner::ChallengeLost : MatchBanner::ChallengeWon) : v.score[0] > v.score[1] ? MatchBanner::Won : v.score[0] < v.score[1] ? MatchBanner::Lost : MatchBanner::Drawn;
    }
    if (v.banner == MatchBanner::None) return;
    read_match_score(v.tally);
    v.dark = 1 - gpu2d_light();
}

}  // namespace

void native_match_enable(bool on) { g_on = on; }
bool native_match_enabled() { return g_on; }

void native_match_install_hooks() {
    if (g_ready || modhooks::locked()) return;
    // Both are already this cartridge's addresses (per_game).
    char where[32];
    std::snprintf(where, sizeof where, "ov001:0x%08x", unsigned(kPlayUpdate));
    modhooks::Target target, picture;
    std::string error;
    g_ready = modhooks::resolve(where, target, error) && modhooks::add(&kOwner, target, IE_HOOK_PRE, play_before, nullptr) >= 0 &&
              modhooks::add(&kOwner, target, IE_HOOK_POST, play_after, nullptr) >= 0;
    std::snprintf(where, sizeof where, "0x%08x", unsigned(kDrawPicture));
    g_ready = g_ready && modhooks::resolve(where, picture, error) &&
              modhooks::add(&kOwner, picture, IE_HOOK_PRE, picture_before, nullptr) >= 0;
    modhooks::Target shown;
    std::snprintf(where, sizeof where, "ov015:0x%08x", unsigned(kOnScreen));
    if (!modhooks::resolve(where, shown, error) || modhooks::add(&kOwner, shown, IE_HOOK_PRE, on_screen_before, nullptr) < 0)
        NTR_LOG("[match] no widescreen hook on %s %s\n", where, error.c_str());
    if (!g_ready) NTR_LOG("[match] the display has no hook on %s %s\n", where, error.c_str());
}

namespace {
bool view_match(MatchView& v) {
    bool players = false;
    if (g_on && g_ready && (view_around(v) || view_scene(v) || view_pens(v) || view_between(v))) return true;
    const uint32_t play = g_on && g_ready ? play_object() : 0, top = top_object(players);
    if (!play || !top || rd8(kClock + 0x1Au)) {
        button_play_show(nullptr, 0);
        show_all();
        return false;
    }
    const uint32_t state = rd32(play + 8);
    if (!match_choice::shown(state)) {
        button_play_show(nullptr, 0);
        show_all();
        // The ball is out: the DS has its board, which says no more than the score.
        if (state == match_choice::kPenalty) return view_penalty(v, play);
        if (players || rd8(kPeriod) >= match_choice::kShootOut) return false;
        g_between = kBetween;
        if (match_choice::replay(state) || g_replayed) {
            v.scene = MatchScene::Scene, v.dark = 1 - gpu2d_light();
            v.replay = true;
            int x = -1, y = -1, w = 0, h = 0, r[4];
            button_play_cursor(x, y, w, h);
            for (const auto what : {MatchButton::Again, MatchButton::Leave})  // a press during it brings them
                if (button_play_field_button(what == MatchButton::Again ? 4 : 5, r))
                    v.buttons.push_back({what, float(r[0]), float(r[1]), float(r[2]), float(r[3]), w > 0 && x == r[0] && y == r[1]});
            v.told = true;
            hide_shown(state);
            g_shouts.own = true, read_shouts(v);
            return true;
        }
        read_score(v, false);
        read_field(v);
        v.tired.clear();
        return true;
    }
    read_score(v, players && rd8(top + kShownCountdown));
    const int ball = int32_t(rd32(kBall + 0x48u)) >= 0 ? int32_t(rd32(kBall + 0x48u)) : int32_t(rd32(kBall + 0x4Cu));
    if (players) read_shown(v, top, ball);
    // The choice begins while the DS's screen still has its board: half a second before its players.
    const match_choice::Kind* const kind = match_choice::of_state(state);
    if (Faced now; kind && v.side[0].empty() && v.side[1].empty() && faced(*kind, now)) {
        v.side[0].push_back(fighter(now.me, ball));
        if (now.other) v.side[1].push_back(fighter(now.other, ball));
    }
    if ((players || kind) && !v.side[0].empty() && !v.side[1].empty()) {
        const int a = v.side[0][0].element, b = v.side[1][0].element;
        v.side[0][0].strong = match_choice::beats(a, b);
        v.side[1][0].strong = match_choice::beats(b, a);
    }
    if (kind) {
        read_totals(play, v);
        const Buttons b = buttons();
        if (g_asked.state == state) v.scene = g_asked.scene;
        v.choosing = choosing(state);
        v.confirm = !v.choosing && confirming(state);
        v.boxes = !v.choosing && !v.confirm && (b.list || b.ok || b.power);
        if (!button_play_taking()) g_leave = b.back;
        if (v.choosing) v.commands = g_asked.commands, v.back = v.scene == MatchScene::Block && g_leave;
        if (v.confirm) v.commands = {*chosen()}, v.back = b.back, v.power = b.power ? std::clamp<int>(rd8(play + kPower), 1, 4) : 0;
    }
    if (v.scene == MatchScene::Play) {
        read_field(v);
        read_says(v);
        v.kick = kick_waits(state);
        // The DS shows its board, not the players: ours with the ball, or the last who had it, keeps his card.
        const uint32_t holder = v.side[0].empty() && v.side[1].empty() ? player_at(ball) : 0;
        if (holder && ours(holder)) v.side[0].push_back(fighter(holder, int32_t(rd32(kBall + 0x48u))));
        for (int i = 0; i < 2; i++) {
            int r[4];
            if (button_play_field_button(i, r))
                v.buttons.push_back({i ? MatchButton::Shot : MatchButton::Timeout, float(r[0]), float(r[1]), float(r[2]), float(r[3])});
        }
    }
    int ids[9], count = 0;
    if (v.choosing)
        for (const MatchCommand& c : v.commands) ids[count++] = c.area;
    if (v.choosing && v.back) ids[count++] = kMatchBack;
    button_play_show(ids, count);
    button_play_confirm(v.confirm ? v.power : -1);
    v.focus = button_play_focus();
    read_ball(v);
    g_between = kBetween;
    hide_shown(state);
    g_says.own = v.scene == MatchScene::Play, g_shouts.own = true;
    read_shouts(v);
    return true;
}

}  // namespace

void native_match_forget() {
    g_kick = {}, g_scene = {}, g_end = {}, g_shouts = {}, g_between = 0, g_replayed = false;
    g_small = rd8(kAsks);  // the board says it, but a savestate of a duel has none on the screen: a big match has no condition
}

bool native_match_view(MatchView& v) {
    const bool shown = view_match(v);
    if (!shown || !(v.scene == MatchScene::Pens || v.pens.on)) g_kick = {};
    if (!g_scene.own) g_scene = {};  // nothing of a scene is left for the next
    if (!shown) return false;
    read_banner(v);
    return true;
}

void native_match_press(int area) { button_play_take(area); }

#else

void native_match_enable(bool) {}
bool native_match_enabled() { return false; }
void native_match_install_hooks() {}
bool native_match_view(MatchView&) { return false; }
void native_match_forget() {}
void native_match_press(int) {}

#endif

}  // namespace ntr
