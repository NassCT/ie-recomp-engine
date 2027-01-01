// The speedrun timer and the match statistics during play (docs/features/SPEEDRUN-STATS.md):
// what the game's memory says each frame, fed to SpeedrunTimer (ntr/speedrun.h) and
// MatchStatsTracker (ntr/match_stats.h). host.cpp calls speedrun_frame() once per game frame
// (never while the pause menu is open: its time is not counted) and draws what they hold.
//
// Splits come by themselves: a story match won (11 against 11, the score read when the match's
// overlay goes away), a new chapter (read from the save when the game saves), the end of the
// story. The run starts when the player leaves the title screen, or with L + R + Select held
// one second. Rewind, fast forward, savestates and NTR_POKE mark the run as assisted.
#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <string_view>

#include <ntr/guest.h>
#include <ntr/match_stats.h>
#include <ntr/runtime.h>
#include <ntr/savedata.h>
#include <ntr/speedrun.h>
#include <ntr/ui.h>

#include "game.h"
#include "rumble.h"
#include "runtime.h"
#include "tournament.h"
#include "versus.h"
#include "wm_link.h"

namespace ntr {

namespace {

constexpr int kScreenStory = 1, kScreenMatch = 2, kScreenTitle = 3;  // presence_screen()
constexpr int kResetHold = 60;                     // frames of L + R + Select for a new run
constexpr uint16_t kResetCombo = (1u << 9) | (1u << 8) | (1u << 2);  // L, R, Select (KEYINPUT bits)
constexpr int kHoldMost = 1800;  // the longest the statistics page is held for a goal not shown yet (30 s; 4 to 11 seen)
[[maybe_unused]] constexpr int kFullTeam = 8;  // at least this many players a side: an 11-a-side match, not a 4-a-side duel

struct Game {
    bool timer_on = false;
    bool stats_on = true;
    SpeedrunTimer timer;
    std::string file;
    bool loaded = false;
    int screen = 0;
    int last_chapter = -1;
    int wins = 0;  // story matches won in this run
    bool finished_story = false;
    int reset_held = 0;
    bool from_title = false;     // the title screen was the last screen before the story
    std::string pending_assist;  // used while no run went: counts if a run starts this frame
    // The match in progress, or the last one.
    bool in_match = false;
    bool console_reset = false;  // asked for during a match: its last frames start no new one
    bool have_match = false;
    bool training_solo = false;
    bool tournament = false;  // not a match of the player's game (tournament.h)
    bool training_interrupted = false;
    MatchStatsTracker stats;
    // What the pause menu's page shows during the match: `stats`, held from the moment the game decides
    // a goal to the one it shows it, or the page would tell the end of the shot.
    MatchStatsTracker page;
    int held = 0;  // frames it has been held for
    MatchRumble rumble;  // what the gamepad makes felt of it
    RumblePulse pulse;   // this frame's
    std::string home, away;
    int goals[2] = {0, 0};
    int players[2] = {0, 0};  // the most players seen on the field per side
    // The card after the final whistle.
    bool card_pending = false;
    bool told = false;  // by the page at the end of the match: no card
    long long frame = 0;  // frames seen by speedrun_frame()
} g;

std::string game_title() { return std::string(game_version().title); }

void save_file() {
    if (g.file.empty()) return;
    std::string error;
    if (!g.timer.save(g.file, game_title(), "Any%", error)) NTR_LOG("[speedrun] %s\n", error.c_str());
}

void load_file() {
    if (g.loaded) return;
    g.loaded = true;
    if (const char* env = std::getenv("NTR_SPEEDRUN_FILE"); env && *env) g.file = env;
    else g.file = host_data_path() + "speedrun/" + file_stem() + ".json";
    std::string error;
    if (!g.timer.load(g.file, error)) NTR_LOG("[speedrun] %s\n", error.c_str());
}

void new_run(const char* why) {
    load_file();
    if (g.timer.running() && g.timer.finish()) NTR_LOG("[speedrun] new personal best\n");
    g.timer.start();
    if (!g.pending_assist.empty()) g.timer.assist(g.pending_assist);  // a savestate loaded from the title screen
    g.last_chapter = -1;
    g.wins = 0;
    g.finished_story = false;
    NTR_LOG("[speedrun] run started (%s)\n", why);
    session_event("speedrun: run started (%s)", why);
}

void split(const std::string& name, const std::string& key) {
    if (!g.timer.split(name, key)) return;
    NTR_LOG("[speedrun] split %s at %s%s\n", key.c_str(), speedrun_format(g.timer.frames()).c_str(),
            g.timer.assisted() ? " (assisted)" : "");
    save_file();
}

// --- the match ---------------------------------------------------------------------------

void read_sample(MatchSample& s) {
#ifdef NTR_MATCH_GOALS_REAL
    s.goals[0] = rd8(NTR_MATCH_GOALS_REAL);
    s.goals[1] = rd8(NTR_MATCH_GOALS_REAL + 1);
    if (s.goals[0] > 99 || s.goals[1] > 99) s.goals[0] = s.goals[1] = 0;
#endif
#ifdef NTR_MATCH_ROSTER_TP
    s.open_play = match_open_play();
    static_assert(NTR_MATCH_ROSTER_COUNT <= MatchSample::kPlayers, "a sample has a place for each roster entry");
    MatchOnField field[MatchSample::kPlayers];
    int on_field[2] = {0, 0};
    const int n = match_on_field(field, MatchSample::kPlayers);
    for (int i = 0; i < n; ++i) {
        const MatchOnField& p = field[i];
        const int team = p.rival ? 1 : 0;
        s.team[p.index] = team;
        s.tp[p.index] = p.tp;
        s.who[p.index] = p.rank;
        ++on_field[team];
        if (p.keeper) {  // where each goal is
            s.keeper_x[team] = p.x;
            s.keeper_y[team] = p.y;
            s.have_keeper[team] = true;
        }
        if (p.holder) {
            s.holder = p.index;
            s.holder_team = team;
            s.holder_keeper = p.keeper;
        }
    }
    for (int t = 0; t < 2; ++t) g.players[t] = std::max(g.players[t], on_field[t]);
    s.ball_x = float(int32_t(rd32(NTR_MATCH_BALL))) / 4096.0f;
    s.ball_y = float(int32_t(rd32(NTR_MATCH_BALL + 4))) / 4096.0f;
#endif
}

void match_started() {
    g.in_match = true;
    g.have_match = true;
    g.training_solo = !versus_on() && wm_link() == nullptr;
    g.training_interrupted = false;
    g.tournament = tournament_away();
    g.stats.reset();
    g.page.reset();
    g.held = 0;
    g.rumble.reset();
    g.goals[0] = g.goals[1] = 0;
    g.players[0] = g.players[1] = 0;
    g.home = g.away = "";
    g.card_pending = g.told = false;
    NTR_LOG("[stats] match started\n");
}

void match_ended() {
    g.in_match = false;
    const TeamMatchStats &h = g.stats.team(0), &a = g.stats.team(1);
    NTR_LOG("[stats] match over %d-%d (%s vs %s): possession %d%%, shots %d-%d, saves %d-%d, passes %d-%d, "
            "balls won %d-%d, techniques %d-%d, %d-%d players\n",
            g.goals[0], g.goals[1], g.home.c_str(), g.away.c_str(), g.stats.possession_percent(0), h.shots, a.shots,
            h.saves, a.saves, h.passes, a.passes, h.balls_won, a.balls_won, h.techniques, a.techniques, g.players[0],
            g.players[1]);
    if (g.stats_on && !g.told && g.stats.frames() > 600) g.card_pending = true;  // not for a match left at once
    // A story match won (11 against 11; the 4-a-side duels of the field are not milestones).
#ifdef NTR_MATCH_ROSTER_TP
    // Nobody read at all: an address is wrong on this cartridge, the win still counts.
    const bool unread = g.players[0] == 0 && g.players[1] == 0;
    const bool full = unread || (g.players[0] >= kFullTeam && g.players[1] >= kFullTeam);
#else
    const bool full = true;  // the teams are not read on this cartridge: every match counts
#endif
    if (g.goals[0] > g.goals[1] && full && !g.tournament && g.timer.running()) {
        ++g.wins;
        // A rival the story has not named yet ("???") is known by the number of the win.
        const std::string rival = g.away.empty() ? "#" + std::to_string(g.wins) : g.away;
        split(std::string(L("Win:")) + " " + rival, "win:" + ascii_fold(rival));
    }
}

void match_frame() {
    MatchSample s;
    read_sample(s);
    g.stats.sample(s);
    // Never for good: a score written another way (a shoot-out) goes through after kHoldMost frames.
    int real[2], shown[2];
    const bool scores = match_goals_now(real, shown);
    if (!scores) shown[0] = shown[1] = -1;
    g.pulse = g.rumble.frame(s, match_duel_asked(), shown);
    const bool ahead = scores && real[0] + real[1] > shown[0] + shown[1];
    g.held = ahead ? g.held + 1 : 0;
    if (!ahead || g.held > kHoldMost) g.page = g.stats;
    if (s.open_play) g.told = false;  // a state of this match was loaded after its end
    // NTR_STATS_LOG=n: a [stats] line every n frames of the match (measurements, tests).
    static const int log_every = [] {
        const char* env = std::getenv("NTR_STATS_LOG");
        return env ? std::atoi(env) : 0;
    }();
    if (log_every > 0 && g.stats.frames() % log_every == 0) {
        const TeamMatchStats &h = g.stats.team(0), &a = g.stats.team(1);
        NTR_LOG("[stats] %lld: open %d holder %d (team %d) ball %.0f,%.0f goals %d-%d possession %d%% shots %d-%d "
                "saves %d-%d passes %d-%d won %d-%d techniques %d-%d\n",
                (long long)g.stats.frames(), s.open_play, s.holder, s.holder_team, s.ball_x, s.ball_y, h.goals, a.goals,
                g.stats.possession_percent(0), h.shots, a.shots, h.saves, a.saves, h.passes, a.passes, h.balls_won,
                a.balls_won, h.techniques, a.techniques);
    }
    g.goals[0] = s.goals[0];
    g.goals[1] = s.goals[1];
    if (g.home.empty()) g.home = presence_team_name(0);
    if (g.away.empty()) g.away = presence_team_name(1);
}

}  // namespace

void speedrun_frame(bool timer_on, bool stats_on, uint16_t ds_buttons) {
    g.stats_on = stats_on;
    if (timer_on != g.timer_on) {
        g.timer_on = timer_on;
        if (timer_on) {
            load_file();
        } else if (g.timer.running()) {
            g.timer.finish();
            save_file();
            g.timer.reset();
        }
    }
    const int screen = presence_screen();
    // NTR_STATS_CARD=frame: the card of the match so far comes up at that frame (screenshots, tests).
    static const long long card_frame = [] {
        const char* env = std::getenv("NTR_STATS_CARD");
        return env ? std::atoll(env) : -1LL;
    }();
    ++g.frame;
    if (g.frame == card_frame && g.have_match) g.card_pending = true;
    // The match: from the overlay of the match to the next screen.
    if (screen != kScreenMatch) g.console_reset = false;
    if (screen == kScreenMatch && !g.in_match && !g.console_reset) match_started();
    g.pulse = {};
    if (g.in_match) {
        if (screen == kScreenMatch) match_frame();
        else match_ended();
    }
    if (g.timer_on) {
        // From the title screen to the story (a video between them, the new game's, is fine;
        // the title's own demo video comes back to the title).
        if (screen == kScreenTitle) g.from_title = true;
        else if (screen == kScreenMatch) g.from_title = false;
        if (screen == kScreenStory && g.from_title) {
            g.from_title = false;
            new_run("left the title screen");
        }
        if ((ds_buttons & kResetCombo) == kResetCombo) {
            if (++g.reset_held == kResetHold) {
                g.pending_assist.clear();  // a fresh start, whatever was used before it
                new_run("L + R + Select");
            }
        } else {
            g.reset_held = 0;
        }
        if (screen == kScreenTitle) g.pending_assist.clear();
        g.timer.tick();
    }
    g.screen = screen;
}

void speedrun_assist(const char* reason) {
    if (!reason || !*reason) return;
    // Do not count objectives through a rewound, loaded or edited timeline. The speedrun timer
    // need not be enabled: the optional match page may be the only feature in use.
    if (g.in_match && (std::string_view(reason) == "rewind" || std::string_view(reason) == "save_state" ||
                       std::string_view(reason) == "debug")) {
        g.training_interrupted = true;
        g.stats.resync();
        g.rumble.reset();
    }
    if (!g.timer_on) return;
    if (!g.timer.running()) {
        g.pending_assist = reason;  // kept until the title screen: a run starting now is assisted
        return;
    }
    if (!g.timer.assisted()) NTR_LOG("[speedrun] run assisted (%s)\n", reason);
    g.timer.assist(reason);
}

void speedrun_save_changed(const SaveSummary& save) {
    if (!g.timer_on || !g.timer.running() || !save.valid || save.empty) return;
    if (g.last_chapter >= 0 && save.chapter > g.last_chapter) {
        char name[64];
        std::snprintf(name, sizeof name, L("Chapter %d"), save.chapter);
        split(name, "chapter:" + std::to_string(save.chapter));
    }
    g.last_chapter = save.chapter;
    if (save.finished && !g.finished_story) {
        g.finished_story = true;
        split(L("The end"), "end");
        if (g.timer.finish()) NTR_LOG("[speedrun] new personal best\n");
        save_file();
    }
}

void speedrun_shutdown() {
    if (!g.timer.running()) return;
    if (g.timer.finish()) NTR_LOG("[speedrun] new personal best\n");
    save_file();
}

void speedrun_console_reset() {
    if (!g.in_match) return;
    match_ended();
    g.console_reset = true;
}

void speedrun_restart() {
    if (g.timer_on) new_run("menu");
}

const SpeedrunTimer& speedrun_timer() { return g.timer; }
const std::string& speedrun_file() { return g.file; }

RumblePulse match_rumble() { return g.pulse; }

bool match_stats_view(ui::MatchStatsView& view) {
    if (!g.have_match) return false;
    view.stats = g.in_match ? &g.page : &g.stats;
    view.home = g.home;
    view.away = g.away;
#ifdef NTR_MATCH_ROSTER_TP
    view.detailed = true;
#else
    view.detailed = false;
#endif
    view.live = g.in_match;
    view.training_solo = g.training_solo && !versus_on() && wm_link() == nullptr;
    view.training_interrupted = g.training_interrupted;
    return true;
}

bool match_stats_take_card() {
    const bool pending = g.card_pending;
    g.card_pending = false;
    return pending;
}

void match_stats_told() {
    g.told = true;
    g.card_pending = false;
}

}  // namespace ntr
