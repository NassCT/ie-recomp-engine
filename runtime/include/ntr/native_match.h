// The match shown by the port's own display (roadmap 4.9, docs/features/NATIVE-SCREENS.md): the score and the clock,
// the players of a duel or of a shot with their energy, the advantage the game gives them, and the commands to choose
// from, drawn at the window's resolution over the field (ui::match_hud). It takes the place of the DS's small screen
// and of its command boxes in widescreen.
//
// Read-only: every frame is read again from the game's memory, so savestates, the rewind and the replays show what
// they should; the choices are pressed by button_play.cpp. What the game does not tell the player is not shown: the
// rival's command, the odds, a result before its scene.
//
// Off unless [video] interface = native or NTR_INTERFACE=new asks for it. The European cartridges of IE1 and IE2 only.
#pragma once

#include <cstdint>
#include <string>
#include <utility>
#include <vector>

#include <ntr/native_stats.h>
#include <ntr/native_team.h>

namespace ntr {

enum class MatchScene {
    Play,     // the ball is in play, or waits for a kick
    Take,     // a duel: our player goes for the ball
    Keep,     // a duel: our player has the ball
    Shoot,    // our player shoots
    Block,    // a rival's shot goes past our player
    Save,     // a rival's shot reaches our goalkeeper
    Place,    // before a kick: our players can be moved
    Timeout,  // the game waits for instructions
    Scene,    // a 3D scene or a goal's replay: only what comes out of it, and the DS's small screen is not over it
    Pens,     // the shoot-out: the kicks, whose turn it is, the zone to choose
};

// Why a command cannot be taken now, from the game's own check.
enum class MatchBar { None, Energy, Partners, Keeper, NotNow };

struct MatchFighter {
    std::string name;
    int number = 0, element = 0;  // 1 wind, 2 wood, 3 fire, 4 earth
    int fp = 0, fp_max = 0, tp = 0, tp_max = 0;
    bool ball = false;
    bool strong = false;  // his element beats the other's
    TeamPlayer face;      // only its picture
};

struct MatchCommand {
    int area = 0;     // the game's touch area, for native_match_press
    uint32_t id = 0;  // the game's number of it
    std::string name;
    int kind = 0;  // 0 a plain command, 1 dribble, 2 block, 3 shot, 4 save
    int element = 0, cost = 0, level = 0;
    MatchBar bar = MatchBar::None;
    char sign = '\0';  // L, C, B; the game still decides the availability above
};

// Someone on the field, for the small map: 0 to 1 from the left and from the top of the field.
struct MatchDot {
    float x = 0, y = 0;
    int side = 0;  // 0 ours, 1 theirs, 2 the ball alone
    bool ball = false;
};

// The buttons a DS shows on the field: where, on the bottom screen (pixels). The stylus still presses the game's own.
struct MatchButton {
    enum What { Timeout, Shot, Start, Continue, Menu, Again, Leave, Flee } what = Timeout;
    float x0 = 0, y0 = 0, x1 = 0, y1 = 0;
    bool chosen = false;  // the cursor is on it
};

// The name of someone on the field, under him: where his feet are, on the bottom screen (pixels).
struct MatchTag {
    std::string name;
    int element = 0, side = 0;
    float x = 0, y = 0;
    bool held = false;  // being moved
};

// What the DS writes over a player's head after what he did: he saw it, « Missed! », « Direct! » and « In force! » for a
// shot, « Nice! », one of his techniques has grown (IE2). x and y: the foot of the box.
struct MatchShout {
    enum What : uint8_t { Look, Missed, Direct, Force, Nice, Grown } what = Look;
    float x = 0, y = 0;
};

// Why the game does not start yet, in its own words, at the placement.
enum class MatchPlacing { Fine, NobodyNear, TooNear, InTheArea };

// What comes out of a 3D scene, when the game shows it: the last figures of a duel or a shot, a goal.
struct MatchResult {
    bool shown = false;
    int total[2] = {};      // ours, theirs; they roll before they stop
    bool better[2] = {};    // the game's own mark, once they have stopped
};
struct MatchGoal {
    bool shown = false, known = false;  // `known`: `by` is who scored
    StatsGoal by;
};

// A penalty: the goal to aim at or to protect and its zones, on the bottom screen (pixels), and the kicks of a shoot-out.
struct MatchZone {
    float x0 = 0, y0 = 0, x1 = 0, y1 = 0;
    bool lit = false;  // the one under the stylus or the cursor
};
struct MatchPens {
    bool on = false;       // the shoot-out: the kicks are known
    int kicks[2][5] = {};  // 0 to come, 1 scored, 2 missed
    int scored[2] = {};
    int turn = -1;  // whose kick it is now, -1 between two of them
    bool choosing = false, protect = false;
    MatchZone goal;
    std::vector<MatchZone> zones;
};

// What is written across the picture: at a whistle what follows, or that the match is over; then how it ends.
enum class MatchBanner { None, HalfTime, NormalTime, ExtraHalf, ShootOut, FullTime, Won, Lost, Drawn, ChallengeWon, ChallengeLost };

struct MatchView {
    MatchScene scene = MatchScene::Play;
    std::string team[2];  // ours, theirs
    int score[2] = {}, seconds = 0;
    int half = 0;  // 1 or 2, 3 extra time; 0: not one of them
    bool countdown = false;
    std::string asks;  // a match of four: how to win it
    bool kick = false;  // the match waits for the player to choose where his kick goes
    bool burning[2] = {};  // the burning phase of each team
    int flames[2] = {};    // what is left of it, 0 to 7, counted as the game does
    std::vector<MatchFighter> side[2];
    bool advantage = false;
    int total[2] = {};
    bool choosing = false;  // the commands are shown
    bool boxes = false;     // the DS's own boxes are at the bottom instead
    // `back` with the commands: a block can be left alone.
    // What comes after a command: `commands` has it alone, with OK, back and the power of a shot (1 to 4, 0: none).
    bool confirm = false, back = false;
    int power = 0;
    std::vector<MatchCommand> commands;
    int focus = 0;  // the area under the cursor
    // In play: everyone on the field, the part of it on the bottom screen (left, top, right, bottom, in the same
    // measure) and ours who are tired, the game's own word: less than half of their FP.
    std::vector<MatchDot> map;
    float field_w = 0, field_h = 0;  // the field, in pixels
    float seen[4] = {};
    std::vector<MatchFighter> tired;
    std::vector<MatchButton> buttons;
    // The placement and the time-out. Not told while the story speaks over them.
    std::vector<MatchTag> tags;
    bool replay = false;  // the goal seen again, on the field with its two buttons once a key is pressed
    bool told = false, shown = false;  // `shown`: the placement begins with a view of the two teams
    MatchPlacing placing = MatchPlacing::Fine;
    std::vector<std::pair<const char*, const char*>> keys;  // what the other buttons do: the DS's button, the text
    MatchBanner banner = MatchBanner::None;  // it is alone in the picture
    MatchScore tally;                       // with a banner or a goal
    float dark = 0;
    // The ball and the player who has it or the buttons move, on the bottom screen (pixels).
    bool ball_seen = false;
    float ball_x = 0, ball_y = 0;
    MatchTag says;  // what a player says in play (`name`; empty: nobody speaks), x and y the top of his head
    std::vector<MatchShout> shouts;
    MatchResult result;
    MatchGoal goal;
    MatchPens pens;
    int spent[2] = {-1, -1};  // in a 3D scene, the TP of the one who uses a technique: left, and before it, out of 100
};

void native_match_enable(bool on);
bool native_match_enabled();
void native_match_install_hooks();
// The display to draw now; false: the DS's own screens stay.
bool native_match_view(MatchView& out);
void native_match_forget();  // another state of the game was loaded
// Areas: the first command, those of the confirmation, the first of the four powers.
constexpr int kMatchFirst = 0x27, kMatchOk = 2, kMatchBack = 3, kMatchPower = 0x23;
void native_match_press(int area);  // a click on a command

}  // namespace ntr
