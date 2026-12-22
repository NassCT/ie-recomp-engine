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

#include <ntr/guest.h>
#include <ntr/match_stats.h>
#include <ntr/runtime.h>
#include <ntr/savedata.h>
#include <ntr/speedrun.h>
#include <ntr/ui.h>

#include "game.h"
#include "runtime.h"

namespace ntr {

namespace {

constexpr int kScreenStory = 1, kScreenMatch = 2, kScreenTitle = 3;  // presence_screen()
constexpr int kResetHold = 60;                     // frames of L + R + Select for a new run
constexpr uint16_t kResetCombo = (1u << 9) | (1u << 8) | (1u << 2);  // L, R, Select (KEYINPUT bits)
constexpr int kFullTeam = 8;  // at least this many players a side: an 11-a-side match, not a 4-a-side duel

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
    bool have_match = false;
    MatchStatsTracker stats;
    std::string home, away;
    int goals[2] = {0, 0};
    int players[2] = {0, 0};  // the most players seen on the field per side
    // The card after the final whistle.
    bool card_pending = false;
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

#ifdef NTR_STATS_ROSTER
// The play screen is the scene manager's current object and says 4 in open play.
bool open_play() {
    const uint32_t obj = rd32(NTR_STATS_PLAY_MANAGER + 0x80);
    if (obj < 0x02000000u || obj >= 0x02400000u - 0x24) return false;
    return rd32(obj) == NTR_STATS_PLAY_CLASS && rd32(obj + 8) == 4 && rd8(obj + 0x20) == 1;
}

float fixed_px(uint32_t addr) { return float(int32_t(rd32(addr))) / 4096.0f; }
#endif

void read_sample(MatchSample& s) {
#ifdef NTR_MATCH_GOALS_REAL
    s.goals[0] = rd8(NTR_MATCH_GOALS_REAL);
    s.goals[1] = rd8(NTR_MATCH_GOALS_REAL + 1);
    if (s.goals[0] > 99 || s.goals[1] > 99) s.goals[0] = s.goals[1] = 0;
#endif
#ifdef NTR_STATS_ROSTER
    s.open_play = open_play();
    int on_field[2] = {0, 0};
    for (int i = 0; i < MatchSample::kPlayers; ++i) {
        const uint32_t e = NTR_STATS_ROSTER + uint32_t(i) * NTR_STATS_ROSTER_SIZE;
        const unsigned slot = rd16(e + NTR_STATS_ROSTER_SLOT);
        const uint32_t place = rd32(e + NTR_STATS_ROSTER_PLACE);
        // The bench (slot 32 and more), and the unused entries after the last player (no place).
        if (slot >= 32 || place < 0x02000000u || place >= 0x02400000u - 8) continue;
        const int team = slot >= 16 ? 1 : 0;
        s.team[i] = team;
        s.tp[i] = rd16(e + NTR_STATS_ROSTER_TP);
        ++on_field[team];
        if (slot == 0 || slot == 16) {  // the keepers: where each goal is
            s.keeper_x[team] = fixed_px(place);
            s.keeper_y[team] = fixed_px(place + 4);
            s.have_keepers = true;
        }
    }
    for (int t = 0; t < 2; ++t) g.players[t] = std::max(g.players[t], on_field[t]);
    const int holder = int32_t(rd32(NTR_STATS_BALL + NTR_STATS_BALL_HOLDER));
    if (holder >= 0 && holder < MatchSample::kPlayers && s.team[holder] >= 0) {
        s.holder = holder;
        s.holder_team = s.team[holder];
        const unsigned slot = rd16(NTR_STATS_ROSTER + uint32_t(holder) * NTR_STATS_ROSTER_SIZE + NTR_STATS_ROSTER_SLOT);
        s.holder_keeper = slot == 0 || slot == 16;
    }
    s.ball_x = fixed_px(NTR_STATS_BALL);
    s.ball_y = fixed_px(NTR_STATS_BALL + 4);
#endif
}

void match_started() {
    g.in_match = true;
    g.have_match = true;
    g.stats.reset();
    g.goals[0] = g.goals[1] = 0;
    g.players[0] = g.players[1] = 0;
    g.home = g.away = "";
    g.card_pending = false;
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
    if (g.stats_on && g.stats.frames() > 600) g.card_pending = true;  // not for a match left at once
    // A story match won (11 against 11; the 4-a-side duels of the field are not milestones).
#ifdef NTR_STATS_ROSTER
    const bool full = g.players[0] >= kFullTeam && g.players[1] >= kFullTeam;
#else
    const bool full = true;  // the teams are not read on this cartridge: every match counts
#endif
    if (g.goals[0] > g.goals[1] && full && g.timer.running()) {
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
    if (screen == kScreenMatch && !g.in_match) match_started();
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
    if (!g.timer_on || !reason || !*reason) return;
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

void speedrun_restart() {
    if (g.timer_on) new_run("menu");
}

const SpeedrunTimer& speedrun_timer() { return g.timer; }
const std::string& speedrun_file() { return g.file; }

bool match_stats_view(ui::MatchStatsView& view) {
    if (!g.have_match) return false;
    view.stats = &g.stats;
    view.home = g.home;
    view.away = g.away;
#ifdef NTR_STATS_ROSTER
    view.detailed = true;
#else
    view.detailed = false;
#endif
    view.live = g.in_match;
    return true;
}

bool match_stats_take_card() {
    const bool pending = g.card_pending;
    g.card_pending = false;
    return pending;
}

}  // namespace ntr
