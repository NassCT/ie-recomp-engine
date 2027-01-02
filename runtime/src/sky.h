// The hour and the weather of the outdoor places and of the matches (docs/graphics/SKY.md): evening, night, snow, rain.
// Off unless asked for; the game knows nothing of it.
//
// Worked out from the finished picture of the scene: the depth gives each pixel its place in the town or the stadium
// through the inverse of the projection (the games put the camera in it, as for scene_light.h), and the way the surface
// faces. So the snow lies on what faces up and keeps the footprints of who walks there, the windows light the street,
// the flakes fall between the houses and behind the characters. What the games draw flat over the scene with the 3D
// engine (bag, panels) comes after, untouched.
#pragma once

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <span>
#include <utility>
#include <vector>

#include "gpu3d_backend.h"
#include "ground_marks.h"
#include "ground_mist.h"
#include "scene_light.h"
#include "sky_lamps.h"
#include "smooth_models.h"

namespace ntr::sky {

using light::V3;

struct Look {
    float night = 0, dusk = 0, snow = 0, rain = 0;  // 0 to 1
    float fog = 0, petals = 0;
    float storm = 0;  // with the rain: wind and lightning
    float sun = 0;    // the walls the sun reaches and those it does not (lighting = full)
    float blizzard = 0;  // with the snow: the wind carries it off, in veils
    float leaves = 0;    // of autumn, in the wind
    float clouds = 0;    // a gray light, and their shadows that go over the ground
    float dawn = 0;      // of the dusk: how much of it is a morning
    float own_dusk = 0, own_night = 0;  // the game painted the place at that hour: only our snow still has to take its light
    // What lies on the ground comes and goes after what falls; below 0: as much as falls.
    float white = -1, wet = -1;
    float lying() const { return white < 0 ? snow : white; }
    float wetness() const { return wet < 0 ? rain : wet; }
    ground::Marks marks{};  // what the techniques left on the pitch; places in units of the field, or of the scene
    std::span<const Lamp> lamps{};  // the street lamps of the place
    float view_x = 0, view_z = 0;  // of the match seen from above: the place on the field of the picture's middle
    // Without the weather.
    Look hour() const {
        Look l;
        l.night = night, l.dusk = dusk, l.dawn = dawn, l.sun = sun, l.own_dusk = own_dusk, l.own_night = own_night;
        return l;
    }
    bool any() const { return night > 0 || dusk > 0 || snow > 0 || rain > 0 || fog > 0 || petals > 0 || leaves > 0 || clouds > 0 || sun > 0 || lying() > 0 || wetness() > 0 || marks.count > 0; }
};

struct Picture {
    uint16_t* color = nullptr;  // 5 bits each, red lowest
    const uint8_t* alpha = nullptr;
    const uint8_t* sprite = nullptr;
    const uint32_t* depth = nullptr;
    int width = 0, height = 0, scale = 1;
    bool w_depth = false;
    uint32_t clear_depth = 0;
    const uint16_t* flags = nullptr;  // `glow` in it: under a light of the game
    uint16_t glow = 0, window = 0;    // `window`: of glass
    bool lit(size_t at) const { return flags && (flags[at] & glow); }
    bool glass(size_t at) const { return flags && (flags[at] & window); }
};

struct Rgb {
    float r = 0, g = 0, b = 0;
    Rgb operator+(const Rgb& o) const { return {r + o.r, g + o.g, b + o.b}; }
    Rgb operator*(const Rgb& o) const { return {r * o.r, g * o.g, b * o.b}; }
    Rgb operator*(float k) const { return {r * k, g * k, b * k}; }
};
inline Rgb mix(const Rgb& a, const Rgb& b, float t) { return a * (1 - t) + b * t; }
inline float luma(const Rgb& c) { return c.r * 0.3f + c.g * 0.59f + c.b * 0.11f; }
inline float step_up(float from, float to, float v) {  // 0 under `from`, 1 above `to`
    const float t = std::clamp((v - from) / (to - from), 0.0f, 1.0f);
    return t * t * (3 - 2 * t);
}
inline int floor_int(float v) { return int(v) - (v < float(int(v))); }
inline uint32_t scramble(uint32_t v) {
    v ^= v >> 16, v *= 0x7FEB352Du, v ^= v >> 15, v *= 0x846CA68Bu;
    return v ^ v >> 16;
}
inline float chance(uint32_t v) { return float(scramble(v) >> 8) * (1.0f / 16777216.0f); }

// The lightning of a storm, now and then: how many frames ago the last one of this moment came. Below 0: not yet, or none.
inline float since_lightning(float time) {
    const uint32_t turn = uint32_t(time / 420);
    if (chance(turn + 7001u) < 0.25f) return -1;
    return time - float(turn) * 420 - chance(turn + 7101u) * 300;
}

// A cloud pattern that repeats every 256 cells, 0 to 1 around 0.5.
class Pattern {
public:
    float at(float x, float y) const {
        const int ix = floor_int(x), iy = floor_int(y);
        const float tx = x - float(ix), ty = y - float(iy);
        const float a = cell(ix, iy), b = cell(ix + 1, iy), c = cell(ix, iy + 1), d = cell(ix + 1, iy + 1);
        return (a + (b - a) * tx) * (1 - ty) + (c + (d - c) * tx) * ty;
    }
    const float* cells() const { return cells_.data(); }
    static const Pattern& get() {
        static const Pattern one;
        return one;
    }

private:
    std::vector<float> cells_ = std::vector<float>(256 * 256);
    float cell(int x, int y) const { return cells_[size_t((y & 255) * 256 + (x & 255))]; }
    Pattern() {
        float total = 0;
        for (int size = 32, turn = 1; size >= 1; size /= 2, turn++) {
            const float weight = std::sqrt(float(size));
            const int n = 256 / size;
            total += weight;
            for (int y = 0; y < 256; y++) {
                for (int x = 0; x < 256; x++) {
                    const int cx = x / size, cy = y / size;
                    const float tx = step_up(0, 1, float(x % size) / float(size)), ty = step_up(0, 1, float(y % size) / float(size));
                    const auto v = [&](int i, int j) { return chance(uint32_t(((cy + j) % n) * n + (cx + i) % n) + uint32_t(turn) * 77777u); };
                    cells_[size_t(y * 256 + x)] += weight * ((v(0, 0) * (1 - tx) + v(1, 0) * tx) * (1 - ty) + (v(0, 1) * (1 - tx) + v(1, 1) * tx) * ty);
                }
            }
        }
        for (float& c : cells_) c = std::clamp((c / total - 0.5f) * 1.7f + 0.5f, 0.0f, 1.0f);
    }
};

// Who walks on the snow, and where they trod. Lengths in the units of the games' models (a player is some 14 high).
class Tracks {
public:
    static constexpr int kSize = 1024;       // cells each way, then it starts over
    static constexpr float kCell = 0.35f;
    void clear() { std::fill(cells_.begin(), cells_.end(), uint8_t(0)), feet_.clear(); }

    // Where the ball touches the ground: a line, as long as it stays there.
    void roll(const V3& ball) {
        const float gone = std::hypot(ball.x - ball_.x, ball.z - ball_.z);
        if (gone > 0.3f && gone < 14)
            for (float t = 0; t <= gone; t += 0.4f) press(ball_.x + (ball.x - ball_.x) * t / gone, ball_.z + (ball.z - ball_.z) * t / gone, 1, 0, 1.0f, 1.0f, 0.75f);
        ball_ = ball;
    }
    // Those standing in this frame. `steps`: how many of the DS's frames since the last one.
    void walk(const std::vector<V3>& standing, int steps) {
        for (Foot& f : feet_) f.seen = false;
        for (const V3& p : standing) {
            Foot* nearest = nullptr;
            float best = 4.0f;
            for (Foot& f : feet_) {
                const float d = std::hypot(f.at.x - p.x, f.at.z - p.z) + std::fabs(f.at.y - p.y);
                if (!f.seen && d < best) best = d, nearest = &f;
            }
            if (!nearest) {
                feet_.push_back({p, p, 0, false, true});
                continue;
            }
            nearest->seen = true, nearest->lost = 0, nearest->at = p;
            const float dx = p.x - nearest->last.x, dz = p.z - nearest->last.z, gone = std::hypot(dx, dz);
            if (gone < kStride) continue;
            nearest->left = !nearest->left, nearest->last = p;
            const float ux = dx / gone, uz = dz / gone, side = nearest->left ? 0.95f : -0.95f;
            tread(p.x - uz * side, p.z + ux * side, ux, uz);
        }
        for (Foot& f : feet_) f.lost += f.seen ? 0 : steps;
        std::erase_if(feet_, [](const Foot& f) { return f.lost > 30; });
        // New snow fills them, a few rows at a time.
        for (int k = 0; k < steps * 2; k++) {
            uint8_t* row = cells_.data() + size_t(fill_) * kSize;
            for (int x = 0; x < kSize; x++) row[x] = uint8_t(row[x] - (row[x] > 24 ? 24 : row[x]));
            fill_ = (fill_ + 1) % kSize;
        }
    }
    float at(float x, float z) const {
        const float fx = x / kCell, fz = z / kCell;
        const int ix = floor_int(fx), iz = floor_int(fz);
        const float tx = fx - float(ix), tz = fz - float(iz);
        const auto v = [&](int i, int j) { return float(cells_[size_t((iz + j) & (kSize - 1)) * kSize + size_t((ix + i) & (kSize - 1))]); };
        return ((v(0, 0) * (1 - tx) + v(1, 0) * tx) * (1 - tz) + (v(0, 1) * (1 - tx) + v(1, 1) * tx) * tz) * (1 / 255.0f);
    }

    const std::vector<uint8_t>& cells() const { return cells_; }

private:
    static constexpr float kStride = 3.2f;
    struct Foot {
        V3 at, last;
        int lost = 0;
        bool left = false, seen = false;
    };
    std::vector<uint8_t> cells_ = std::vector<uint8_t>(size_t(kSize) * kSize);
    std::vector<Foot> feet_;
    int fill_ = 0;
    V3 ball_;

    void tread(float x, float z, float ux, float uz) { press(x, z, ux, uz, 1.45f, 0.8f, 1); }
    void press(float x, float z, float ux, float uz, float long_, float wide, float deep) {
        const int reach = int(long_ * 1.5f / kCell) + 1, cx = floor_int(x / kCell), cz = floor_int(z / kCell);
        for (int j = -reach; j <= reach; j++) {
            for (int i = -reach; i <= reach; i++) {
                const float px = float(cx + i) * kCell - x, pz = float(cz + j) * kCell - z;
                const float along = (px * ux + pz * uz) / long_, across = (px * uz - pz * ux) / wide;
                const float in = 1 - step_up(0.55f, 1.15f, std::sqrt(along * along + across * across));
                uint8_t& c = cells_[size_t((cz + j) & (kSize - 1)) * kSize + size_t((cx + i) & (kSize - 1))];
                c = std::max(c, uint8_t(in * deep * 255));
            }
        }
    }
};

class Sky {
public:
    Tracks tracks, pitch;  // of the towns, of the match seen from above

    // The match seen from above: flat tiles, all at one distance, behind everything else. Its corner is the same tile in
    // every picture, so it says where on the pitch the picture is. False: another view.
    bool field_of(const smooth::Frame& frame) {
        field_ = false;
        int tiles = 0, back = 0;
        double shown = 0;  // of the picture, by these tiles
        const smooth::Corner* first = nullptr;
        for (const smooth::Poly& p : frame.polys) {
            const auto& m = frame.projs[p.proj];
            if (m[3] || m[7] || m[11]) return false;
            const smooth::Corner* c = &frame.corners[p.first];
            const bool flat = std::all_of(c, c + p.count, [&](const smooth::Corner& o) { return o.clip[2] == c->clip[2]; });
            if (!flat || c->clip[2] < c->clip[3] * 9 / 10 || c->clip[2] < back) continue;
            if (c->clip[2] > back) back = c->clip[2], tiles = 0, shown = 0, first = c;
            tiles++;
            const auto side = [&](int k) {
                const auto [low, high] = std::minmax_element(c, c + p.count, [&](const auto& a, const auto& b) { return a.clip[k] < b.clip[k]; });
                return double(high->clip[k] - low->clip[k]) / (2.0 * c->clip[3]);
            };
            shown += side(0) * side(1) * (p.count == 3 ? 0.5 : 1);
        }
        if (tiles < 30 && (tiles < 12 || shown < 0.95)) return false;  // some pitches are of large tiles
        corner_ = {float(first->clip[0]) / float(first->clip[3]) * 128 / kDots, 0, -float(first->clip[1]) / float(first->clip[3]) * 96 / kDots};
        ground_ = float(back) / float(first->clip[3]);
        // Its left and top sides from the middle of the picture, and the smallest of its tiles.
        edge_ = {1e9f, 0, 1e9f}, tile_ = {1e9f, 0, 1e9f};
        for (const smooth::Poly& p : frame.polys) {
            const smooth::Corner* c = &frame.corners[p.first];
            if (c->clip[2] != back) continue;
            const auto [left, right] = std::minmax_element(c, c + p.count, [](const auto& a, const auto& b) { return a.clip[0] < b.clip[0]; });
            const auto [low, high] = std::minmax_element(c, c + p.count, [](const auto& a, const auto& b) { return a.clip[1] < b.clip[1]; });
            const float x = 128 / kDots / float(c->clip[3]), z = 96 / kDots / float(c->clip[3]);
            edge_ = {std::min(edge_.x, float(left->clip[0]) * x), 0, std::min(edge_.z, -float(high->clip[1]) * z)};
            tile_ = {std::min(tile_.x, float(right->clip[0] - left->clip[0]) * x), 0, std::min(tile_.z, float(high->clip[1] - low->clip[1]) * z)};
        }
        return field_ = true;
    }
    void no_field() { field_ = false; }
    bool field() const { return field_; }

    // The characters of a new frame of the game: panels that face the viewer, standing on their bottom side.
    void walk(const smooth::Frame& frame, uint64_t clock, bool match) {
        if (match) return walk_field(frame, clock);
        if (!look_at(frame)) return;
        tracks.walk(standing_, int(std::min<uint64_t>(clock - walked_, 8)));
        walked_ = clock;
    }

    // The mist on the ground, one step further: what stands in its way is taken from the frame, every fourth time.
    void breathe(const smooth::Frame& frame, uint64_t clock) {
        if (!look_at(frame)) return;
        const V3 mid = middle_;
        if (standing_.empty() && !low_known_) return;
        if (!standing_.empty()) {
            // The player is the one the camera follows, in the middle of the picture; the others keep the ground's height.
            const V3 at = mid * low::kToMist;
            const bool far = !low_known_ || std::fabs(at.y - low_floor_) > 3;
            low_floor_ = far ? at.y : low_floor_ + (at.y - low_floor_) * 0.08f;
            low_at_ = at;
        }
        const low::Plot around = low::Plot::around(low_at_.x, low_at_.z);
        if (!low_known_ || !(relief_.plot == around) || ++low_turn_ % 4 == 0) {
            relief_.begin(around, low_floor_);
            std::array<std::array<float, 3>, 4> at;
            for (const smooth::Poly& p : frame.polys) {
                const smooth::Corner* c = &frame.corners[p.first];
                if (p.count < 3 || p.count > 4 || (p.attr >> 16 & 31) != 31 || !same_camera(frame, p)) continue;
                if (std::any_of(c, c + p.count, [](const smooth::Corner& o) { return o.clip[3] <= 0; })) continue;
                for (int k = 0; k < p.count; k++) {
                    const double clip[4] = {c[k].clip[0] / 4096.0, c[k].clip[1] / 4096.0, c[k].clip[2] / 4096.0, c[k].clip[3] / 4096.0};
                    const V3 q = place_of_clip(clip) * low::kToMist;
                    at[size_t(k)] = {q.x, q.y, q.z};
                }
                relief_.triangle(at[0], at[1], at[2]);
                if (p.count == 4) relief_.triangle(at[0], at[2], at[3]);
            }
        }
        low_known_ = true;
        low_.step(relief_, 0.25f, double(clock) / 60, {low_at_.x, low_at_.z});
    }
    // For a machine that does not keep up (sky_effort.h), from 0 to kEases, little by little. First fewer drops and flakes,
    // and what is soft worked out for larger squares; then the wet ground between the puddles shows the clouds only. Of
    // what the processor paints only.
    static constexpr int kEases = 2;
    float ease = 0;
    bool volume = false;  // the trial: mist on the ground, rain that splashes, street lamps
    void forget_mist() { low_known_ = false, low_.forget(); }

    void walk_field(const smooth::Frame& frame, uint64_t clock) {
        if (!field_of(frame)) return;
        standing_.clear();
        for (const smooth::Poly& p : frame.polys) {  // their shadows are where they stand
            const smooth::Corner* c = &frame.corners[p.first];
            const uint32_t solid = p.attr >> 16 & 31;
            if (p.count != 4 || c->clip[2] <= 0 || c->clip[2] > c->clip[3] * 9 / 10 || solid == 31 || solid == 0) continue;
            const float w = float(c->clip[3]), wide = std::fabs(float(c[2].clip[0] - c[0].clip[0])) / w * 128;
            const V3 at{float(c[0].clip[0] + c[2].clip[0]) / w * 64 / kDots - corner_.x, 0, -float(c[0].clip[1] + c[2].clip[1]) / w * 48 / kDots - corner_.z};
            if (wide > 28 && wide < 36) standing_.push_back(at);
            else if (wide > 12 && wide < 20) pitch.roll(at);
        }
        pitch.walk(standing_, int(std::min<uint64_t>(clock - walked_, 8)));
        walked_ = clock;
    }

    // The match seen from above, for a picture whose field_of is known.
    void begin_field(const Picture& pic, const Look& look, double time) {
        pic_ = pic, look_ = look, match_ = true, pitch_y_ = 0, time_ = float(std::fmod(time, 72000.0));
        gw_ = pic.width / pic.scale, gh_ = pic.height / pic.scale;
        clouds_ = mirrored_clouds();
        place_marks();
    }
    // The marks keep a place of the field, the picture is placed by its first tile. The view may be a frame older or newer
    // than the picture: the sides of the field say where it is, as they begin at 0, or a few whole tiles further.
    void place_marks() {
        if (!look_.marks.count || tile_.x < 1 || tile_.z < 1) return;
        const auto from = [](float view, float edge, float tile) { return std::round((view + edge) / tile) * tile - edge; };
        const float x = from(look_.view_x, edge_.x, tile_.x) + corner_.x, z = from(look_.view_z, edge_.z, tile_.z) + corner_.z;
        for (int k = 0; k < look_.marks.count; k++) look_.marks.of[size_t(k)].x -= x, look_.marks.of[size_t(k)].z -= z;
    }
    void paint_field(int from, int to) {
        const auto [ground, folk, on_snow] = tints_field();
        const Rgb mist = this->mist();
        const float to_unit = 1 / (kDots * float(pic_.scale));
        const V3 left{-float(pic_.width) * 0.5f * to_unit - corner_.x, 0, -float(pic_.height) * 0.5f * to_unit - corner_.z};
        const uint32_t behind = depth_at(ground_ - 0.006f), before = depth_at(0.9f), front = depth_at(0);
        for (int y = from; y < to; y++) {
            for (int x = 0; x < pic_.width; x++) {
                const size_t at = size_t(y) * size_t(pic_.width) + size_t(x);
                const uint32_t depth = pic_.depth[at];
                if (!pic_.alpha[at] || depth <= front || (depth >= before && depth < behind)) continue;  // the panels, the orders' arrows
                Rgb c = unpack(pic_.color[at]);
                const V3 p{left.x + (float(x) + 0.5f) * to_unit, 0, left.z + (float(y) + 0.5f) * to_unit};
                if (depth < before) {
                    c = mix(c * folk * under_clouds(p), mist, thick_field(p) * 0.6f);
                } else if (depth != pic_.clear_depth) {
                    float lies = 0;
                    if (look_.lying() > 0) c = snowed(c, p, {0, 1, 0}, pitch, true, lies);
                    if (look_.wetness() > 0) c = wet_field(c, p);
                    if (look_.petals > 0 || look_.leaves > 0) c = strewn(c, p);
                    Rgb own;
                    if (look_.marks.count) c = marked(c, p, own, lies);
                    // At night, the floodlights: brighter in the middle of what is seen.
                    const float dx = (float(x) / float(pic_.width) - 0.5f) * 2, dy = (float(y) / float(pic_.height) - 0.5f) * 2;
                    c = c * mix(ground, on_snow, lies) * (1 + look_.night * (0.34f - 0.42f * (dx * dx + dy * dy))) * under_clouds(p) + own;
                    c = mix(c, mist, thick_field(p));
                }
                pic_.color[at] = pack(c, dither(x, y));
            }
        }
    }
    void scatter_field() {
        flakes_.clear(), drops_.clear(), rings_.clear();
        const float w = float(pic_.width), h = float(pic_.height), dot = float(pic_.scale);
        const auto within = [](float v, float size) { return v - std::floor(v / size) * size; };
        for (int k = 0, count = int(std::max({look_.snow * 420 * (1 + look_.blizzard * 0.4f), look_.petals * 130, look_.leaves * 70})); k < count; k++) {
            const bool leaf = float(k) < look_.leaves * 70;
            const float carried = leaf ? 0.45f : this->carried(uint32_t(k)), near = chance(uint32_t(k) * 3 + 11), phase = chance(uint32_t(k) * 3 + 12) * 6.28f, wide = w + 40 * dot, high = h + 40 * dot;
            Falling f{};
            f.x = within(chance(uint32_t(k) * 7 + 1) * wide + (corner_.x * kDots * (1.05f + near * 0.5f) + time_ * (0.12f - carried * 2.6f) + std::sin(time_ * 0.02f + phase) * 5) * dot, wide) - 20 * dot;
            f.y = within(chance(uint32_t(k) * 7 + 2) * high + (corner_.z * kDots * (1.05f + near * 0.5f) + time_ * (0.35f + near * 0.5f + carried * 0.5f)) * dot, high) - 20 * dot;
            f.r = (0.55f + near * near * 1.5f) * (1 + look_.petals * 0.5f) * (leaf ? 1.9f : 1.0f) * dot, f.solid = 0.85f - near * (leaf ? 0.1f : 0.35f);
            if (leaf) turning(uint32_t(k), f);
            else if (carried > 0) blown_by(f, std::atan2(0.85f + near * 0.5f, 0.12f - carried * 2.6f));
            flakes_.push_back(f);
        }
        for (int k = 0, count = int(look_.rain * (260 + 180 * look_.storm)); k < count; k++) {
            const float wide = w + 40 * dot, high = h + 60 * dot, near = chance(uint32_t(k) * 3 + 21), blown = this->blown(uint32_t(k));
            Falling f{};
            f.x = within(chance(uint32_t(k) * 7 + 3) * wide + (corner_.x * kDots + time_ * (0.5f - 4 * blown)) * dot, wide) - 20 * dot;
            f.y = within(chance(uint32_t(k) * 7 + 4) * high + (corner_.z * kDots + time_ * (7 + near * 4)) * dot, high) - 30 * dot;
            f.x1 = f.x + (1 + 7 * blown) * dot, f.y1 = f.y - (12 + near * 10) * dot;
            f.r = std::max(1.0f, dot * 0.4f), f.solid = 0.4f;
            drops_.push_back(f);
        }
        for (int k = 0, count = int(look_.rain * 150); k < count; k++) {  // where they land
            const float turn = time_ / 26 + chance(uint32_t(k) * 5 + 31), age = turn - std::floor(turn);
            const uint32_t which = uint32_t(k) * 7919u + uint32_t(turn) * 104729u;
            Falling f{};
            f.x = within(chance(which) * w + corner_.x * kDots * dot, w), f.y = within(chance(which + 1) * h + corner_.z * kDots * dot, h);
            f.r = (0.6f + age * 4.5f) * dot, f.solid = (1 - age) * 0.55f;
            rings_.push_back(f);
        }
    }
    void fall_field(int from, int to) {
        rings(from, to);
        flakes(from, to);
        drops(from, to);
    }

    // False: no scene in this picture (a menu, a flat drawing). `time`: in the DS's frames.
    bool begin(const smooth::Frame& frame, const Picture& pic, const Look& look, double time, bool match) {
        light::Camera camera;
        if (!camera.find(frame, pic.width, pic.height, pic.scale)) return false;
        pic_ = pic, look_ = look, match_ = match, time_ = float(std::fmod(time, 72000.0));
        unit_ = match ? 1.0f : 0.1f;
        look_through(camera.back);
        for (int k = 0; k < 4; k++) to_w_[k] = camera.to_w[k];
        // The camera's own matrix again, from its inverse: places in units to clip space.
        for (const auto& m : frame.projs) {
            if (std::fabs(m[3] / 4096.0 - to_w_[0]) + std::fabs(m[7] / 4096.0 - to_w_[1]) + std::fabs(m[11] / 4096.0 - to_w_[2]) + std::fabs(m[15] / 4096.0 - to_w_[3]) > 1e-6) continue;
            for (int k = 0; k < 16; k++) to_clip_[k] = float(m[size_t(k)] / 4096.0) * (k < 12 ? unit_ : 1);
        }
        for (int k = 0; k < 3; k++) to_w_[k] *= unit_;
        if (std::fabs(back_.m[11]) < 1e-9) return false;
        if (match && !in_stadium(frame)) look_ = look_.hour();
        eye_ = {float(back_.m[8] / back_.m[11]), float(back_.m[9] / back_.m[11]), float(back_.m[10] / back_.m[11])};
        zoom_ = camera.zoom * unit_;
        gw_ = pic.width / pic.scale, gh_ = pic.height / pic.scale;
        if (!pic.color) return true;  // for the graphics card
        glow_.assign(size_t(gw_) * size_t(gh_), Rgb{});
        seen_.resize(size_t(pic.width) * size_t(pic.height));
        if (look.wetness() > 0 || (match && (look.lying() > 0 || look.marks.count))) copy_.assign(pic.color, pic.color + size_t(pic.width) * size_t(pic.height));
        return true;
    }

    // Some techniques leave the stadium for a place of their own (space, stripes that go by): nothing falls there. The game
    // sends the whole stadium, seen or not, hundreds of units wide, and then none of it.
    bool in_stadium(const smooth::Frame& frame) const {
        constexpr float kWide = 200;
        for (const smooth::Poly& p : frame.polys) {
            if (!same_camera(frame, p)) continue;
            for (const smooth::Corner* c = &frame.corners[p.first]; c < &frame.corners[p.first] + p.count; c++) {
                const double clip[4] = {c->clip[0] / 4096.0, c->clip[1] / 4096.0, c->clip[2] / 4096.0, c->clip[3] / 4096.0};
                const V3 at = place_of_clip(clip);
                if (std::fabs(at.x) > kWide || std::fabs(at.z) > kWide) return true;
            }
        }
        return false;
    }

    // The place of a corner the game sent.
    V3 place_of_clip(const double clip[4]) const {
        double v[4];
        for (int c = 0; c < 4; c++) v[c] = clip[0] * back_.m[c] + clip[1] * back_.m[4 + c] + clip[2] * back_.m[8 + c] + clip[3] * back_.m[12 + c];
        const double k = v[3] != 0 ? 1 / v[3] : 0;
        return {float(v[0] * k), float(v[1] * k), float(v[2] * k)};
    }

    // The places of the rows [from, to); then, once all are there, what falls.
    void places(int from, int to) {
        for (int y = from; y < to; y++) find_row(y);
    }
    void look_around() {
        // What the middle of the picture looks at: the flakes fall around it.
        focus_ = eye_;
        float far = 0;
        for (int k = 0; k < 9; k++) {
            V3 p;
            const float w = place(pic_.width * (2 + k % 3) / 6, pic_.height * (2 + k / 3) / 6, p);
            if (w > 0 && (far == 0 || w < far)) far = w, focus_ = p;
        }
        reach_ = std::clamp(far / unit_, 60.0f, 320.0f);
        glasses_.clear();
        for (const Lamp& l : burning() > 0 ? look_.lamps : std::span<const Lamp>{}) {
            Seen s{};
            if ((s.w = project(glass_of(l), s.p.x, s.p.y)) > 0) glasses_.push_back(s);
        }
        if (look_.wetness() > 0) {
            clouds_ = mirrored_clouds();
            coarse_.resize(size_t(gw_) * size_t(gh_));
            // The columns of the picture with a character in them: only those are looked through by stood_over.
            folk_.assign(size_t(pic_.width), 0);
            for (int y = pic_.scale / 2; y < pic_.height; y += pic_.scale) {
                const uint8_t* const row = pic_.sprite + size_t(y) * size_t(pic_.width);
                for (size_t x = 0; x < folk_.size(); x++) folk_[x] |= row[x];
            }
            for (int y = 0; y < gh_; y++) {
                for (int x = 0; x < gw_; x++) {
                    const Seen& s = seen_[size_t(y * pic_.scale + pic_.scale / 2) * size_t(pic_.width) + size_t(x * pic_.scale + pic_.scale / 2)];
                    coarse_[size_t(y) * size_t(gw_) + size_t(x)] = {s.w, s.p.y};
                }
            }
        }
        // How high the pitch is: some techniques shake it.
        heights_.clear();
        for (int y = pic_.scale; match_ && y < pic_.height; y += 6 * pic_.scale) {
            for (int x = pic_.scale; x < pic_.width; x += 6 * pic_.scale) {
                V3 p;
                if (const uint16_t c = pic_.color[size_t(y) * size_t(pic_.width) + size_t(x)]; (green(c) || earth(unpack(c)) > 0.5f) && place(x, y, p) > 0) heights_.push_back(p.y);
            }
        }
        pitch_y_ = 0;
        if (heights_.size() > 20) {
            const auto middle = heights_.begin() + long(heights_.size() / 2);
            std::nth_element(heights_.begin(), middle, heights_.end());
            pitch_y_ = *middle;
        }
        scatter();
    }

    int cells() const { return gh_; }
    int height() const { return pic_.height; }

    // What gives light, in squares of the DS's pixels; then spread around. Only when it is dark.
    void lamps(int from, int to) {
        if (!dark() || match_) return;
        const int s = pic_.scale;
        for (int y = from; y < to; y++) {
            for (int x = 0; x < gw_; x++) {
                const int px = x * s + s / 2, py = y * s + s / 2;
                const size_t at = size_t(py) * size_t(pic_.width) + size_t(px);
                if (pic_.sprite[at] || !pic_.alpha[at] || pic_.lit(at) || !pic_.glass(at)) continue;
                V3 p, n;
                if (place(px, py, p) <= 0 || !facing(px, py, p, n)) continue;
                glow_[size_t(y) * size_t(gw_) + size_t(x)] = shining(unpack(pic_.color[at]), p, n);
            }
        }
    }
    // In two halves that share nothing, 0 and 1.
    void spread(int half) {
        if (!dark() || match_) return;
        std::vector<Rgb>& out = half ? wide_ : near_;
        out = glow_;
        if (std::none_of(out.begin(), out.end(), [](const Rgb& c) { return c.r > 0 || c.g > 0 || c.b > 0; })) return;
        for (const int reach : half ? std::array{13, 13, 9} : std::array{2, 2, 0})
            if (reach) blur(out, turn_[half], reach);
    }
    void spread() { spread(0), spread(1); }

    // The picture's rows [from, to), once `spread` is done.
    void paint(int from, int to) {
        const float dark = std::max(look_.night, look_.dusk * 0.5f);
        const auto [ground, folk, on_snow] = tints();
        const Rgb glow = mix(folk, {1, 1, 1}, 0.5f);  // it gives its own light
        // Lighter (ease): what is shared between neighboring pixels is for one of the DS's pixels; each band goes over to
        // it at its own moment.
        const int half = chance(uint32_t(from) + 900001u) < eased(0) ? pic_.scale : (pic_.scale + 1) / 2;
        const bool glows = dark > 0 && !match_;
        const Rgb mist = this->mist();
        const Far beyond = far();
        const bool shadowed = shadows() > 0;
        const float sun = sunlight();
        const bool lamps = burning() > 0;
        // Whether the way the surfaces face is looked at, apart from the windows'.
        const bool shapes = look_.lying() > 0 || look_.wetness() > 0 || look_.petals > 0 || look_.leaves > 0 || sun > 0 || lamps || look_.marks.count;
        std::vector<Rgb> near_row, wide_row;
        Squares<Side> sides(half, pic_.width);
        Mirrors mirrors{{pic_.scale, pic_.width}, {half, pic_.width}};
        Squares<Air> airs(half, pic_.width);
        for (int y = from; y < to; y++) {
            const size_t row = size_t(y) * size_t(pic_.width);
            if (glows) light_row(near_, y, 0.28f, near_row), light_row(wide_, y, 2.6f, wide_row);
            for (int x = 0; x < pic_.width; x++) {
                const size_t at = row + size_t(x);
                if (!pic_.alpha[at]) continue;
                Rgb c = unpack(pic_.color[at]);
                const Rgb c0 = c;
                V3 p, n;
                const float w = place(x, y, p);
                Rgb out;
                // The mist and the lamps, for a square of pixels at the same distance.
                const auto air = [&](const V3* faces) -> const Air& {
                    const float kind = faces ? 1.0f : pic_.sprite[at] ? 2.0f : 0.0f;
                    return airs.at(x, y, [&](const Air& a) { return a.kind == kind && std::fabs(a.w - w) <= w * 0.004f; }, [&] {
                        Air a{w, kind, 0, {}, {}, {}};
                        if (look_.fog > 0 && w > 0) a.thick = thick(p, w);
                        if (lamps && w > 0) a.on = lamplight(p, faces), a.around = !faces ? a.on : look_.fog > 0 ? lamplight(p, nullptr) : Rgb{};  // around: for the mist
                        if (lamps) a.halo = halo(x, y, w);
                        return a;
                    });
                };
                const V3* facing_way = nullptr;
                if (pic_.sprite[at]) {
                    out = c * folk * (w > 0 ? under_clouds(p) : 1.0f);
                    if (glows) out = out + c * along(wide_row, x) * 0.9f;
                    if (lamps && w > 0) out = out + c * air(nullptr).on;
                } else if (w <= 0) {
                    out = far_away(c, beyond);
                } else {
                    const bool lit = pic_.lit(at), glass = dark > 0 && !lit && pic_.glass(at);
                    const Side none{};
                    const Side& side = !shapes && !glass ? none : sides.at(x, y, [&](const Side& s) { return std::fabs(s.w - w) < w * 0.004f; }, [&] {
                        Side s{{}, w, false};
                        s.faces = facing(x, y, p, s.n);
                        if (!match_ && (!s.faces || s.n.y < 0.85f) && level(x, y, p)) s.faces = true, s.n = {0, 1, 0};
                        return s;
                    });
                    const bool faces = side.faces;
                    n = side.n;
                    const Rgb own = glass && faces ? shining(c, p, n) : Rgb{};
                    float lies = 0;
                    const float blue = c.b - c.r;
                    if (faces && !lit && look_.lying() > 0) c = snowed(c, p, n, tracks, match_ && thin(x, y, w), lies);
                    if (faces && !lit && look_.wetness() > 0) c = wet(c, p, n, w, x, y, mirrors);
                    if (faces && !lit && (look_.petals > 0 || look_.leaves > 0) && n.y > 0.8f && (!match_ || on_pitch(c0, p, n, false))) c = strewn(c, p);
                    if (faces && !lit && sun > 0) c = c * sunlit(n, sun);
                    Rgb fire;
                    if (match_ && look_.marks.count && faces && !lit && on_pitch(c0, p, n, thin(x, y, w))) c = marked(c, p, fire, lies);
                    out = c * (lit ? glow : (lies > 0 ? mix(ground, on_snow, lies) : ground) * (shadowed ? under_clouds(p) : 1.0f)) + fire;
                    if (match_ && w > 120) {  // nearer, nothing is far away
                        const float much = std::max(step_up(300, 700, w), step_up(120, 200, w) * step_up(0.12f, 0.3f, blue));
                        if (much > 0) out = mix(out, far_away(c, beyond), much);
                    }
                    if (glows) out = out * (1 - std::min(1.0f, luma(own) * 1.5f)) + c * along(wide_row, x) + own;
                    if (faces) facing_way = &n;
                    if (lamps) out = out + c * air(facing_way).on * (1 - 0.6f * lies);  // snow gives back most of it: not a white hole
                }
                if (look_.fog > 0 && w > 0) out = mix(out, (glows ? mist + along(wide_row, x) * 0.6f : mist) + (lamps ? air(facing_way).around * 0.45f : Rgb{}), air(facing_way).thick);
                if (lamps) out = out + air(facing_way).halo;
                if (glows) out = out + along(near_row, x);
                pic_.color[at] = pack(out, dither(x, y));
            }
        }
    }

    // The flakes or the drops in the rows [from, to).
    void fall(int from, int to) {
        flakes(from, to);  // or petals, or leaves
        if (look_.rain > 0) drops(from, to);
        for (const Landing& l : landings_) land(l, from, to);
    }

    // What sky.comp.hlsl needs, after `begin` or `begin_field` with a picture without pixels. The depth is counted from
    // the far plane there, as for the soft shadows (describe_corners, gpu3d.cpp).
    void describe(Gpu3dScene::Sky& s) {
        s.cells_x = uint32_t(gw_), s.cells_y = uint32_t(gh_);
        s.flags = uint32_t(pic_.w_depth) | uint32_t(match_) << 1 | uint32_t(field_) << 2 | uint32_t(dark() && !match_) << 3;
        float* to = s.params;
        const auto four = [&](double a, double b, double c, double d) { *to++ = float(a), *to++ = float(b), *to++ = float(c), *to++ = float(d); };
        const auto row = [&](int k) { four(back_.m[k], back_.m[k + 1], back_.m[k + 2], back_.m[k + 3]); };
        const auto sum = [&](double much) {  // of the rows of the depth and of 1
            for (int k = 0; k < 4; k++) *to++ = float(back_.m[12 + k] + much * back_.m[8 + k]);
        };
        row(0), row(4);
        if (pic_.w_depth) sum(0.9), sum(-1);
        else row(8), sum(1);
        four(to_w_[0], to_w_[1], to_w_[2], to_w_[3]);
        four(zoom_, 1.5 / pic_.height, -0.75 * pic_.width / pic_.height, 0);
        for (int k = 0; k < 16; k++) *to++ = to_clip_[k];
        four(eye_.x, eye_.y, eye_.z, zoom_);
        four(look_.night, look_.dusk, look_.lying(), look_.wetness());
        four(time_, unit_, corner_.x, corner_.z);
        const Rgb mist = this->mist();
        four(look_.fog, look_.storm, flash(), sunlight()), four(mist.r, mist.g, mist.b, look_.petals);
        const Tints tint = field_ ? tints_field() : tints();
        const Rgb air = this->air();
        four(tint.ground.r, tint.ground.g, tint.ground.b, look_.blizzard), four(tint.folk.r, tint.folk.g, tint.folk.b, look_.leaves);
        four(tint.on_snow.r, tint.on_snow.g, tint.on_snow.b, shadows()), four(air.r, air.g, air.b, look_.dawn);
        four(low_.plot().x, low_.plot().z, low_floor_, lying_mist() ? 1 : 0);
        const Rgb clouds = mirrored_clouds();
        four(clouds.r, clouds.g, clouds.b, 0);
        if (lying_mist()) s.mist = low_.dense();
        for (size_t k = 0; k < kMostLamps; k++) {
            const bool there = burning() > 0 && k < look_.lamps.size();
            const V3 at = there ? glass_of(look_.lamps[k]) : V3{};
            four(at.x, at.y, at.z, there ? burning() : 0);
        }
        s.marks = uint32_t(look_.marks.count);
        for (const ground::Mark& m : look_.marks.of) {
            four(m.x, m.z, m.dx, m.dz), four(m.length, m.width, m.kind, m.seed), four(m.strong, m.left, m.grown, m.none);
        }
        s.pattern = Pattern::get().cells();
        if (look_.lying() > 0) {
            const std::vector<uint8_t>& cells = (field_ ? pitch : tracks).cells();
            s.tracks.resize(cells.size() / 4);
            std::memcpy(s.tracks.data(), cells.data(), cells.size());
        }
        if (!field_) {
            s.flakes = uint32_t(flakes_wanted()), s.landing = s.flakes + uint32_t(drops_wanted()), s.falling = s.landing + uint32_t(landings_wanted());
            return;
        }
        s.depths[0] = depth_at(ground_ - 0.006f), s.depths[1] = depth_at(0.9f), s.depths[2] = depth_at(0);
        scatter_field();
        float kind = 0;
        for (const auto* all : {&flakes_, &drops_, &rings_}) {
            for (const Falling& f : *all) s.field.insert(s.field.end(), {f.x, f.y, f.x1, f.y1, f.r, f.solid, kind, f.w});
            kind++;
        }
        if (s.field.size() > kMostField * 8) s.field.resize(kMostField * 8);
        s.landing = s.falling = uint32_t(s.field.size() / 8);
    }

private:
    static constexpr float kFlakes = 4200, kDrops = 2600, kPetals = 700, kLeaves = 420, kLandings = 900;
    static constexpr size_t kMostField = 1024;  // kSkyField in gpu3d_native.cpp
    // Speeds are multiplied by the time: they have two values, or a weather that comes slowly would throw all of it about.
    // Each drop and flake goes over to the other one at its own moment.
    float eased(int step) const { return std::clamp(ease - float(step), 0.0f, 1.0f); }
    float blown(uint32_t k) const { return chance(k + 700001u) < look_.storm ? 1.0f : 0.0f; }
    float fluttering(uint32_t k) const { return chance(k + 800001u) < look_.petals ? 1.0f : 0.0f; }
    float carried(uint32_t k) const { return chance(k + 810001u) < look_.blizzard ? 1.0f : 0.0f; }
    int flakes_wanted() const { return int(fewer() * std::max({look_.snow * kFlakes * (1 + look_.blizzard * 0.5f), look_.petals * kPetals, look_.leaves * kLeaves})); }
    int landings_wanted() const { return volume && !match_ ? int(fewer() * look_.rain * kLandings) : 0; }
    int drops_wanted() const { return int(fewer() * look_.rain * kDrops * (1 + look_.storm * 0.6f)); }
    float fewer() const { return pic_.color ? 1 - eased(0) * 0.4f : 1; }

    // The lightning of a storm: now and then a soft light over everything, and a weaker one after it.
    float flash() const {
        if (look_.storm <= 0) return 0;
        const float since = since_lightning(time_);
        if (since < 0) return 0;
        return look_.storm * std::min(1.0f, std::exp(since / -9) + (since > 24 ? 0.5f * std::exp((since - 24) / -14) : 0));
    }
    Rgb stormy(const Rgb& c) const {
        return c * mix({1, 1, 1}, {0.80f, 0.83f, 0.90f}, look_.storm * (1 - look_.night * 0.5f)) + Rgb{0.30f, 0.34f, 0.42f} * flash();
    }
    Rgb mist() const {
        return stormy(mix(mix(Rgb{0.83f, 0.87f, 0.91f}, mix(Rgb{0.95f, 0.74f, 0.62f}, Rgb{0.90f, 0.82f, 0.86f}, look_.dawn), look_.dusk), Rgb{0.24f, 0.29f, 0.46f}, look_.night) * mix(mix({1, 1, 1}, {1.0f, 0.86f, 0.76f}, look_.own_dusk), {0.42f, 0.50f, 0.62f}, look_.own_night));
    }
    // How much of it is between the viewer and a place: more with the distance, in banks that drift.
    float thick(const V3& p, float w) const {
        if (lying_mist()) return low_thick(p, w);
        const float still = Pattern::get().at(p.x * 0.05f + time_ * 0.0025f, p.z * 0.05f - p.y * 0.03f);
        const float bank = look_.blizzard > 0 ? still + (gust(p) - still) * look_.blizzard : still;
        return look_.fog * std::clamp(0.40f + 0.45f * step_up(0.95f, 1.5f, w / std::max(1e-3f, w_of(focus_))) + (bank - 0.5f) * 1.1f, 0.0f, 0.88f);
    }
    // The street lamps: how much they burn, what one gives to a place, and the air that shines around their glass.
    float burning() const { return volume && !match_ && !look_.lamps.empty() ? std::max(look_.night, look_.dusk * 0.5f) : 0; }
    static constexpr float kLampReach = 95;
    static V3 glass_of(const Lamp& l) { return {l.x * 10, l.y * 10, l.z * 10}; }
    Rgb lamplight(const V3& p, const V3* n) const {
        float sum = 0;
        for (const Lamp& l : look_.lamps) {
            const V3 way = glass_of(l) - p;
            const float far2 = way.x * way.x + way.y * way.y + way.z * way.z;
            if (far2 >= kLampReach * kLampReach) continue;
            const float far = std::sqrt(far2);
            const float left = (1 - far / kLampReach) / (1 + far * far * (1.0f / 900));
            sum += left * (n ? 0.25f + 0.75f * std::max(0.0f, (n->x * way.x + n->y * way.y + n->z * way.z) / std::max(1.0f, far)) : 0.8f);
        }
        if (sum <= 0) return {};
        return Rgb{1.0f, 0.80f, 0.48f} * (1.35f * (1 - std::exp(-2.6f * sum)) * burning());
    }
    Rgb halo(int x, int y, float w) const {
        float sum = 0;
        for (const Seen& l : glasses_) {
            const float dx = float(x) + 0.5f - l.p.x, dy = float(y) + 0.5f - l.p.y, size = l.w / zoom_;
            const float far2 = (dx * dx + dy * dy) * size * size;
            if (far2 >= 40 * 40) continue;
            const float far = std::sqrt(far2);
            const float before = w <= 0 ? 1.0f : step_up(-14, 4, (w - l.w) / unit_), edge = 1 - far / 40;
            sum += before * (0.9f * std::exp(-far2 / 9) + edge * edge * (0.10f + 0.22f * std::max(look_.fog, look_.wetness() * 0.6f)));
        }
        if (sum <= 0) return {};
        return Rgb{1.0f, 0.82f, 0.52f} * (std::min(1.0f, sum) * burning());
    }

    // The mist that lies on the ground: what the look goes through of it, from its top down to the place, and a little
    // more far away.
    bool lying_mist() const { return low_known_ && !match_ && look_.fog > 0 && look_.blizzard <= 0; }
    static constexpr float kMistTop = 2.1f, kMistUnder = 0.8f;
    static constexpr int kMistSteps = 6;
    float low_thick(const V3& p, float w) const {
        const float back = step_up(0.95f, 1.7f, w / std::max(1e-3f, w_of(focus_)));
        const V3 at = p * low::kToMist, eye = eye_ * low::kToMist;
        const float top = low_floor_ + kMistTop, from = std::max(at.y, low_floor_ - kMistUnder);
        float sum = 0;
        if (from < top && eye.y > top) {
            const V3 way = (eye - at) * (1 / (eye.y - at.y));  // for a length up
            const float step = (top - from) / float(kMistSteps), along = light::length(way) * step;
            for (int k = 0; k < kMistSteps; k++) {
                const float y = from + (float(k) + 0.5f) * step, up = (y - low_floor_) / kMistTop;
                const V3 q = at + way * (y - at.y);
                sum += mist_at(q.x, q.z) * (1 - low::soft(up)) * along;
            }
        }
        return look_.fog * (1 - (1 - back * 0.4f) * (0.94f * std::exp(-1.0f * sum) + 0.06f));
    }
    float mist_at(float x, float z) const {
        const float fx = std::clamp(x / low::Plot::kCell - float(low_.plot().x), 0.0f, float(low::Plot::kSide) - 1.001f);
        const float fz = std::clamp(z / low::Plot::kCell - float(low_.plot().z), 0.0f, float(low::Plot::kSide) - 1.001f);
        const size_t i = size_t(fx), k = size_t(fz) * size_t(low::Plot::kSide);
        const float tx = fx - float(i), tz = fz - std::floor(fz);
        const float* d = low_.dense().data() + k + i;
        return (d[0] * (1 - tx) + d[1] * tx) * (1 - tz) + (d[low::Plot::kSide] * (1 - tx) + d[low::Plot::kSide + 1] * tx) * tz;
    }
    // The snow the wind of a blizzard lifts: long veils that go by.
    float gust(const V3& p) const { return Pattern::get().at(p.x * 0.05f + time_ * 0.045f, p.z * 0.14f + p.y * 0.05f + time_ * 0.006f); }
    // The shadows of the clouds, by day only.
    float shadows() const { return look_.clouds * (1 - look_.night) * (1 - std::max({look_.rain, look_.fog, look_.snow})); }
    float under_clouds(const V3& p) const {
        const float much = shadows();
        return much > 0 ? 1 - much * 0.38f * step_up(0.46f, 0.6f, Pattern::get().at(p.x * 0.2f + time_ * 0.018f, p.z * 0.2f + time_ * 0.007f)) : 1.0f;
    }
    float thick_field(const V3& p) const {
        if (look_.fog <= 0) return 0;
        const float still = Pattern::get().at(p.x * 0.035f + time_ * 0.0025f, p.z * 0.035f) * 0.75f + Pattern::get().at(p.x * 0.12f - time_ * 0.004f, p.z * 0.12f) * 0.25f;
        const float bank = look_.blizzard > 0 ? still + (gust(p) - still) * look_.blizzard : still;
        return look_.fog * (0.2f + 0.5f * step_up(0.3f, 0.75f, bank));
    }
    // The sun is low on the left, in front of what faces the viewer. The ground keeps its light.
    float sunlight() const {
        const float veiled = std::max({look_.rain, look_.fog * 0.8f, look_.snow * 0.6f, look_.clouds * 0.9f});
        return std::min(1.0f, look_.dusk * (0.8f - look_.dawn * 0.35f) + look_.sun * (1 - look_.night)) * (1 - veiled * 0.75f);
    }
    static Rgb sunlit(const V3& n, float much) {
        const float s = n.x * -0.72f + n.y * 0.30f + n.z * 0.62f - 0.30f;
        return s > 0 ? mix({1, 1, 1}, {1.50f, 1.26f, 0.92f}, std::min(1.0f, s * 2) * much) : mix({1, 1, 1}, {0.55f, 0.62f, 0.84f}, std::min(1.0f, s * -1.3f) * much);
    }
    // The colors of the leaves: yellow, orange, red, brown.
    static Rgb leaf_color(float which) {
        return which < 0.3f ? Rgb{0.93f, 0.70f, 0.20f} : which < 0.62f ? Rgb{0.88f, 0.45f, 0.13f} : which < 0.85f ? Rgb{0.72f, 0.23f, 0.12f} : Rgb{0.50f, 0.32f, 0.17f};
    }
    // Petals or leaves on the ground, here and there.
    Rgb strewn(const Rgb& c, const V3& p) const {
        const float heap = Pattern::get().at(p.x * 0.09f + 30, p.z * 0.09f), petals = look_.petals * step_up(0.3f, 0.8f, heap) * 0.4f;
        if (petals > 0) {  // one in some squares, askew on the ground or they would show as rows
            const float x = p.x * 0.80f + p.z * 0.41f, z = p.z * 0.80f - p.x * 0.41f;
            const int ix = floor_int(x), iz = floor_int(z);
            const uint32_t one = scramble(uint32_t(ix) * 73856093u ^ uint32_t(iz) * 19349663u);
            if (chance(one) < petals) {
                const float turn = chance(one + 1) * 6.2831853f, ux = std::cos(turn), uz = std::sin(turn);
                const float dx = x - float(ix) - 0.35f - chance(one + 2) * 0.3f, dz = z - float(iz) - 0.35f - chance(one + 3) * 0.3f;
                const float along = dx * ux + dz * uz, across = dz * ux - dx * uz;
                if (along * along + across * across * 2 < 0.14f) return mix(c, Rgb{1.0f, 0.70f, 0.80f} * (0.5f + 0.6f * luma(c)), 0.85f);
            }
        }
        // A leaf in some squares, anywhere in them, turned any way.
        const float lx = p.x * 0.45f, lz = p.z * 0.45f;
        const int cx = floor_int(lx), cz = floor_int(lz);
        const uint32_t which = scramble(uint32_t(cx) * 73856093u ^ uint32_t(cz) * 19349663u);
        if (chance(which) >= look_.leaves * (0.05f + 0.5f * step_up(0.42f, 0.8f, heap))) return c;
        const float turn = chance(which + 1) * 6.2831853f, ux = std::cos(turn), uz = std::sin(turn);
        const float ox = lx - float(cx) - 0.36f - chance(which + 2) * 0.28f, oz = lz - float(cz) - 0.36f - chance(which + 3) * 0.28f;
        const float along = ox * ux + oz * uz, across = oz * ux - ox * uz;
        if (along * along + across * across * 5 > 0.12f) return c;
        return mix(c, leaf_color(chance(which + 4)) * (0.45f + 0.6f * luma(c)), 0.9f);
    }
    struct Tints {
        Rgb ground, folk, on_snow;  // the snow gives back the moon's light
    };
    Tints tints_field() const {
        const Rgb white{1, 1, 1}, gray{0.74f, 0.79f, 0.86f};
        const float cloudy = std::max({look_.rain, look_.snow * (0.2f + look_.blizzard * 0.5f), look_.fog * 0.4f, look_.clouds * 0.45f}) * (1 - look_.night * 0.6f);
        const Rgb ground = mix(mix(white, mix(Rgb{1.04f, 0.78f, 0.6f}, Rgb{0.90f, 0.74f, 0.84f}, look_.dawn), look_.dusk), Rgb{0.42f, 0.5f, 0.78f}, look_.night) * mix(white, gray, cloudy);
        const Rgb folk = mix(mix(white, mix(Rgb{1.05f, 0.88f, 0.76f}, Rgb{0.98f, 0.86f, 0.93f}, look_.dawn), look_.dusk), Rgb{0.84f, 0.88f, 1.0f}, look_.night) * mix(white, gray, cloudy * 0.6f);
        return {stormy(ground), stormy(folk), stormy(mix(ground, Rgb{0.60f, 0.69f, 0.95f}, look_.night))};
    }
    Tints tints() const {
        const Rgb white{1, 1, 1}, gray{0.72f, 0.77f, 0.84f};
        const auto tint = [&](const Rgb& at_dusk, const Rgb& at_dawn, const Rgb& at_night) {
            const Rgb hour = mix(mix(white, mix(at_dusk, at_dawn, look_.dawn), look_.dusk), at_night, look_.night);
            return hour * mix(white, gray, std::max({look_.rain, look_.snow * (0.25f + look_.blizzard * 0.45f), look_.fog * 0.4f, look_.clouds * 0.45f}) * (1 - look_.night * 0.6f));
        };
        const Rgb ground = tint({1.0f, 0.78f, 0.64f}, {0.86f, 0.70f, 0.82f}, match_ ? Rgb{0.60f, 0.66f, 0.92f} : Rgb{0.27f, 0.34f, 0.60f});
        const Rgb folk = tint({1.04f, 0.86f, 0.74f}, {0.98f, 0.84f, 0.92f}, match_ ? Rgb{0.86f, 0.89f, 1.0f} : Rgb{0.52f, 0.58f, 0.84f});
        const Rgb on_snow = mix(ground, match_ ? Rgb{0.80f, 0.87f, 1.05f} : Rgb{0.44f, 0.54f, 0.86f}, look_.night);
        return {stormy(ground), stormy(folk), stormy(on_snow * mix(mix(white, {1.0f, 0.80f, 0.66f}, look_.own_dusk), {0.61f, 0.67f, 0.82f}, look_.own_night))};
    }

    Picture pic_;
    Look look_;
    static constexpr float kDots = 1.75f;  // of the DS for a unit, in the match seen from above
    bool match_ = false, field_ = false;
    V3 corner_, edge_, tile_;
    float ground_ = 0, pitch_y_ = 0;
    std::vector<float> heights_;
    static bool green(uint16_t c) { return float(c >> 5 & 31) > 1.12f * float(std::max(c & 31, c >> 10 & 31)); }
    static float dither(int x, int y) {
        static constexpr uint8_t kPattern[16] = {0, 8, 2, 10, 12, 4, 14, 6, 3, 11, 1, 9, 15, 7, 13, 5};
        return (float(kPattern[(y & 3) * 4 + (x & 3)]) + 0.5f) / 16;
    }
    static uint32_t depth_at(float z) { return uint32_t((double(z) * 0x4000 + 0x3FFF) * 0x200); }
    float time_ = 0;
    smooth::Matrix back_;
    float to_w_[4] = {}, to_clip_[16] = {}, zoom_ = 1, reach_ = 100;
    float unit_ = 1;  // of the lengths here, in the scene's: a character is some 14 high in a match, 1.4 in a town
    V3 eye_, focus_;
    int gw_ = 0, gh_ = 0;
    std::vector<Rgb> glow_, near_, wide_, turn_[2];
    std::vector<uint16_t> copy_;
    std::vector<V3> standing_;
    uint64_t walked_ = 0;
    // The mist on the ground, in its own lengths (ground_mist.h).
    V3 middle_, low_at_;  // who stands in the middle of the picture; the same for the mist
    low::Relief relief_;
    low::MistField low_;
    float low_floor_ = 0;
    uint32_t low_turn_ = 0;
    bool low_known_ = false;

    // The camera of a frame, and who stands there: panels that face the viewer, standing on their bottom side.
    bool same_camera(const smooth::Frame& frame, const smooth::Poly& p) const {
        const auto& m = frame.projs[p.proj];
        bool same = true;
        for (int k = 0; k < 4; k++) same &= std::fabs(float(m[size_t(k * 4 + 3)] / 4096.0) - to_w_[k]) < 1e-5f;
        return same;
    }
    bool look_at(const smooth::Frame& frame) {
        light::Camera camera;
        if (!camera.find(frame, 256, 192, 1)) return false;
        unit_ = 0.1f;
        look_through(camera.back);
        standing_.clear();
        for (int k = 0; k < 4; k++) to_w_[k] = camera.to_w[k];
        float best = 1e9f;
        for (const smooth::Poly& p : frame.polys) {
            const smooth::Corner* c = &frame.corners[p.first];
            if (p.count != 4 || !(p.teximage >> 26 & 7)) continue;
            const int w = c[0].clip[3];
            if (std::abs(w - 4096) < 3 || w <= 0 || std::any_of(c + 1, c + 4, [&](const smooth::Corner& o) { return std::abs(o.clip[3] - w) > w / 500 + 1; })) continue;
            if (!same_camera(frame, p)) continue;
            int left = c[0].clip[0], right = left, low = c[0].clip[1], high = low;
            for (int k = 1; k < 4; k++) left = std::min(left, c[k].clip[0]), right = std::max(right, c[k].clip[0]), low = std::min(low, c[k].clip[1]), high = std::max(high, c[k].clip[1]);
            const double z = c[0].clip[2] / 4096.0, ww = w / 4096.0, middle = (double(left) + right) / 8192.0;
            const double bottom[4] = {middle, low / 4096.0, z, ww}, top[4] = {middle, high / 4096.0, z, ww};
            const V3 foot = place_of_clip(bottom), head = place_of_clip(top);
            const float tall = light::length(head - foot);
            if (tall <= 7 || tall >= 40) continue;
            standing_.push_back(foot);
            const float off = float(std::hypot(middle / ww, (low + high) / 8192.0 / ww));
            if (off < best) best = off, middle_ = foot;
        }
        return true;
    }

    void look_through(const smooth::Matrix& back) {
        back_ = back;
        for (int k = 0; k < 16; k++)
            if (k % 4 != 3) back_.m[k] /= double(unit_);
    }
    bool dark() const { return look_.night > 0 || look_.dusk > 0; }
    static Rgb unpack(uint16_t c) { return Rgb{float(c & 31), float(c >> 5 & 31), float(c >> 10 & 31)} * (1 / 31.0f); }
    static uint16_t pack(const Rgb& c, float up) {
        const auto one = [&](float v) { return uint16_t(std::clamp(int(v * 31 + up), 0, 31)); };
        return uint16_t(one(c.r) | one(c.g) << 5 | one(c.b) << 10);
    }

    // The place, and the distance (0: nothing there).
    struct Seen {
        V3 p;
        float w;
    };
    std::vector<uint8_t> folk_;
    std::vector<Seen> seen_, glasses_;  // of the pixels; of the street lamps, on the picture
    std::vector<std::pair<float, float>> coarse_;  // distance and height, one for a pixel of the DS: small enough to look into at random
    Rgb clouds_{};  // what the water shows of the sky
    float place(int x, int y, V3& out) const {
        const Seen& s = seen_[size_t(y) * size_t(pic_.width) + size_t(x)];
        out = s.p;
        return s.w;
    }
    float far_at(int x, int y) const { return seen_[size_t(y) * size_t(pic_.width) + size_t(x)].w; }
    // As SceneLight::place_of, for a row of the picture.
    void find_row(int y) {
        const uint32_t* const depth = pic_.depth + size_t(y) * size_t(pic_.width);
        Seen* const out = seen_.data() + size_t(y) * size_t(pic_.width);
        const double turn = 1.5 / pic_.height, ny = 1 - (y + 0.5) * 2 / pic_.height;
        double left[4], right[4], deep[4];
        for (int c = 0; c < 4; c++) {
            left[c] = (0.5 - pic_.width * 0.5) * turn * back_.m[c] + ny * back_.m[4 + c] + back_.m[12 + c];
            right[c] = turn * back_.m[c], deep[c] = back_.m[8 + c];
        }
        const auto at = [&](int x, double nz) {
            double v[4];
            for (int c = 0; c < 4; c++) v[c] = left[c] + x * right[c] + nz * deep[c];
            const double k = v[3] != 0 ? 1 / v[3] : 0;
            return V3{float(v[0] * k), float(v[1] * k), float(v[2] * k)};
        };
        for (int x = 0; x < pic_.width; x++) {
            out[x].w = 0;
            if (depth[x] == pic_.clear_depth) continue;
            if (pic_.w_depth) {
                const V3 a = at(x, -1), b = at(x, 0.9);
                const float wa = w_of(a), wb = w_of(b), t = wb != wa ? (float(depth[x]) / 4096 - wa) / (wb - wa) : 0;
                out[x].p = a + (b - a) * t;
            } else {
                out[x].p = at(x, (double(depth[x]) / 0x200 - 0x3FFF) / 0x4000);
            }
            const float w = w_of(out[x].p);
            out[x].w = w > 0 && w < 4000 ? w : 0;
        }
    }
    float w_of(const V3& p) const { return p.x * to_w_[0] + p.y * to_w_[1] + p.z * to_w_[2] + to_w_[3]; }

    // The way the surface faces, from the neighbours a pixel of the DS away, on the side where the distance changes least.
    bool facing(int x, int y, const V3& p, V3& n) const {
        const int s = pic_.scale;
        const float here = w_of(p);
        const auto side = [&](int dx, int dy, V3& way) {
            float best = 1e9f;
            for (int turn = -1; turn <= 1; turn += 2) {
                const int xx = x + dx * turn * s, yy = y + dy * turn * s;
                if (xx < 0 || yy < 0 || xx >= pic_.width || yy >= pic_.height) continue;
                if (pic_.sprite[size_t(yy) * size_t(pic_.width) + size_t(xx)]) continue;
                V3 q;
                const float w = place(xx, yy, q);
                if (w <= 0 || std::fabs(w - here) >= best) continue;
                best = std::fabs(w - here), way = (q - p) * float(turn);
            }
            return best < 1e9f;
        };
        V3 across, down;
        if (!side(1, 0, across) || !side(0, 1, down)) return false;
        n = light::unit(light::cross(down, across));
        return true;
    }

    // A line of the pitch has grass on both sides; a flash, a smoke or a flame of a technique has not.
    bool thin(int x, int y, float w) const {
        const float unit = zoom_ / w;
        const auto how_green = [&](int xx, int yy) {
            const Rgb c = unpack(copy_[size_t(yy) * size_t(pic_.width) + size_t(xx)]);
            return c.g / (std::max(c.r, c.b) + 0.01f);
        };
        const float least = std::max(1.12f, how_green(x, y) * 1.12f);  // a flash also makes the grass pale
        const auto grass = [&](int xx, int yy) {
            return xx >= 0 && yy >= 0 && xx < pic_.width && yy < pic_.height && how_green(xx, yy) > least;
        };
        for (const float far : {1.2f, 2.4f}) {
            const int dx = std::max(1, int(far * unit)), dy = std::max(1, int(far * unit * 0.5f));
            if ((grass(x - dx, y) && grass(x + dx, y)) || (grass(x, y - dy) && grass(x, y + dy))) return true;
        }
        return false;
    }

    // On the ground, where a kerb or a drawing laid on it makes a step of a few pixels: the ground goes on above and below.
    bool level(int x, int y, const V3& p) const {
        const int far = 4 * pic_.scale;
        for (const int yy : {y - far, y + far}) {
            if (yy < 0 || yy >= pic_.height || pic_.sprite[size_t(yy) * size_t(pic_.width) + size_t(x)]) return false;
            V3 q;
            if (place(x, yy, q) <= 0 || std::fabs(q.y - p.y) > 0.9f) return false;
        }
        return true;
    }

    // The light a window gives of itself: its panes, blue in both games, on a wall. Not as strong everywhere, but without
    // an edge between two rooms, which would cut a pane in two.
    Rgb shining(const Rgb& c, const V3& p, const V3& n) const {
        const float how = std::max(look_.night, look_.dusk * 0.6f), lum = luma(c);
        const float pane = step_up(0.05f, 0.16f, c.b - c.r) * step_up(0.2f, 0.45f, lum) * (1 - step_up(0.35f, 0.7f, std::fabs(n.y)));
        if (pane <= 0) return {};
        const float in = step_up(0.25f, 0.6f, rooms({p.x / 26, p.y / 20, p.z / 26}));
        return Rgb{1.0f, 0.76f + in * 0.06f, 0.40f + in * 0.06f} * (pane * how * (0.35f + 0.65f * in) * (0.55f + lum * 0.7f));
    }
    static float rooms(const V3& p) {
        const int x = floor_int(p.x), y = floor_int(p.y), z = floor_int(p.z);
        const float tx = step_up(0, 1, p.x - float(x)), ty = step_up(0, 1, p.y - float(y)), tz = step_up(0, 1, p.z - float(z));
        float sum = 0;
        for (int k = 0; k < 8; k++) {
            const int i = k & 1, j = k >> 1 & 1, l = k >> 2;
            const uint32_t room = uint32_t(x + i) * 73856093u ^ uint32_t(y + j) * 19349663u ^ uint32_t(z + l) * 83492791u;
            sum += chance(room) * (i ? tx : 1 - tx) * (j ? ty : 1 - ty) * (l ? tz : 1 - tz);
        }
        return sum;
    }
    Rgb lit(int x, int y) const { return smooth_at(wide_, x, y) * 2.6f; }
    // A row of the picture of `from`, not yet stretched across; then the pixel x of it.
    void light_row(const std::vector<Rgb>& from, int y, float much, std::vector<Rgb>& out) const {
        const float fy = (float(y) + 0.5f) / float(pic_.scale) - 0.5f, ty = fy - float(floor_int(fy));
        const Rgb* const above = &from[size_t(std::clamp(floor_int(fy), 0, gh_ - 1)) * size_t(gw_)];
        const Rgb* const below = &from[size_t(std::clamp(floor_int(fy) + 1, 0, gh_ - 1)) * size_t(gw_)];
        out.resize(size_t(gw_));
        for (size_t x = 0; x < out.size(); x++) out[x] = mix(above[x], below[x], ty) * much;
    }
    Rgb along(const std::vector<Rgb>& row, int x) const {
        const float fx = (float(x) + 0.5f) / float(pic_.scale) - 0.5f;
        const int x0 = floor_int(fx);
        return mix(row[size_t(std::clamp(x0, 0, gw_ - 1))], row[size_t(std::clamp(x0 + 1, 0, gw_ - 1))], fx - float(x0));
    }
    Rgb smooth_at(const std::vector<Rgb>& from, int x, int y) const {
        const float turn = 1.0f / float(pic_.scale), fx = (float(x) + 0.5f) * turn - 0.5f, fy = (float(y) + 0.5f) * turn - 0.5f;
        const int x0 = floor_int(fx), y0 = floor_int(fy);
        const float tx = fx - float(x0), ty = fy - float(y0);
        const auto v = [&](int i, int j) -> const Rgb& {
            return from[size_t(std::clamp(y0 + j, 0, gh_ - 1)) * size_t(gw_) + size_t(std::clamp(x0 + i, 0, gw_ - 1))];
        };
        return (v(0, 0) * (1 - tx) + v(1, 0) * tx) * (1 - ty) + (v(0, 1) * (1 - tx) + v(1, 1) * tx) * ty;
    }
    void blur(std::vector<Rgb>& what, std::vector<Rgb>& turn, int reach) const {  // a running mean each way
        turn.resize(what.size());
        const float part = 1.0f / float(2 * reach + 1);
        const size_t wide = size_t(gw_);
        for (int y = 0; y < gh_; y++) {
            const Rgb* const in = &what[size_t(y) * wide];
            Rgb* const out = &turn[size_t(y) * wide];
            Rgb sum;
            for (int k = -reach; k <= reach; k++) sum = sum + in[std::clamp(k, 0, gw_ - 1)];
            for (int k = 0; k < gw_; k++) {
                out[k] = sum * part;
                sum = sum + in[std::min(k + reach + 1, gw_ - 1)] + in[std::max(k - reach, 0)] * -1.0f;
            }
        }
        // Down: whole rows at a time, one after the other in memory.
        std::vector<Rgb> sums(wide);
        const auto row = [&](int y) { return &turn[size_t(std::clamp(y, 0, gh_ - 1)) * wide]; };
        for (int k = -reach; k <= reach; k++) {
            const Rgb* const in = row(k);
            for (size_t x = 0; x < wide; x++) sums[x] = sums[x] + in[x];
        }
        for (int y = 0; y < gh_; y++) {
            Rgb* const out = &what[size_t(y) * wide];
            const Rgb *const come = row(y + reach + 1), *const gone = row(y - reach);
            for (size_t x = 0; x < wide; x++) out[x] = sums[x] * part, sums[x] = sums[x] + come[x] + gone[x] * -1.0f;
        }
    }

    // The sky and what is beyond the town.
    // What is the same for every pixel of it: worked out once for a band.
    struct Far {
        float grey, dusk, night, storm, fog;
        Rgb evening, flash, mist;
    };
    Far far() const {
        return {std::max({look_.wetness(), look_.lying() * 0.6f, shadows() * 0.6f}) * 0.75f, look_.dusk * 0.75f, look_.night * 0.92f, 1 - look_.storm * 0.25f, look_.fog * 0.8f,
                mix(Rgb{1.05f, 0.62f, 0.42f}, Rgb{0.98f, 0.74f, 0.78f}, look_.dawn), Rgb{0.45f, 0.48f, 0.58f} * flash(), mist()};
    }
    static Rgb far_away(const Rgb& c, const Far& f) {
        const float lum = luma(c);
        Rgb out = mix(c, Rgb{0.72f, 0.77f, 0.84f} * (0.55f + lum * 0.5f), f.grey);
        if (f.dusk > 0) out = mix(out, f.evening * (0.35f + lum * 0.7f), f.dusk);
        if (f.night > 0) out = mix(out, Rgb{0.05f, 0.07f, 0.2f} + Rgb{0.1f, 0.13f, 0.26f} * lum, f.night);
        out = out * f.storm + f.flash;
        return f.fog > 0 ? mix(out, f.mist, f.fog) : out;
    }

    Rgb snowed(const Rgb& c, const V3& p, const V3& n, const Tracks& tracks_, bool lined, float& lies) const {
        const Pattern& cloud = Pattern::get();
        const float drift = cloud.at(p.x * 0.42f, p.z * 0.42f), grain = cloud.at(p.x * 3.1f + 40, p.z * 3.1f);
        const float need = 1 - look_.lying() * 0.95f;
        float cover = step_up(0.55f, 0.82f, n.y) * step_up(need - 0.22f, need + 0.12f, drift * 0.75f + grain * 0.25f);
        if (match_) {
            if (p.y > pitch_y_ + 0.5f) return c;  // a ball, a shoulder: only the pitch
            // On the grass or the earth only; the lines of the grass are painted red, as is done when it snows.
            const float line = lined ? step_up(0.34f, 0.5f, std::min(c.r, c.b)) : 0, grass = step_up(1.08f, 1.25f, c.g / (std::max(c.r, c.b) + 0.01f));
            cover *= std::max({line, grass, earth(c)});
            if (line > 0 && cover > 0) {
                lies = cover * 0.6f;
                return mix(mix(c, Rgb{0.93f, 0.95f, 1.0f}, cover * (1 - line)), Rgb{0.86f, 0.24f, 0.2f}, cover * line * 0.85f);
            }
        }
        if (cover <= 0) return c;
        const float trod = tracks_.at(p.x, p.z), lee = tracks_.at(p.x - 0.5f, p.z - 0.5f);
        cover *= 1 - trod * (match_ ? 0.6f : 0.35f);
        // The shadows painted on the ground stay; the wind left small hills, lit from one side.
        const float hills = cloud.at(p.x * 0.42f, p.z * 0.42f) - cloud.at(p.x * 0.42f - 0.8f, p.z * 0.42f - 0.8f) + (grain - cloud.at(p.x * 3.1f + 39, p.z * 3.1f - 1)) * 0.35f;
        const float shade = std::min(1.0f, (match_ ? 0.5f : 0.42f) + luma(c) * 1.15f) * (0.96f + hills * 0.55f) * (1 - trod * 0.24f) + (trod - lee) * 0.3f;
        Rgb white = mix(Rgb{0.62f, 0.75f, 1.0f}, Rgb{0.98f, 0.99f, 1.0f}, std::clamp((shade - 0.4f) * 1.7f, 0.0f, 1.0f)) * std::clamp(shade, 0.0f, 1.05f);
        // A grain that shines now and then.
        const float spark = chance(uint32_t(floor_int(p.x * 2.6f)) * 73856093u ^ uint32_t(floor_int(p.z * 2.6f)) * 19349663u);
        if (spark > 0.985f && trod < 0.2f) white = white * (1 + 0.5f * std::max(0.0f, std::sin(time_ * 0.06f + spark * 9000)));
        lies = cover;
        return mix(c, white, cover);
    }

    // A pitch of beaten earth: orange or brown, and not as bright as a flame.
    static float earth(const Rgb& c) {
        return step_up(0.95f, 1.15f, c.r / (c.g + 0.01f)) * step_up(1.6f, 2.2f, c.g / (c.b + 0.01f)) * (1 - step_up(0.84f, 0.95f, c.r));
    }
    // The grass or the earth and its lines, in the scene of a technique: not a player, a flame, the stands.
    bool on_pitch(const Rgb& c, const V3& p, const V3& n, bool lined) const {
        if (n.y < 0.7f || std::fabs(p.y - pitch_y_) > 0.6f) return false;
        return c.g > 1.08f * (std::max(c.r, c.b) + 0.01f) || earth(c) > 0.5f || (lined && std::min(c.r, c.b) > 0.34f);
    }
    // What the techniques left on the ground at `p`. `own`: the light it gives by itself, whatever the hour.
    Rgb marked(Rgb c, const V3& p, Rgb& own, float& lies) const {
        const Pattern& cloud = Pattern::get();
        for (int k = 0; k < look_.marks.count; k++) {
            const ground::Mark& m = look_.marks.of[size_t(k)];
            const float ox = p.x - m.x, oz = p.z - m.z, along = ox * m.dx + oz * m.dz, across = oz * m.dx - ox * m.dz;
            const float beyond = along - std::clamp(along, 0.0f, m.length), far = std::sqrt(beyond * beyond + across * across) / (m.width * m.grown);
            if (far > 1.7f) continue;
            const float rough = cloud.at(p.x * 0.55f + m.seed, p.z * 0.55f), fine = cloud.at(p.x * 2.3f + m.seed, p.z * 2.3f + 50);
            const float edge = far + (rough - 0.5f) * 0.9f + (fine - 0.5f) * 0.3f, cover = (1 - step_up(0.6f, 1.0f, edge)) * m.left;
            const float around = (1 - step_up(0.8f, 1.35f, edge)) * m.left, lum = luma(c);
            if (m.kind == 1) {  // burnt grass, embers, then flames that go up
                c = mix(c, c * Rgb{1.0f, 0.7f, 0.36f}, around * 0.75f);
                c = mix(c, Rgb{0.10f, 0.085f, 0.07f} * (0.5f + fine) + c * 0.2f, cover * 0.86f);
                lies *= 1 - around;
                if (m.strong <= 0) continue;
                const float vein = 1 - std::fabs(cloud.at(p.x * 1.1f + m.seed, p.z * 1.1f + time_ * 0.004f) * 2 - 1);
                own = own + Rgb{1.0f, 0.36f, 0.06f} * (step_up(0.8f, 1.0f, vein) * cover * m.strong * (0.75f + 0.25f * std::sin(time_ * 0.13f + rough * 20)));
                const float tongue = cloud.at(p.x * 0.8f + m.seed, p.z * 0.42f + time_ * 0.11f) * 0.75f + cloud.at(p.x * 1.9f, p.z * 0.9f + time_ * 0.19f) * 0.25f;
                const float flame = step_up(0.52f, 0.74f, tongue + (around - 1) * 0.35f) * std::min(1.0f, around * 2) * m.strong;
                c = c * (1 - flame * 0.9f);
                own = own + mix(Rgb{0.92f, 0.2f, 0.02f}, Rgb{1.0f, 0.82f, 0.28f}, step_up(0.55f, 0.95f, flame)) * flame;
            } else if (m.kind == 2) {  // ice: its cracks, its shine
                const float crack = 1 - step_up(0.0f, 0.07f, std::fabs(cloud.at(p.x * 0.7f + m.seed + 20, p.z * 0.7f) - 0.5f));
                const float sheen = cloud.at((p.x + p.z) * 0.35f + m.seed, (p.x - p.z) * 0.12f);
                Rgb ice = mix(Rgb{0.42f, 0.70f, 0.92f}, Rgb{0.86f, 0.96f, 1.0f}, std::clamp(sheen * 1.3f - 0.25f + (lum - 0.45f) * 0.8f, 0.0f, 1.0f));
                ice = mix(ice, Rgb{0.95f, 0.99f, 1.0f}, crack * 0.8f);
                c = mix(c, mix(c, Rgb{0.88f, 0.95f, 1.0f}, 0.6f), (around - cover) * 0.8f * step_up(0.45f, 0.6f, fine));  // frosted blades
                c = mix(c, ice, cover * 0.88f);
                const float spark = chance(uint32_t(floor_int(p.x * 2.2f)) * 73856093u ^ uint32_t(floor_int(p.z * 2.2f)) * 19349663u);
                const float turn = std::max(0.0f, std::sin(time_ * 0.09f + spark * 9000));
                if (spark > 0.93f) own = own + Rgb{0.8f, 0.95f, 1.0f} * (turn * turn * cover * (0.25f + 0.75f * m.strong));
                const float mist = cloud.at(p.x * 0.28f + time_ * 0.012f, p.z * 0.28f - time_ * 0.008f);
                c = mix(c, Rgb{0.9f, 0.96f, 1.0f}, around * m.strong * step_up(0.45f, 0.8f, mist) * 0.6f);
            } else {  // torn turf: earth in strips along the shot, dust that spreads
                const float strip = cloud.at(along * 0.16f + m.seed, across * 1.3f + m.seed);
                const float bare = step_up(0.32f, 0.6f, cover * (0.35f + strip * 0.9f)) * m.left;
                c = mix(c, c * Rgb{0.78f, 0.74f, 0.6f}, around * 0.6f);
                c = mix(c, Rgb{0.46f, 0.31f, 0.18f} * (0.55f + fine * 0.8f), bare * 0.85f);
                const float puff = step_up(0.4f, 0.75f, cloud.at(p.x * 0.5f - time_ * 0.02f, p.z * 0.5f + time_ * 0.03f) + (around - 0.6f) * 0.3f);
                c = mix(c, Rgb{0.80f, 0.73f, 0.58f}, puff * std::min(1.0f, around * 1.5f) * m.strong * 0.7f);
            }
        }
        return c;
    }

    Rgb wet_field(const Rgb& c, const V3& p) const {
        const Pattern& cloud = Pattern::get();
        const float hollow = cloud.at(p.x * 0.30f + 90, p.z * 0.30f + 17);
        const float puddle = step_up(0.58f, 0.60f, hollow), rim = step_up(0.52f, 0.58f, hollow) * (1 - puddle);
        const float ripple = cloud.at(p.x * 1.4f + time_ * 0.11f, p.z * 1.4f - time_ * 0.07f) + cloud.at(p.x * 1.4f - time_ * 0.09f, p.z * 1.4f + time_ * 0.1f) - 1;
        const Rgb soaked = mix(c, c * c * 0.4f + c * 0.5f, look_.wetness() * 0.8f) * (1 - look_.wetness() * rim * 0.3f);
        return mix(soaked, clouds_ * (0.9f + ripple * 0.35f), look_.wetness() * (0.05f + puddle * 0.42f));
    }
    // What is worked out once for a square of pixels of a band, not for each of them.
    template <class T>
    struct Squares {
        int side;
        std::vector<std::pair<int, T>> row;  // the row of squares each is of
        Squares(int side_, int width) : side(std::max(1, side_)), row(size_t(width / side + 1), {-1, T{}}) {}
        template <class Same, class Make>
        const T& at(int x, int y, Same&& same, Make&& make) {
            auto& [of, value] = row[size_t(x / side)];
            if (of != y / side || !same(value)) of = y / side, value = make();
            return value;
        }
    };
    struct Side {
        V3 n;
        float w = 0;
        bool faces = false;
    };
    struct Air {
        float w = -1, kind = 0, thick = 0;
        Rgb around, on, halo;
    };
    struct Mirrors {
        Squares<std::pair<Rgb, float>> faint, puddle;  // what is mirrored, and how flat the sight of it is
    };
    Rgb wet(const Rgb& c, const V3& p, const V3& n, float w, int x, int y, Mirrors& mirrors) const {
        const float flat = step_up(0.8f, 0.96f, n.y);
        const Rgb soaked = mix(c, c * c * 0.35f + c * 0.55f, look_.wetness() * (0.45f + 0.55f * flat));
        if (flat <= 0) return soaked;
        const Pattern& cloud = Pattern::get();
        const float hollow = cloud.at(p.x * 0.30f + 90, p.z * 0.30f + 17);
        const float grass = match_ ? 0 : step_up(0.03f, 0.14f, c.g - std::max(c.r, c.b));  // it drinks the water
        const float puddle = flat * step_up(0.56f, 0.68f, hollow) * (match_ ? 0.6f : 1 - grass * 0.55f) * step_up(0, 0.8f, look_.wetness());
        const float shine = 0.22f * flat * std::min(1.0f, look_.wetness() * 2) + 0.5f * puddle;
        const float clouds = puddle > 0.1f ? 0 : eased(1);
        const auto mirrored = [&]() -> std::pair<Rgb, float> {
            const V3 sight = light::unit(p - eye_);
            const auto [a, b] = waves(p);
            const Rgb beyond = clouds >= 1 ? clouds_ : mix(seen_along(p, {sight.x + a * 0.02f, -sight.y, sight.z + b * 0.02f}, w), clouds_, clouds);
            Rgb who;
            const float much = stood_over(x, y, p, a, who);
            return {much > 0 ? mix(beyond, who, much) : beyond, 1 - std::fabs(sight.y)};
        };
        const auto& [seen, lean] = (puddle > 0.1f ? mirrors.puddle : mirrors.faint).at(x, y, [](const auto&) { return true; }, mirrored);
        return mix(soaked, seen, std::min(0.85f, shine * (0.55f + 0.9f * lean)));
    }
    // The character who stands at the edge of this place of the wet ground, upside down: the picture as far above the feet.
    // How much of it there is: less and less further from the feet.
    float stood_over(int x, int y, const V3& p, float ripple, Rgb& out) const {
        if (match_) return 0;
        const int s = pic_.scale, across = std::clamp(x + int(ripple * 0.8f * float(s)), 0, pic_.width - 1);
        if (!folk_[size_t(across)]) return 0;
        for (int k = 1; k < 25; k++) {
            const int feet = y - k * s, there = y - (2 * k + 1) * s;
            if (there < 0) return 0;
            if (!pic_.sprite[size_t(feet) * size_t(pic_.width) + size_t(across)]) continue;
            V3 q;
            const size_t at = size_t(there) * size_t(pic_.width) + size_t(across);
            if (place(across, feet, q) <= 0 || std::fabs(q.y - p.y) > 5 || !pic_.sprite[at]) return 0;
            out = unpack(copy_[at]);
            return 1 - float(k) / 25;
        }
        return 0;
    }
    // The slope of the water, that moves: long and smooth waves, or what is mirrored would be torn to pieces.
    std::array<float, 2> waves(const V3& p) const {
        const float t = time_;
        return {0.6f * std::sin(p.x * 0.42f + p.z * 0.63f + t * 0.055f) + 0.4f * std::sin(p.z * 0.95f - p.x * 0.31f - t * 0.083f),
                0.6f * std::sin(p.x * 0.58f - p.z * 0.37f + t * 0.060f) + 0.4f * std::sin(p.x * 0.83f + p.z * 0.51f - t * 0.071f)};
    }
    // The clouds in the water. Darker where the game painted the night or the dusk itself: no tint of ours comes over them there.
    Rgb mirrored_clouds() const {
        return Rgb{0.60f, 0.67f, 0.76f} * (1 - look_.night * (match_ ? 0.6f : 0.35f)) * mix(mix({1, 1, 1}, {1.0f, 0.82f, 0.70f}, look_.own_dusk), {0.34f, 0.42f, 0.52f}, look_.own_night);
    }
    // What a puddle shows: the picture where the way up from it meets something, else the clouds.
    Rgb seen_along(const V3& from, const V3& way, float w) const {
        const Rgb& clouds = clouds_;
        float length = 1.0f + w / unit_ * 0.004f;
        // project() of a point of the way: what changes along it is worked out once.
        float start[4], step[4];
        for (int k = 0; k < 4; k++) {
            start[k] = from.x * to_clip_[k] + from.y * to_clip_[4 + k] + from.z * to_clip_[8 + k] + to_clip_[12 + k];
            step[k] = way.x * to_clip_[k] + way.y * to_clip_[4 + k] + way.z * to_clip_[8 + k];
        }
        const float half_w = float(pic_.width) * 0.5f, half_h = float(pic_.height) * 0.5f, across = float(pic_.height) / 1.5f;
        const auto point = [&](float at, float& x, float& y) {
            const float cw = start[3] + step[3] * at;
            if (cw < 2 * unit_) return 0.0f;
            const float k = 1 / cw;
            x = half_w + (start[0] + step[0] * at) * k * across, y = (1 - (start[1] + step[1] * at) * k) * half_h;
            return cw;
        };
        const float cell = 1 / float(pic_.scale), edge_x = float(pic_.width), edge_y = float(pic_.height);
        for (int k = 0; k < 22; k++, length *= 1.17f) {
            float x, y;
            const float qw = point(length, x, y);
            if (qw <= 0 || !(x >= 0 && y >= 0 && x < edge_x && y < edge_y)) break;
            const auto& [tw, high] = coarse_[size_t(std::min(int(y * cell), gh_ - 1)) * size_t(gw_) + size_t(std::min(int(x * cell), gw_ - 1))];
            if (tw <= 0) continue;
            if (qw > tw && qw - tw < (2.5f + length * 0.5f) * unit_) {
                if (high < from.y + 0.6f) continue;
                // Between the last point before it and this one.
                int ix = int(x), iy = int(y);
                float before = length / 1.17f, after = length, behind = qw - tw;
                for (int turn = 0; turn < 5; turn++) {
                    const float middle = (before + after) * 0.5f;
                    float mx = 0, my = 0;
                    const float mw = point(middle, mx, my);
                    const int jx = std::clamp(floor_int(mx), 0, pic_.width - 1), jy = std::clamp(floor_int(my), 0, pic_.height - 1);
                    const float hw = far_at(jx, jy);
                    if (hw > 0 && mw > hw) after = middle, ix = jx, iy = jy, behind = mw - hw;
                    else before = middle;
                }
                if (behind > (0.7f + after * 0.03f) * unit_) continue;  // it goes by behind it, without meeting it
                if (!match_ && pic_.sprite[size_t(iy) * size_t(pic_.width) + size_t(ix)]) continue;  // leans back as the view does: stood_over
                return mix(unpack(copy_[size_t(iy) * size_t(pic_.width) + size_t(ix)]), clouds, std::min(0.7f, after / 60));
            }
        }
        return clouds;
    }
    float project(const V3& p, float& x, float& y) const {
        float c[4];
        for (int k = 0; k < 4; k++) c[k] = p.x * to_clip_[k] + p.y * to_clip_[4 + k] + p.z * to_clip_[8 + k] + to_clip_[12 + k];
        if (c[3] < 2 * unit_) return 0;
        x = float(pic_.width) * 0.5f + c[0] / c[3] * float(pic_.height) / 1.5f;
        y = (1 - c[1] / c[3]) * 0.5f * float(pic_.height);
        return c[3];
    }

    // One of many things falling in a box around the focus, that comes in on one side when it leaves by the other.
    V3 falling(uint32_t which, float speed, float sway, float box, float wind = 0.045f) const {
        const float phase = chance(which * 5 + 3) * 6.2831853f, gust = time_ * 0.017f + phase;
        const V3 at{chance(which * 5) * box + std::sin(gust) * sway + time_ * wind, chance(which * 5 + 1) * box - time_ * speed, chance(which * 5 + 2) * box + std::cos(gust * 0.8f) * sway};
        const auto wrap = [&](float v, float middle) {
            const float d = (v - middle) / box;
            return middle + (d - float(floor_int(d)) - 0.5f) * box;
        };
        const V3 middle = focus_ + (eye_ - focus_) * 0.42f;
        return {wrap(at.x, middle.x), wrap(at.y, middle.y), wrap(at.z, middle.z)};
    }
    Rgb air() const {
        const Rgb hour = mix(mix(Rgb{1, 1, 1}, mix(Rgb{1.0f, 0.86f, 0.74f}, Rgb{0.96f, 0.90f, 0.95f}, look_.dawn), look_.dusk), match_ ? Rgb{0.92f, 0.95f, 1.0f} : Rgb{0.62f, 0.70f, 0.95f}, look_.night);
        return hour * mix({1, 1, 1}, {1.0f, 0.68f, 0.79f}, look_.petals);
    }
    Rgb air_light(int x, int y) const { return dark() && !match_ ? air() + lit(x, y) : air(); }
    void blend(int x, int y, const Rgb& with, float much) {
        const size_t at = size_t(y) * size_t(pic_.width) + size_t(x);
        if (!pic_.alpha[at]) return;
        pic_.color[at] = pack(mix(unpack(pic_.color[at]), with, much), 0.5f);
    }
    bool hidden(int x, int y, float w) const {
        const float tw = far_at(x, y);
        return tw > 0 && tw < w;
    }

    // Everything in the air of this picture, on the screen: worked out once, drawn by rows.
    struct Falling {
        float x, y, w, x1, y1, r, solid;
        Rgb color;
    };
    std::vector<Falling> flakes_, drops_, rings_;
    // Where a drop lands in a town: on the first thing the picture shows below it, a roof or the ground.
    struct Landing {
        V3 p;
        float x, y, across, down, solid, age;  // on the picture: the middle, the two half widths of the ring
        uint32_t which;
    };
    std::vector<Landing> landings_;
    bool landing(uint32_t k, Landing& l) const {
        const float turn = time_ / 16 + chance(k * 5 + 61);
        const uint32_t which = (k * 7919u + uint32_t(floor_int(turn)) * 104729u) & 0xFFFFFFu;
        const float box = reach_ * 1.25f;
        const auto near = [&](float v, float middle) {
            const float d = (v - middle) / box;
            return middle + (d - float(floor_int(d)) - 0.5f) * box;
        };
        V3 q{near(chance(which) * box, focus_.x), 0, near(chance(which + 1) * box, focus_.z)};
        float w = 0, x = 0, y = 0;
        const auto under = [&](float high) {  // 1: behind what is seen there; 0: before it; -1: out of the picture
            q.y = high, w = project(q, x, y);
            if (w <= 0 || !(x >= 0 && y >= 0 && x < float(pic_.width) && y < float(pic_.height))) return -1;
            const float seen = far_at(int(x), int(y));
            return seen > 0 && w > seen ? 1 : 0;
        };
        constexpr float kStep = 5;
        float high = focus_.y + 50;  // what the middle shows may be a roof, far above the street
        int k_ = 0;
        while (k_ < 36 && under(high) != 1) high -= kStep, k_++;
        if (k_ == 36 || k_ == 0) return false;
        float above = high + kStep, below = high;
        for (int half = 0; half < 6; half++) {
            const float middle = (above + below) * 0.5f;
            (under(middle) == 1 ? below : above) = middle;
        }
        if (under(above) < 0) return false;
        const int px = int(x), py = int(y);
        V3 n;
        if (pic_.sprite[size_t(py) * size_t(pic_.width) + size_t(px)] || place(px, py, l.p) <= 0 || light::length(l.p - q) > 1.5f || !facing(px, py, l.p, n) || n.y < 0.8f) return false;
        l.age = turn - float(floor_int(turn)), l.which = which;
        const float pool = step_up(0.56f, 0.68f, Pattern::get().at(l.p.x * 0.30f + 90, l.p.z * 0.30f + 17)), r = 0.25f + l.age * (0.6f + 0.8f * pool);  // as in wet()
        float ax = 0, ay = 0, bx = 0, by = 0;
        l.x = x, l.y = y;
        if (project(l.p + V3{r, 0, 0}, ax, ay) <= 0 || project(l.p + V3{0, 0, r}, bx, by) <= 0) return false;
        l.across = std::fabs(ax - x), l.down = std::max(1.0f, std::fabs(by - y)), l.solid = (1 - l.age) * (0.2f + 0.3f * pool);
        return l.across >= 1 && l.across < float(pic_.width) * 0.05f;
    }
    // A ring that opens, and three drops that jump out of it.
    void land(const Landing& l, int from, int to) {
        const Rgb color = air_light(int(l.x), int(l.y)) + (burning() > 0 ? lamplight(l.p, nullptr) : Rgb{});
        const float wide = std::max(1.0f, float(pic_.scale) * 0.4f);
        for (int y = std::max(from, int(l.y - l.down - 1)), y1 = std::min(to - 1, int(l.y + l.down) + 1); y <= y1; y++) {
            for (int x = std::max(0, int(l.x - l.across - 1)), x1 = std::min(pic_.width - 1, int(l.x + l.across) + 1); x <= x1; x++) {
                const float dx = (float(x) + 0.5f - l.x) / l.across, dy = (float(y) + 0.5f - l.y) / l.down, off = std::hypot(dx, dy);
                const float in = 1 - std::fabs(off - 1) * l.across / wide;
                V3 p;
                if (in <= 0 || pic_.sprite[size_t(y) * size_t(pic_.width) + size_t(x)] || place(x, y, p) <= 0 || std::fabs(p.y - l.p.y) > 1.2f) continue;
                blend(x, y, color, in * l.solid);
            }
        }
        if (l.age > 0.7f) return;
        const float t = l.age / 0.7f;
        for (uint32_t k = 0; k < 3; k++) {
            const float way = (chance(l.which + 11 + k) + float(k)) * 2.0943951f, far = t * (0.7f + chance(l.which + 17 + k) * 0.8f);
            float x = 0, y = 0;
            const float w = project(l.p + V3{std::cos(way) * far, t * (1 - t) * (5 + 3 * chance(l.which + 23 + k)), std::sin(way) * far}, x, y);
            if (w <= 0 || !(x >= 0 && y >= 0 && x < float(pic_.width) && y < float(pic_.height))) continue;
            const int size = std::clamp(int(0.22f * zoom_ / w), 1, (pic_.scale + 1) / 2), x0 = int(x), y0 = int(y);
            if (hidden(x0, y0, w - 0.5f * unit_)) continue;
            for (int j = std::max(from, y0); j < std::min({to, y0 + size, pic_.height}); j++)
                for (int i = x0; i < std::min(x0 + size, pic_.width); i++) blend(i, j, color, 0.75f * (1 - t * 0.6f));
        }
    }
    void rings(int from, int to) {
        const uint32_t ground = depth_at(0.9f);
        for (const Falling& f : rings_) {
            const float high = f.r * 0.6f;
            const int x0 = std::max(0, int(f.x - f.r)), x1 = std::min(pic_.width - 1, int(f.x + f.r) + 1);
            for (int y = std::max(from, int(f.y - high)), y1 = std::min(to - 1, int(f.y + high) + 1); y <= y1; y++) {
                for (int x = x0; x <= x1; x++) {
                    if (pic_.depth[size_t(y) * size_t(pic_.width) + size_t(x)] < ground) continue;
                    const float d = std::hypot((float(x) + 0.5f - f.x), (float(y) + 0.5f - f.y) / 0.6f) - f.r + float(pic_.scale) * 0.5f;
                    const float in = 1 - std::fabs(d) / (float(pic_.scale) * 0.5f);
                    if (in > 0) blend(x, y, Rgb{0.86f, 0.92f, 1.0f}, in * f.solid);
                }
            }
        }
    }
    void scatter() {
        flakes_.clear(), drops_.clear(), landings_.clear();
        for (int k = 0, count = landings_wanted(); k < count; k++) {
            if (Landing l; landing(uint32_t(k), l)) landings_.push_back(l);
        }
        const auto on_screen = [&](float x, float y) { return x >= 0 && y >= 0 && x < float(pic_.width) && y < float(pic_.height); };
        for (int k = 0, count = flakes_wanted(); k < count; k++) {
            const float weight = chance(uint32_t(k) + 900001u), fluttering = this->fluttering(uint32_t(k)), carried = this->carried(uint32_t(k));
            const bool leaf = float(k) < look_.leaves * kLeaves;  // the first ones: no more of them when it snows too
            Falling f{};
            f.w = project(leaf ? falling(uint32_t(k), 0.10f + weight * 0.10f, 6, reach_ * 1.25f, -0.22f)
                               : falling(uint32_t(k), (0.16f + weight * 0.14f) * (1 - fluttering * 0.35f) + carried * 0.22f, 2.5f + fluttering * 4, reach_ * 1.25f, 0.045f - carried * 0.95f), f.x, f.y);
            if (f.w < 6 * unit_ || !on_screen(f.x, f.y) || hidden(int(f.x), int(f.y), f.w)) continue;
            f.r = std::clamp((0.13f + weight * 0.22f) * (1 + look_.petals) * (leaf ? 2.6f : 1.0f) * zoom_ / f.w, 0.6f, float(pic_.height) * (leaf ? 0.02f : 0.014f));
            f.solid = (0.5f + weight * 0.45f) * step_up(6, 40, f.w / unit_);
            if (leaf) f.solid = 0.95f * step_up(6, 40, f.w / unit_);
            f.w = 0;
            if (leaf) turning(uint32_t(k), f);
            if (!leaf && carried > 0) {  // drawn out along its way
                float x = 0, y = 0;
                const V3 next = falling(uint32_t(k), 0.38f + weight * 0.14f, 2.5f, reach_ * 1.25f, -0.905f) + V3{-1.8f, -0.8f - weight * 0.3f, 0};
                if (project(next, x, y) > 0) blown_by(f, std::atan2(y - f.y, x - f.x));
            }
            flakes_.push_back(f);
        }
        for (int k = 0, count = drops_wanted(); k < count; k++) {
            const float blown = this->blown(uint32_t(k));
            const V3 p = falling(uint32_t(k) + 50000u, 2.6f, 0, reach_ * 1.25f, 0.045f - blown);
            Falling f{};
            f.w = project(p, f.x, f.y);
            if (f.w < 12 * unit_ || !on_screen(f.x, f.y) || project(p + V3{0.35f + blown * 2.5f, 6.5f, 0}, f.x1, f.y1) <= 0 || hidden(int(f.x), int(f.y), f.w)) continue;
            f.r = std::max(1.0f, 0.10f * zoom_ / f.w);
            f.solid = 0.42f * step_up(12, 60, f.w / unit_);
            if (burning() > 0) f.color = lamplight(p, nullptr);
            drops_.push_back(f);
        }
    }
    // A leaf turns as it goes: its way on the screen, how narrow it is seen, its color (`w`, 0 for a flake).
    void turning(uint32_t k, Falling& f) const {
        const float phase = chance(k + 830001u) * 6.2831853f, turn = time_ * (0.03f + chance(k + 840001u) * 0.03f) + phase;
        f.x1 = turn, f.y1 = 1 + 2.6f * std::fabs(std::sin(turn * 1.7f + phase)), f.w = 0.01f + chance(k + 850001u);
    }
    // A flake of a blizzard is longer than wide; `w` below 0.
    static void blown_by(Falling& f, float way) { f.r *= 2.1f, f.x1 = way, f.y1 = 2.6f, f.w = -1; }
    void flakes(int from, int to) {
        for (const Falling& f : flakes_) {
            const int x0 = std::max(0, floor_int(f.x - f.r)), x1 = std::min(pic_.width - 1, floor_int(f.x + f.r) + 1);
            const int y0 = std::max(from, floor_int(f.y - f.r)), y1 = std::min(to - 1, floor_int(f.y + f.r) + 1);
            if (y0 > y1) continue;
            const Rgb white = air_light(int(f.x), int(f.y)) * (f.w > 0 ? leaf_color(f.w) : Rgb{1, 1, 1});
            const float ux = std::cos(f.x1), uy = std::sin(f.x1), narrow = f.w != 0 ? f.y1 : 1.0f;
            for (int j = y0; j <= y1; j++) {
                for (int i = x0; i <= x1; i++) {
                    const float ox = float(i) + 0.5f - f.x, oy = float(j) + 0.5f - f.y;
                    const float d = f.w != 0 ? std::hypot(ox * ux + oy * uy, (oy * ux - ox * uy) * narrow) : std::hypot(ox, oy);
                    const float in = std::clamp((f.r + 0.5f - d) / std::max(1.0f, f.r * 0.6f), 0.0f, 1.0f);
                    if (in > 0) blend(i, j, white, in * f.solid);
                }
            }
        }
    }
    void drops(int from, int to) {
        for (const Falling& f : drops_) {
            if (std::max(f.y, f.y1) < float(from) || std::min(f.y, f.y1) >= float(to)) continue;
            const Rgb gray = (air_light(int(f.x), int(f.y)) + f.color) * Rgb{0.84f, 0.9f, 1.0f};
            const float length = std::max(1.0f, std::fabs(f.y1 - f.y)), way = f.y1 < f.y ? -1.0f : 1.0f;
            for (float t = 0; t <= length; t++) {
                const int x = floor_int(f.x + (f.x1 - f.x) * t / length), y = floor_int(f.y + way * t);
                if (y < from || y >= to) continue;
                for (int i = 0; i < int(f.r); i++)
                    if (x + i >= 0 && x + i < pic_.width) blend(x + i, y, gray, f.solid * (1 - t / length * 0.8f));
            }
        }
    }
};

}  // namespace ntr::sky
