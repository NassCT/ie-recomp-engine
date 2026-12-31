// See tournament.h and docs/features/TOURNAMENT.md.
#include "tournament.h"

#include <cstdlib>
#include <string>
#include <utility>
#include <vector>

#include <ntr/ie2_online_hooks.h>
#include <ntr/tournament.h>

#include "game.h"
#include "game_address.h"
#include "game_files.h"
#include "pxi.h"
#include "runtime.h"

namespace ntr {

#if defined(NTR_EUROPEAN) && !defined(__ANDROID__)

namespace {

constexpr uint32_t per_game(uint32_t ie1, uint32_t ie2) { return moved(NTR_BP_GAME == 1 ? ie1 : ie2); }

constexpr uint32_t kMatch = per_game(0x020E8E00u, 0x020E8720u);
constexpr uint32_t kChooseMatch = per_game(0x0206CD78u, 0x0206DC84u);  // (match, record of games.dat): 0 when there is none
constexpr uint32_t kRuleFlags = kMatch + 0x22C + 6;  // of the match's rule: what may follow a half
constexpr uint16_t kCupRule = 0x04 | 0x08 | 0x10;    // extra time, its second half, the shoot-out
constexpr uint32_t kSetLevel = per_game(0x0206CCA4u, 0x0206DB94u);     // (match, level or 0, 0: from the average of the team)
constexpr uint32_t kTeamLevel = per_game(0x0206B4B8u, 0x0206C2A8u);    // (match, team): the average level
constexpr uint32_t kAskMode = per_game(0x0203E2FCu, 0x0203E400u);      // the application's next mode
// What the field does before a match, screen 0 standing for both: already dark or on its way? (start it) still on its way?
constexpr uint32_t kFadeStarted = per_game(0x02132E6Cu, 0x02133CD8u), kFadeOut = per_game(0x02132B88u, 0x02133A24u),
                   kFading = per_game(0x02132CD4u, 0x02133B38u);
constexpr uint32_t kFadeFrames = 6;
constexpr uint32_t kModeMatch = 2;

constexpr uint32_t kOver = per_game(0x020CACBDu, 0x020CA3FDu);        // 1 once the match is decided
constexpr uint32_t kGoals = per_game(0x020CACC6u, 0x020CA408u);       // a byte per team
constexpr uint32_t kPeriod = per_game(0x020CACBEu, 0x020CA3FFu);      // 12 and more: the shoot-out
constexpr uint32_t kShootout = per_game(0x020E9354u, 0x020E8CD4u);    // the goals of each team, then the round
constexpr uint8_t kShootoutPeriod = 12;

constexpr int kPatience = 20 * 60;  // frames for a match to open
constexpr int kPause = 3 * 60;      // in the world, between two matches
constexpr int kLastPicture = 200;   // from « Fin du match » to the end of « Victoire ! »

enum class Phase : uint8_t { Off, Asked, Keeping, Fading, Opening, Match, Leaving, Returning, Between };

struct {
    bool ready = false;
    Phase phase = Phase::Off;
    int frames = 0;  // in this phase
    std::vector<uint8_t> world, save_image;
    std::vector<tournament::Round> rounds;
    TournamentScore score;
    bool playing = false;  // the match's own « decided » is there, no longer the one of a match before
    bool ended = false, failed = false;
    int ended_for = 0;  // frames
    TournamentNews news = TournamentNews::None;
} g;

void enter(Phase phase) { g.phase = phase, g.frames = 0; }

void over(TournamentNews news) {
    g.news = news;
    enter(Phase::Off);
}

uint32_t call(Cpu& c, uint32_t fn, uint32_t r0 = 0, uint32_t r1 = 0, uint32_t r2 = 0) {
    const uint32_t sp = c.r[13];
    c.r[0] = r0, c.r[1] = r1, c.r[2] = r2;
    call_address(c, fn);
    c.r[13] = sp;
    return c.r[0];
}

std::vector<uint8_t> matches() {
    const std::string folder = NTR_BP_GAME == 1 ? std::string("data_iz/logic/") + NTR_LANGUAGE + "/" : "data_iz/logic/";
    const NitroFile* file = game_file_find(folder + "games.dat");
    return file ? game_file_current(file->id) : std::vector<uint8_t>();
}

void ask_round(int round) {
    g.score = {round};
    g.playing = g.ended = g.failed = false;
    g.ended_for = 0;
    g.world.clear();
    enter(Phase::Asked);
}

void leave(const char* why) {
    NTR_LOG("[tournament] match %d: %s, %d - %d\n", g.score.round, why, g.score.mine, g.score.theirs);
    enter(Phase::Leaving);
}

void read_score() {
    const uint8_t mine = rd8(kGoals), theirs = rd8(kGoals + 1);
    if (mine <= 99 && theirs <= 99) g.score.mine = mine, g.score.theirs = theirs;
    const uint32_t my_kicks = rd32(kShootout), their_kicks = rd32(kShootout + 4);
    g.score.shootout = rd8(kPeriod) >= kShootoutPeriod && rd32(kShootout + 8) != 0 && my_kicks <= 99 && their_kicks <= 99;
    if (g.score.shootout) g.score.my_kicks = int(my_kicks), g.score.their_kicks = int(their_kicks);
}

// Back in the world as it was: what the match has given.
void world_back(bool ok) {
    card_set_image(std::exchange(g.save_image, {}));
    card_keep_in_memory(false);
    g.world = {};
    rewind_clear();  // nor back into the match
    if (!ok) {  // the game's own title: nothing of the match may stay
        over(TournamentNews::Stopped);
        host_request_reset(0);
        return;
    }
    const TournamentScore& s = g.score;
    const bool won = s.mine > s.theirs || (s.mine == s.theirs && s.shootout && s.my_kicks > s.their_kicks);
    if (!g.ended) return over(g.failed ? TournamentNews::NotStarted : TournamentNews::Stopped);
    if (!won) return over(TournamentNews::Lost);
    if (s.round >= int(g.rounds.size())) return over(TournamentNews::Champion);
    g.news = TournamentNews::Won;
    enter(Phase::Between);
}

}  // namespace

void tournament_install() {
    const char* v = std::getenv("NTR_TOURNAMENT");
    online::Cartridge cart{};
    g.ready = v && v[0] == '1' && !host_online_session() && online::is_online_cartridge(game_version().game_code, cart, true);
}

bool tournament_ready() { return g.ready; }
bool tournament_on() { return g.phase != Phase::Off; }
bool tournament_away() { return g.phase >= Phase::Fading && g.phase <= Phase::Returning; }
bool tournament_moving() { return g.phase >= Phase::Keeping && g.phase <= Phase::Returning && g.phase != Phase::Match; }

bool tournament_takes_reset() {
    if (!tournament_away()) return false;
    if (g.phase < Phase::Leaving) leave("the game started again");
    return true;
}

TournamentNews tournament_take_news(TournamentScore& score) {
    score = g.score;
    return std::exchange(g.news, TournamentNews::None);
}

void tournament_guest_frame(Cpu& c) {
    if (g.phase != Phase::Fading) return;
    if (g.rounds.empty()) {
        const int level = int(call(c, kTeamLevel, kMatch, 0));
        g.rounds = tournament::draw(matches(), level);
        NTR_LOG("[tournament] a team of level %d, %zu matches\n", level, g.rounds.size());
        for (const tournament::Round& r : g.rounds) NTR_LOG("[tournament] match %u against team %u, level %+d\n", r.match, r.opponent, r.delta);
        g.failed = g.rounds.empty();
    }
    if (g.failed) return;
    if (call(c, kFadeStarted) == 0) {
        call(c, kFadeOut, kFadeFrames);
        return;
    }
    if (call(c, kFading) != 0) return;
    const tournament::Round& round = g.rounds[size_t(g.score.round - 1)];
    g.failed = call(c, kChooseMatch, kMatch, round.match) == 0;
    if (g.failed) return;
    call(c, kSetLevel, kMatch, 0, uint32_t(int32_t(round.delta)));
    call(c, kAskMode, kModeMatch);
    enter(Phase::Opening);
}

void tournament_frame(const TournamentWorld& world) {
    g.frames++;
    switch (g.phase) {
    case Phase::Off:
        if (!world.asked || !world.calm) break;
        g.rounds.clear();
        ask_round(1);
        break;
    case Phase::Asked:
        // Not on a frame the rewind keeps, nor while a save is still on its way to the disk.
        if (world.calm && !card_save_unwritten() && moment_request_keep([](std::vector<uint8_t>&& moment) { g.world = std::move(moment); })) enter(Phase::Keeping);
        else if (g.frames > kPatience) over(TournamentNews::NotStarted);
        break;
    case Phase::Keeping:
        if (g.world.empty()) {
            if (g.frames > 1) over(TournamentNews::NotStarted);  // said in the log
            break;
        }
        g.save_image = card_save_data();
        card_keep_in_memory(true);
        rewind_clear();  // no goal of before is played again on the way
        g.news = TournamentNews::Round;
        enter(Phase::Fading);
        break;
    case Phase::Fading:
        if (g.failed || g.frames > kPatience) g.failed = true, leave("cannot be opened");
        break;
    case Phase::Opening:
        if (world.in_match) {
            NTR_LOG("[tournament] match %d opens\n", g.score.round);
            enter(Phase::Match);
        } else if (g.frames > kPatience) {
            g.failed = true, leave("did not open");
        }
        break;
    case Phase::Match:
        // As in the cup of the story: a friendly stops at a draw. The game reads its rule again while the match opens.
        if (world.in_match) wr16(kRuleFlags, rd16(kRuleFlags) | kCupRule);
        if (!g.playing) {
            g.playing = world.in_match && rd8(kOver) == 0;
            if (g.playing) rewind_clear();  // it stops at this match
            if (!world.in_match) leave("left");
            break;
        }
        g.ended_for = rd8(kOver) == 1 ? g.ended_for + 1 : 0;
        if (g.ended_for) read_score(), g.ended = true;
        else if (world.in_match) g.ended = false;  // the rewind went back before the end
        // The page of the experience and the items comes next, which are not for this match.
        if (g.ended_for >= kLastPicture) leave("over");
        else if (!world.in_match) leave(g.ended ? "over" : "left");
        break;
    case Phase::Leaving:
        if (moment_request_load(g.world, world_back)) enter(Phase::Returning);
        break;
    case Phase::Returning: break;
    case Phase::Between:
        if (world.asked) return over(TournamentNews::Stopped);
        if (world.calm && g.frames >= kPause) ask_round(g.score.round + 1);
        break;
    }
}

#else

void tournament_install() {}
bool tournament_ready() { return false; }
bool tournament_on() { return false; }
bool tournament_away() { return false; }
bool tournament_moving() { return false; }
bool tournament_takes_reset() { return false; }
TournamentNews tournament_take_news(TournamentScore&) { return TournamentNews::None; }
void tournament_guest_frame(Cpu&) {}
void tournament_frame(const TournamentWorld&) {}

#endif

}  // namespace ntr
