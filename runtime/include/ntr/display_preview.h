// The pause menu's preview of the picture (Display page): what does not need the window. The host
// (host.cpp, "The Display page's preview") keeps the frame the menu opened on, draws it again with the
// settings chosen and shows a part of it pixel for pixel.
// Without SDL: tested alone by tools/tests/cpp/display_preview_test.cpp.
#pragma once

#include <algorithm>
#include <cstddef>
#include <cstdint>

namespace ntr::preview {

struct Point {
    float x = 0.5f, y = 0.5f;  // fractions of the picture
};
struct Box {
    int x = 0, y = 0, w = 0, h = 0;  // pixels
};

// Where the eye goes first: the middle of what is 3D in a screen's picture (ARGB8888 with the 3D in
// the alpha, runtime.h host_present), rows `scale` by `scale` pixels. The middle of the picture when
// nothing is, or nearly: `found` tells.
inline Point middle_of_3d(const uint32_t* pixels, int width, int height, int step, bool* found = nullptr) {
    if (found) *found = false;
    if (!pixels || width <= 0 || height <= 0) return {};
    step = std::max(step, 1);
    double sum_x = 0, sum_y = 0;
    size_t in = 0, all = 0;
    for (int y = step / 2; y < height; y += step) {
        const uint32_t* row = pixels + size_t(y) * size_t(width);
        for (int x = step / 2; x < width; x += step) {
            all++;
            if (row[x] >> 24 != 0xFF) continue;
            in++;
            sum_x += x;
            sum_y += y;
        }
    }
    if (in * 200 < all) return {};
    if (found) *found = true;
    return {float(sum_x / double(in) / width), float(sum_y / double(in) / height)};
}

// The part of a `width` x `height` picture shown in a view of `view_w` x `view_h`, around `at`: whole
// pixels, never past an edge. A picture smaller than the view is shown whole.
inline Box part(int width, int height, int view_w, int view_h, Point at) {
    Box b;
    b.w = std::clamp(view_w, 0, std::max(width, 0));
    b.h = std::clamp(view_h, 0, std::max(height, 0));
    b.x = std::clamp(int(at.x * float(width)) - b.w / 2, 0, std::max(width - b.w, 0));
    b.y = std::clamp(int(at.y * float(height)) - b.h / 2, 0, std::max(height - b.h, 0));
    return b;
}

// `at` moved by (dx, dy) pixels, kept where the view still moves (else a drag past an edge would have
// to be undone before the picture follows again).
inline Point moved(int width, int height, int view_w, int view_h, Point at, float dx, float dy) {
    auto axis = [](int size, int view, float from, float by) {
        if (size <= 0 || view >= size) return 0.5f;
        const float half = float(view) / 2 / float(size);
        return std::clamp(std::clamp(from, half, 1 - half) + by / float(size), half, 1 - half);
    };
    return {axis(width, view_w, at.x, dx), axis(height, view_h, at.y, dy)};
}

// The picture alone takes more of a frame than what the slowdown notice aims at (perf_warning.h
// kTargetPermille): the game, which has to run in the same time, would slow down.
inline bool too_heavy(uint64_t draw_ns, uint64_t frame_ns) { return frame_ns && draw_ns * 10 > frame_ns * 7; }

// The 3D sizes worth offering on a display this high: up to the first that has a pixel for each of the
// display's (a larger one is thrown away when the picture is made to fit), and the one in use.
inline bool size_useful(int scale, int display_height, int chosen) {
    if (scale == chosen || display_height <= 0) return true;
    constexpr int kSizes[] = {1, 2, 3, 4, 6, 8, 10};
    for (int n : kSizes) {
        if (scale <= n) return true;
        if (n * 192 >= display_height) return false;
    }
    return true;
}

}  // namespace ntr::preview
