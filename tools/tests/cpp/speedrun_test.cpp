// Unit tests of the speedrun timer (runtime/src/speedrun.cpp) and the match statistics
// (runtime/include/ntr/match_stats.h), run by tools/tests/test_speedrun_stats.py.
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <string>

#include <ntr/common.h>
#include <ntr/json.h>
#include <ntr/match_stats.h>
#include <ntr/speedrun.h>

// What files.cpp needs from the rest of the runtime.
namespace ntr {
void log_printf(const char*, ...) {}
const GameVersion& game_version() {
    static const GameVersion version{};
    return version;
}
}  // namespace ntr

namespace {

int g_failures = 0;

void expect(bool ok, const char* what) {
    if (!ok) {
        std::printf("FAIL: %s\n", what);
        ++g_failures;
    }
}

void run_frames(ntr::SpeedrunTimer& t, int n) {
    for (int i = 0; i < n; ++i) t.tick();
}

void test_format() {
    expect(ntr::speedrun_format(0) == "0:00.000", "format 0");
    expect(ntr::speedrun_format(60) == "0:01.003", "format one second of DS frames (59.8261 a second)");
    expect(ntr::speedrun_format(215374) == "1:00:00.001", "format an hour with hours");
    expect(ntr::speedrun_format(-60, true) == "-0:01.003", "negative delta");
    expect(ntr::speedrun_format(60, true) == "+0:01.003", "positive delta");
}

void test_runs(const std::string& dir) {
    const std::string file = dir + "/splits.json";
    ntr::SpeedrunTimer t;
    std::string error;
    expect(t.load(file, error), "a missing file is no error");
    t.tick();
    expect(t.frames() == 0, "nothing counted before the start");
    t.start();
    run_frames(t, 600);
    expect(t.split("Chapter 2", "chapter:2"), "first split");
    expect(!t.split("Chapter 2", "chapter:2"), "the same milestone splits once");
    run_frames(t, 900);
    expect(t.split("Win: A", "win:a"), "second split");
    expect(t.splits().size() == 2 && t.splits()[1].frames == 1500, "split times are run times");
    expect(t.colour(0) == ntr::SplitColour::None, "no colour without a personal best");
    expect(t.finish(), "the first run becomes the personal best");
    expect(t.attempts() == 1, "one attempt");
    expect(t.save(file, "IE2", "Any%", error), "saved");
    expect(std::filesystem::exists(dir + "/splits.lss"), "the LiveSplit file is written next to it");

    // A second run, loaded from the file: faster first segment (gold), slower second.
    ntr::SpeedrunTimer u;
    expect(u.load(file, error), "load");
    expect(u.personal_best().size() == 2 && u.personal_best()[1].frames == 1500, "personal best read back");
    expect(u.best_segment("win:a") == 900, "best segment read back");
    u.start();
    run_frames(u, 500);
    int64_t live = 0;
    expect(u.live_delta(live) && live == -100, "live delta against the next split");
    expect(u.next_split_name() == "Chapter 2", "next split name");
    u.split("Chapter 2", "chapter:2");
    expect(u.colour(0) == ntr::SplitColour::Gold, "a better segment is gold");
    run_frames(u, 1100);
    u.split("Win: A", "win:a");
    int64_t d = 0;
    expect(u.delta(1, d) && d == 100, "delta of the second split");
    expect(u.colour(1) == ntr::SplitColour::BehindLosing, "behind and losing time");
    expect(!u.finish(), "a slower run does not replace the personal best");
    expect(u.personal_best()[1].frames == 1500, "personal best kept");
    expect(u.best_segment("chapter:2") == 500, "best segment lowered by the slower run's good segment");

    // An assisted run never becomes the personal best, however fast.
    u.start();
    run_frames(u, 100);
    u.assist("rewind");
    u.assist("rewind");
    expect(u.assist_reasons().size() == 1, "a reason is recorded once");
    u.split("Chapter 2", "chapter:2");
    run_frames(u, 100);
    u.split("Win: A", "win:a");
    u.split("Win: B", "win:b");
    expect(u.colour(0) != ntr::SplitColour::Gold, "no gold in an assisted run");
    expect(u.best_segment("chapter:2") == 500, "an assisted run does not change best segments");
    expect(!u.finish(), "an assisted run is not recorded");
    expect(u.personal_best().size() == 2, "personal best untouched by the assisted run");

    // Further (more splits) beats faster.
    u.start();
    run_frames(u, 700);
    u.split("Chapter 2", "chapter:2");
    run_frames(u, 1000);
    u.split("Win: A", "win:a");
    run_frames(u, 10);
    u.split("Win: B", "win:b");
    expect(u.colour(1) == ntr::SplitColour::BehindLosing, "behind");
    expect(u.finish(), "a run with more splits is the new personal best");
    expect(u.save(file, "IE2", "Any%", error), "saved again");
    ntr::Json doc;
    FILE* f = std::fopen(file.c_str(), "rb");
    std::string text;
    char chunk[4096];
    size_t got;
    while (f && (got = std::fread(chunk, 1, sizeof chunk, f)) > 0) text.append(chunk, got);
    if (f) std::fclose(f);
    expect(ntr::json_parse(text, doc, error), "the splits file is JSON");
    expect(doc.get("segments").items().size() == 3, "three segments in the file");
    expect(doc.get("segments").items()[2].get("time").as_string() == "0:28.583", "segment time text");
    expect(doc.get("last_run").get("assisted").as_bool(true) == false, "last run not assisted");
    std::string lss = u.to_lss("IE2 <Fire>", "Any%");
    expect(lss.find("<GameName>IE2 &lt;Fire&gt;</GameName>") != std::string::npos, "LSS escapes the game name");
    expect(lss.find("<Name>Win: B</Name>") != std::string::npos, "LSS has the segments");
    expect(lss.find("<GameTime>00:00:28.5830000</GameTime>") != std::string::npos, "LSS game time");

    u.start();
    run_frames(u, 10);
    u.reset();
    expect(!u.running() && u.frames() == 0 && u.splits().empty(), "reset drops the run");
}

ntr::MatchSample sample(int holder, int team_of_holder, float bx, float by) {
    ntr::MatchSample s;
    s.open_play = true;
    for (int i = 0; i < 22; ++i) {
        s.team[i] = i < 11 ? 0 : 1;
        s.tp[i] = 50;
    }
    s.holder = holder;
    s.holder_team = team_of_holder;
    s.holder_keeper = holder == 0 || holder == 11;
    s.ball_x = bx;
    s.ball_y = by;
    s.have_keepers = true;
    s.keeper_x[0] = 308;
    s.keeper_y[0] = 690;  // our keeper at the bottom
    s.keeper_x[1] = 308;
    s.keeper_y[1] = 30;   // theirs at the top
    return s;
}

void test_match() {
    ntr::MatchStatsTracker m;
    // We hold the ball 300 frames, pass (player 5 -> 7), then shoot; their keeper catches it.
    for (int i = 0; i < 300; ++i) m.sample(sample(5, 0, 300, 400));
    for (int i = 0; i < 20; ++i) m.sample(sample(-1, -1, 300, 380 - i));
    for (int i = 0; i < 100; ++i) m.sample(sample(7, 0, 300, 200));
    for (int i = 0; i < 30; ++i) m.sample(sample(-1, -1, 300, 200 - i * 5.5f));  // reaches y 40: a shot
    m.sample(sample(11, 1, 308, 32));  // the keeper's catch
    for (int i = 0; i < 99; ++i) m.sample(sample(11, 1, 308, 32));
    const auto& us = m.team(0);
    const auto& them = m.team(1);
    expect(us.passes == 1, "one pass");
    expect(us.shots == 1, "one shot");
    expect(them.saves == 1, "one save");
    expect(them.balls_won == 1, "the catch wins the ball");
    expect(m.possession_percent(0) == 80, "possession 400 / 500 frames");
    // They lose it to a tackle, we score: a goal counts a shot even without a flight seen.
    m.sample(sample(3, 0, 300, 300));
    expect(us.balls_won == 1, "a tackle wins the ball");
    ntr::MatchSample goal = sample(-1, -1, 300, 20);
    goal.goals[0] = 1;
    m.sample(goal);
    expect(us.goals == 1 && us.shots == 2, "a goal is also a shot");
    // A technique: a player spends TP.
    ntr::MatchSample tech = sample(3, 0, 300, 300);
    tech.goals[0] = 1;
    tech.tp[3] = 30;
    m.sample(tech);
    tech.tp[3] = 31;  // TP coming back is not a technique
    m.sample(tech);
    expect(us.techniques == 1 && them.techniques == 0, "one technique");
    tech.who[3] = 14;  // a substitution: another player there, with less TP
    tech.tp[3] = 12;
    m.sample(tech);
    expect(us.techniques == 1, "a substitution is not a technique");
    // Out of open play (a set piece): no possession counted.
    const int64_t before = us.possession_frames;
    ntr::MatchSample set = sample(3, 0, 300, 300);
    set.goals[0] = 1;
    set.open_play = false;
    m.sample(set);
    expect(us.possession_frames == before, "no possession outside open play");
    m.reset();
    expect(m.team(0).goals == 0 && m.possession_percent(0) == 50, "reset");
}

}  // namespace

int main(int argc, char** argv) {
    const std::string dir = argc > 1 ? argv[1] : ".";
    test_format();
    test_runs(dir);
    test_match();
    if (g_failures) return 1;
    std::printf("ok\n");
    return 0;
}
