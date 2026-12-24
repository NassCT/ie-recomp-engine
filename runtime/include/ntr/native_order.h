// The order of the shooters of a penalty shoot-out, as a page of the port over the DS's own (docs/features/NATIVE-SCREENS.md).
#pragma once

#include <string>
#include <vector>

#include <ntr/native_team.h>

namespace ntr {

// What can be clicked: the way out, what is held put back, then each shooter in the order shown.
enum OrderArea { kOrderDone = 0x35, kOrderBack = 0x36, kOrderPick = 0x40 };
constexpr int kOrderFirst = 5;  // the kicks of a shoot-out for each team; the others shoot when nobody has won after them

struct OrderPlayer {
    TeamPlayer who;
    int kick = 0;  // the stat, 0 while it is not known
    int fp = 0, fp_max = 0;
};

struct OrderView {
    float dark = 0;  // opening or closing, 1: black
    std::vector<OrderPlayer> players;
    int focus = 0, carried = -1;  // the one held, to change places with another
};

void native_order_install_hooks();        // before the native mods' (mods_apply)
bool native_order_view(OrderView& view);  // false: it is not there
void native_order_forget();               // another state of the game was loaded

}  // namespace ntr
