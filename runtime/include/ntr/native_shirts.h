// The shirt of the friendly matches ("Maillot" of the field's menu, IE1 and IE2) as one page of the window
// (native_page.h). The cartridge's own screen goes on running under it: it draws the player in 3D, which the page shows,
// and does what the buttons ask. The game's side is native_shirts.cpp, the drawing runtime/ui/shirts_page.h.
#pragma once

#include <string>
#include <vector>

#include <ntr/native_page.h>

struct SDL_Texture;

namespace ntr {

enum ShirtsArea : int { kShirtsBack = 1, kShirtsWear, kShirtsKeeper, kShirtsPlayerBefore, kShirtsPlayerNext, kShirtsLine = 0x100 };

struct ShirtsLine {
    std::string name;
    bool worn = false;
};

struct ShirtsView {
    PageTheme theme = PageTheme::None;
    bool ready = false;
    float dark = 0;
    std::vector<ShirtsLine> lines;
    int line = 0;
    std::string about;   // of the shirt under the cursor
    std::string player;  // who tries it on
    bool keeper = false;
    SDL_Texture* scene = nullptr;  // the DS screen of the 3D player, its alpha is where the 3D is (host.cpp)
};

bool native_shirts_view(ShirtsView& out);
void native_shirts_drawn(bool on);  // by the host, each picture of the window: is the page in it?
bool native_shirts_open();  // the page is over the DS screen: its sprites are not drawn

}  // namespace ntr
