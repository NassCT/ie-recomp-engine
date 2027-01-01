// What is around a picture that does not fill the window: a page of the game (a menu, the teams, the name's keyboard)
// is 4:3, and in a wide window it was between black bands. Its own edges are carried on instead, darker further away.
// The places and texture points only, so that it is tested without a window.
#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <vector>

namespace ntr {

struct SurroundPoint {
    float x, y;   // in the window
    float u, v;  // in the texture, 0 to 1
    float light; // of the texture's colour: 1 beside the picture
};

// Four points each: top left, top right, bottom right, bottom left. Empty ones have no size.
using SurroundQuad = std::array<SurroundPoint, 4>;

constexpr float kSurroundFar = 0.75f; // the light at the end of a band as wide as a third of the picture's height

struct SurroundRect {
    float x, y, w, h;
};

// The eight bands around `at` in a window of `width` by `height`, for a texture of `texels_w` by `texels_h` of which
// `part` is the picture shown there.
inline std::array<SurroundQuad, 8> page_surround(const SurroundRect& at, float width, float height, const SurroundRect& part,
                                                 float texels_w, float texels_h) {
    // The middle of the first and last texels: no other colour comes in.
    const float u0 = (part.x + 0.5f) / texels_w, u1 = (part.x + part.w - 0.5f) / texels_w;
    const float v0 = (part.y + 0.5f) / texels_h, v1 = (part.y + part.h - 0.5f) / texels_h;
    const float xs[4] = {0.0f, at.x, at.x + at.w, width}, ys[4] = {0.0f, at.y, at.y + at.h, height};
    const float us[4] = {u0, u0, u1, u1}, vs[4] = {v0, v0, v1, v1};
    auto light = [&](int column, int row) {
        const float dx = column == 0 ? at.x : column == 3 ? width - at.x - at.w : 0.0f;
        const float dy = row == 0 ? at.y : row == 3 ? height - at.y - at.h : 0.0f;
        const float away = (dx > dy ? dx : dy) / (at.h / 3.0f);
        return 1.0f - (1.0f - kSurroundFar) * (away < 0.0f ? 0.0f : away > 1.0f ? 1.0f : away);
    };
    auto point = [&](int column, int row) {
        return SurroundPoint{xs[column], ys[row], us[column], vs[row], light(column, row)};
    };
    std::array<SurroundQuad, 8> out{};
    int n = 0;
    for (int row = 0; row < 3; row++) {
        for (int column = 0; column < 3; column++) {
            if (row == 1 && column == 1) continue;
            SurroundQuad& quad = out[size_t(n++)];
            if (xs[column + 1] <= xs[column] || ys[row + 1] <= ys[row]) continue;
            quad = {point(column, row), point(column + 1, row), point(column + 1, row + 1), point(column, row + 1)};
        }
    }
    return out;
}

// The colours a page is carried on with, row by row from top to bottom: those of its first and last columns, without the
// buttons that touch an edge ("Quitter", bottom right): a line of one button's colours would cross the band. A button is
// a short stretch where the two edges differ, and beside which its own edge has the colour the other one has there.
struct PageEdges {
    std::vector<uint32_t> left, right;  // xRGB

    void clean() {
        const std::vector<uint32_t> was_left = left, was_right = right;
        clean(right, was_right, was_left);
        clean(left, was_left, was_right);
        darken(left);
        darken(right);
    }

    // Whether both columns are made of a few plain stretches (the cards before a match, the board of a formation) rather
    // than of a detailed picture (the town map), of which only streaks would be carried on. Asked of the DS's 192 rows.
    bool plain() const { return changes(left) <= kFewChanges && changes(right) <= kFewChanges; }

private:
    static constexpr int kFewChanges = 16;
    static constexpr int kNight = 24;  // of 255

    // An edge faded to almost black (the lit oval before a match) is only the last dots of the fade, another on nearly
    // each row: black beside it, not faint lines. A single dark colour is carried on as it is.
    static void darken(std::vector<uint32_t>& column) {
        bool same = true;
        for (const uint32_t c : column) {
            if (int(c >> 16 & 255) > kNight || int(c >> 8 & 255) > kNight || int(c & 255) > kNight) return;
            same = same && c == column[0];
        }
        if (!same)
            for (uint32_t& c : column) c = 0;
    }

    static int changes(const std::vector<uint32_t>& column) {
        int n = 0;
        for (size_t y = 1; y < column.size(); y++) n += far_apart(column[y - 1], column[y]);
        return n;
    }
    // Of 255, on one of the three colours: 40 in the light, less in the dark, where the black outline of a letter is not
    // that far from the green of a formation.
    static bool far_apart(uint32_t a, uint32_t b) {
        int most = 0, light = 0;
        for (int shift = 0; shift < 24; shift += 8) {
            const int x = int(a >> shift & 255), y = int(b >> shift & 255);
            const int d = std::abs(x - y);
            if (d > most) most = d;
            if (x > light) light = x;
            if (y > light) light = y;
        }
        const int by = light / 3;
        return most > (by < 16 ? 16 : by > 40 ? 40 : by);
    }
    static void clean(std::vector<uint32_t>& out, const std::vector<uint32_t>& own, const std::vector<uint32_t>& other) {
        const size_t rows = own.size() < other.size() ? own.size() : other.size();
        for (size_t from = 0; from < rows; from++) {
            if (!far_apart(own[from], other[from])) continue;
            size_t to = from;
            while (to < rows && far_apart(own[to], other[to])) to++;
            const bool above = from > 0 && !far_apart(own[from - 1], other[from]);
            const bool below = to < rows && !far_apart(own[to], other[to - 1]);
            if ((to - from) * 8 <= rows * 3 && (above || below))
                for (size_t y = from; y < to; y++) out[y] = other[y];
            from = to;
        }
    }
};

// PageEdges::plain over the frames of a page. The first look counts at once; then a page that has been one thing for half
// a second only changes after as long: a face that slides in through the edge of a formation, a plain place on a map.
struct PageVerdict {
    bool plain(bool now) {
        run_ = now == last_ ? run_ + 1 : 1;
        last_ = now;
        if (!settled_ || run_ >= kSettled) shown_ = now;
        if (run_ >= kSettled) settled_ = true;
        return shown_;
    }

private:
    static constexpr int kSettled = 30;
    int run_ = 0;
    bool last_ = true, shown_ = true, settled_ = false;
};

}  // namespace ntr
