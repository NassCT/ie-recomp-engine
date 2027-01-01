// The page of « Perf. Multi. » (native_results.h), in the place of the cartridge's scene 104 (overlay 55 of IE1, 60 of IE2) as
// the field's menu opens it. Nothing to choose: as there, A and B both close it. What it says is read with the menu's own
// reader (field_menu.cpp); what it shares with the other pages is native_game.h, docs/features/NATIVE-SCREENS.md.
#include <ntr/native_results.h>

#include <algorithm>

#include "list_rules.h"
#include "native_game.h"

namespace ntr {

#ifdef NTR_NATIVE_SCREENS

using namespace native;

namespace {

constexpr uint32_t kScene = 0x68, kMenuTop = 0x8D;  // the menu's own scene, which stays on the other screen
constexpr uint32_t kMark = kept_mark(kScene, 1);  // the version goes up when Kept changes

struct Kept {
    uint32_t mark = 0;
    int16_t frames = 0, leaving = 0;
};

bool wanted() { return theme_on() != PageTheme::None && second_scene_now() == kMenuTop; }
void forget() {}
void off(const Game&) {}  // nothing waits

void frame(const Game& game, const PageInput& in) {
    using enum team::Key;
    Kept p = load_kept<Kept>();
    if (p.mark != kMark) p = {.mark = kMark};
    ask_results(game);
    p.frames = int16_t(std::clamp(p.frames + 1, 0, 100));
    if (p.leaving) {
        p.leaving = int16_t(std::clamp<int>(p.leaving, 1, kFadeFrames) - 1);
        if (!p.leaving) {
            p.mark = 0;
            store_kept(p);
            leave_page(game, kScene, 0);
            return;
        }
    } else if (p.frames >= kFadeFrames && (in.area == kResultsBack || in.pressed & (kA | kB))) {
        sound(game, list::kSoundBack);
        p.leaving = kFadeFrames;
        fade_out(game);
    }
    store_kept(p);
}

}  // namespace

const Page native::kResultsPage = {kScene, wanted, frame, forget, off, true};

bool native_results_view(ResultsView& v) {
    if (!page_shown(kScene)) return false;
    v = {};
    v.dark = 1;
    v.theme = theme_on();
    const Kept p = load_kept<Kept>();
    if (p.mark != kMark || !read_results(v.team)) return true;
    v.ready = true;
    v.dark = darkness(p.frames, p.leaving);
    v.name = results_word();
    return true;
}

#else

bool native_results_view(ResultsView&) { return false; }

#endif

}  // namespace ntr
