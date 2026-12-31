// The mist that lies on the ground of the towns (sky.h; a trial, NTR_WEATHER_VOLUME=1): it goes around walls and people,
// and who walks through it leaves a gap. The same as in the 3DS engine (weather_volume.h there), on its scale: a player
// is 1.5 high here, 14 in the units of the DS games' models (kToMist).
#pragma once

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <vector>

namespace ntr::sky::low {

inline constexpr float kToMist = 1.0f / 9;

// A square of the world around what the camera looks at, by cells that stay where they are in the world.
struct Plot {
    static constexpr int kSide = 128;
    static constexpr float kCell = .5f;
    int x = 0, z = 0;  // of the world's cell in the corner
    static size_t at(int i, int k) { return size_t(k) * kSide + size_t(i); }
    static Plot around(float wx, float wz) {  // by steps of 8 cells, not to move the fluid at each breath of the camera
        const auto corner = [](float w) { return int(std::floor(w / kCell / 8)) * 8 - kSide / 2; };
        return {corner(wx), corner(wz)};
    }
    bool operator==(const Plot &) const = default;
};

inline float far(float x, float y, float z) { return std::sqrt(x * x + y * y + z * z); }
inline float between(float a, float b, float t) { return a + (b - a) * t; }
template <class Real>
int whole(Real v) { const int n = int(v); return n - int(v < Real(n)); }

inline constexpr float kNoGround = -1e9f;

// What the picture shows over each cell: its highest thing, and whether something stands on the ground there.
class Relief {
public:
    Plot plot;
    float floor = 0;  // the ground one walks on
    void begin(Plot p, float ground) {
        plot = p, floor = ground;
        top_.assign(size_t(Plot::kSide) * Plot::kSide, kNoGround), stands_.assign(top_.size(), 0);
    }
    void triangle(const std::array<float, 3>& a, const std::array<float, 3>& b, const std::array<float, 3>& c) {
        // walls and people have no width from above: along their edges, from their feet to their top
        const float ux = b[0] - a[0], uy = b[1] - a[1], uz = b[2] - a[2], vx = c[0] - a[0], vy = c[1] - a[1], vz = c[2] - a[2];
        const float nx = uy * vz - uz * vy, ny = uz * vx - ux * vz, nz = ux * vy - uy * vx;
        const bool steep = std::fabs(ny) < .5f * far(nx, ny, nz);
        const bool stands = steep && std::min({a[1], b[1], c[1]}) < floor + kHead && std::max({a[1], b[1], c[1]}) > floor + kKnee;
        edge(a, b, stands), edge(b, c, stands), edge(c, a, stands);
        const float ax = cell_x(a), az = cell_z(a), bx = cell_x(b), bz = cell_z(b), cx = cell_x(c), cz = cell_z(c);
        const float area = (bx - ax) * (cz - az) - (bz - az) * (cx - ax);
        if (!std::isfinite(area) || std::fabs(area) < 1e-3f) return;
        const auto from = [](float v) { return int(std::ceil(std::clamp(v, 0.0f, float(Plot::kSide)))); };
        const auto to = [](float v) { return int(std::floor(std::clamp(v, -1.0f, float(Plot::kSide - 1)))); };
        for (int k = from(std::min({az, bz, cz})); k <= to(std::max({az, bz, cz})); k++)
            for (int i = from(std::min({ax, bx, cx})); i <= to(std::max({ax, bx, cx})); i++) {
                const float x = float(i), z = float(k);
                const float u = ((bx - x) * (cz - z) - (bz - z) * (cx - x)) / area;
                const float v = ((cx - x) * (az - z) - (cz - z) * (ax - x)) / area, w = 1 - u - v;
                if (u >= 0 && v >= 0 && w >= 0) raise(i, k, u * a[1] + v * b[1] + w * c[1], stands);
            }
    }
    float cell(int i, int k) const {
        return i < 0 || k < 0 || i >= Plot::kSide || k >= Plot::kSide || top_.empty() ? kNoGround : top_[Plot::at(i, k)];
    }
    // Something the mist goes around; what hangs overhead lets it by.
    bool stands(int i, int k) const { return i >= 0 && k >= 0 && i < Plot::kSide && k < Plot::kSide && !stands_.empty() && stands_[Plot::at(i, k)]; }

private:
    static constexpr float kKnee = .7f, kHead = 2.2f;
    float cell_x(const std::array<float, 3>& p) const { return p[0] / Plot::kCell - float(plot.x); }
    float cell_z(const std::array<float, 3>& p) const { return p[2] / Plot::kCell - float(plot.z); }
    void raise(int i, int k, float y, bool stands) {
        const size_t c = Plot::at(i, k);
        if (y > top_[c]) top_[c] = y;
        if (stands || (y > floor + kKnee && y < floor + kHead)) stands_[c] = 1;
    }
    void edge(const std::array<float, 3>& a, const std::array<float, 3>& b, bool stands) {
        const float ax = cell_x(a), az = cell_z(a), bx = cell_x(b), bz = cell_z(b);
        const float n = std::max(std::fabs(bx - ax), std::fabs(bz - az));
        if (!(n < 4 * Plot::kSide)) return;
        const int steps = int(std::ceil(n)) + 1;
        for (int s = 0; s <= steps; s++) {
            const float t = float(s) / float(steps), x = std::floor(ax + (bx - ax) * t + .5f), z = std::floor(az + (bz - az) * t + .5f);
            if (x >= 0 && z >= 0 && x < Plot::kSide && z < Plot::kSide) raise(int(x), int(z), a[1] + (b[1] - a[1]) * t, stands);
        }
    }
    std::vector<float> top_;
    std::vector<uint8_t> stands_;
};

inline float soft(float t) {
    const float x = std::clamp(t, 0.0f, 1.0f);
    return x * x * (3 - 2 * x);
}
inline float chance(uint32_t v) {
    v ^= v >> 16, v *= 0x7FEB352Du, v ^= v >> 15, v *= 0x846CA68Bu, v ^= v >> 16;
    return float(v >> 8) * (1.0f / 16777216.0f);
}
inline float soft_noise(double x, double z, uint32_t salt) {
    const int fx = whole(x), fz = whole(z);
    const float tx = soft(float(x - fx)), tz = soft(float(z - fz));
    const auto n = [&](int a, int b) { return chance((uint32_t(fx + a) * 7919u + uint32_t(fz + b)) * 31u + salt); };
    return between(between(n(0, 0), n(1, 0), tx), between(n(0, 1), n(1, 1), tx), tz);
}

// The mist over the ground, seen from above: how much of it in each cell, and where it goes. An incompressible fluid
// (its push on itself solved a few times over), carried by the wind, stopped by what stands higher than the knees.
class MistField {
public:
    static constexpr float kStep = 1.0f / 30;
    // `strength`: how hard it blows, 0 to 1. The clock may stand still (a pause, a photo): nothing moves then.
    // `walker`: where the player is; walking pushes the mist aside and drags it along.
    void step(const Relief& relief, float strength, double seconds, std::array<float, 2> walker) {
        const bool first = !known_ || seconds < last_ || seconds > last_ + 1;
        if (first || !(relief.plot == plot_)) move(relief.plot, first);
        mark(relief);
        const float passed = float(seconds - walked_at_);  // since the walker's last place, not since the last step
        walks_ = {};
        if (!first && passed > .01f && std::hypot(walker[0] - walker_[0], walker[1] - walker_[1]) < 14 * passed)
            walks_ = {(walker[0] - walker_[0]) / passed, (walker[1] - walker_[1]) / passed};
        if (first || passed > .01f) walker_ = walker, walked_at_ = seconds;
        if (first) {
            for (int k = 0; k < kSide; k++)
                for (int i = 0; i < kSide; i++) dense_[Plot::at(i, k)] = solid_[Plot::at(i, k)] ? 0 : bank(i, k, seconds);
            last_ = seconds - 1, known_ = true;  // a second of it, for the wind to find its way
        }
        for (; last_ + kStep <= seconds; last_ += kStep) advance(1.2f + 3.2f * strength, last_);
    }
    void forget() { known_ = false; }
    const std::vector<float>& dense() const { return dense_; }
    const Plot& plot() const { return plot_; }

private:
    static constexpr int kSide = Plot::kSide;
    static bool inside(int i, int k) { return i >= 0 && k >= 0 && i < kSide && k < kSide; }
    // Banks and clearings that drift, from three sizes of soft noise.
    float bank(int i, int k, double seconds) const {
        const double x = double(plot_.x + i) * Plot::kCell - seconds * .9, z = double(plot_.z + k) * Plot::kCell - seconds * .3;
        const float n = .55f * soft_noise(x / 5.5, z / 5.5, 71) + .30f * soft_noise(x / 2.4, z / 2.4, 72) + .15f * soft_noise(x / 1.2, z / 1.2, 73);
        return std::clamp((n - .40f) * 3.2f, 0.0f, 1.0f);
    }
    void move(Plot to, bool empty) {
        const int dx = to.x - plot_.x, dz = to.z - plot_.z;
        const size_t cells = size_t(kSide) * kSide;
        for (auto* field : {&dense_, &u_, &w_, &push_}) {
            next_.assign(cells, 0);
            if (!empty && field->size() == cells)
                for (int k = 0; k < kSide; k++)
                    for (int i = 0; i < kSide; i++) next_[Plot::at(i, k)] = (*field)[Plot::at(std::clamp(i + dx, 0, kSide - 1), std::clamp(k + dz, 0, kSide - 1))];
            field->swap(next_);
        }
        next_.assign(cells, 0), other_.assign(cells, 0), solid_.assign(cells, 0), plot_ = to;
    }
    void mark(const Relief& relief) {
        for (int k = 0; k < kSide; k++)
            for (int i = 0; i < kSide; i++) solid_[Plot::at(i, k)] = relief.stands(i, k);
    }
    float sample(const std::vector<float>& f, float x, float z) const {
        x = std::clamp(x, 0.0f, float(kSide) - 1.001f), z = std::clamp(z, 0.0f, float(kSide) - 1.001f);
        const int i = int(x), k = int(z);
        const float tx = x - float(i), tz = z - float(k);
        return between(between(f[Plot::at(i, k)], f[Plot::at(i + 1, k)], tx), between(f[Plot::at(i, k + 1)], f[Plot::at(i + 1, k + 1)], tx), tz);
    }
    void advance(float blow, double seconds) {
        const float reach = kStep / Plot::kCell;
        // carried along by itself, and pulled back towards the wind
        for (int k = 0; k < kSide; k++)
            for (int i = 0; i < kSide; i++) {
                const size_t c = Plot::at(i, k);
                const float x = float(i) - u_[c] * reach, z = float(k) - w_[c] * reach;
                const bool edge = i == 0 || k == 0 || i == kSide - 1 || k == kSide - 1;
                const float pull = edge ? 1 : .06f;
                next_[c] = solid_[c] ? 0 : between(sample(u_, x, z), blow, pull);
                other_[c] = solid_[c] ? 0 : between(sample(w_, x, z), blow * .32f, pull);
            }
        u_.swap(next_), w_.swap(other_);
        const float pace = std::hypot(walks_[0], walks_[1]), x0 = walker_[0] / Plot::kCell - float(plot_.x), z0 = walker_[1] / Plot::kCell - float(plot_.z);
        for (int k = int(z0) - 5; pace > .5f && k <= int(z0) + 6; k++)
            for (int i = int(x0) - 5; i <= int(x0) + 6; i++) {
                if (!inside(i, k) || solid_[Plot::at(i, k)]) continue;
                const size_t c = Plot::at(i, k);
                const float near = 1 - soft(std::hypot(float(i) - x0, float(k) - z0) / 5);
                u_[c] = between(u_[c], walks_[0], .5f * near), w_[c] = between(w_[c], walks_[1], .5f * near);
                dense_[c] *= 1 - .30f * near * std::min(1.0f, pace / 5);
            }
        // it cannot pile up nor go through a wall: around, then
        for (int turn = 0; turn < 8; turn++)
            for (int k = 1; k < kSide - 1; k++)
                for (int i = 1 + (k + turn) % 2; i < kSide - 1; i += 2) {
                    const size_t c = Plot::at(i, k);
                    if (solid_[c]) continue;
                    const float here = push_[c];
                    const auto beside = [&](size_t n) { return solid_[n] ? here : push_[n]; };
                    const float spread = .5f * (u_[c + 1] - u_[c - 1] + w_[c + size_t(kSide)] - w_[c - size_t(kSide)]);
                    push_[c] = .25f * (beside(c + 1) + beside(c - 1) + beside(c + size_t(kSide)) + beside(c - size_t(kSide)) - spread);
                }
        for (int k = 1; k < kSide - 1; k++)
            for (int i = 1; i < kSide - 1; i++) {
                const size_t c = Plot::at(i, k);
                if (solid_[c]) continue;
                const auto beside = [&](size_t n) { return solid_[n] ? push_[c] : push_[n]; };
                u_[c] -= .5f * (beside(c + 1) - beside(c - 1)), w_[c] -= .5f * (beside(c + size_t(kSide)) - beside(c - size_t(kSide)));
                u_[c] = std::clamp(u_[c], -12.0f, 12.0f), w_[c] = std::clamp(w_[c], -12.0f, 12.0f);
            }
        for (int k = 0; k < kSide; k++)
            for (int i = 0; i < kSide; i++) {
                const size_t c = Plot::at(i, k);
                next_[c] = solid_[c] ? 0 : sample(dense_, float(i) - u_[c] * reach, float(k) - w_[c] * reach);
            }
        dense_.swap(next_);
        // new banks form slowly, a quarter of the rows at a time
        for (int k = int(turn_++ % 4); k < kSide; k += 4)
            for (int i = 0; i < kSide; i++)
                if (float& d = dense_[Plot::at(i, k)]; !solid_[Plot::at(i, k)]) d = between(d, bank(i, k, seconds), .047f);
    }

    Plot plot_;
    std::vector<float> dense_, u_, w_, push_, next_, other_;
    std::vector<uint8_t> solid_;
    double last_ = 0, walked_at_ = 0;
    uint32_t turn_ = 0;
    std::array<float, 2> walker_{}, walks_{};
    bool known_ = false;
};

}  // namespace ntr::sky::low
