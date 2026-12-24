#include "traced_letter.h"

#include <algorithm>
#include <cmath>
#include <set>
#include <utility>

namespace ntr {

namespace {

using Point = TracedLetter::Point;
struct Pixel {
    int x, y;
    auto operator<=>(const Pixel&) const = default;
};
constexpr int kAround[8][2] = {{1, 0}, {0, 1}, {-1, 0}, {0, -1}, {1, 1}, {-1, 1}, {-1, -1}, {1, -1}};
constexpr float kReach = 0.38f;  // how far from the middle of its pixel a line may go
constexpr int kStraight = 3;     // steps in a row the same way: a straight stroke, that stays one
constexpr int kParts = 5;        // of a line between two pixels

// The line through the pixels that bends the least, kReach away from their middles at most.
std::vector<Point> smooth(const std::vector<Pixel>& chain, bool loop) {
    const int n = int(chain.size()) - loop;
    std::vector<Point> middle, room(size_t(n), {kReach, kReach});
    for (int i = 0; i < n; i++) middle.push_back({float(chain[size_t(i)].x) + 0.5f, float(chain[size_t(i)].y) + 0.5f});
    if (n < 3) return middle;
    const int steps = loop ? n : n - 1;
    const auto step = [&](int i) {
        const Pixel &a = chain[size_t((i % steps + steps) % steps)], &b = chain[size_t((i % steps + steps) % steps + 1)];
        return Pixel{b.x - a.x, b.y - a.y};
    };
    int first = 0;
    while (loop && first < steps && step(first) == step(first - 1)) first++;
    for (int i = first; i < first + steps;) {
        int end = i + 1;
        while (end < first + steps && step(end) == step(i)) end++;
        const Pixel way = step(i);
        if (end - i >= kStraight && std::abs(way.x) + std::abs(way.y) == 1) {
            const int from = loop || i > 0 ? i + 1 : i, to = loop || end < steps ? end - 1 : end;
            for (int k = from; k <= to; k++) (way.x == 0 ? room[size_t(k % n)].x : room[size_t(k % n)].y) = 0;
        }
        i = end;
    }
    std::vector<Point> at = middle, next = at;
    const auto get = [&](int i) -> Point {
        if (loop) return at[size_t((i % n + n) % n)];
        if (i < 0) return {2 * at[0].x - at[size_t(-i)].x, 2 * at[0].y - at[size_t(-i)].y};
        if (i < n) return at[size_t(i)];
        const Point &last = at[size_t(n - 1)], &back = at[size_t(2 * (n - 1) - i)];
        return {2 * last.x - back.x, 2 * last.y - back.y};
    };
    for (int round = 0; round < 300; round++) {
        for (int i = 0; i < n; i++) {
            if (!loop && (i == 0 || i == n - 1)) continue;
            const Point a = get(i - 2), b = get(i - 1), c = get(i), d = get(i + 1), e = get(i + 2), &m = middle[size_t(i)], &r = room[size_t(i)];
            next[size_t(i)] = {std::clamp(c.x - 0.06f * (a.x - 4 * b.x + 6 * c.x - 4 * d.x + e.x), m.x - r.x, m.x + r.x),
                               std::clamp(c.y - 0.06f * (a.y - 4 * b.y + 6 * c.y - 4 * d.y + e.y), m.y - r.y, m.y + r.y)};
        }
        at = next;
    }
    std::vector<Point> out;
    for (int i = 0; i < steps; i++) {
        const Point a = get(i - 1), b = get(i), c = get(i + 1), d = get(i + 2);
        for (int k = 0; k < kParts; k++) {
            const float t = float(k) / kParts;
            const auto on = [t](float p, float q, float r, float s) {
                return 0.5f * (2 * q + (r - p) * t + (2 * p - 5 * q + 4 * r - s) * t * t + (3 * q - p - 3 * r + s) * t * t * t);
            };
            out.push_back({on(a.x, b.x, c.x, d.x), on(a.y, b.y, c.y, d.y)});
        }
    }
    out.push_back(get(steps));
    return out;
}

}  // namespace

TracedLetter trace_letter(int w, int h, const std::function<bool(int, int)>& ink, bool word) {
    TracedLetter out;
    const auto on = [&](int x, int y) { return x >= 0 && y >= 0 && x < w && y < h && ink(x, y); };
    std::vector<Pixel> pixels;
    for (int y = 0; y < h; y++)
        for (int x = 0; x < w; x++)
            if (on(x, y)) pixels.push_back({x, y});
    if (pixels.empty()) return out;
    out.left = w, out.top = h;
    for (const Pixel& p : pixels) {
        out.left = std::min(out.left, p.x), out.right = std::max(out.right, p.x);
        out.top = std::min(out.top, p.y), out.bottom = std::max(out.bottom, p.y);
    }
    // In a word the foot or the bar of a « t » touches the « o » beside it by a corner. From p, the side of the « o », the
    // way goes round, over a hollow and to its other side, wider than under a foot or a bar.
    const auto round = [&](Pixel p, int dx, int dy) {
        int width = 0, x = p.x + dx;
        while (on(x, p.y + dy) && !on(x, p.y)) x += dx, width++;
        return width * 2 + (width > 1 && on(x, p.y));
    };
    const auto next_letter = [&](Pixel p, int dx, int dy) {
        return on(p.x, p.y - dy) && !on(p.x, p.y + dy) && on(p.x - 1, p.y + dy) && on(p.x + 1, p.y + dy) && round(p, dx, dy) < round(p, -dx, dy);
    };
    // Two strokes side by side are of two letters.
    const auto beside = [&](Pixel p, int dx) {
        return (on(p.x, p.y - 1) && on(p.x + dx, p.y - 1)) || (on(p.x, p.y + 1) && on(p.x + dx, p.y + 1));
    };
    // Two pixels that touch by a corner are joined unless one beside them already joins them.
    const auto joined = [&](Pixel p) {
        std::vector<Pixel> all;
        for (int k = 0; k < 8; k++) {
            const int dx = kAround[k][0], dy = kAround[k][1];
            if (word && k >= 4 && (next_letter(p, dx, dy) || next_letter({p.x + dx, p.y + dy}, -dx, -dy))) continue;
            if (word && dy == 0 && beside(p, dx)) continue;
            if (on(p.x + dx, p.y + dy) && (k < 4 || (!on(p.x + dx, p.y) && !on(p.x, p.y + dy)))) all.push_back({p.x + dx, p.y + dy});
        }
        return all;
    };
    // Where a line stops: its end, a crossing, or a square corner.
    const auto stops = [&](Pixel p) {
        const std::vector<Pixel> n = joined(p);
        if (n.size() != 2) return true;
        const int ax = n[0].x - p.x, ay = n[0].y - p.y, bx = n[1].x - p.x, by = n[1].y - p.y;
        return ax * bx + ay * by == 0 && std::abs(ax) + std::abs(ay) == 1 && std::abs(bx) + std::abs(by) == 1;
    };
    std::set<std::pair<Pixel, Pixel>> done;
    const auto pass = [&](Pixel a, Pixel b) { return done.insert(std::minmax(a, b)).second; };
    const auto add = [&](std::vector<Pixel> chain) {
        const bool loop = chain.size() > 3 && chain.front() == chain.back() && !stops(chain.front());
        TracedLetter::Line line;
        line.at = smooth(chain, loop);
        for (const int end : {0, 1}) {
            if (loop || chain.size() < 2) break;
            const Pixel p = end ? chain.back() : chain.front();
            const Point &tip = end ? line.at.back() : line.at.front(), &in = line.at[end ? line.at.size() - 2 : 1];
            const float dx = std::fabs(tip.x - in.x), dy = std::fabs(tip.y - in.y);
            line.square[end] = joined(p).size() == 1 && std::min(dx, dy) < 0.25f * std::max(dx, dy);
        }
        out.lines.push_back(std::move(line));
    };
    const auto walk = [&](Pixel from, Pixel to) {
        std::vector<Pixel> chain = {from, to};
        while (!stops(chain.back()) && !(chain.back() == from)) {
            const std::vector<Pixel> n = joined(chain.back());
            const Pixel next = n[0] == chain[chain.size() - 2] ? n[1] : n[0];
            if (!pass(chain.back(), next)) break;
            chain.push_back(next);
        }
        add(std::move(chain));
    };
    for (const bool rings : {false, true}) {  // the lines with ends first, then those that have none
        for (const Pixel& p : pixels) {
            const std::vector<Pixel> n = joined(p);
            if (!rings && n.empty()) add({p});
            if (!rings && !stops(p)) continue;
            for (const Pixel& q : n)
                if (pass(p, q)) walk(p, q);
        }
    }
    return out;
}

TracedLetter fit_letter(const TracedLetter& from, int left, int top, int right, int bottom) {
    TracedLetter out = from;
    const auto place = [](float v, int a0, int a1, int b0, int b1) {
        const float k = a1 > a0 && b1 > b0 ? float(b1 - b0) / float(a1 - a0) : 1.0f;
        return float(b0 + b1 + 1) / 2 + (v - float(a0 + a1 + 1) / 2) * k;
    };
    for (TracedLetter::Line& line : out.lines)
        for (Point& p : line.at) p = {place(p.x, from.left, from.right, left, right), place(p.y, from.top, from.bottom, top, bottom)};
    out.left = left, out.top = top, out.right = right, out.bottom = bottom;
    return out;
}

void draw_letter(std::vector<uint8_t>& cover, int w, int h, const TracedLetter& letter, float x, float y, float unit, float radius) {
    const float pen = radius * unit;
    const auto mark = [&](Point a, Point b, const auto& away) {
        const int x0 = std::max(0, int(std::min(a.x, b.x) - pen - 1)), x1 = std::min(w - 1, int(std::max(a.x, b.x) + pen + 1));
        const int y0 = std::max(0, int(std::min(a.y, b.y) - pen - 1)), y1 = std::min(h - 1, int(std::max(a.y, b.y) + pen + 1));
        for (int v = y0; v <= y1; v++) {
            for (int u = x0; u <= x1; u++) {
                const float in = std::clamp(pen - away(float(u) + 0.5f, float(v) + 0.5f) + 0.5f, 0.0f, 1.0f);
                uint8_t& to = cover[size_t(v) * size_t(w) + size_t(u)];
                to = std::max(to, uint8_t(in * 255 + 0.5f));
            }
        }
    };
    for (const TracedLetter::Line& line : letter.lines) {
        const auto at = [&](size_t i) { return Point{x + line.at[i].x * unit, y + line.at[i].y * unit}; };
        for (size_t i = 0; i < line.at.size(); i++) {
            const Point a = at(i), b = at(std::min(i + 1, line.at.size() - 1));
            const float dx = b.x - a.x, dy = b.y - a.y, length = dx * dx + dy * dy;
            mark(a, b, [&](float u, float v) {
                const float t = length > 0 ? std::clamp(((u - a.x) * dx + (v - a.y) * dy) / length, 0.0f, 1.0f) : 0.0f;
                return std::hypot(u - a.x - t * dx, v - a.y - t * dy);
            });
        }
        for (const int end : {0, 1}) {
            if (!line.square[end] || line.at.size() < 2) continue;
            const Point tip = at(end ? line.at.size() - 1 : 0), in = at(end ? line.at.size() - 2 : 1);
            const float length = std::hypot(tip.x - in.x, tip.y - in.y);
            if (length <= 0) continue;
            const float dx = (tip.x - in.x) / length, dy = (tip.y - in.y) / length, reach = unit / 2;  // to the pixel's edge
            mark(tip, tip, [&](float u, float v) {
                const float along = (u - tip.x) * dx + (v - tip.y) * dy, across = std::fabs((u - tip.x) * dy - (v - tip.y) * dx);
                return std::max({along + pen - reach, pen - along, across});
            });
        }
    }
}

}  // namespace ntr
