// The cartridge's help ("Système" of the field's menu, "Aide") as one page of the window (native_page.h): the subjects of
// its two tabs, and the one chosen beside them, a picture of the game or one of our cards. The game's side is
// native_help.cpp, the drawing runtime/ui/help_page.h.
#pragma once

#include <vector>

#include <ntr/control_words.h>
#include <ntr/native_page.h>
#include <ntr/native_team.h>

namespace ntr {

constexpr int kHelpTabs = 2, kHelpSubjects = 12;
constexpr int kHelpWidth = 256 * 4, kHelpHeight = 192 * 4;

enum HelpArea : int { kHelpBack = 1, kHelpNext, kHelpBefore, kHelpTab = 0x10, kHelpSubject = 0x20 };

struct HelpView {
    bool ready = false, ie1 = false;
    float dark = 0;
    PageTheme theme = PageTheme::None;  // the look, as TeamView's
    int tab = 0, subject = 0;           // the one with the cursor
    int count = 0;                      // the subjects of the tab
    bool known[kHelpSubjects] = {};     // the story has explained it; the game shows « ? » for the others
    int number[kHelpSubjects] = {};     // of its name, as the game numbers its buttons
    int page = 0, pages = 0;            // of the subject
    bool wheel = false;                 // this page is what each element beats: drawn, not shown
    std::vector<ControlMark> marks;     // where it speaks of the DS's controls: one of our cards, or buttons to cover
    uint32_t picture_id = 0;
    TeamPicture picture;                // kHelpWidth x kHelpHeight, RGBA; none: not in this cartridge
};

bool native_help_view(HelpView& out);

}  // namespace ntr
