// The match shown by the port's own display (roadmap 4.9, docs/features/NATIVE-SCREENS.md): the score and the clock,
// the players of a duel or of a shot with their energy, the advantage the game gives them, and the commands to choose
// from, drawn at the window's resolution over the field (ui::match_hud). It takes the place of the DS's small screen
// and of its command boxes in widescreen.
//
// Read-only: every frame is read again from the game's memory, so savestates, the rewind and the replays show what
// they should; the choices are pressed by button_play.cpp. What the game does not tell the player is not shown: the
// rival's command, the odds, a result before its scene.
//
// Off unless [video] native_screens or NTR_NATIVE_SCREENS=1 asks for it. The French cartridges of IE1 and IE2 only.
#pragma once

#include <cstdint>
#include <string>
#include <vector>

#include <ntr/native_team.h>

namespace ntr {

enum class MatchScene {
    Play,     // the ball is in play, or waits for a kick
    Take,     // a duel: our player goes for the ball
    Keep,     // a duel: our player has the ball
    Shoot,    // our player shoots
    Block,    // a rival's shot goes past our player
    Save,     // a rival's shot reaches our goalkeeper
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
    int area = 0;  // the game's touch area, for native_match_press
    std::string name;
    int kind = 0;  // 0 a plain command, 1 dribble, 2 block, 3 shot, 4 save
    int element = 0, cost = 0, level = 0;
    MatchBar bar = MatchBar::None;
};

struct MatchView {
    MatchScene scene = MatchScene::Play;
    std::string team[2];  // ours, theirs
    int score[2] = {}, seconds = 0;
    int half = 0;  // 1 or 2; 0: not one of them
    bool countdown = false;
    bool burning[2] = {};  // the burning phase of each team
    std::vector<MatchFighter> side[2];
    bool advantage = false;
    int total[2] = {};
    bool choosing = false;  // the commands are shown
    bool boxes = false;     // the DS's own boxes are at the bottom: OK, the power or the kind of a shot
    std::vector<MatchCommand> commands;
    int focus = 0;  // the area under the cursor
    float dark = 0;
    // The ball and the player who has it or the buttons move, on the bottom screen (pixels).
    bool ball_seen = false;
    float ball_x = 0, ball_y = 0;
};

void native_match_enable(bool on);
bool native_match_enabled();
void native_match_install_hooks();
// The display to draw now; false: the DS's own screens stay.
bool native_match_view(MatchView& out);
void native_match_press(int area);  // a click on a command

}  // namespace ntr
