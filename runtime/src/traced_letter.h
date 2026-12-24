// The letters of the game's own font as lines, to draw them at any size (docs/graphics/REDRAWN-2D.md): the cartridge has
// them as small bitmaps of strokes one pixel wide; the lines go through the middle of those pixels, with the steps of the
// slopes and the curves evened out. Straight strokes and square corners stay where they are.
#pragma once

#include <cstdint>
#include <functional>
#include <vector>

namespace ntr {

struct TracedLetter {
    struct Point {
        float x, y;
    };
    struct Line {
        std::vector<Point> at;
        bool square[2] = {};  // a straight stroke that ends there: cut square, not round
    };
    std::vector<Line> lines;                    // in pixels of the bitmap; the middle of the first is 0.5, 0.5
    int left = 0, top = 0, right = -1, bottom = -1;  // the pixels of the bitmap it takes
    float radius = 0.5f;                        // of the pen
};

// `word`: several letters, some touching, that must not run into each other.
TracedLetter trace_letter(int w, int h, const std::function<bool(int, int)>& ink, bool word = false);
// The same letter in the place of a smaller one (the pixels left to right, top to bottom).
TracedLetter fit_letter(const TracedLetter& from, int left, int top, int right, int bottom);
// Adds it to a picture of w x h covers (0 to 255), its bitmap's corner at x, y and a pixel of it `unit` large.
void draw_letter(std::vector<uint8_t>& cover, int w, int h, const TracedLetter& letter, float x, float y, float unit, float radius);

}  // namespace ntr
