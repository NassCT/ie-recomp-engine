// The title's menu of the cartridge (New game, Continue, Multiplayer) and the screen of the files behind it as one page of
// the window (native_page.h): the save is shown at once, and the videos have their own line. As the name entry's page it
// is over the cartridge's scenes, which keep what each line does. The game's side is native_title.cpp, the drawing
// runtime/ui/title_page.h.
#pragma once

#include <ntr/native_page.h>
#include <ntr/native_save.h>

namespace ntr {

enum class TitleRow { Continue, New, Multiplayer, Videos };
constexpr int kTitleRows = 4;
constexpr int kTitleWidth = 256 * 4, kTitleHeight = 192 * 4;

enum TitleArea : int { kTitleRow = 0x10 };  // + its place in the list

struct TitleView {
    bool ready = false;
    float dark = 0;
    TitleRow rows[kTitleRows] = {};
    int count = 0, cursor = 0;
    bool going = false;      // the line chosen is being opened
    bool gallery = false;    // the videos are a part of the gallery (IE2)
    bool any = false;        // the save's card is known
    SaveCard save;
    uint32_t ground_id = 0, logo_id = 0;
    TeamPicture ground, logo;  // kTitleWidth x kTitleHeight, RGBA; the logo between these parts of its height
    float logo_top = 0, logo_bottom = 1;
};

bool native_title_view(TitleView& out);
bool native_title_open();

}  // namespace ntr
