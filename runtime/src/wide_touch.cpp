// Widescreen touch: game hooks (config/<game>/hle.tsv) that let the stylus act in the
// widescreen columns of the bottom screen. The DS gives the game x from 0 to 255 only
// (host_touch); these hooks hand the wider x (host_touch_wide) to the code that can use it.
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdlib>

#include <ntr/nitro.h>

#include "game.h"
#include "runtime.h"
#include "widescreen.h"

namespace ntr {

namespace {

#if defined(NTR_WIDE_TOUCH_DATA) || defined(NTR_WIDE_BAG_PLACE)
bool wide_log() {
    static const bool on = std::getenv("NTR_WIDE_LOG") != nullptr;
    return on;
}
#endif

#ifdef NTR_WIDE_TOUCH_DATA
int g_touch_wide = 0;  // the wide x of this frame's point (hle_wide_touch_poll), 0 for a 4:3 one
WideTouchTracker g_touch_tracker;
#endif

#ifdef NTR_FIELD_CAMERA
// video.camera_zoom: 60 to 120 percent of the size on screen, less pulls the field's camera back.
// The camera holds the sine and cosine of half its vertical field of view (8 degrees); the game
// sets them with each place and never touches them after, so the wider angle is put back whenever
// the game's own is there. Its culling, sprites, bubbles and touch use the same camera.
struct FieldAngle { uint32_t sin, cos; };
constexpr FieldAngle kFieldAngle{570, 4056};
FieldAngle g_field_wanted = kFieldAngle, g_field_applied = kFieldAngle;

// Turns the camera from one angle to the other; false when it has another one (or no place is loaded).
bool field_angle_swap(const FieldAngle& from, const FieldAngle& to) {
    const uint32_t cam = rd32(NTR_FIELD_CAMERA);
    if (cam < 0x02000000u || cam > 0x023FFFF8u || (cam & 3u)) return false;
    if (rd32(cam) != from.sin || rd32(cam + 4) != from.cos) return false;
    wr32(cam, to.sin);
    wr32(cam + 4, to.cos);
    return true;
}

// Once a frame: the game's angle, or the one put there before the setting changed, becomes the wanted one.
// The old one is forgotten only when the camera is seen with either: no place may be loaded just then.
void field_zoom() {
    if (g_field_applied.sin == kFieldAngle.sin && g_field_wanted.sin == kFieldAngle.sin) return;
    if (field_angle_swap(kFieldAngle, g_field_wanted) || field_angle_swap(g_field_applied, g_field_wanted))
        g_field_applied = g_field_wanted;
}
#endif

}  // namespace

#ifdef NTR_WIDE_TOUCH_DATA

// The game's touch poll: it copies the point (TPData) to NTR_WIDE_TOUCH_DATA and hands that to
// the touch listeners. The point itself keeps the DS's 0..255: the field's walk reads x as
// 8 bits (a drag from the middle of the screen beyond the 4:3 part turned Mark around, -4
// read as 252), so the wide x is only kept here, for the bag icon (wide_touch_lend).
void hle_wide_touch_poll(Cpu& c, GuestFn orig) {
    orig(c);
    g_touch_wide = 0;
    // Only in the story overlay (the field, where the 3D is widened): matches and menus keep
    // the 4:3 point.
    const bool field = overlay_active_at(NTR_WIDE_TOUCH_OVERLAY, NTR_WIDE_TOUCH_OVERLAY_AT);
#ifdef NTR_FIELD_CAMERA
    if (field) field_zoom();
#endif
    const bool active = host_touch_reach() > 0 && field;
    const bool game_down = rd16(NTR_WIDE_TOUCH_DATA + 4) != 0;
    const int game_x = int(rd16(NTR_WIDE_TOUCH_DATA));
    int hx = 0, hy = 0;
    const bool host_down = host_touch_wide(hx, hy);
    const int x = g_touch_tracker.update(active, game_down, game_x, host_down, hx);
    if (x == 0) return;
    g_touch_wide = x;
    if (wide_log()) NTR_LOG("[wide] touch %d\n", x);
}

#else
void hle_wide_touch_poll(Cpu& c, GuestFn orig) {
    orig(c);
#ifdef NTR_FIELD_CAMERA
    field_zoom();
#endif
}
#endif

#ifdef NTR_WIDE_BAG_PLACE
// The bag icon (the field menu) of the exploration screen. While the stylus drags it, the game
// places it at the touch's x - 16, clamped to 1..224 (y to 1..160), keeps that in the icon
// (NTR_WIDE_BAG_ICON_X) and stores it with Bag_SetPlace (base + 0x938, 0 meaning "not set");
// Bag_GetPlace clamps it again (1..224, 224 when not set) when the screen opens. In widescreen
// the icon goes on both sides up to the edges of the widened picture (wide_bag_clamp), but the
// game's place, which the save keeps, never leaves the DS's range: it gets 1 or 224 and the wide x
// stays on the host (g_bag_wide, for the session), so the save stays the one a DS writes. Widescreen
// turned off, the icon comes back to that place (hle_wide_bag_fit). Dropped there, it is drawn thanks
// to hle_wide_bag_draw.
namespace {

int ds_place(int x) { return std::clamp(x, 1, NTR_WIDE_BAG_MAX_X); }

constexpr int kBagIconSize = 32;  // the icon's sprite, x and y from menu + NTR_WIDE_BAG_ICON_X
constexpr uint32_t kBagArea = 0x18, kBagButton = 0x400;  // the icon's touch area and the X button it gives

constexpr int kNoWide = 1;  // any x of the 4:3 picture
int g_bag_wide = kNoWide;   // the icon's x beyond 1..224 last chosen in widescreen
bool bag_wide_set() { return wide_bag_beyond(g_bag_wide, NTR_WIDE_BAG_MAX_X); }

uint32_t g_bag_menu = 0;  // the field menu, while its icon is beyond 1..224

bool bag_menu(uint32_t menu) {
    const uint32_t icon = menu + NTR_WIDE_BAG_SPRITE;
    return rd16(icon) == kBagArea && rd16(icon + 2) == kBagButton;
}
#ifdef NTR_WIDE_TOUCH_DATA
bool g_bag_touch_down = false;
bool g_bag_touch_on = false;
#endif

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
// and drag it into the widened columns, read as a signed halfword there), kept on the icon as on
// a DS (wide_bag_touch_x: a drag let go past the stopped icon left the next tap without effect);
// any other touch keeps the nearest point of the 4:3 edge, as host_touch gives it, and walks the
// same way as on a DS.
void wide_touch_lend(Cpu& c, GuestFn orig) {
#ifdef NTR_WIDE_TOUCH_DATA
    const uint32_t menu = c.r[0], point = c.r[1];
    if (point != NTR_WIDE_TOUCH_DATA) {
        orig(c);
        return;
    }
    if (rd16(point + 4) == 0) {
        g_bag_touch_down = g_bag_touch_on = false;
    } else if (!g_bag_touch_down) {
        g_bag_touch_down = true;
        const int x = g_touch_wide != 0 ? g_touch_wide : int16_t(rd16(point));
        const int y = int16_t(rd16(point + 2));
        const int icon_x = int16_t(rd16(menu + NTR_WIDE_BAG_ICON_X));
        const int icon_y = int16_t(rd16(menu + NTR_WIDE_BAG_ICON_X + 2));
        g_bag_touch_on = x >= icon_x && x < icon_x + kBagIconSize && y >= icon_y && y < icon_y + kBagIconSize;
        if (wide_log() && g_bag_touch_on && host_touch_reach() > 0) NTR_LOG("[wide] bag taken at %d\n", x);
    }
    if (!g_bag_touch_on || g_touch_wide == 0) {
        orig(c);
        return;
    }
    const uint16_t ds_x = rd16(point);
    const int lent =
        wide_bag_touch_x(g_touch_wide, host_touch_reach(), NTR_WIDE_BAG_MAX_X, kBagIconSize);
    wr16(point, uint16_t(int16_t(lent)));
    orig(c);
    wr16(point, ds_x);  // the 4:3 point again for the listeners after it
#else
    orig(c);
#endif
}

}  // namespace

// The field menu's touch handler (FieldMenu_OnTouch, r0: the menu), called every frame the
// field is shown: an icon beyond the picture comes back inside once widescreen is off or narrower
// (changed in the pause menu, or a savestate made in a wider one): it would otherwise stay out of
// the picture, where the stylus cannot reach it. Widescreen on again, the wide x comes back the
// next time the screen opens (Bag_GetPlace). In widescreen, the handler gets the wide x only for
// the bag icon (wide_touch_lend).
void hle_wide_bag_fit(Cpu& c, GuestFn orig) {
    const uint32_t menu = c.r[0];
    const int x = int16_t(rd16(menu + NTR_WIDE_BAG_ICON_X));
    if (wide_bag_beyond(x, NTR_WIDE_BAG_MAX_X) && bag_menu(menu)) {
        const int margin = gpu3d_widescreen();
        const int fit = wide_bag_clamp(x, margin, NTR_WIDE_BAG_MAX_X);
        if (fit != x) {
            bag_move(c, menu, fit);
            if (wide_log()) {
                if (margin == 0) NTR_LOG("[wide] bag back at %d (no widescreen)\n", fit);
                else NTR_LOG("[wide] bag fit to %d (margin %d)\n", fit, margin);
            }
        } else if (!bag_wide_set()) {
            // Restore host wide position after loading a savestate made with the bag in a side margin.
            g_bag_wide = x;
        }
    }
    wide_touch_lend(c, orig);
    g_bag_menu = wide_bag_beyond(int16_t(rd16(menu + NTR_WIDE_BAG_ICON_X)), NTR_WIDE_BAG_MAX_X) ? menu : 0;
}

// Draws one part of a 2D sprite (Sprite_DrawPart, r0: the sprite manager, r1: the sprite, r2: the part, r3: the
// pass). Out of the 4:3 picture (x from 255, or its right side below 0) an unturned part is given up before any
// polygon; a turned one never is, which is why the bag shows everywhere while it is dragged. The dropped bag, once
// beyond that picture, gets the smallest angle for the call: under a step of the sine table (16), it turns
// nothing. Any other sprite keeps the game's test: it parks some of them just out of the picture.
void hle_wide_bag_draw(Cpu& c, GuestFn orig) {
    const uint32_t menu = g_bag_menu, part = c.r[2];
    constexpr uint32_t kSprites = 0x1C, kSpriteSize = 0x20, kAngle = 0x14, kFullTurn = 0x3FFF;
    if (menu == 0 || gpu3d_widescreen() == 0 || !overlay_active_at(NTR_WIDE_BAG_OVERLAY, NTR_WIDE_BAG_DRAG_RET) ||
        !bag_menu(menu) || c.r[1] != rd32(c.r[0] + kSprites) + kSpriteSize * (rd16(menu + NTR_WIDE_BAG_SPRITE + 6) - 1u) ||
        (rd16(part + kAngle) & kFullTurn) != 0) {
        orig(c);
        return;
    }
    const uint16_t angle = rd16(part + kAngle);
    wr16(part + kAngle, uint16_t(angle + 1));
    orig(c);
    wr16(part + kAngle, angle);
}

// Register indices live in FieldMenu_OnTouch when it calls Bag_SetPlace:
// touch point (TPData*) and field menu object (IE2: r9 / r10; IE1: r8 / r9).
#ifndef NTR_WIDE_BAG_DRAG_TOUCH_REG
#define NTR_WIDE_BAG_DRAG_TOUCH_REG 9
#endif
#ifndef NTR_WIDE_BAG_DRAG_MENU_REG
#define NTR_WIDE_BAG_DRAG_MENU_REG 10
#endif

void hle_wide_bag_set(Cpu& c, GuestFn orig) {
    // Called from the drag (touch point in NTR_WIDE_BAG_DRAG_TOUCH_REG, menu object in
    // NTR_WIDE_BAG_DRAG_MENU_REG); r1 = x, r2 = y.
    const int margin = host_touch_reach();
    const bool drag = c.r[14] == NTR_WIDE_BAG_DRAG_RET && overlay_active_at(NTR_WIDE_BAG_OVERLAY, c.r[14]);
    if (margin > 0 && drag) {
        // The menu's copy of the point is a 4:3 one again on the frame the stylus is lifted
        // (near the border, x 254 or 0): an icon already beyond the border stays there, while
        // actively dragging it back through these columns moves smoothly pixel by pixel.
        const int want = int16_t(rd16(c.r[NTR_WIDE_BAG_DRAG_TOUCH_REG])) - 16;
        int hx = 0, hy = 0;
        const bool host_down = host_touch_wide(hx, hy);
#ifdef NTR_WIDE_TOUCH_DATA
        const bool game_down = rd16(NTR_WIDE_TOUCH_DATA + 4) != 0;
#else
        const bool game_down = host_down;
#endif
        const bool lifted = !host_down || !game_down;
        const int x = wide_bag_resolve_x(want, g_bag_wide, lifted, margin, NTR_WIDE_BAG_MAX_X);
        wr16(c.r[NTR_WIDE_BAG_DRAG_MENU_REG] + NTR_WIDE_BAG_ICON_X, uint16_t(int16_t(x)));
        g_bag_wide = x;
        // The game's place (and so the save) keeps the DS's range: 1 or 224 for any wide x.
        c.r[1] = uint32_t(ds_place(x));
        if (wide_log()) NTR_LOG("[wide] bag at %d (place %d)\n", x, int(c.r[1]));
    } else if (drag || int(c.r[1]) != ds_place(g_bag_wide)) {
        g_bag_wide = kNoWide;  // placed again without widescreen, or elsewhere by the game
    }
    orig(c);
}

void hle_wide_bag_get(Cpu& c, GuestFn orig) {
    const uint32_t base = c.r[0], out_x = c.r[1];
    // A place past 224 (saves made with the first widescreen bag, which kept the wide x there)
    // is brought back to the DS's range, its x kept as the wide one.
    const int stored = int16_t(rd16(base + NTR_WIDE_BAG_PLACE));
    if (stored > NTR_WIDE_BAG_MAX_X) {
        g_bag_wide = wide_bag_clamp(stored, kUltrawideMargin, NTR_WIDE_BAG_MAX_X);
        wr16(base + NTR_WIDE_BAG_PLACE, uint16_t(NTR_WIDE_BAG_MAX_X));
    }
    orig(c);
    const int margin = gpu3d_widescreen();
    const int x = int16_t(rd16(base + NTR_WIDE_BAG_PLACE));
    if (margin > 0 && bag_wide_set() && x == ds_place(g_bag_wide))
        wr16(out_x, uint16_t(int16_t(wide_bag_clamp(g_bag_wide, margin, NTR_WIDE_BAG_MAX_X))));
}
#else
void hle_wide_bag_fit(Cpu& c, GuestFn orig) { orig(c); }
void hle_wide_bag_set(Cpu& c, GuestFn orig) { orig(c); }
void hle_wide_bag_get(Cpu& c, GuestFn orig) { orig(c); }
void hle_wide_bag_draw(Cpu& c, GuestFn orig) { orig(c); }
#endif

#ifdef NTR_WIDE_WORLD_TO_SCR
// 3D sprite/character visibility check (Sprite3D_IsOnScreen in IE1/IE2): projects
// obj->pos (+0x0C..+0x14) + part->offset (+0x28..+0x30) via NNS_G3dWorldPosToScrPos and
// checks [-16, 272) x [-32, 224). On a full-width perspective viewport in widescreen, X widens
// symmetrically by the active margin so 3D NPCs and billboards stay visible in the side columns
// instead of popping out at the 4:3 edge. 4:3, sub-viewports and orthographic views delegate
// directly to the original guest function.
void hle_wide_sprite_cull(Cpu& c, GuestFn orig) {
    const int margin = gpu3d_wide_perspective_margin();
    if (margin <= 0) {
        orig(c);
        return;
    }
    const uint32_t obj = c.r[1];
    const uint32_t part = c.r[2];
    const uint32_t wx = rd32(obj + 0x0Cu) + rd32(part + 0x28u);
    const uint32_t wy = rd32(obj + 0x10u) + rd32(part + 0x2Cu);
    const uint32_t wz = rd32(obj + 0x14u) + rd32(part + 0x30u);
    constexpr uint32_t kOffscreenSentinel = 0x40000000u;
    const uint32_t sp = (c.r[13] - 0x18u) & ~7u;  // 8-byte aligned scratch frame: sy(+0), sx(+4), VecFx32(+8)
    wr32(sp + 0x00u, kOffscreenSentinel);
    wr32(sp + 0x04u, kOffscreenSentinel);
    wr32(sp + 0x08u, wx);
    wr32(sp + 0x0Cu, wy);
    wr32(sp + 0x10u, wz);
    const Cpu saved = c;
    c.r[13] = sp;
    c.r[0] = sp + 0x08u;
    c.r[1] = sp + 0x04u;
    c.r[2] = sp + 0x00u;
    call_address(c, NTR_WIDE_WORLD_TO_SCR);
    const int32_t in_43 = int32_t(c.r[0]);
    const int32_t sx = int32_t(rd32(sp + 0x04u));
    const int32_t sy = int32_t(rd32(sp + 0x00u));
    const int32_t budget = c.budget;
    c = saved;
    c.budget = budget;
    const bool visible_43 = (in_43 == 0) || wide_sprite_on_screen(sx, sy, 0);
    const bool visible = visible_43 || wide_sprite_on_screen(sx, sy, margin);
    gpu3d_note_sprite_cull(visible && !visible_43);
    c.r[0] = visible ? 1u : 0u;
}
#else
void hle_wide_sprite_cull(Cpu& c, GuestFn orig) { orig(c); }
#endif

void field_zoom_set(int percent) {
#ifdef NTR_FIELD_CAMERA
    percent = std::clamp(percent, 60, 120);
    const double t = double(kFieldAngle.sin) / kFieldAngle.cos * 100.0 / percent;
    const double c = 4096.0 / std::sqrt(1.0 + t * t);
    g_field_wanted = percent == 100 ? kFieldAngle : FieldAngle{uint32_t(std::lround(c * t)), uint32_t(std::lround(c))};
#else
    (void)percent;
#endif
}

double field_zoom_shown() {
#ifdef NTR_FIELD_CAMERA
    return (double(kFieldAngle.sin) / kFieldAngle.cos) / (double(g_field_applied.sin) / g_field_applied.cos);
#else
    return 1;
#endif
}

void field_zoom_saving(bool begin) {
#ifdef NTR_FIELD_CAMERA
    static bool undone = false;
    if (begin) undone = g_field_applied.sin != kFieldAngle.sin && field_angle_swap(g_field_applied, kFieldAngle);
    else if (undone) field_angle_swap(kFieldAngle, g_field_applied);
#else
    (void)begin;
#endif
}

void wide_touch_reset() {
#ifdef NTR_WIDE_TOUCH_DATA
    g_touch_wide = 0;
    g_touch_tracker.reset();
#endif
#ifdef NTR_WIDE_BAG_PLACE
    g_bag_wide = kNoWide;
    g_bag_menu = 0;
#ifdef NTR_WIDE_TOUCH_DATA
    g_bag_touch_down = false;
    g_bag_touch_on = false;
#endif
#endif
}

}  // namespace ntr
