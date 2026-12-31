// Soft shadows where surfaces come close to each other ([video] lighting, off at the start; docs/graphics/SMOOTH-3D.md):
// less light gets under a chin, between a ball and the shirt behind it, at the foot of a wall.
//
// They are found from the picture's depth: each point seen is put back in its place in the town or the stadium through
// the inverse of the projection (the games put the camera in it), and looks for what rises around it. They darken the
// opaque pixels, before anything translucent is drawn over them. The shadows on the ground are the game's own.
//
// Worked out for squares of pixels (half the DS's own), then spread to the pixels by depth.
#pragma once

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <vector>

#include "smooth_models.h"

namespace ntr::light {

struct V3 {
    float x = 0, y = 0, z = 0;
    V3 operator+(const V3& o) const { return {x + o.x, y + o.y, z + o.z}; }
    V3 operator-(const V3& o) const { return {x - o.x, y - o.y, z - o.z}; }
    V3 operator*(float k) const { return {x * k, y * k, z * k}; }
};
inline float dot(const V3& a, const V3& b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
inline V3 cross(const V3& a, const V3& b) { return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x}; }
inline float length(const V3& a) { return std::sqrt(dot(a, a)); }
inline V3 unit(const V3& a) {
    const float l = length(a);
    return l > 0 ? a * (1 / l) : V3{};
}

// Lengths in the units of the games' models: a player is some 14 high.
constexpr float kCornerReach = 3.0f;     // how far a surface takes light from another one
constexpr float kCornerDark = 1.15f;     // how much
constexpr float kNothingBeyond = 260;    // from the viewer: the depth is too coarse there, and it is the sky
constexpr int kTaps = 14;

// The picture as render_frame has it.
struct Picture {
    const uint32_t* depth = nullptr;
    const uint8_t* sprite = nullptr;  // not 0: drawn flat, like a 2D sprite: no shadow on it nor from it
    int width = 0, height = 0, scale = 1;  // `scale` pixels for each of the DS's
    bool w_depth = false;
    uint32_t clear_depth = 0;
};

// The camera of a frame, and the squares of pixels the shadows are worked out for.
struct Camera {
    smooth::Matrix back;  // clip space to the place, for places in units
    float to_w[4] = {};   // a place to its distance
    float zoom = 1;       // how many pixels something 1 unit high takes at a distance of 1
    int step = 1, w = 0, h = 0;

    // For a picture of that size. False: the frame has none (a menu, a flat drawing).
    bool find(const smooth::Frame& frame, int width, int height, int scale, bool economy = false) {
        std::vector<uint32_t> corners(frame.projs.size());
        for (const smooth::Poly& p : frame.polys) corners[p.proj] += p.count;
        int best = -1;
        for (size_t i = 0; i < frame.projs.size(); i++) {
            const auto& m = frame.projs[i];
            if (!m[3] && !m[7] && !m[11]) continue;
            if (corners[i] >= 60 && (best < 0 || corners[i] > corners[size_t(best)])) best = int(i);
        }
        if (best < 0 || !smooth::invert(frame.projs[size_t(best)], back)) return false;
        const auto& m = frame.projs[size_t(best)];
        for (int k = 0; k < 4; k++) to_w[k] = float(m[size_t(k * 4 + 3)] / 4096.0);
        zoom = float(smooth::length({double(m[1]), double(m[5]), double(m[9])}) / 4096.0) * float(height) / 2;
        // The quality profile samples at twice native resolution; the mobile
        // profile retains native-resolution contacts, cutting the number of
        // positions, rays and depth-aware blur samples by about four at x2/x4.
        step = economy ? std::max(1, scale) : std::max(1, scale / 2);
        w = width / step, h = height / step;
        return true;
    }
};

// With the processor; corners.comp.hlsl does the same on the graphics card.
class SceneLight {
public:
    bool begin(const smooth::Frame& frame, const Picture& pic, bool economy = false) {
        pic_ = pic;
        Camera camera;
        if (!camera.find(frame, pic.width, pic.height, pic.scale, economy)) return false;
        back_ = camera.back, std::copy_n(camera.to_w, 4, to_w_), zoom_ = camera.zoom;
        step_ = camera.step, w_ = camera.w, h_ = camera.h;
        place_.resize(size_t(w_) * size_t(h_)), far_.resize(place_.size()), shade_.resize(place_.size()), soft_.resize(place_.size());
        return true;
    }

    int rows() const { return h_; }
    int height() const { return pic_.height; }

    // The three passes over the rows [from, to); each needs the one before to be finished for the whole picture.
    void places(int from, int to) {
        for (int y = from; y < to; y++) {
            for (int x = 0; x < w_; x++) {
                const size_t at = size_t(y) * size_t(w_) + size_t(x);
                const int px = x * step_ + step_ / 2, py = y * step_ + step_ / 2;
                const size_t pixel = size_t(py) * size_t(pic_.width) + size_t(px);
                far_[at] = pic_.sprite[pixel] ? 0 : place_of(px, py, pic_.depth[pixel], place_[at]);
            }
        }
    }
    void shade(int from, int to) {
        for (int y = from; y < to; y++) {
            for (int x = 0; x < w_; x++) shade_[size_t(y) * size_t(w_) + size_t(x)] = light_at(x, y);
        }
    }
    void soften(int from, int to) {  // the taps turn from pixel to pixel in squares of 4x4: their mean over one
        for (int y = from; y < to; y++) {
            for (int x = 0; x < w_; x++) {
                const size_t at = size_t(y) * size_t(w_) + size_t(x);
                const float here = far_[at];
                soft_[at] = shade_[at];
                if (here <= 0) continue;
                float sum = 0, n = 0;
                for (int j = -2; j < 2; j++) {
                    const int yy = std::clamp(y + j, 0, h_ - 1);
                    for (int i = -2; i < 2; i++) {
                        const size_t o = size_t(yy) * size_t(w_) + size_t(std::clamp(x + i, 0, w_ - 1));
                        if (std::fabs(far_[o] - here) > near_enough(here)) continue;
                        sum += shade_[o], n++;
                    }
                }
                if (n > 0) soft_[at] = sum / n;
            }
        }
    }
    // Darkens one row of colors (5 bits each). `depth(x)` and `color(x)`: what is drawn there, 0xFFFFFFFF for nothing. Usually
    // the picture's own; or what a pixel at the edge of a shape hides in part.
    template <class Depth, class Color>
    void apply(int y, Depth&& depth, Color&& color) const {
        // 32 levels only: the pattern makes the steps between them invisible once enlarged.
        static constexpr uint8_t kPattern[16] = {0, 8, 2, 10, 12, 4, 14, 6, 3, 11, 1, 9, 15, 7, 13, 5};
        const float turn = 1.0f / float(step_), fy = (float(y) + 0.5f) * turn - 0.5f;
        const int y0 = whole(fy);
        const float ty = fy - float(y0);
        for (int x = 0; x < pic_.width; x++) {
            const uint32_t deep = depth(x);
            if (deep == 0xFFFFFFFF || deep == pic_.clear_depth) continue;
            const float fx = (float(x) + 0.5f) * turn - 0.5f;
            const int x0 = whole(fx);
            const float tx = fx - float(x0);
            size_t o[4];
            float most = 0, least = 1;
            for (int k = 0; k < 4; k++) {
                o[k] = size_t(std::clamp(y0 + (k >> 1), 0, h_ - 1)) * size_t(w_) + size_t(std::clamp(x0 + (k & 1), 0, w_ - 1));
                most = std::max(most, soft_[o[k]]), least = std::min(least, soft_[o[k]]);
            }
            if (least >= 0.995f) continue;
            V3 place;
            const float here = most - least > 0.01f ? place_of(x, y, deep, place) : 0;
            float sum = 0, total = 0;
            for (int k = 0; k < 4; k++) {
                float weight = (k & 1 ? tx : 1 - tx) * (k >> 1 ? ty : 1 - ty) + 1e-4f;
                if (here > 0 && std::fabs(far_[o[k]] - here) > near_enough(here)) weight *= 0.001f;
                sum += weight * soft_[o[k]], total += weight;
            }
            const float light = sum / total;
            if (light >= 0.995f) continue;
            uint16_t& c = color(x);
            const float up = (float(kPattern[(y & 3) * 4 + (x & 3)]) + 0.5f) / 16;
            uint16_t out = 0;
            for (int shift = 0; shift < 15; shift += 5) out |= uint16_t(std::min(31, int(float((c >> shift) & 31) * light + up)) << shift);
            c = out;
        }
    }

private:
    Picture pic_;
    smooth::Matrix back_;  // Camera's
    float to_w_[4] = {};
    float zoom_ = 1;
    int step_ = 1, w_ = 0, h_ = 0;
    std::vector<V3> place_;
    std::vector<float> far_, shade_, soft_;  // the distance (0: nothing there), then the light left

    static int whole(float v) { return int(v + 64) - 64; }  // std::floor from -64 up, without a call
    static float near_enough(float distance) { return 0.4f + distance * 0.02f; }

    // Where the pixel is in the scene; its distance to the viewer (clip w), 0 when nothing is there.
    float place_of(int x, int y, uint32_t depth, V3& out) const {
        if (depth == pic_.clear_depth) return 0;
        const double nx = (x + 0.5) * 2 / (pic_.height * 4 / 3.0) - double(pic_.width) / (pic_.height * 4 / 3.0), ny = 1 - (y + 0.5) * 2 / pic_.height;
        const auto at = [&](double nz) {
            double v[4];
            for (int col = 0; col < 4; col++) v[col] = nx * back_.m[col] + ny * back_.m[4 + col] + nz * back_.m[8 + col] + back_.m[12 + col];
            const double k = v[3] != 0 ? 1 / v[3] : 0;
            return V3{float(v[0] * k), float(v[1] * k), float(v[2] * k)};
        };
        if (pic_.w_depth) {
            const V3 a = at(-1), b = at(0.9);
            const float wa = w_of(a), wb = w_of(b), t = wb != wa ? (float(depth) / 4096 - wa) / (wb - wa) : 0;
            out = a + (b - a) * t;
        } else {
            out = at((double(depth) / 0x200 - 0x3FFF) / 0x4000);
        }
        const float w = w_of(out);
        return w > 0 && w < kNothingBeyond * 4 ? w : 0;
    }
    float w_of(const V3& p) const { return p.x * to_w_[0] + p.y * to_w_[1] + p.z * to_w_[2] + to_w_[3]; }

    float light_at(int x, int y) const {
        const size_t at = size_t(y) * size_t(w_) + size_t(x);
        const float here = far_[at];
        if (here <= 0 || here > kNothingBeyond) return 1;
        const V3 p = place_[at];
        // The way the surface faces: from the neighbours on the side where the distance changes least.
        const auto side = [&](int dx, int dy, V3& way) {
            const auto one = [&](int s, float& change) {
                const int xx = x + dx * s, yy = y + dy * s;
                if (xx < 0 || yy < 0 || xx >= w_ || yy >= h_) return V3{};
                const size_t o = size_t(yy) * size_t(w_) + size_t(xx);
                if (far_[o] <= 0) return V3{};
                change = std::fabs(far_[o] - here);
                return (place_[o] - p) * float(s);
            };
            float a = 1e9f, b = 1e9f;
            const V3 before = one(-1, a), after = one(1, b);
            way = a < b ? before : after;
            return std::min(a, b) < 1e9f;
        };
        V3 across, down;
        if (!side(1, 0, across) || !side(0, 1, down)) return 1;
        const V3 n = unit(cross(down, across));  // to the viewer
        const float fade = std::clamp((kNothingBeyond - here) / (kNothingBeyond * 0.3f), 0.0f, 1.0f);
        return 1 - fade * corner(x, y, p, n, here);
    }

    // The points looked at, a spiral turned by a 16th from one place to the next.
    static const std::array<std::array<float, 2 * kTaps>, 16>& taps() {
        static const auto table = [] {
            std::array<std::array<float, 2 * kTaps>, 16> out;
            for (size_t turn = 0; turn < 16; turn++) {
                for (size_t k = 0; k < kTaps; k++) {
                    const float r = (float(k) + 0.5f) / kTaps, angle = float(turn) * (6.2831853f / 16) + float(k) * 2.3999632f;
                    out[turn][2 * k] = std::cos(angle) * r, out[turn][2 * k + 1] = std::sin(angle) * r;
                }
            }
            return out;
        }();
        return table;
    }

    float corner(int x, int y, const V3& p, const V3& n, float here) const {
        const float reach = std::min(kCornerReach * zoom_ / here / float(step_), 48.0f);
        if (reach < 1.5f) return 0;
        const std::array<float, 2 * kTaps>& around = taps()[size_t((x & 3) * 4 + (y & 3))];
        const float bias = 0.12f + here * 0.0006f, reach2 = kCornerReach * kCornerReach;
        float taken = 0;
        for (int k = 0; k < kTaps; k++) {
            const int xx = x + whole(around[size_t(2 * k)] * reach + 0.5f), yy = y + whole(around[size_t(2 * k + 1)] * reach + 0.5f);
            if (xx < 0 || yy < 0 || xx >= w_ || yy >= h_) continue;
            const size_t o = size_t(yy) * size_t(w_) + size_t(xx);
            if (far_[o] <= 0) continue;
            const V3 to = place_[o] - p;
            const float d2 = dot(to, to), above = dot(to, n) - bias;
            if (above <= 0 || d2 >= reach2) continue;
            taken += above / std::sqrt(d2 + 0.01f) * (1 - d2 / reach2);
        }
        return std::min(0.75f, taken / kTaps * 2 * kCornerDark);
    }
};

}  // namespace ntr::light
