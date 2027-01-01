// Pure layout, touch-mapping and focus logic for the second-window display mode
// ([video] second_window, roadmap 2.5.c). Tested alone by tools/tests/cpp/second_window_test.cpp.
#pragma once

#include <algorithm>
#include <cmath>

namespace ntr::second_win {

constexpr int kScreenWidth = 256;
constexpr int kScreenHeight = 192;

struct Rect {
    float x = 0, y = 0, w = 0, h = 0;
};

// Which physical screen (0 = top, 1 = bottom) each window shows when second_window is on. The main window
// keeps the screen that is large in one window (the bottom one, where the game is played); the other goes.
inline int primary_screen(bool swap_screens) { return swap_screens ? 0 : 1; }
inline int secondary_screen(bool swap_screens) { return swap_screens ? 1 : 0; }

// Largest rectangle of `aspect` (width / height) centered inside `box`. 42 columns on each side make a picture a hair
// narrower than 16:9 (340 x 192), so a full screen kept a black line of 4 pixels at its left and right: under half a
// percent, the picture fills the box.
inline Rect fit_aspect(const Rect& box, float aspect) {
    float w = box.w, h = box.w / aspect;
    if (h > box.h) {
        h = box.h;
        w = h * aspect;
    }
    if (w >= box.w * 0.995f && h >= box.h * 0.995f) return box;
    return {box.x + (box.w - w) / 2, box.y + (box.h - h) / 2, w, h};
}

// Rectangle where a single DS screen (with `margin` widescreen columns on each side) is drawn
// inside a window of `win_w` x `win_h` output pixels.
// - With `integer_scale`: largest whole multiple k >= 1 of (256 + 2 * margin) x 192 that fits,
//   centered (falling back to aspect-preserving letterbox if the window is smaller than 1x).
// - Without `integer_scale`: aspect-preserving letterbox. When `frame_margin > margin` (e.g.
//   main window in widescreen showing a 2D 4:3 frame), centers the 4:3 picture inside the
//   widescreen box so its height does not jump between 3D and 2D frames.
inline Rect fit_screen(float win_w, float win_h, int margin, bool integer_scale, int frame_margin = 0) {
    win_w = std::max(win_w, 1.0f);
    win_h = std::max(win_h, 1.0f);
    const float nw = float(kScreenWidth + 2 * margin);
    const float nh = float(kScreenHeight);
    if (integer_scale) {
        const int k = std::min(int(std::floor(win_w / nw)), int(std::floor(win_h / nh)));
        if (k >= 1) {
            const float rw = nw * k, rh = nh * k;
            return {std::floor((win_w - rw) / 2), std::floor((win_h - rh) / 2), rw, rh};
        }
    }
    Rect area = {0, 0, win_w, win_h};
    if (frame_margin > margin) area = fit_aspect(area, float(kScreenWidth + 2 * frame_margin) / nh);
    return fit_aspect(area, nw / nh);
}

// Initial size of a single-screen 4:3 window (multiples of 256x192, clamped to 80% of the
// monitor's usable bounds).
inline void initial_size(int scale, int usable_w, int usable_h, int& out_w, int& out_h) {
    scale = std::clamp(scale, 1, 16);
    int w = kScreenWidth * scale;
    int h = kScreenHeight * scale;
    const int max_w = std::max(kScreenWidth, usable_w * 80 / 100);
    const int max_h = std::max(kScreenHeight, usable_h * 80 / 100);
    if (w > max_w) {
        w = max_w;
        h = w * kScreenHeight / kScreenWidth;
    }
    if (h > max_h) {
        h = max_h;
        w = h * kScreenWidth / kScreenHeight;
    }
    out_w = std::max(w, kScreenWidth);
    out_h = std::max(h, kScreenHeight);
}

// Maps renderer output coordinates (rx, ry) inside a screen rectangle `r` to DS screen pixels
// (tx in [-margin, 255 + margin], ty in [0, 191]). Returns false outside `r`.
inline bool map_point(const Rect& r, int margin, float rx, float ry, int& tx, int& ty) {
    if (r.w <= 0 || r.h <= 0 || rx < r.x || rx >= r.x + r.w || ry < r.y || ry >= r.y + r.h) return false;
    const int width = kScreenWidth + 2 * margin;
    tx = int(std::floor((rx - r.x) * width / r.w)) - margin;
    ty = int((ry - r.y) * kScreenHeight / r.h);
    return tx >= -margin && tx < kScreenWidth + margin && ty >= 0 && ty < kScreenHeight;
}

// Keyboard focus across the primary window and the optional second window: [audio] mute_unfocused
// only mutes when neither window has focus, and held keyboard keys are only cleared then.
struct FocusState {
    bool primary = true;
    bool secondary = false;
    bool secondary_open = false;

    bool any() const { return primary || (secondary_open && secondary); }

    void set_primary(bool focused) { primary = focused; }
    void set_secondary(bool focused) { secondary = secondary_open && focused; }
    void set_secondary_open(bool open) {
        secondary_open = open;
        if (!open) secondary = false;
    }
};

}  // namespace ntr::second_win
