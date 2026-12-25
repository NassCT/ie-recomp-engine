// Rounder 3D models (experiment, off: NTR_SMOOTH_MODELS=1; docs/graphics/SMOOTH-3D.md).
//
// The DS draws its characters with few polygons: a head has some eight sides, an arm four or five. Each polygon of a
// model is cut here into up to 16 (32 for one of four sides), whose new corners lie on a curved surface that goes through the
// corners of the game and follows the way the surface turns around them ("curved PN triangles", Vlachos et al. 2001).
// The corners of the game do not move, the texture and the colors neither.
//
//   - two polygons share a corner when it is at the same place in space, whatever list or texture they came with;
//   - each side of a polygon is curved once, for all the polygons that have it: no gap can open between them;
//   - where the surface turns more than kCrease (a box, a goal post, a collar), it stays a sharp side;
//   - what is flat stays flat, to the pixel;
//   - what the game put on a surface (a seam, a ridge) stays seen on it, though it bulges (the depth, in cut()).
//
// Nothing here is seen by the game: the list it can read back is not changed (gpu3d.cpp, smooth_list).
#pragma once

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <vector>

namespace ntr::smooth {

struct Vec {
    double x = 0, y = 0, z = 0;
    Vec operator+(const Vec& o) const { return {x + o.x, y + o.y, z + o.z}; }
    Vec operator-(const Vec& o) const { return {x - o.x, y - o.y, z - o.z}; }
    Vec operator*(double k) const { return {x * k, y * k, z * k}; }
};
inline double dot(const Vec& a, const Vec& b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
inline Vec cross(const Vec& a, const Vec& b) { return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x}; }
inline double length(const Vec& a) { return std::sqrt(dot(a, a)); }
inline Vec unit(const Vec& a) {
    const double l = length(a);
    return l > 0 ? a * (1 / l) : Vec{};
}

// A corner as the game sent it, before culling and clipping.
struct Corner {
    int32_t clip[4];
    float rgb[3];
    float u, v;
};
struct Poly {
    uint32_t first = 0;  // in Frame::corners
    uint32_t attr = 0, teximage = 0, palette = 0;
    int32_t vp[4] = {};
    uint32_t proj = 0;  // in Frame::projs
    uint8_t count = 0;
};
// The polygons of a 3D frame, and the projections (4x4, 20.12, row vectors) they went through.
struct Frame {
    std::vector<Corner> corners;
    std::vector<Poly> polys;
    std::vector<std::array<int32_t, 16>> projs;
    void clear() { corners.clear(), polys.clear(), projs.clear(); }
};

constexpr int kCut = 4;  // pieces a side is cut into, at most
constexpr double kSeen = 0.5;  // pixels: a side that would bend by less on the screen stays straight
constexpr double kFine = 2.0;  // from here on it is cut in kCut, under it in 2: the same error
constexpr double kLongest = 8 * 4096;  // a longer side is a building's, not a character's (some 14 high) or a ball's: straight
constexpr double kPi = 3.14159265358979323846;
constexpr double kCrease = 50.0;  // degrees between two polygons from which their side stays sharp

struct Matrix {
    double m[16];
};

inline bool invert(const std::array<int32_t, 16>& in, Matrix& out) {
    double a[4][8];
    double largest = 0;
    for (int r = 0; r < 4; r++) {
        for (int c = 0; c < 4; c++) a[r][c] = in[size_t(r * 4 + c)] / 4096.0, a[r][c + 4] = r == c, largest = std::max(largest, std::fabs(a[r][c]));
    }
    for (int c = 0; c < 4; c++) {
        int best = c;
        for (int r = c + 1; r < 4; r++) {
            if (std::fabs(a[r][c]) > std::fabs(a[best][c])) best = r;
        }
        if (std::fabs(a[best][c]) < 1e-9 * largest || largest == 0) return false;
        for (int k = 0; k < 8; k++) std::swap(a[c][k], a[best][k]);
        const double d = a[c][c];
        for (int k = 0; k < 8; k++) a[c][k] /= d;
        for (int r = 0; r < 4; r++) {
            if (r == c) continue;
            const double f = a[r][c];
            for (int k = 0; k < 8; k++) a[r][k] -= f * a[c][k];
        }
    }
    for (int r = 0; r < 4; r++) {
        for (int c = 0; c < 4; c++) out.m[r * 4 + c] = a[r][c + 4];
    }
    return true;
}

// Numbers found again by a key, without an allocation per entry: a frame has thousands, sixty times a second.
class Lookup {
public:
    void start(size_t most) {
        size_t size = 64;
        while (size < most * 2) size *= 2;
        heads_.assign(size, ~0u), keys_.clear(), next_.clear();
        keys_.reserve(most), next_.reserve(most);
    }
    // The entries are numbered as they come. `test(i)`: whether entry `i`, which has that key, is the one.
    template <class Test>
    uint32_t find(uint64_t key, Test&& test) const {
        for (uint32_t i = heads_[slot(key)]; i != ~0u; i = next_[i]) {
            if (keys_[i] == key && test(i)) return i;
        }
        return ~0u;
    }
    uint32_t add(uint64_t key) {
        uint32_t& head = heads_[slot(key)];
        keys_.push_back(key), next_.push_back(head);
        return head = uint32_t(keys_.size() - 1);
    }

private:
    std::vector<uint32_t> heads_, next_;
    std::vector<uint64_t> keys_;
    size_t slot(uint64_t key) const { return size_t((key * 0x9E3779B97F4A7C15u) >> 32) & (heads_.size() - 1); }
};

class Smoother {
public:
    // The pieces of polygon `i` of the frame given to prepare(), three corners each; false: it stays as it is.
    struct Piece {
        Corner corner[3];
    };

    // `height`: of the picture, in its own pixels.
    void prepare(const Frame& frame, int height) {
        f_ = &frame;
        half_height_ = height * 0.5;
        faces_.clear(), points_.clear(), edges_.clear();
        first_face_.assign(frame.polys.size() + 1, 0);
        for (size_t start = 0; start < frame.projs.size(); start++) prepare_projection(uint32_t(start));
        const auto before = [](const Face& a, const Face& b) { return a.poly < b.poly; };
        if (!std::is_sorted(faces_.begin(), faces_.end(), before)) std::stable_sort(faces_.begin(), faces_.end(), before);
        for (const Face& t : faces_) first_face_[t.poly + 1]++;
        for (size_t i = 1; i < first_face_.size(); i++) first_face_[i] += first_face_[i - 1];
        seen_of_ = nullptr;
        find_normals();
        curve_edges();
    }

    // Polygon `i` has a curved side in common with one of `shown`: its own pieces may turn to the viewer.
    bool beside(size_t i, const std::vector<bool>& shown) {
        if (seen_of_ != &shown) {
            seen_of_ = &shown;
            seen_.assign(edges_.size(), false);
            for (const Face& t : faces_) {
                if (!shown[t.poly]) continue;
                for (uint32_t e : t.edge) seen_[e] = seen_[e] || edges_[e].cut > 1;
            }
        }
        for (uint32_t k = first_face_[i]; k < first_face_[i + 1]; k++) {
            for (uint32_t e : faces_[k].edge) {
                if (seen_[e]) return true;
            }
        }
        return false;
    }

    bool pieces(size_t i, std::vector<Piece>& out) const {
        const uint32_t from = first_face_[i], to = first_face_[i + 1];
        bool curved = false;
        for (uint32_t k = from; k < to; k++) curved |= faces_[k].cut > 1;
        if (!curved) return false;
        for (uint32_t k = from; k < to; k++) cut(faces_[k], out);
        return true;
    }

private:
    struct Face {
        uint32_t poly = 0;
        uint32_t corner[3];  // in Frame::corners
        uint32_t point[3];   // in points_
        Vec normal;          // of its plane, unit
        double angle[3];     // at each corner
        Vec at[3];           // the normal of the surface at each corner, for this face
        uint32_t edge[3];    // corner k to k + 1, in edges_
        uint32_t proj = 0;
        int cut = 1;  // pieces of its sides: the most any of them needs
    };
    struct Edge {
        uint32_t a = 0, b = 0;  // points, a < b
        Vec near_a, near_b;     // the control points of the curve
        int sides = 0;
        uint32_t proj = 0;
        int cut = 1;  // 1: straight, 2 or kCut
    };

    const Frame* f_ = nullptr;
    double half_height_ = 96;
    std::vector<Face> faces_;
    std::vector<uint32_t> first_face_;
    std::vector<Vec> points_;
    std::vector<Edge> edges_;
    const std::vector<bool>* seen_of_ = nullptr;
    std::vector<bool> seen_;  // the curved edges of what is shown
    std::vector<uint32_t> around_, first_around_;  // the corners at each point: 3 * face + corner; where each point's begin
    Lookup cells_, sides_;
    std::vector<Vec> place_;
    std::vector<uint32_t> polys_;

    static bool wanted(const Poly& p) {
        if (p.count < 3 || p.count > 4) return false;
        return ((p.attr >> 4) & 3) != 3 && ((p.attr >> 16) & 31) != 0;  // not a shadow, nor only its outline (alpha 0)
    }

    void prepare_projection(uint32_t proj) {
        const auto& m = f_->projs[proj];
        if (!m[3] && !m[7] && !m[11]) return;  // no perspective: a flat drawing
        Matrix back;
        if (!invert(m, back)) return;
        std::vector<Vec>& place = place_;
        std::vector<uint32_t>& polys = polys_;
        place.clear(), polys.clear();
        double side = 0;
        for (uint32_t i = 0; i < f_->polys.size(); i++) {
            const Poly& p = f_->polys[i];
            if (p.proj != proj || !wanted(p)) continue;
            polys.push_back(i);
            for (int k = 0; k < p.count; k++) {
                const Corner& c = f_->corners[p.first + size_t(k)];
                double v[4] = {};
                for (int col = 0; col < 4; col++) {
                    for (int r = 0; r < 4; r++) v[col] += c.clip[r] * back.m[r * 4 + col];
                }
                place.push_back({v[0], v[1], v[2]});
                if (k) side += length(place.back() - place[place.size() - 2]);
            }
        }
        if (place.empty()) return;
        // Corners closer than this are the same one: the game rounds each matrix it makes.
        const double reach = std::clamp(side / double(place.size()) * 0.01, 2.0, 64.0);
        // In cells twice as large: one within reach is in the same cell, or in the ones on the nearer sides.
        const uint32_t first = uint32_t(points_.size());
        cells_.start(place.size());
        const auto point_of = [&](const Vec& p) {
            const double in[3] = {p.x / (reach * 2), p.y / (reach * 2), p.z / (reach * 2)};
            int64_t cell[3], nearer[3];
            for (int k = 0; k < 3; k++) cell[k] = int64_t(std::floor(in[k])), nearer[k] = in[k] - double(cell[k]) < 0.5 ? -1 : 1;
            const auto key = [&](int n) {
                const auto part = [&](int k) { return uint64_t(cell[k] + (n >> k & 1 ? nearer[k] : 0)) & 0x1FFFFF; };
                return part(0) << 42 | part(1) << 21 | part(2);
            };
            for (int n = 0; n < 8; n++) {
                const uint32_t q = cells_.find(key(n), [&](uint32_t i) { return length(points_[first + i] - p) <= reach; });
                if (q != ~0u) return first + q;
            }
            points_.push_back(p);
            return first + cells_.add(key(0));
        };
        size_t at = 0;
        for (uint32_t i : polys) {
            const Poly& p = f_->polys[i];
            uint32_t pt[4] = {};
            for (int k = 0; k < p.count; k++) pt[k] = point_of(place[at++]);
            if (p.count == 3) {
                add_face(i, p, pt, 0, 1, 2);
            } else if (length(points_[pt[0]] - points_[pt[2]]) <= length(points_[pt[1]] - points_[pt[3]])) {
                add_face(i, p, pt, 0, 1, 2), add_face(i, p, pt, 0, 2, 3);
            } else {
                add_face(i, p, pt, 0, 1, 3), add_face(i, p, pt, 1, 2, 3);
            }
        }
    }

    void add_face(uint32_t poly, const Poly& p, const uint32_t* pt, int a, int b, int c) {
        Face t;
        t.poly = poly;
        t.proj = p.proj;
        const int k[3] = {a, b, c};
        for (int i = 0; i < 3; i++) t.corner[i] = p.first + uint32_t(k[i]), t.point[i] = pt[k[i]];
        const Vec p0 = points_[t.point[0]], p1 = points_[t.point[1]], p2 = points_[t.point[2]];
        t.normal = unit(cross(p1 - p0, p2 - p0));
        for (int i = 0; i < 3; i++) {
            const Vec here = points_[t.point[i]];
            const Vec u = unit(points_[t.point[(i + 1) % 3]] - here), v = unit(points_[t.point[(i + 2) % 3]] - here);
            t.angle[i] = std::acos(std::clamp(dot(u, v), -1.0, 1.0));
        }
        faces_.push_back(t);
    }

    static bool flat(const Face& t) { return dot(t.normal, t.normal) < 0.5; }  // no area

    // The normal at each corner of a face: of the faces around that point that it reaches without a sharp side, each
    // counting for its angle there.
    void find_normals() {
        first_around_.assign(points_.size() + 2, 0), around_.resize(faces_.size() * 3);
        for (const Face& t : faces_) {
            for (uint32_t p : t.point) first_around_[p + 2]++;
        }
        for (size_t i = 2; i < first_around_.size(); i++) first_around_[i] += first_around_[i - 1];
        for (uint32_t i = 0; i < faces_.size(); i++) {
            for (uint32_t k = 0; k < 3; k++) around_[first_around_[faces_[i].point[k] + 1]++] = i * 3 + k;
        }
        const double limit = std::cos(kCrease * kPi / 180);
        for (uint32_t i = 0; i < faces_.size(); i++) {
            Face& t = faces_[i];
            for (int k = 0; k < 3; k++) {
                Vec sum;
                for (uint32_t i2 = first_around_[t.point[k]]; i2 < first_around_[t.point[k] + 1]; i2++) {
                    const Face& o = faces_[around_[i2] / 3];
                    if (flat(o) || (!flat(t) && dot(o.normal, t.normal) < limit)) continue;
                    sum = sum + o.normal * o.angle[around_[i2] % 3];
                }
                t.at[k] = unit(sum);
            }
        }
    }

    // The control point of the curve from p to q, near p, where the surface has the normal n.
    static Vec control(const Vec& p, const Vec& q, const Vec& n) {
        const Vec way = q - p;
        const double most = length(way) * 0.5;  // a normal far from the side's: not a surface to follow
        const double off = std::clamp(dot(way, n), -most, most);
        return (p * 2 + q - n * off) * (1.0 / 3);
    }

    void curve_edges() {
        sides_.start(faces_.size() * 3);
        const auto any = [](uint32_t) { return true; };
        for (Face& t : faces_) {
            for (int k = 0; k < 3; k++) {
                const int j = (k + 1) % 3;
                const uint32_t p = t.point[k], q = t.point[j];
                const uint64_t key = uint64_t(std::min(p, q)) << 32 | std::max(p, q);
                uint32_t at = sides_.find(key, any);
                if (at == ~0u) {
                    at = sides_.add(key);
                    edges_.emplace_back();
                    edges_.back().a = std::min(p, q), edges_.back().b = std::max(p, q), edges_.back().proj = t.proj;
                }
                t.edge[k] = at;
                if (flat(t)) continue;
                Edge& e = edges_[at];
                const Vec from_p = control(points_[p], points_[q], t.at[k]), from_q = control(points_[q], points_[p], t.at[j]);
                e.near_a = e.near_a + (p < q ? from_p : from_q);
                e.near_b = e.near_b + (p < q ? from_q : from_p);
                e.sides++;
            }
        }
        for (Edge& e : edges_) {
            const Vec a = points_[e.a], b = points_[e.b];
            if (!e.sides) {
                e.near_a = (a * 2 + b) * (1.0 / 3), e.near_b = (b * 2 + a) * (1.0 / 3);
                continue;
            }
            e.near_a = e.near_a * (1.0 / e.sides), e.near_b = e.near_b * (1.0 / e.sides);
            const Vec bend_a = e.near_a - (a * 2 + b) * (1.0 / 3), bend_b = e.near_b - (b * 2 + a) * (1.0 / 3);
            const double bend = std::max(length(bend_a), length(bend_b)), side = length(b - a);
            if (side < kLongest && bend > side * 0.004) {
                const double seen = pixels(e, bend_a, bend_b);
                e.cut = seen > kFine ? kCut : seen > kSeen ? 2 : 1;
            }
            if (e.cut == 1) e.near_a = (a * 2 + b) * (1.0 / 3), e.near_b = (b * 2 + a) * (1.0 / 3);
        }
        for (Face& t : faces_) t.cut = std::max({edges_[t.edge[0]].cut, edges_[t.edge[1]].cut, edges_[t.edge[2]].cut});
        // A polygon beside a curved one is cut too, or the steps of their side would leave holes: it has that side.
    }

    // How far a side moves on the screen with its bends, in pixels: what goes to the viewer or away does not show.
    double pixels(const Edge& e, const Vec& bend_a, const Vec& bend_b) const {
        const auto& m = f_->projs[e.proj];
        const auto clip = [&](const Vec& p, size_t col) { return (p.x * m[col] + p.y * m[4 + col] + p.z * m[8 + col]) / 4096.0; };
        const auto one = [&](const Vec& p, const Vec& bend) {
            const double w = clip(p, 3) + m[15];
            if (w <= 0) return -1.0;
            const double dw = clip(bend, 3) / w;
            const double x = (clip(bend, 0) - (clip(p, 0) + m[12]) * dw) / w, y = (clip(bend, 1) - (clip(p, 1) + m[13]) * dw) / w;
            return std::hypot(x * 4 / 3, y) * half_height_;
        };
        const double at_a = one(points_[e.a], bend_a), at_b = one(points_[e.b], bend_b);
        return at_a < 0 || at_b < 0 ? 0 : std::max(at_a, at_b);  // one end behind the viewer: straight, or where it is cut off would move
    }

    Vec on_edge(const Edge& e, double t) const {  // t of the way from a to b
        const double s = 1 - t;
        return points_[e.a] * (s * s * s) + e.near_a * (3 * s * s * t) + e.near_b * (3 * s * t * t) + points_[e.b] * (t * t * t);
    }

    void cut(const Face& t, std::vector<Piece>& out) const {
        const int n = t.cut;
        if (n == 1) {
            out.push_back({{f_->corners[t.corner[0]], f_->corners[t.corner[1]], f_->corners[t.corner[2]]}});
            return;
        }
        const auto& m = f_->projs[t.proj];
        const Corner* c[3] = {&f_->corners[t.corner[0]], &f_->corners[t.corner[1]], &f_->corners[t.corner[2]]};
        const Vec p[3] = {points_[t.point[0]], points_[t.point[1]], points_[t.point[2]]};
        // The control points of side k, near its corners k and k + 1.
        Vec near_from[3], near_to[3], sum;
        for (int k = 0; k < 3; k++) {
            const Edge& e = edges_[t.edge[k]];
            const bool forward = e.a == t.point[k];
            near_from[k] = forward ? e.near_a : e.near_b, near_to[k] = forward ? e.near_b : e.near_a;
            sum = sum + near_from[k] + near_to[k];
        }
        const Vec middle = sum * (1.0 / 6) + (sum * (1.0 / 6) - (p[0] + p[1] + p[2]) * (1.0 / 3)) * 0.5;

        // What the clip z and w gain with the place, and the way the viewer looks.
        const Vec deeper = Vec{double(m[2]), double(m[6]), double(m[10])} * (1 / 4096.0), deeper_w = Vec{double(m[3]), double(m[7]), double(m[11])} * (1 / 4096.0);
        const Vec ahead = unit(deeper_w);
        const bool ahead_all = std::min({c[0]->clip[3], c[1]->clip[3], c[2]->clip[3]}) > 0;  // or the depths between them mean nothing

        Corner grid[kCut + 1][kCut + 1];
        int place[kCut + 1][kCut + 1];  // where each is, once moved
        for (int i = 0; i <= n; i++) {
            for (int j = 0; j <= n - i; j++) {
                int part[3] = {n - i - j, i, j};
                int side = -1;
                for (int k = 0; k < 3; k++) {
                    if (part[(k + 2) % 3] == 0) side = k;
                }
                // On a side cut in fewer pieces, the nearest place that its other polygon has too.
                if (side >= 0 && edges_[t.edge[side]].cut < n) {
                    const Edge& e = edges_[t.edge[side]];
                    int &from = part[side], &to = part[(side + 1) % 3];  // the shares of its two corners
                    int& far = e.a == t.point[side] ? to : from;         // from a to b
                    const int step = n / e.cut;
                    const int at = 2 * far > n ? (far + step - 1) / step * step : far / step * step;
                    (&far == &to ? from : to) = n - at;
                    far = at;
                }
                place[i][j] = part[1] * (kCut + 1) + part[2];
                Corner& g = grid[i][j];
                for (int k = 0; k < 3; k++) {
                    if (part[k] == n) g = *c[k];
                }
                if (std::max({part[0], part[1], part[2]}) == n) continue;  // a corner of the game, as it came
                const double w[3] = {double(part[0]) / n, double(part[1]) / n, double(part[2]) / n};
                Vec at;
                if (side >= 0) {
                    const Edge& e = edges_[t.edge[side]];
                    at = on_edge(e, double(e.a == t.point[side] ? part[(side + 1) % 3] : part[side]) / n);
                } else {
                    at = middle * (6 * w[0] * w[1] * w[2]);
                    for (int k = 0; k < 3; k++) {
                        const int j2 = (k + 1) % 3;
                        at = at + p[k] * (w[k] * w[k] * w[k]) + near_from[k] * (3 * w[k] * w[k] * w[j2]) + near_to[k] * (3 * w[k] * w[j2] * w[j2]);
                    }
                }
                for (int col = 0; col < 4; col++) {
                    const double v = at.x * m[size_t(col)] + at.y * m[size_t(4 + col)] + at.z * m[size_t(8 + col)];
                    g.clip[col] = int32_t(std::clamp(std::floor(v / 4096.0 + m[size_t(12 + col)] + 0.5), -2147483000.0, 2147483000.0));
                }
                // Its depth is the one of the flat polygon there, as much farther as the surface bulges: what the game put
                // on it (a seam, a ridge, a number) stays seen.
                double z = 0, depth_w = 0;
                for (int k = 0; k < 3; k++) z += w[k] * c[k]->clip[2], depth_w += w[k] * c[k]->clip[3];
                const double bulge = length(at - (p[0] * w[0] + p[1] * w[1] + p[2] * w[2]));
                z += bulge * dot(deeper, ahead), depth_w += bulge * length(deeper_w);
                if (ahead_all && depth_w > 0 && g.clip[3] > 0) g.clip[2] = int32_t(std::clamp(std::floor(z / depth_w * g.clip[3] + 0.5), -2147483000.0, 2147483000.0));
                for (int k = 0; k < 3; k++) g.rgb[k] = float(w[0] * c[0]->rgb[k] + w[1] * c[1]->rgb[k] + w[2] * c[2]->rgb[k]);
                g.u = float(w[0] * c[0]->u + w[1] * c[1]->u + w[2] * c[2]->u);
                g.v = float(w[0] * c[0]->v + w[1] * c[1]->v + w[2] * c[2]->v);
            }
        }
        const auto add = [&](int i0, int j0, int i1, int j1, int i2, int j2) {
            const int a = place[i0][j0], b = place[i1][j1], d = place[i2][j2];
            if (a != b && b != d && d != a) out.push_back({{grid[i0][j0], grid[i1][j1], grid[i2][j2]}});
        };
        for (int i = 0; i < n; i++) {
            for (int j = 0; j < n - i; j++) {
                add(i, j, i + 1, j, i, j + 1);
                if (j < n - i - 1) add(i + 1, j, i + 1, j + 1, i, j + 1);
            }
        }
    }
};

}  // namespace ntr::smooth
