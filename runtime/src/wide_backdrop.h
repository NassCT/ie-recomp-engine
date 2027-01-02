// Widescreen: the painted sky of a set made for the DS's screen may end inside the extra columns, with nothing behind it
// (the Parliament at the start of IE2's chapter 7). gpu3d.cpp; tested alone by tools/tests/cpp/wide_backdrop_test.cpp.
#pragma once

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <vector>

namespace ntr {

// A corner of the polygon taken to another point of the screen: everything it carries follows the polygon's own plane. False,
// and nothing written, when the plane cannot be told or goes behind the camera.
template <class Polygon, class Vertex>
bool corner_at(const Polygon& p, int corner, float x, float y, Vertex& out) {
    const auto& a = p.vert[0];
    int best = 0;
    float most = 0;
    const auto area = [&](int k) {
        const auto &b = p.vert[k], &c = p.vert[k + 1];
        return (b.x - a.x) * (c.y - a.y) - (c.x - a.x) * (b.y - a.y);
    };
    for (int k = 1; k + 1 < p.count; k++)
        if (std::fabs(area(k)) > most) most = std::fabs(area(k)), best = k;
    if (most < 1.0f) return false;
    const auto &b = p.vert[best], &c = p.vert[best + 1];
    if (!(a.w > 0 && b.w > 0 && c.w > 0)) return false;
    auto v = p.vert[corner];
    const float det = area(best), dx = x - v.x, dy = y - v.y;
    // How much a value linear on the screen changes from the corner to there.
    const auto change = [&](float va, float vb, float vc) {
        return (((vb - va) * (c.y - a.y) - (vc - va) * (b.y - a.y)) * dx + ((vc - va) * (b.x - a.x) - (vb - va) * (c.x - a.x)) * dy) / det;
    };
    const float before = 1 / v.w, after = before + change(1 / a.w, 1 / b.w, 1 / c.w);
    if (!(after > before / 4)) return false;
    v.x = x, v.y = y, v.w = 1 / after;
    v.z += change(a.z, b.z, c.z);
    v.u = (v.u * before + change(a.u / a.w, b.u / b.w, c.u / c.w)) / after;
    v.v = (v.v * before + change(a.v / a.w, b.v / b.w, c.v / c.w)) / after;
    for (int i = 0; i < 3; i++) v.rgb[i] = std::clamp((v.rgb[i] * before + change(a.rgb[i] / a.w, b.rgb[i] / b.w, c.rgb[i] / c.w)) / after, 0.0f, 31.0f);
    out = v;
    return true;
}

// The sky: one opaque textured quad (its corners may be cut by the screen) behind all the rest, from the top of the screen, that reaches one side of the widened
// picture and ends in the columns of the other. It goes on to that side, with the clouds painted right in front of it. Nothing changes over the DS's screen.
template <class Polygon>
void widen_backdrop(std::vector<Polygon>& list, int margin, int width, int height) {
    if (margin <= 0) return;
    const float whole = float(width + 2 * margin), band = float(margin);
    const auto textured = [](const Polygon& p) { return (p.teximage >> 26 & 7) != 0; };
    const auto opaque = [](const Polygon& p) { return !p.translucent && (p.attr >> 16 & 31) == 31; };
    for (const float side : {0.0f, whole}) {
        const auto from_side = [&](const auto& v) { return std::fabs(v.x - side); };
        const auto short_of = [&](const auto& v) { return from_side(v) > 0.5f && from_side(v) < band; };
        for (Polygon& sky : list) {
            if (sky.count < 4 || sky.count > 6 || !opaque(sky) || !textured(sky) || (sky.attr >> 4 & 3) != 0) continue;
            int ends[6], n = 0, across = 0;
            float top = 1e9f, bottom = -1e9f, far = 1e30f;
            for (int k = 0; k < sky.count; k++) {
                const auto& v = sky.vert[k];
                if (short_of(v)) ends[n++] = k, top = std::min(top, v.y), bottom = std::max(bottom, v.y), far = std::min(far, v.w);
                across += std::fabs(v.x - (whole - side)) < 0.5f;
            }
            if (n != 2 || across < 2 || top > 0.5f || bottom < float(height) * 0.75f) continue;
            const bool last = std::all_of(list.begin(), list.end(), [&](const Polygon& p) {
                if (&p == &sky || !opaque(p)) return true;
                for (int k = 0; k < p.count; k++)
                    if (p.vert[k].w > far) return false;
                return true;
            });
            if (!last) continue;
            // Each end goes on along its own edge.
            Polygon whole_sky = sky;
            bool told = true;
            for (const int k : {ends[0], ends[1]}) {
                const int next = (k + 1) % sky.count, before = (k + sky.count - 1) % sky.count;
                const auto &v = sky.vert[k], &from = sky.vert[short_of(sky.vert[next]) ? before : next];
                const float y = v.y + (v.y - from.y) / (v.x - from.x) * (side - v.x);
                told = told && corner_at(sky, k, side, std::clamp(y, 0.0f, float(height)), whole_sky.vert[k]);
            }
            if (!told) continue;
            sky = whole_sky;
            // The clouds: they end beside it, and their picture repeats. A strip goes on from each polygon's outer edge.
            const auto cloud = [&](const Polygon& p, const auto& v) {
                return p.translucent && textured(p) && (p.teximage >> 16 & 1) && short_of(v) && v.w > far * 0.9f && v.w < far * 1.1f;
            };
            float edge = band;
            for (const Polygon& p : list)
                for (int k = 0; k < p.count; k++)
                    if (cloud(p, p.vert[k])) edge = std::min(edge, from_side(p.vert[k]));
            for (size_t i = 0; i < list.size(); i++) {
                const Polygon p = list[i];
                for (int k = 0; k < p.count; k++) {
                    const int next = (k + 1) % p.count;
                    const auto &a = p.vert[k], &b = p.vert[next];
                    if (!cloud(p, a) || !cloud(p, b) || from_side(a) > edge + 8 || from_side(b) > edge + 8 || std::fabs(a.y - b.y) < 1) continue;
                    Polygon strip = p;
                    strip.count = 4, strip.vert[0] = b, strip.vert[1] = a;
                    strip.y_top = std::min(a.y, b.y), strip.y_bottom = std::max(a.y, b.y);
                    if (corner_at(p, k, side, a.y, strip.vert[2]) && corner_at(p, next, side, b.y, strip.vert[3])) list.insert(list.begin() + ptrdiff_t(++i), strip);
                    break;
                }
            }
            break;
        }
    }
}

}  // namespace ntr
