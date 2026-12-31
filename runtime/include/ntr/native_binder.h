// IE2's index of techniques ("Infos" of the field's menu) as one page of the window (native_page.h): the techniques of a
// kind on the left, the one under the cursor and who knows it on the right. The rules are binder_rules.h, the game's side
// native_binder.cpp, the drawing runtime/ui/binder_page.h.
#pragma once

#include <string>
#include <vector>

#include <ntr/native_page.h>
#include <ntr/native_team.h>

namespace ntr {

constexpr int kBinderLines = 10, kBinderPeople = 10;  // shown at once: techniques, players
constexpr int kBinderTabs = 5;                        // shots, dribbles, blocks, saves, skills: the cartridge's order

enum BinderSort : uint8_t { kBinderByCost, kBinderByName, kBinderByElement, kBinderSorts };

enum BinderArea : int {
    kBinderBack = 1, kBinderSortNext, kBinderMore,  // the next players
    kBinderTab = 0x40,                              // + the kind
    kBinderLine = 0x100,                            // + the place in the list shown
};

struct BinderLine {
    bool known = false;  // else nothing of it is told
    std::string name;
    int element = 0, cost = 0, players = 0, manuals = 0;
    char sign = '\0';    // cartridge marker L (long), C (chain), B (block)
};

struct BinderView {
    bool ready = false;
    float dark = 0;
    PageTheme theme = PageTheme::None;
    int tab = 0, sort = 0;
    int count = 0, known = 0, line = 0, scroll = 0;
    BinderLine shown[kBinderLines], chosen;
    std::string about;
    int page = 0, pages = 0;  // of who knows it
    std::vector<TeamPlayer> people;
};

bool native_binder_view(BinderView& out);

}  // namespace ntr
