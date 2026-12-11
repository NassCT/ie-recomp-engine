// Widescreen touch: game hooks (config/<game>/hle.tsv) that let the stylus act in the
// widescreen columns of the bottom screen. The DS gives the game x from 0 to 255 only
// (host_touch); these hooks hand the wider x (host_touch_wide) to the code that can use it.
#include <algorithm>
#include <cstdint>
#include <cstdlib>

#include <ntr/nitro.h>

#include "game.h"
#include "runtime.h"

namespace ntr {

namespace {

bool wide_log() {
    static const bool on = std::getenv("NTR_WIDE_LOG") != nullptr;
    return on;
}

}  // namespace

#ifdef NTR_WIDE_TOUCH_DATA
// The game's touch poll: after it, the copy of the point the game hands to its touch
// listeners holds the wide x (a signed halfword) while the stylus is beside the 4:3 part.
void hle_wide_touch_poll(Cpu& c, GuestFn orig) {
    orig(c);
    // The game's point can lag the stylus by a frame (it takes the last good sample): a point
    // on the 4:3 border, at the side where the stylus last was beyond it, gets that x.
    static int last = 0;  // the last wide x given, 0 when none
    // Only in the story overlay (the field, where the 3D is widened and its code reads x
    // signed): matches and menus keep the 4:3 point.
    if (rd16(NTR_WIDE_TOUCH_DATA + 4) == 0 || host_touch_reach() == 0 ||
        !overlay_active_at(NTR_WIDE_TOUCH_OVERLAY, NTR_WIDE_TOUCH_OVERLAY_AT)) {
        last = 0;
        return;
    }
    int x = 0, y = 0;
    if (host_touch_wide(x, y) && (x < 0 || x > 255)) {
        last = x;
    } else {
        const int game_x = rd16(NTR_WIDE_TOUCH_DATA);
        if (!((last < 0 && game_x == 0) || (last > 255 && game_x == 255))) {
            last = 0;
            return;
        }
        x = last;
    }
    wr16(NTR_WIDE_TOUCH_DATA, uint16_t(int16_t(x)));
    if (wide_log()) NTR_LOG("[wide] touch %d\n", x);
}
#else
void hle_wide_touch_poll(Cpu& c, GuestFn orig) { orig(c); }
#endif

#ifdef NTR_WIDE_BAG_PLACE
// The bag icon (the field menu) of the exploration screen. While the stylus drags it, the game
// places it at the touch's x - 16, clamped to 1..224 (y to 1..160), keeps that in the icon
// (NTR_WIDE_BAG_ICON_X) and stores it with Bag_SetPlace (base + 0x938, 0 meaning "not set");
// Bag_GetPlace clamps it again when the screen opens. In widescreen both let it go further
// right, into the widened columns (bag_clamp). A real DS reading a place past 224 from the
// save puts the bag back at its default place (224).
namespace {

// Only as far as the game still draws the icon once it is dropped: its 3D sprite is hidden
// further out (seen at 21:9: drawn at x 249, gone at 309 and at -39, while the icon being
// dragged shows everywhere). The game's own test was not found, so the right side gains
// NTR_WIDE_BAG_RIGHT columns and the left side none.
int bag_clamp(int x, int margin) {
    return std::clamp(x, 1, NTR_WIDE_BAG_MAX_X + std::min(margin, NTR_WIDE_BAG_RIGHT));
}

}  // namespace

void hle_wide_bag_set(Cpu& c, GuestFn orig) {
    // Called from the drag (r9: the touch point, r10: the menu object); r1 = x, r2 = y.
    const int margin = host_touch_reach();
    if (margin > 0 && c.r[14] == NTR_WIDE_BAG_DRAG_RET && overlay_active_at(NTR_WIDE_BAG_OVERLAY, c.r[14])) {
        // The menu's copy of the point is a 4:3 one again on the frame the stylus is lifted
        // (near the border, x 254 or so): an icon already beyond the border stays there.
        const int want = int16_t(rd16(c.r[9])) - 16;
        static int prev = NTR_WIDE_BAG_MAX_X;  // the game has already written its own clamp there
        const int touch_x = want + 16;
        const bool lifted_beyond = prev > NTR_WIDE_BAG_MAX_X && touch_x >= 248 && touch_x <= 255;
        const int x = bag_clamp(lifted_beyond ? prev : want, margin);
        prev = x;
        wr16(c.r[10] + NTR_WIDE_BAG_ICON_X, uint16_t(int16_t(x)));
        c.r[1] = uint32_t(x);
        if (wide_log()) NTR_LOG("[wide] bag at %d\n", x);
    }
    orig(c);
}

void hle_wide_bag_get(Cpu& c, GuestFn orig) {
    const uint32_t base = c.r[0], out_x = c.r[1];
    orig(c);
    const int margin = gpu3d_widescreen();
    const int x = int16_t(rd16(base + NTR_WIDE_BAG_PLACE));
    if (margin > 0 && x > NTR_WIDE_BAG_MAX_X) wr16(out_x, uint16_t(int16_t(bag_clamp(x, margin))));
}
#else
void hle_wide_bag_set(Cpu& c, GuestFn orig) { orig(c); }
void hle_wide_bag_get(Cpu& c, GuestFn orig) { orig(c); }
#endif

}  // namespace ntr
