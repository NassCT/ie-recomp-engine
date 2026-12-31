// What the game puts over a word drawn over the window (window_text.h).
#pragma once

#include <algorithm>
#include <cmath>
#include <vector>

#include "runtime.h"

namespace ntr::window_text {

// Whether something is over the word there: the letter whose ink is the nearest tells, at the nearest place of its ink.
// Outside of its ink a letter says nothing of its neighbours.
inline bool covered(const std::vector<WindowGlyph>& letters, float x, float y) {
    const WindowGlyph* nearest = nullptr;
    float least = 1e9f;
    for (const WindowGlyph& g : letters) {
        const float column = (x - g.x) / g.zoom;
        const float away = std::max({float(g.left) - column, column - float(g.right + 1), 0.0f});
        if (away < least) least = away, nearest = &g;
    }
    if (!nearest) return false;
    const int column = std::clamp(int(std::floor((x - nearest->x) / nearest->zoom)), int(nearest->left), int(nearest->right));
    const int row = std::clamp(int(std::floor((y - nearest->y) / nearest->zoom)), int(nearest->top), int(nearest->bottom));
    return nearest->hidden[row] >> column & 1;
}

}  // namespace ntr::window_text
