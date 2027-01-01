// Widescreen geometry, display-aspect selection, 2D/3D side-column composition, and touch
// helpers (video.widescreen: 16:10, 16:9, 21:9 or off): shared between gpu3d.cpp, gpu2d.cpp,
// host.cpp and wide_touch.cpp, and tested standalone by tools/tests/test_widescreen.py.
//
// Remaining game-code-side limits (require per-game ROM verification and hooks):
// - POS_TEST (0x71) and CLIPMTX_RESULT (0x04000640) intentionally remain 4:3 so 2D markers,
//   billboards and touch picking stay aligned. 3D character/NPC sprite culling
//   (Sprite3D_IsOnScreen) is widened per game via hle_wide_sprite_cull (wide_touch.cpp) on
//   full-width perspective viewports across IE1 and IE2.
// - Dropped bag icon visibility past x 254 (and left of x 1) on IE1/IE2's field: the game's
//   own ARM sprite check hides the dropped icon from x 255 onward.
// - Wide-touch game hooks beyond IE1/IE2 EU's story overlay (IE1 JP, matches, 2D menus):
//   without ROM-verified hooks, side-margin touches safely clamp to the nearest 4:3 border pixel.
#pragma once

#include <algorithm>
#include <cmath>
#include <cstdint>

namespace ntr {

constexpr int kWideBaseWidth = 256;
constexpr int kWideBaseHeight = 192;

// True when widescreen is enabled and the 3D viewport spans the full DS screen width.
// Sub-viewports (for example, 3D preview boxes inside 2D menus) keep exact 4:3 bounds.
inline bool widescreen_viewport(int margin, int vp_x1, int vp_x2) {
    return margin > 0 && vp_x1 == 0 && vp_x2 == kWideBaseWidth - 1;
}

// Numerator of the widened X clip reach over kWideBaseWidth (256):
//   4:3   (margin 0)  -> 256 / 256 = 1.0
//   16:10 (margin 26) -> 308 / 256 = 1.203125
//   16:9  (margin 42) -> 340 / 256 = 1.328125
//   21:9  (margin 96) -> 448 / 256 = 1.75
inline int widescreen_x_reach_num(int margin, int vp_x1, int vp_x2) {
    return widescreen_viewport(margin, vp_x1, vp_x2) ? kWideBaseWidth + 2 * margin : kWideBaseWidth;
}

inline double widescreen_x_reach(int margin, int vp_x1, int vp_x2) {
    return double(widescreen_x_reach_num(margin, vp_x1, vp_x2)) / double(kWideBaseWidth);
}

// The clip x of a point cut at the widened right edge, for its clip w. Rounded down, the point falls a hair inside the last
// column, whose pixel at the DS's size then stays uncovered (ds_corner, gpu3d.cpp): what is behind shows there.
inline int64_t widescreen_right_cut(double reach, int64_t w) { return int64_t(std::ceil(reach * double(w))); }

// GX BOX_TEST (0x70) frustum check for eight clip-space corners (x, y, z, w in 20.12).
// A box is visible unless all eight corners lie outside the same clip plane.
// When widescreen is active on a full-width viewport, left and right X planes widen by
// (256 + 2 * margin) / 256 in exact int64 arithmetic so objects in the widened side margins
// pass BOX_TEST instead of being discarded, while Y and Z planes stay strictly [-w, +w].
inline bool widescreen_box_in_frustum(const int32_t corner[8][4], int margin, int vp_x1, int vp_x2) {
    const int64_t x_num = widescreen_x_reach_num(margin, vp_x1, vp_x2);
    const int64_t x_den = kWideBaseWidth;
    for (int axis = 0; axis < 3; axis++) {
        const int64_t num = axis == 0 ? x_num : 1;
        const int64_t den = axis == 0 ? x_den : 1;
        for (int side = -1; side <= 1; side += 2) {
            bool any_inside = false;
            for (int i = 0; i < 8; i++) {
                if (side * int64_t(corner[i][axis]) * den <= int64_t(corner[i][3]) * num) {
                    any_inside = true;
                    break;
                }
            }
            if (!any_inside) return false;
        }
    }
    return true;
}

// 3D sprite/character visibility bounds (Sprite3D_IsOnScreen in IE1/IE2, wide_touch.cpp):
// Original DS keeps sprites whose projected screen coordinates lie in [-16, 272) x [-32, 224).
// In widescreen on a full-width perspective viewport, X widens symmetrically by `margin` native
// columns on each side while Y keeps exact DS bounds.
inline bool wide_sprite_on_screen(int sx, int sy, int margin) {
    const int m = std::max(0, margin);
    return sx >= -16 - m && sx < kWideBaseWidth + 16 + m && sy >= -32 && sy < kWideBaseHeight + 32;
}

// What a match asks before it draws a player, a name or the ball (native_match.cpp): whether x to x + w touches the
// 256 columns. For something in the added columns, the x that gets a yes; else x as it is.
inline int wide_match_x(int x, int w, int margin) {
    if (margin <= 0 || w <= 0 || w > kWideBaseWidth) return x;
    if (x >= kWideBaseWidth && x < kWideBaseWidth + margin) return kWideBaseWidth - 1;
    if (x + w < 0 && x + w >= -margin) return -w;
    return x;
}

// Maps drawing coordinates (x, y) over a screen rectangle (rx, ry, rw, rh) showing
// (256 + 2 * margin) x 192 native pixels into bottom-screen pixel coordinates counted from the
// left edge of the 4:3 part: [-margin, 255 + margin] x [0, 191].
// When `clamp_outside` is false (initial press), points outside the rectangle return false.
// When `clamp_outside` is true (active drag), points outside clamp cleanly to the nearest edge.
inline bool widescreen_map_touch(float rx, float ry, float rw, float rh, int margin, float x, float y,
                                 bool clamp_outside, int& tx, int& ty) {
    if (rw <= 0.0f || rh <= 0.0f) return false;
    const int m = std::max(0, margin);
    if (!clamp_outside && (x < rx || x >= rx + rw || y < ry || y >= ry + rh)) return false;
    const int width = kWideBaseWidth + 2 * m;
    const int raw_x = int(std::floor(double(x - rx) * double(width) / double(rw))) - m;
    const int raw_y = int(std::floor(double(y - ry) * double(kWideBaseHeight) / double(rh)));
    tx = std::clamp(raw_x, -m, kWideBaseWidth + m - 1);
    ty = std::clamp(raw_y, 0, kWideBaseHeight - 1);
    return true;
}

// Converts a continuous stylus cursor coordinate to its native pixel index using floor so
// negative coordinates in the left widescreen margin map uniformly (unlike int truncation,
// which collapses (-1, 0) onto column 0 and shifts every left-margin column right by 1).
inline int widescreen_stylus_pixel(float coord, int min_v, int max_v) {
    return std::clamp(int(std::floor(coord)), min_v, max_v);
}

// Clamps a host touch coordinate into the DS 4:3 range [0, 255] x [0, 191] for ARM7/NitroSDK.
inline void widescreen_clamp_touch_4_3(int x, int y, int& out_x, int& out_y) {
    out_x = std::clamp(x, 0, kWideBaseWidth - 1);
    out_y = std::clamp(y, 0, kWideBaseHeight - 1);
}

// Clamps a host touch coordinate into the widened range [-reach, 255 + reach] x [0, 191].
inline void widescreen_clamp_touch_wide(int x, int y, int reach, int& out_x, int& out_y) {
    const int r = std::max(0, reach);
    out_x = std::clamp(x, -r, kWideBaseWidth - 1 + r);
    out_y = std::clamp(y, 0, kWideBaseHeight - 1);
}

// Tracks the wide touch x across the 1-frame ARM7->ARM9 TPData ring lag in wide_touch.cpp.
// Also matches right-edge ADC calibration rounding: pixel 255 calibrates to 254 on the default
// DS user settings (boot.cpp), so both 254 and 255 represent the right 4:3 border.
struct WideTouchTracker {
    static constexpr int kMaxLagFrames = 2;
    int last_wide_x = 0;
    int lag_left = 0;

    void reset() {
        last_wide_x = 0;
        lag_left = 0;
    }

    int update(bool active, bool game_down, int game_x, bool host_down, int host_x) {
        if (!active) {
            reset();
            return 0;
        }
        if (host_down && (host_x < 0 || host_x > kWideBaseWidth - 1)) {
            last_wide_x = host_x;
            lag_left = kMaxLagFrames;
            return game_down ? host_x : 0;
        }
        if (!game_down) {
            reset();
            return 0;
        }
        const bool left_edge = last_wide_x < 0 && game_x <= 1;
        const bool right_edge = last_wide_x > kWideBaseWidth - 1 && game_x >= kWideBaseWidth - 2;
        if (lag_left > 0 && (left_edge || right_edge)) {
            lag_left--;
            return last_wide_x;
        }
        reset();
        return 0;
    }
};

// The field's bag icon, dragged anywhere: on a DS its x stays in 1..base_max (224: its 32 columns end at the
// picture's edge). Widescreen gives it the same room up to the widened edges, on both sides.
inline int wide_bag_min_x(int margin) { return 1 - std::max(0, margin); }
inline int wide_bag_max_x(int margin, int base_max) { return base_max + std::max(0, margin); }

inline int wide_bag_clamp(int x, int margin, int base_max) {
    return std::clamp(x, wide_bag_min_x(margin), wide_bag_max_x(margin, base_max));
}

inline bool wide_bag_beyond(int x, int base_max) { return x < 1 || x > base_max; }

// The stylus x handed to the field menu for a touch that began on the bag icon. The game puts the icon at
// x - 16, clamped, so on a DS the stylus (0..255) always stays on the icon (x .. x + icon_size - 1, as
// 255 = 224 + 31). A stylus past the stopped icon would leave it: the game's touch buttons then see it lifted
// off the icon, the drag flag of the menu stays set and the next tap on the bag only clears it instead of
// opening the menu. Kept on the icon, as on a DS.
inline int wide_bag_touch_x(int x, int margin, int base_max, int icon_size) {
    return std::clamp(x, wide_bag_min_x(margin), wide_bag_max_x(margin, base_max) + icon_size - 1);
}

// Resolves the bag icon's x during a drag or release in widescreen.
// On the lift frame, the menu's copy of TPData drops back to the 4:3 border (0..7 or 248..255): an icon
// beyond that border keeps its place then, and only then, so that dragging the bag back through these
// columns moves smoothly without freezing.
inline int wide_bag_resolve_x(int want_x, int prev_x, bool lifted, int margin, int base_max) {
    const int touch_x = want_x + 16;
    const bool right = prev_x > base_max && touch_x >= kWideBaseWidth - 8 && touch_x <= kWideBaseWidth - 1;
    const bool left = prev_x < 1 && touch_x >= 0 && touch_x <= 7;
    return wide_bag_clamp(lifted && (left || right) ? prev_x : want_x, margin, base_max);
}

// Extra native columns added on each side of the 256x192 DS frame:
//   - 16:10: 26 -> 308x192 (aspect 1.604, multiple of 4 for 16-byte aligned rows from 4x up)
//   - 16:9:  42 -> 340x192 (aspect 1.771)
//   - 21:9:  96 -> 448x192 (aspect 2.333)
constexpr int kWide1610Margin = 26;
constexpr int kWideMargin = 42;
constexpr int kUltrawideMargin = 96;

// video.widescreen = auto: picks the widescreen shape from the display's aspect ratio (width
// over height).
//   - >= 2.05 (21:9, 32:9)       -> "21:9"
//   - >= 1.68 and < 2.05 (16:9)  -> "16:9"
//   - >= 1.50 and < 1.68 (16:10, 3:2; e.g. Steam Deck, Legion Go) -> "16:10"
//   - <  1.50 (4:3, 5:4) or invalid size -> "off"
inline const char* auto_widescreen_for_size(int w, int h) {
    if (w <= 0 || h <= 0) return "off";
    const double ratio = double(w) / double(h);
    if (ratio >= 2.05) return "21:9";
    if (ratio >= 1.68) return "16:9";
    if (ratio >= 1.50) return "16:10";
    return "off";
}

// --- 2D/3D widescreen side-column helpers (gpu2d.cpp) --------------------------------------

// Layer numbers shared with gpu2d.cpp (BG0-BG3 are 0-3).
constexpr uint8_t kSideSprites = 4;
constexpr uint8_t kSideBackdrop = 5;
constexpr uint8_t kBackdropKey = 0xFF;
constexpr int kMinLetterboxRows = 4;

// One native pixel of a line that shows 3D: the two highest layers other than BG0, each
// with its drawing order key (priority * 6 for the sprites, priority * 6 + 1 + n for BGn,
// kBackdropKey for the backdrop), so the 3D frame can be slotted in between later.
// Kept in savestates inside BigLine as raw bytes: the layout must not change.
struct BigPixel {
    uint16_t color[2];
    uint8_t layer[2];
    uint8_t key[2];
    uint8_t window;     // layers and effects the windows allow here
    uint8_t obj_blend;  // as Scanline::obj_blend
};
static_assert(sizeof(BigPixel) == 10, "BigPixel is stored in savestates");
// The columns past the edges beside a full page (gpu3d_page_shown): neither 3D nor effect there.
inline constexpr BigPixel kBlackSide = {{0, 0}, {kSideBackdrop, kSideBackdrop}, {kBackdropKey, kBackdropKey}, 0, 0};

// The line's backdrop color, taken from any pixel that recorded it, else `fallback`.
template <class Line>
inline uint16_t line_backdrop(const Line& line, int width, uint16_t fallback) {
    for (int x = 0; x < width; x++) {
        if (line.px[x].layer[1] == kSideBackdrop) return line.px[x].color[1];
        if (line.px[x].layer[0] == kSideBackdrop) return line.px[x].color[0];
    }
    return fallback;
}

// An edge pixel of a line as the widescreen columns past that edge use it:
// - Sprites are always dropped (from both slots) so they are never smeared across the sides.
// - 2D backgrounds in front of 3D (key < bg0_key, such as a dialogue box border, shadow or
//   HUD touching x=0 or x=255) are dropped too unless `keep_overlay` is true (a full-screen
//   uniform 2D fade or top/bottom black letterbox bar): otherwise their edge pixel extends
//   sideways over the widened 3D and creates a stray border/seam beside the 4:3 box.
// - 2D backgrounds behind 3D (key > bg0_key, e.g. a sky) and the backdrop carry on sideways.
// Vacated slots fall back to the line's backdrop color.
inline BigPixel side_pixel(const BigPixel& edge, uint8_t bg0_key, uint16_t backdrop, bool keep_overlay) {
    BigPixel p = edge;
    p.obj_blend = 0;
    auto keep = [&](int i) {
        if (p.layer[i] == kSideSprites) return false;
        if (p.layer[i] == kSideBackdrop) return true;
        return keep_overlay || p.key[i] > bg0_key;
    };
    int kept = 0;
    for (int i = 0; i < 2; i++) {
        if (!keep(i)) continue;
        if (kept != i) {
            p.color[kept] = p.color[i];
            p.layer[kept] = p.layer[i];
            p.key[kept] = p.key[i];
        }
        kept++;
    }
    for (int i = kept; i < 2; i++) {
        p.color[i] = backdrop;
        p.layer[i] = kSideBackdrop;
        p.key[i] = kBackdropKey;
    }
    return p;
}

// True when every pixel on a 3D line has the same 2D background layer on top, in front of 3D,
// with the same color and window flags.
template <class Line>
inline bool uniform_overlay_line(const Line& line, int width, uint8_t& layer, uint16_t& color) {
    if (!line.with_3d) return false;
    const BigPixel& first = line.px[0];
    if (first.layer[0] == kSideSprites || first.layer[0] == kSideBackdrop || first.key[0] >= line.bg0_key) {
        return false;
    }
    for (int x = 1; x < width; x++) {
        const BigPixel& p = line.px[x];
        if (p.layer[0] != first.layer[0] || p.key[0] != first.key[0] || p.color[0] != first.color[0] ||
            p.window != first.window) {
            return false;
        }
    }
    layer = first.layer[0];
    color = first.color[0];
    return true;
}

// Decides per scanline whether a 2D background layer drawn in front of 3D should carry into
// the widescreen side columns:
//   1. A full-screen uniform 2D fade/curtain (every 3D line of the frame shares the same
//      uniform layer and color).
//   2. Top or bottom black cutscene letterbox bars (at least kMinLetterboxRows contiguous
//      uniform black lines anchored to y = 0 or y = height - 1).
// Anything else (dialogue boxes, borders, non-black padding rows, HUDs, menus) stays strictly
// inside the 4:3 region so the widened 3D shows cleanly beside it.
template <class Line>
inline void compute_keep_overlay(const Line* lines, int height, int width, bool* keep_overlay) {
    constexpr int kMaxLines = 256;
    bool uniform[kMaxLines] = {};
    uint8_t u_layer[kMaxLines] = {};
    uint16_t u_color[kMaxLines] = {};
    bool any_3d = false;
    bool all_same_uniform = true;
    uint8_t frame_layer = 0;
    uint16_t frame_color = 0;
    const int n = height < kMaxLines ? height : kMaxLines;
    for (int y = 0; y < height; y++) keep_overlay[y] = false;
    for (int y = 0; y < n; y++) {
        if (!lines[y].with_3d) continue;
        uniform[y] = uniform_overlay_line(lines[y], width, u_layer[y], u_color[y]);
        if (!uniform[y]) {
            all_same_uniform = false;
        } else if (!any_3d) {
            frame_layer = u_layer[y];
            frame_color = u_color[y];
        } else if (u_layer[y] != frame_layer || u_color[y] != frame_color) {
            all_same_uniform = false;
        }
        any_3d = true;
    }
    if (any_3d && all_same_uniform) {
        for (int y = 0; y < n; y++) {
            if (lines[y].with_3d) keep_overlay[y] = true;
        }
        return;
    }
    // Top black letterbox bar anchored at y = 0.
    if (n >= kMinLetterboxRows && uniform[0] && u_color[0] == 0) {
        int end = 1;
        while (end < n && uniform[end] && u_color[end] == 0 && u_layer[end] == u_layer[0]) end++;
        if (end >= kMinLetterboxRows) {
            for (int y = 0; y < end; y++) keep_overlay[y] = true;
        }
    }
    // Bottom black letterbox bar anchored at y = n - 1.
    if (n >= kMinLetterboxRows && uniform[n - 1] && u_color[n - 1] == 0) {
        int start = n - 2;
        while (start >= 0 && uniform[start] && u_color[start] == 0 && u_layer[start] == u_layer[n - 1]) start--;
        start++;
        if (n - start >= kMinLetterboxRows) {
            for (int y = start; y < n; y++) keep_overlay[y] = true;
        }
    }
}

// Whether the 2D behind the 3D is a picture (the town map) rather than a plain sky, a gradient or a
// solid color: many of its lines change color close to the edges. Carried on sideways, a picture is only
// streaks. Asked when the 3D itself shows nothing on the sides.
template <class Line>
inline bool picture_behind(const Line* lines, int height, int width) {
    constexpr int kBand = 16;     // native columns looked at on each side
    constexpr int kAlike = 2;     // of 31, per channel: a dithered gradient is still plain
    constexpr int kShare = 8;     // one line in this many is enough
    auto far_apart = [](uint16_t a, uint16_t b) {
        for (int shift = 0; shift < 15; shift += 5) {
            const int d = int(a >> shift & 31) - int(b >> shift & 31);
            if (d > kAlike || d < -kAlike) return true;
        }
        return false;
    };
    int with_3d = 0, busy = 0;
    for (int y = 0; y < height; y++) {
        const Line& line = lines[y];
        if (!line.with_3d) continue;
        with_3d++;
        // The highest background behind the 3D at x, as side_pixel would carry it on.
        auto behind = [&](int x, uint16_t& color) {
            const BigPixel& p = line.px[x];
            for (int i = 0; i < 2; i++) {
                if (p.layer[i] == kSideSprites || p.key[i] <= line.bg0_key) continue;
                color = p.color[i];
                return true;
            }
            return false;
        };
        auto changes = [&](int edge, int step) {
            uint16_t first = 0, color = 0;
            if (!behind(edge, first)) return false;
            for (int i = 1; i < kBand && i < width; i++) {
                if (behind(edge + i * step, color) && far_apart(first, color)) return true;
            }
            return false;
        };
        busy += changes(0, 1) || changes(width - 1, -1);
    }
    return busy * kShare > with_3d;
}

// For a scanline without 3D inside a widescreen frame: carry a uniform color (e.g. a solid
// black bar or fade) across the side columns; leave non-uniform 2D lines with black margins
// instead of smearing their edge pixel across the sides.
inline uint32_t non_3d_side_pixel(const uint32_t* src, int width) {
    if (width <= 0) return 0u;
    const uint32_t first = src[0];
    for (int x = 1; x < width; x++) {
        if (src[x] != first) return 0u;
    }
    return first;
}

}  // namespace ntr
