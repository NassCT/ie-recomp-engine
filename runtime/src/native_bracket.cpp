// The "Tournoi" page of IE1 (native_bracket.h). The cartridge has no list of the matches: its screen (overlay 51) shows one
// picture out of ten, tn03 to tn12, by a variable of the story. What the pictures say is written here.
// What it shares with the other pages is native_game.h, docs/features/NATIVE-SCREENS.md.
#include <ntr/native_bracket.h>

#include <algorithm>
#include <iterator>
#include <string_view>

#include "list_rules.h"
#include "native_game.h"

namespace ntr {

#ifdef NTR_NATIVE_SCREENS

using namespace native;

namespace {

constexpr uint32_t kScene = 0x6F;
constexpr uint32_t kMark = kept_mark(kScene, 1);  // the version goes up when Kept changes
constexpr uint32_t kStep = 0x17;                  // the story's variable

struct Kept {
    uint32_t mark = 0;
    int16_t frames = 0, leaving = 0;
};

// The names in the pictures of each cartridge. Nobody has seen the Spanish and the Italian ones: the DS screen stays there.
constexpr std::string_view kLanguage = NTR_LANGUAGE;
constexpr bool kEnglish = kLanguage == "en", kKnown = kEnglish || kLanguage == "fr";
constexpr const char* name(const char* french, const char* english) { return kEnglish ? english : french; }

// The rounds each one wins, all told. The first and the last of the qualifiers start at the second round.
constexpr BracketTeam kQualifiers[kBracketPlaces] = {
    {name("Cybertech", "Brainwashing"), 1}, {}, {"Wild", 0}, {"Raimon", 4}, {"Otaku", 2}, {"Rampage", 0}, {name("Occulte", "Occult"), 1}, {"Beacon", 0},
    {"Historic", 1}, {"Bounty", 0}, {"Polaris", 0}, {"Empress", 2}, {"Shun", 1}, {"Monument", 0}, {}, {"Royal Academy", 3}};
constexpr BracketTeam kNational[kBracketPlaces] = {
    {"Nephilim", 0}, {"Mangrove", 2}, {"Global", 1}, {"Celestial", 0}, {"Grace", 0}, {"Halide", 1}, {"Royal Academy", 0}, {"Zeus", 3},
    {"Alps", 0}, {"Kirkwood", 2}, {"Decorum", 1}, {"Mechatech", 0}, {"Shuriken", 0}, {"Raimon", 4}, {"Betta Academy", 0}, {name("Terria", "Farm"), 1}};

struct Step {
    bool national;
    int round, us, against;
};
constexpr Step kSteps[] = {{false, 0, 3, 2}, {false, 1, 3, 0}, {false, 2, 3, 4}, {false, 3, 3, 15},                       // tn03 to tn06
                           {true, 0, 13, 12}, {true, 1, 13, 15}, {true, 2, 13, 9}, {true, 3, 13, 7}, {false, 4, 3, -1}};  // tn07 to tn11
int step() { return std::max(int(state().event_variable(kStep)), 3) - 3; }  // before the first one, the first one as well

// The last picture, tn12, shows matches the story does not have: the DS screen, if it is ever asked for.
bool wanted() { return kIe1 && kKnown && step() < int(std::size(kSteps)); }
void forget() {}

void frame(const Game& game, const PageInput& in) {
    using enum team::Key;
    Kept p = load_kept<Kept>();
    if (p.mark != kMark) p = {kMark, 0, 0};
    p.frames = int16_t(std::clamp(p.frames + 1, 0, 100));
    if (p.leaving) {
        if (p.leaving < 0 || p.leaving > kFadeFrames) p.leaving = kFadeFrames;
        if (--p.leaving == 0) {
            p.mark = 0;
            store_kept(p);
            leave_page(game, kScene, 0);
            return;
        }
    } else if (p.frames >= kFadeFrames && (in.area == kBracketBack || in.pressed & (kA | kB))) {  // any button, on the DS
        sound(game, list::kSoundBack);
        p.leaving = kFadeFrames;
        fade_out(game);
    }
    store_kept(p);
}

void off(const Game&) {}  // nothing waits

}  // namespace

const Page native::kBracketPage = {kScene, wanted, frame, forget, off, true};

bool native_bracket_view(BracketView& v) {
    if (!kIe1 || !page_shown(kScene)) return false;
    v = {};
    v.theme = theme_on();
    v.dark = 1;
    const Kept p = load_kept<Kept>();
    if (p.mark != kMark) return true;
    v.ready = true;
    v.dark = darkness(p.frames, p.leaving);
    const Step& at = kSteps[std::min(step(), int(std::size(kSteps)) - 1)];
    v.national = at.national, v.round = at.round, v.us = at.us, v.against = at.against;
    std::copy_n(at.national ? kNational : kQualifiers, kBracketPlaces, v.team);
    for (BracketTeam& team : v.team) team.wins = std::min(team.wins, v.round);
    return true;
}

#else

bool native_bracket_view(BracketView&) { return false; }

#endif

}  // namespace ntr
