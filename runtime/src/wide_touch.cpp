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

#ifdef NTR_WIDE_TOUCH_DATA
int g_touch_wide = 0;  // the wide x of this frame's point (hle_wide_touch_poll), 0 for a 4:3 one
#endif

}  // namespace

#ifdef NTR_WIDE_TOUCH_DATA

// The game's touch poll: it copies the point (TPData) to NTR_WIDE_TOUCH_DATA and hands that to
// the touch listeners. The point itself keeps the DS's 0..255: the field's walk reads x as
// 8 bits (a drag from the middle of the screen beyond the 4:3 part turned Mark around, -4
// read as 252), so the wide x is only kept here, for the bag icon (wide_touch_lend).
void hle_wide_touch_poll(Cpu& c, GuestFn orig) {
    orig(c);
    // The game's point can lag the stylus by a frame (it takes the last good sample): a point
    // on the 4:3 border, at the side where the stylus last was beyond it, gets that x.
    static int last = 0;  // the last wide x given, 0 when none
    g_touch_wide = 0;
    // Only in the story overlay (the field, where the 3D is widened): matches and menus keep
    // the 4:3 point.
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
    g_touch_wide = x;
    if (wide_log()) NTR_LOG("[wide] touch %d\n", x);
}

#else
void hle_wide_touch_poll(Cpu& c, GuestFn orig) { orig(c); }
#endif

#ifdef NTR_WIDE_BAG_PLACE
// The bag icon (the field menu) of the exploration screen. While the stylus drags it, the game
// places it at the touch's x - 16, clamped to 1..224 (y to 1..160), keeps that in the icon
// (NTR_WIDE_BAG_ICON_X) and stores it with Bag_SetPlace (base + 0x938, 0 meaning "not set");
// Bag_GetPlace clamps it again (1..224, 224 when not set) when the screen opens. In widescreen
// the icon goes further right, into the widened columns (bag_clamp), but the game's place, which
// the save keeps, never leaves the DS's range: it gets 224 and the wide x stays on the host
// (g_bag_wide, for the session), so the save stays the one a DS writes. Widescreen turned off,
// the icon comes back to 224 (hle_wide_bag_fit).
namespace {

// Only as far as the game still draws the icon once it is dropped: its sprite is drawn up to
// x 254 and hidden from 255 (the icon being dragged shows everywhere), so the right side gains
// NTR_WIDE_BAG_RIGHT columns (254 - 224) and the left side none (gone at -39).
int bag_clamp(int x, int margin) {
    return std::clamp(x, 1, NTR_WIDE_BAG_MAX_X + std::min(margin, NTR_WIDE_BAG_RIGHT));
}

constexpr int kBagIconSize = 32;  // the icon's sprite, x and y from menu + NTR_WIDE_BAG_ICON_X

int g_bag_wide = 0;  // the icon's x beyond 224 last chosen in widescreen, 0 when none

// The dropped icon moved to x: its sprite (menu + NTR_WIDE_BAG_SPRITE, x at + 0xA) is only
// made again from its place when the game shows it (Sprite_SetShown: hidden, then shown again,
// as when a talk hides the menu).
void bag_move(Cpu& c, uint32_t menu, int x) {
    wr16(menu + NTR_WIDE_BAG_ICON_X, uint16_t(int16_t(x)));
    const uint32_t sprite = menu + NTR_WIDE_BAG_SPRITE;
    if (rd8(sprite + 8) == 0) return;  // hidden: made at its new place when shown again
    const Cpu saved = c;
    for (uint32_t shown : {0u, 1u}) {
        c.r[0] = sprite;
        c.r[1] = shown;
        call_address(c, NTR_WIDE_BAG_SET_SHOWN);
    }
    const int32_t budget = c.budget;
    c = saved;  // the handler goes on with its own registers
    c.budget = budget;
}


// The field menu's touch handler also walks Mark towards the stylus, and reads x as 8 bits there:
// a point beyond the 4:3 part (-4, 262) turned into one on the other side (252, 6), so a drag
// from the middle of the screen into the widened columns turned Mark around. The point (r1)
// gets the wide x only for a touch that began on the bag icon (to take it beside the 4:3 part
// and drag it into the widened columns, read as a signed halfword there); any other touch keeps
// the nearest point of the 4:3 edge, as host_touch gives it, and walks the same way as on a DS.
void wide_touch_lend(Cpu& c, GuestFn orig) {
#ifdef NTR_WIDE_TOUCH_DATA
    static bool down = false, on_bag = false;
    const uint32_t menu = c.r[0], point = c.r[1];
    if (point != NTR_WIDE_TOUCH_DATA) {
        orig(c);
        return;
    }
    if (rd16(point + 4) == 0) {
        down = on_bag = false;
    } else if (!down) {
        down = true;
        const int x = g_touch_wide != 0 ? g_touch_wide : int16_t(rd16(point));
        const int y = int16_t(rd16(point + 2));
        const int icon_x = int16_t(rd16(menu + NTR_WIDE_BAG_ICON_X));
        const int icon_y = int16_t(rd16(menu + NTR_WIDE_BAG_ICON_X + 2));
        on_bag = x >= icon_x && x < icon_x + kBagIconSize && y >= icon_y && y < icon_y + kBagIconSize;
        if (wide_log() && on_bag && host_touch_reach() > 0) NTR_LOG("[wide] bag taken at %d\n", x);
    }
    if (!on_bag || g_touch_wide == 0) {
        orig(c);
        return;
    }
    const uint16_t ds_x = rd16(point);
    wr16(point, uint16_t(int16_t(g_touch_wide)));
    orig(c);
    wr16(point, ds_x);  // the 4:3 point again for the listeners after it
#else
    orig(c);
#endif
}

}  // namespace

// The field menu's touch handler (FieldMenu_OnTouch, r0: the menu), called every frame the
// field is shown: an icon beyond 224 comes back to 224 once widescreen is off (turned off in
// the pause menu, or a savestate made in widescreen loaded without it): it would otherwise stay
// out of the 4:3 picture, where the stylus cannot reach it. Widescreen on again, the wide x
// comes back the next time the screen opens (Bag_GetPlace). In widescreen, the handler gets the
// wide x only for the bag icon (wide_touch_lend).
void hle_wide_bag_fit(Cpu& c, GuestFn orig) {
    const int x = int16_t(rd16(c.r[0] + NTR_WIDE_BAG_ICON_X));
    if (gpu3d_widescreen() == 0 && x > NTR_WIDE_BAG_MAX_X && x <= NTR_WIDE_BAG_MAX_X + NTR_WIDE_BAG_RIGHT) {
        bag_move(c, c.r[0], NTR_WIDE_BAG_MAX_X);
        if (wide_log()) NTR_LOG("[wide] bag back at %d (no widescreen)\n", NTR_WIDE_BAG_MAX_X);
    }
    wide_touch_lend(c, orig);
}

void hle_wide_bag_set(Cpu& c, GuestFn orig) {
    // Called from the drag (r9: the touch point, r10: the menu object); r1 = x, r2 = y.
    const int margin = host_touch_reach();
    const bool drag = c.r[14] == NTR_WIDE_BAG_DRAG_RET && overlay_active_at(NTR_WIDE_BAG_OVERLAY, c.r[14]);
    if (margin > 0 && drag) {
        // The menu's copy of the point is a 4:3 one again on the frame the stylus is lifted
        // (near the border, x 254 or so): an icon already beyond the border stays there.
        const int want = int16_t(rd16(c.r[9])) - 16;
        static int prev = NTR_WIDE_BAG_MAX_X;  // the game has already written its own clamp there
        const int touch_x = want + 16;
        const bool lifted_beyond = prev > NTR_WIDE_BAG_MAX_X && touch_x >= 248 && touch_x <= 255;
        const int x = bag_clamp(lifted_beyond ? prev : want, margin);
        prev = x;
        wr16(c.r[10] + NTR_WIDE_BAG_ICON_X, uint16_t(int16_t(x)));
        g_bag_wide = x > NTR_WIDE_BAG_MAX_X ? x : 0;
        // The game's place (and so the save) keeps the DS's range: 224 for any wide x.
        c.r[1] = uint32_t(std::min(x, NTR_WIDE_BAG_MAX_X));
        if (wide_log()) NTR_LOG("[wide] bag at %d (place %d)\n", x, int(c.r[1]));
    } else if (drag || int(c.r[1]) != NTR_WIDE_BAG_MAX_X) {
        g_bag_wide = 0;  // placed again without widescreen, or elsewhere by the game
    }
    orig(c);
}

void hle_wide_bag_get(Cpu& c, GuestFn orig) {
    const uint32_t base = c.r[0], out_x = c.r[1];
    // A place past 224 (saves made with the first widescreen bag, which kept the wide x there)
    // is brought back to the DS's range, its x kept as the wide one.
    const int stored = int16_t(rd16(base + NTR_WIDE_BAG_PLACE));
    if (stored > NTR_WIDE_BAG_MAX_X) {
        g_bag_wide = std::min(stored, NTR_WIDE_BAG_MAX_X + NTR_WIDE_BAG_RIGHT);
        wr16(base + NTR_WIDE_BAG_PLACE, uint16_t(NTR_WIDE_BAG_MAX_X));
    }
    orig(c);
    const int margin = gpu3d_widescreen();
    const int x = int16_t(rd16(base + NTR_WIDE_BAG_PLACE));
    if (margin > 0 && g_bag_wide > NTR_WIDE_BAG_MAX_X && x == NTR_WIDE_BAG_MAX_X) {
        const int wide = bag_clamp(g_bag_wide, margin);
        wr16(out_x, uint16_t(int16_t(wide)));
    }
}
#else
void hle_wide_bag_fit(Cpu& c, GuestFn orig) { orig(c); }
void hle_wide_bag_set(Cpu& c, GuestFn orig) { orig(c); }
void hle_wide_bag_get(Cpu& c, GuestFn orig) { orig(c); }
#endif

}  // namespace ntr
