// The record of the wireless games, « Perf. Multi. » of the field's menu, as one page of the window (native_page.h): with the
// themes only, since the menu of the other interface says it all itself (field_menu.h). The game's side is
// native_results.cpp, the drawing runtime/ui/themed_tally.h.
#pragma once

#include <string>

#include <ntr/field_menu.h>
#include <ntr/native_page.h>

namespace ntr {

enum ResultsArea : int { kResultsBack = 1 };

struct ResultsView {
    PageTheme theme = PageTheme::None;
    bool ready = false;
    float dark = 0;
    std::string name;    // what the cartridge calls the screen
    FieldMenuTeam team;
};

bool native_results_view(ResultsView& out);

}  // namespace ntr
