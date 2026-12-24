// The crest of the multiplayer's team (native_emblem.h). Two scenes of the cartridge, both in overlay 39 of IE1 and 44 of
// IE2, the same code: the choice (0x64), then the question that keeps the name and the crest (0x65).
// docs/features/NATIVE-SCREENS.md.
#include <ntr/native_emblem.h>

#include <algorithm>
#include <utility>

#include "list_rules.h"
#include "native_game.h"

namespace ntr {

#ifdef NTR_NATIVE_SCREENS

using namespace native;

namespace {

constexpr uint32_t kChoice = 0x64, kQuestion = 0x65;
constexpr uint32_t mark_of(uint32_t scene) { return kept_mark(scene, 1); }  // the version goes up when Kept changes

constexpr int kFirstCrest = 0x65;  // the number of the first one among the teams'

// The name being written (native_name.cpp): its letters, the crest, 1 for a team that is not the story's.
constexpr uint32_t kName = per_game(0x020C5014u, 0x020C4A14u), kLetters = kName + 0x14, kCrest = kName + 0x5F, kOther = kName + 0x72;
constexpr uint32_t kNameSize = 0x19, kTeamCrest = 0x2D;  // of a team, its name first
constexpr uint32_t kFlags = per_game(0x020D4280u, 0x020D3B60u);
constexpr uint32_t kChosenFlag = 0x12C, kKeptFlag = 0x12D;  // what the scene before reads: 1 chosen; 1 kept, 2 thrown away
constexpr uint32_t kSetFlag = per_game(0x0209B7B0u, 0x0209E684u);   // (flags, number, value)
constexpr uint32_t kHasOther = per_game(0x0203E30Cu, 0x0203E410u);  // (): 1 asks again before a name is kept
// The number of the game's sentences, in its table (NTR_MENU_WORDS).
constexpr uint32_t kSecondWords = per_game(0x150u, 0x13Au), kThirdWords = per_game(0x10Bu, 0xF5u);

struct Kept {
    uint32_t mark = 0;
    int16_t frames = 0, leaving = 0;
    int16_t chosen = 0, step = 0;  // `step`: of the question, from 0
    int16_t yes = 1, unused = 0;
    uint32_t words = 0;  // where the sentence of the step is, 0: ours
};

bool wanted() { return true; }
void forget() {}
void off(const Game&) {}  // nothing waits

// The frames every scene has: false while it opens or closes, `closed` once it is dark.
bool runs(Kept& p, bool& closed) {
    p.frames = int16_t(std::clamp(p.frames + 1, 0, 100));
    closed = false;
    if (p.leaving) {
        p.leaving = int16_t(std::clamp<int>(p.leaving, 1, kFadeFrames) - 1);
        closed = !p.leaving;
        return false;
    }
    return p.frames >= kFadeFrames;
}

void leave(const Game& game, Kept& p) {
    p.leaving = kFadeFrames;
    fade_out(game);
}

void close(const Game& game, Kept& p, uint32_t scene) {
    p.mark = 0;
    store_kept(p);
    leave_page(game, scene, 0);
}

void choice_frame(const Game& game, const PageInput& in) {
    using enum team::Key;
    Kept p = load_kept<Kept>();
    if (p.mark != mark_of(kChoice)) {
        p = {};
        p.mark = mark_of(kChoice);
        const int now = rd8(game(code::kGetTeam, {tables(), 0}) + kTeamCrest) - kFirstCrest;
        p.chosen = int16_t(now >= 0 && now < kEmblems ? now : 0);
    }
    p.chosen = int16_t(std::clamp<int>(p.chosen, 0, kEmblems - 1));
    bool closed;
    if (runs(p, closed)) {
        const auto choose = [&](int to) {
            if (to != p.chosen) sound(game, list::kSoundMove);
            p.chosen = int16_t(to);
        };
        const auto ends = [&](bool ok) {
            sound(game, ok ? list::kSoundOk : list::kSoundBack);
            game(kSetFlag, {kFlags, kChosenFlag, ok});
            if (ok) wr8(kCrest, uint8_t(kFirstCrest + p.chosen));
            else {
                const int now = rd8(game(code::kGetTeam, {tables(), 0}) + kTeamCrest);
                wr8(kCrest, uint8_t(now >= kFirstCrest && now < kFirstCrest + kEmblems ? now : kFirstCrest));
            }
            leave(game, p);
        };
        const int x = p.chosen % kEmblemColumns, y = p.chosen / kEmblemColumns, lines = kEmblems / kEmblemColumns;
        if (in.area >= kEmblemFirst && in.area < kEmblemFirst + kEmblems) choose(in.area - kEmblemFirst);
        else if (in.area == kEmblemOk || in.pressed & kA) ends(true);
        else if (in.area == kEmblemBack || in.pressed & kB) ends(false);
        else if (in.repeated & (kLeft | kRight)) choose(y * kEmblemColumns + (x + (in.repeated & kRight ? 1 : kEmblemColumns - 1)) % kEmblemColumns);
        else if (in.repeated & (kUp | kDown)) choose((y + (in.repeated & kDown ? 1 : lines - 1)) % lines * kEmblemColumns + x);
    }
    if (closed) close(game, p, kChoice);
    else store_kept(p);
}

// The name and the crest become the team's.
void keep(const Game& game) {
    const uint32_t team = game(code::kGetTeam, {tables(), game(code::kSide, {})});
    uint32_t i = 0;
    for (uint8_t c; i < kNameSize && (c = rd8(kLetters + i)); i++) wr8(team + i, c);
    wr8(team + i, 0);
    wr8(team + kTeamCrest, rd8(kCrest));
}

// Yes keeps them, no throws them away. When the game asks again before it keeps them, yes goes to a second question, and
// a no there to a third: throw them away?
void answer(const Game& game, Kept& p, bool yes) {
    sound(game, yes ? 6 : list::kSoundBack);  // 6: the sound the cartridge has for it
    const auto ends = [&](uint32_t kept) {
        if (kept == 1) keep(game);
        game(kSetFlag, {kFlags, kKeptFlag, kept});
        leave(game, p);
    };
    const auto asks = [&](int step) {
        p.step = int16_t(step), p.yes = 1;
        const uint32_t words = rd32(NTR_MENU_WORDS);
        p.words = valid(words) ? rd32(words + 4 * (step == 1 ? kSecondWords : kThirdWords)) : 0;
    };
    if (!yes && p.step != 1) return ends(0);
    if (!yes) return asks(2);
    if (p.step == 0 && !rd8(kOther) && game(kHasOther, {}) == 1) return asks(1);
    ends(p.step == 2 ? 2 : 1);
}

void question_frame(const Game& game, const PageInput& in) {
    using enum team::Key;
    Kept p = load_kept<Kept>();
    if (p.mark != mark_of(kQuestion)) p = {}, p.mark = mark_of(kQuestion);
    p.step = int16_t(std::clamp<int>(p.step, 0, 2));
    bool closed;
    if (runs(p, closed)) {
        if (in.area == kEmblemYes) answer(game, p, true);
        else if (in.area == kEmblemNo || in.area == kEmblemBack || in.pressed & kB) answer(game, p, false);
        else if (in.pressed & kA) answer(game, p, p.yes);
        else if (in.repeated & (kLeft | kRight)) {
            const int16_t yes = in.repeated & kLeft ? 1 : 0;
            if (std::exchange(p.yes, yes) != yes) sound(game, list::kSoundMove);
        }
    }
    if (closed) close(game, p, kQuestion);
    else store_kept(p);
}

}  // namespace

const Page native::kEmblemPage = {kChoice, wanted, choice_frame, forget, off, true};
const Page native::kEmblemQuestionPage = {kQuestion, wanted, question_frame, forget, off, true};

bool native_emblem_view(EmblemView& v) {
    const bool asking = page_shown(kQuestion);
    if (!asking && !page_shown(kChoice)) return false;
    v = {};
    v.dark = 1;
    const Kept p = load_kept<Kept>();
    if (p.mark != mark_of(asking ? kQuestion : kChoice)) return true;
    v.ready = true;
    v.dark = darkness(p.frames, p.leaving);
    v.asking = asking, v.yes = p.yes != 0;
    v.chosen = std::clamp<int>(asking ? rd8(kCrest) - kFirstCrest : p.chosen, 0, kEmblems - 1);
    v.name = letters_at(kLetters, kNameSize);
    if (valid(p.words)) v.question = letters_at(p.words, 256);
    for (int i = 0; i < kEmblems; i++)
        if (i < p.frames * 3 || i == v.chosen) crest(uint32_t(kFirstCrest + i), v.crests[i]);  // a few in each picture
    return true;
}

#else

bool native_emblem_view(EmblemView&) { return false; }

#endif

}  // namespace ntr
