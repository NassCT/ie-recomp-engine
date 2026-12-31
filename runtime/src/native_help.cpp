// The "Aide" page (native_help.h). The cartridge's screens (overlays 24 and 76 of IE1, 29 of IE2) follow a list,
// SystemMenuOrder.dat: for each subject its tab, the bit of the story that gives it, its place, and the names of its
// pictures, whole screens with their words in them. docs/features/NATIVE-SCREENS.md.
#include <ntr/native_help.h>

#include <algorithm>
#include <string>
#include <utility>
#include <vector>

#include "list_rules.h"
#include "native_game.h"

namespace ntr {

#ifdef NTR_NATIVE_SCREENS

using namespace native;

namespace {

constexpr uint32_t kScene = 0x74;
constexpr uint32_t kMark = kept_mark(kScene, 1);  // the version goes up when Kept changes
constexpr uint32_t kExplained = 0x22;             // the story's variables, one a tab: a bit a subject

struct Subject {
    int tab = 0, bit = -1, number = 0;
    std::vector<std::string> pictures;
    bool known() const { return bit < 0 || state().event_variable(kExplained + uint32_t(tab)) >> bit & 1; }
};

// The list: a count, then six bytes a subject (tab, bit or 0xFF, place, tab, button, pictures) and each picture's name
// after its length.
const std::vector<Subject> (&subjects())[kHelpTabs] {
    static std::vector<Subject> tabs[kHelpTabs];
    static const bool read = [] {
        const std::vector<uint8_t>& f = native_file("/data_iz/logic/SystemMenuOrder.dat");
        size_t at = 1;
        for (int i = 0; !f.empty() && i < f[0] && at + 6 <= f.size(); i++) {
            Subject s{f[at], int8_t(f[at + 1]), f[at + 4] - (f[at] ? 1 : 0), {}};
            const int pictures = f[at + 5];
            at += 6;
            for (int k = 0; k < pictures && at < f.size(); k++) {
                const size_t size = std::min<size_t>(f[at], f.size() - at - 1);
                s.pictures.emplace_back(f.begin() + long(at) + 1, f.begin() + long(at + 1 + size));
                at += 1 + size;
            }
            if (s.tab < kHelpTabs && s.bit < 32 && s.number >= 0 && s.number < kHelpSubjects && !s.pictures.empty() && tabs[s.tab].size() < kHelpSubjects)
                tabs[s.tab].push_back(std::move(s));
        }
        return true;
    }();
    (void)read;
    return tabs;
}

struct Kept {
    uint32_t mark = 0;
    int16_t frames = 0, leaving = 0;
    int16_t tab = 0, page = 0;
    int16_t line[kHelpTabs] = {};
};

void keep_in_range(Kept& p) {
    p.tab = int16_t(std::clamp<int>(p.tab, 0, kHelpTabs - 1));
    for (int t = 0; t < kHelpTabs; t++) p.line[t] = int16_t(std::clamp<int>(p.line[t], 0, std::max(int(subjects()[t].size()) - 1, 0)));
    const std::vector<Subject>& tab = subjects()[p.tab];
    p.page = int16_t(std::clamp<int>(p.page, 0, tab.empty() ? 0 : int(tab[size_t(p.line[p.tab])].pictures.size()) - 1));
}

// Not on the title's menus, and after the story asks for it a scene waits.
bool wanted() { return !rd8(save_data() + 0x1Au) && scene_now() != 0x1C && scene_now() != 0x1E && !subjects()[0].empty(); }
void forget() {}

// What the buttons and the mouse do; the game's sound for it.
int act(Kept& p, uint16_t pressed, uint16_t repeated, int area) {
    using enum team::Key;
    const std::vector<Subject>& tab = subjects()[p.tab];
    const auto open_tab = [&](int to) {
        if (to == p.tab || subjects()[to].empty()) return 0;
        p.tab = int16_t(to), p.page = 0;
        return int(list::kSoundMove);
    };
    const auto choose = [&](int line) {
        if (line == p.line[p.tab] || line >= int(tab.size())) return 0;
        p.line[p.tab] = int16_t(line), p.page = 0;
        return int(list::kSoundMove);
    };
    const auto turn = [&](int by) {
        const Subject& s = tab[size_t(p.line[p.tab])];
        const int pages = int(s.pictures.size());
        if (!s.known()) return int(list::kSoundNo);
        if (pages < 2) return 0;
        p.page = int16_t((p.page + by + pages) % pages);
        return int(list::kSoundOk);
    };
    if (area >= kHelpTab && area < kHelpTab + kHelpTabs) return open_tab(area - kHelpTab);
    if (area >= kHelpSubject && area < kHelpSubject + kHelpSubjects) return choose(area - kHelpSubject);
    if (pressed & (kL | kR)) return open_tab(p.tab ^ 1);
    if (repeated & (kUp | kDown)) {
        const int count = int(tab.size());
        return choose((p.line[p.tab] + (repeated & kDown ? 1 : count - 1)) % count);
    }
    if (area == kHelpNext || area == kPageNext || pressed & (kA | kRight)) return turn(1);
    if (area == kHelpBefore || area == kPagePrevious || pressed & kLeft) return turn(-1);
    return 0;
}

void frame(const Game& game, const PageInput& in) {
    using enum team::Key;
    Kept p = load_kept<Kept>();
    if (p.mark != kMark) p = {}, p.mark = kMark;
    keep_in_range(p);
    p.frames = int16_t(std::clamp(p.frames + 1, 0, 100));
    if (p.leaving) {
        if (p.leaving < 0 || p.leaving > kFadeFrames) p.leaving = kFadeFrames;
        if (--p.leaving == 0) {
            p.mark = 0;
            store_kept(p);
            leave_page(game, kScene, 0);
            return;
        }
    } else if (p.frames >= kFadeFrames && !subjects()[p.tab].empty()) {
        if (in.area == kHelpBack || in.pressed & kB) {
            sound(game, list::kSoundBack);
            p.leaving = kFadeFrames;
            fade_out(game);
        } else {
            sound(game, uint32_t(act(p, in.pressed, in.repeated, in.area)));
        }
    }
    store_kept(p);
}

void off(const Game&) {}  // nothing waits

// A picture of the cartridge: its header (where the pixels are, how many, then the same of the 256 colours), a byte a
// pixel. Kept until another is shown.
struct Shown {
    std::string name;
    uint32_t id = 0;
    TeamPicture picture;
    std::vector<ControlMark> marks;
};
const Shown& picture(const std::string& name) {
    static Shown shown;
    if (shown.name == name) return shown;
    shown = {name, 0, nullptr, {}};
    std::vector<uint16_t> pixels;
    if (!whole_screen("/data_iz/pic3d/script/" NTR_LANGUAGE "/" + name + ".pac_", pixels)) return shown;
    control_marks_in(pixels.data(), shown.marks);
    shown.picture = enlarge_screen(std::move(pixels), shown.id);
    return shown;
}

}  // namespace

const Page native::kHelpPage = {kScene, wanted, frame, forget, off};

bool native_help_view(HelpView& v) {
    if (!page_shown(kScene)) return false;
    v = {};
    v.dark = 1;
    v.theme = theme_on();
    Kept p = load_kept<Kept>();
    if (p.mark != kMark) return true;
    keep_in_range(p);
    v.ready = true, v.ie1 = kIe1;
    v.dark = darkness(p.frames, p.leaving);
    const std::vector<Subject>& tab = subjects()[p.tab];
    v.tab = p.tab, v.subject = p.line[p.tab], v.count = int(tab.size());
    for (int i = 0; i < v.count; i++) v.known[i] = tab[size_t(i)].known(), v.number[i] = tab[size_t(i)].number;
    if (tab.empty() || !v.known[v.subject]) return true;
    const Subject& s = tab[size_t(v.subject)];
    v.page = p.page, v.pages = int(s.pictures.size());
    const std::string& name = s.pictures[size_t(p.page)];
    v.wheel = name == "tt51";
    if (v.wheel) return true;
    const Shown& shown = picture(name);
    v.picture_id = shown.id, v.picture = shown.picture;
    if (g_control_words_on && g_control_words_on()) v.marks = shown.marks;
    return true;
}

#else

bool native_help_view(HelpView&) { return false; }

#endif

}  // namespace ntr
