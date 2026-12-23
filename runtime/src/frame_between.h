// The 3D pictures between two of the game's ([video] interpolate_3d; gpu3d.cpp).
//
// The games draw their 3D 30 times a second. Every polygon they send is kept as it came, before
// culling and clipping, in clip space (BetweenFrame). When the next 3D frame comes, plan() finds
// where each of its objects was in the previous one, and blend() gives its polygons anywhere on
// the way. Nothing of a picture is ever mixed: each picture in between is drawn from its polygons.
//
// An object is what the game draws between BEGIN_VTXS and END_VTXS: a piece of scenery, a
// character's picture, a shadow. It is followed by what it is (its number of polygons, texture,
// palette and place in the texture), never by its place in the list: the characters are sorted by
// depth, and change places when they pass each other. Several alike (shadows, fence posts):
// the one whose way agrees with the scenery's. A character whose picture changed (a step of its
// walk) moves without changing shape: the new picture, on its way.
//
// Objects that share vertices are the pieces of one model (the ball of a cutscene): found again
// together, in their order. A model or a piece that turned too far to go straight from one place to the
// other without shrinking on the way is moved as it is, all its pieces together.
//
// The scenery stands still: seen by a camera that moves or turns, all of it goes through one and the same
// linear map of clip space (Camera), found from the objects there is only one of. It says
// where a new piece of scenery was before it came into view, and whether an object that seems to have
// gone far was elsewhere or is only close to the camera. An object that was elsewhere is drawn where it
// is. When too little is recognized, or everything jumps (another scene, a camera cut), there is no
// picture in between.
// Pure logic, without the engine: tools/tests/cpp/frame_between_test.cpp.
#pragma once

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <limits>
#include <unordered_map>
#include <vector>

namespace ntr::between {

struct Vertex {
    int32_t clip[4];  // x, y, z, w, 20.12
    float rgb[3];
    float u, v;
};

struct Poly {
    uint32_t first = 0;  // in Frame::verts
    uint8_t count = 0;
    uint16_t host_tex = 0;
    uint32_t attr = 0, teximage = 0, palette = 0;
    int vp[4] = {};  // the viewport: x1, y1, x2, y2
};

struct Object {
    uint32_t first = 0, count = 0;  // in Frame::polys
};

struct Frame {
    std::vector<Vertex> verts;
    std::vector<Poly> polys;
    std::vector<Object> objects;
    int margin = 0;
    bool manual = false, w_depth = false;
    bool open = false;  // the next polygon belongs to the last object
    void clear() {
        verts.clear(), polys.clear(), objects.clear();
        open = false;
    }
};


// Where an object of the new frame was in the previous one.
struct Motion {
    enum Kind : uint8_t {
        Stay,      // new, or in doubt: drawn where it is
        Vertices,  // every vertex on its way from the same one of `old_object`
        Shift,     // the whole object, `shift` away (clip space) in the previous frame
        Scenery,   // new, but part of the scenery: as the camera moved
    } kind = Stay;
    uint32_t old_object = 0;
    double shift[4] = {};
};

// Where what stands still was in the previous frame, from where it is in the new one (clip space).
struct Camera {
    double m[4][4] = {{1, 0, 0, 0}, {0, 1, 0, 0}, {0, 0, 1, 0}, {0, 0, 0, 1}};
    bool sure = false;  // most of the objects agree
    void before(const double* now, double* was) const {
        for (int r = 0; r < 4; r++) was[r] = m[r][0] * now[0] + m[r][1] * now[1] + m[r][2] * now[2] + m[r][3] * now[3];
    }
};

struct Plan {
    bool usable = false;
    Camera camera;
    std::vector<Motion> motions;  // one per object of the new frame
    // What happened, for the logs and the tests: objects by what became of them, the share of the polygons
    // recognized, and how far the objects moved (the median), in native pixels.
    uint32_t vertices = 0, shifted = 0, scenery = 0, stayed = 0, jumped = 0;
    float known = 0, speed = 0;
};

// Native pixels between two 3D frames (a thirtieth of a second).
constexpr float kObjectJump = 40;   // further from the objects around it than this: elsewhere, not moving
constexpr double kShrink = 0.9;     // (the size on the way / the size)^2, below it: moved without its turn
constexpr float kPieceJump = 128;   // the same, for the pieces of a cutscene where everything moves by itself
constexpr float kAlikeReach = 7;    // among several alike, or another picture: no further than this from the way expected
constexpr float kCutSpeed = 14;     // the whole picture moving at least this, all of a sudden: a camera cut
constexpr float kCutGrowth = 3;     // all of a sudden: this many times the frame before
constexpr float kKnownShare = 0.5f; // less of the polygons recognized: another scene
constexpr float kJumpShare = 0.05f; // more of them elsewhere: the picture moves too fast to follow

class Planner {
public:
    // Forgets how fast the picture moved (a savestate, a pause).
    void restart() { speed_ = 0; }

    void plan(const Frame& from, const Frame& to, Plan& out) {
        out = {};
        out.motions.assign(to.objects.size(), {});
        if (from.objects.empty() || to.objects.empty() || from.margin != to.margin) return;
        describe(from, old_);
        describe(to, new_);
        used_.assign(from.objects.size(), 0);
        taken_.assign(to.objects.size(), 0);
        pairs_.clear();
        turned_.clear();
        // 0. The models.
        exact_ = true;
        models(from, old_, old_models_);
        models(to, new_, new_models_);
        match_models(from, to);
        // 1. The objects there is only one of: the same polygons, texture, palette and picture.
        match(&Look::exact, true);
        median_ = median_way();
        fit_camera();
        // 2. Several alike.
        match(&Look::exact, false);
        // 3. Another picture of the same kind (a step of a walk, water that flows).
        exact_ = false;
        match(&Look::loose, false);

        uint64_t polys = 0, known = 0;
        ways_.clear();
        for (size_t i = 0; i < to.objects.size(); i++) polys += to.objects[i].count;
        for (const Pair& pair : pairs_) {
            const Object& object = to.objects[pair.to];
            known += object.count;
            const Look &a = old_[pair.from], &b = new_[pair.to];
            if (!a.placed || !b.placed) continue;
            ways_.push_back(std::hypot(a.x - b.x, a.y - b.y));
        }
        out.known = polys ? float(known) / float(polys) : 0;
        if (!ways_.empty()) {
            const auto mid = ways_.begin() + std::ptrdiff_t(ways_.size() / 2);
            std::nth_element(ways_.begin(), mid, ways_.end());
            out.speed = *mid;
        }
        const float before = speed_;
        speed_ = out.speed;
        if (out.known < kKnownShare) return;
        if (out.speed > kCutSpeed && out.speed > kCutGrowth * before) return;
        for (const Pair& pair : pairs_) move(from, to, pair, out);
        uint64_t jumped = 0;
        for (const Pair& pair : pairs_) jumped += out.motions[pair.to].kind == Motion::Stay ? to.objects[pair.to].count : 0;
        if (float(jumped) > std::max(8.0f, kJumpShare * float(known))) return;
        out.camera = camera_;
        for (size_t i = 0; i < out.motions.size(); i++) {
            Motion& m = out.motions[i];
            if (m.kind != Motion::Stay) continue;
            if (camera_.sure && !taken_[i] && new_[i].deep) {
                m.kind = Motion::Scenery;
                out.scenery++;
            } else {
                out.stayed++;
            }
        }
        out.usable = true;
    }

    // Tests and logs.
    struct Look {
        uint64_t exact = 0, loose = 0;
        bool placed = false;       // in front of the camera: x and y hold
        bool deep = false;         // seen in perspective: part of a place, not of a 2D panel
        float x = 0, y = 0;        // its centre, native pixels
        double clip[4] = {};       // its centre in clip space
    };
    const std::vector<Look>& old_looks() const { return old_; }
    const std::vector<Look>& new_looks() const { return new_; }

private:
    struct Way {
        float x = 0, y = 0;
    };
    struct Pair {
        uint32_t from, to;
        bool exact;
        int32_t turned = -1;  // in turned_: a piece of a model moved as it is
    };
    struct Model {
        uint32_t first, count;  // objects
        uint64_t key;
    };
    struct Turned {
        double shift[4];
        bool elsewhere;
    };
    struct Candidate {
        float cost;
        uint32_t from, to;
    };

    static void mix(uint64_t& h, uint64_t v) {
        h = (h ^ v) * 0x9E3779B97F4A7C15ull;
        h ^= h >> 29;
    }

    static void describe(const Frame& f, std::vector<Look>& out) {
        out.assign(f.objects.size(), {});
        for (size_t i = 0; i < f.objects.size(); i++) {
            const Object& object = f.objects[i];
            Look& look = out[i];
            if (!object.count) continue;
            const Poly& p = f.polys[object.first];
            uint64_t loose = 1469598103934665603ull;
            mix(loose, object.count);
            mix(loose, (p.attr & 0x3F000030u) | (p.attr >> 16 & 31 ? 1 : 0));  // ID and mode, not how faint it is
            mix(loose, p.teximage >> 20 & 0x3FF);                             // size and format
            mix(loose, uint64_t(p.palette) << 16 | p.host_tex);
            mix(loose, uint64_t(uint32_t(p.vp[0] << 8 | p.vp[1])) << 32 | uint32_t(p.vp[2] << 8 | p.vp[3]));
            uint64_t exact = loose;
            double sum[4] = {};
            size_t n = 0;
            look.placed = true;
            for (uint32_t k = 0; k < object.count; k++) {
                const Poly& q = f.polys[object.first + k];
                mix(loose, q.count);
                mix(exact, uint64_t(q.teximage) << 8 | q.count);
                for (int v = 0; v < q.count; v++) {
                    const Vertex& vert = f.verts[q.first + v];
                    if (k < 4) {  // enough of them to tell two pictures apart
                        uint32_t uv[2];
                        std::memcpy(uv, &vert.u, 8);
                        mix(exact, uint64_t(uv[0]) << 32 | uv[1]);
                    }
                    for (int c = 0; c < 4; c++) sum[c] += vert.clip[c];
                    if (vert.clip[3] <= 0) look.placed = false;
                    if (vert.clip[3] != 4096) look.deep = true;
                    n++;
                }
            }
            look.exact = exact;
            look.loose = loose;
            for (int c = 0; c < 4; c++) look.clip[c] = sum[c] / double(n);
            if (look.clip[3] <= 0) look.placed = false;
            if (look.placed) {
                look.x = float(look.clip[0] / look.clip[3] * 128);
                look.y = float(look.clip[1] / look.clip[3] * 96);
            }
        }
    }

    Way way(const Pair& p) const { return {old_[p.from].x - new_[p.to].x, old_[p.from].y - new_[p.to].y}; }

    Way median_way() {
        std::vector<float> x, y;
        for (const Pair& p : pairs_) {
            if (!old_[p.from].placed || !new_[p.to].placed) continue;
            x.push_back(way(p).x), y.push_back(way(p).y);
        }
        if (x.empty()) return {};
        const size_t mid = x.size() / 2;
        std::nth_element(x.begin(), x.begin() + std::ptrdiff_t(mid), x.end());
        std::nth_element(y.begin(), y.begin() + std::ptrdiff_t(mid), y.end());
        return {x[mid], y[mid]};
    }

    // The way of what stands still at a place.
    Way expected(const Look& look) const {
        if (!camera_.sure || !look.deep) return median_;
        double was[4];
        camera_.before(look.clip, was);
        if (was[3] <= 0) return median_;
        return {float(was[0] / was[3] * 128) - look.x, float(was[1] / was[3] * 96) - look.y};
    }

    // The camera's map: of many tried, each from four objects, the one most others agree with; then least
    // squares over those. (Least squares alone do not do: a few objects that move along with the camera, a
    // sky, weigh too much.)
    void fit_camera() {
        camera_ = {};
        fit_.clear();
        for (const Pair& p : pairs_) {
            if (new_[p.to].deep && old_[p.from].placed && new_[p.to].placed) fit_.push_back(&p);
        }
        const size_t n = fit_.size();
        if (n < 12) return;
        Camera best;
        size_t most = agreeing(best);
        uint32_t seed = 1;
        for (int attempt = 0; attempt < 64 && most * 10 < n * 9; attempt++) {
            Solver four;
            for (int i = 0; i < 4; i++) {
                seed = seed * 1664525 + 1013904223;
                four.add(old_[fit_[(seed >> 8) % n]->from].clip, new_[fit_[(seed >> 8) % n]->to].clip);
            }
            Camera tried;
            if (!four.solve(tried, 1e-12)) continue;
            const size_t count = agreeing(tried);
            if (count > most) most = count, best = tried;
        }
        for (int round = 0; round < 3; round++) {
            Solver all;
            for (const Pair* p : fit_) {
                if (miss(best, *p) < 1) all.add(old_[p->from].clip, new_[p->to].clip);
            }
            Camera finer;
            if (!all.solve(finer, 1e-9 * double(n))) break;
            const size_t count = agreeing(finer);
            if (count < most) break;
            most = count, best = finer;
        }
        camera_ = best;
        camera_.sure = most * 10 >= n * 6;
    }

    // How far from where it was the map puts an object, in native pixels.
    double miss(const Camera& c, const Pair& p) const {
        const double *now = new_[p.to].clip, *was = old_[p.from].clip;
        double guess[4];
        c.before(now, guess);
        if (guess[3] <= 0) return 1e9;
        return std::hypot((guess[0] / guess[3] - was[0] / was[3]) * 128, (guess[1] / guess[3] - was[1] / was[3]) * 96) +
               std::fabs(guess[3] / was[3] - 1) * 50;
    }

    size_t agreeing(const Camera& c) const {
        size_t n = 0;
        for (const Pair* p : fit_) n += miss(c, *p) < 1;
        return n;
    }

    // The linear map from `now` to `was`, by least squares.
    struct Solver {
        double a[4][8] = {};  // the normal equations: a (left) * m' = a (right)
        void add(const double* was, const double* now) {
            const double weight = 1 / (now[3] * now[3]);
            for (int r = 0; r < 4; r++) {
                for (int c = 0; c < 4; c++) a[r][c] += weight * now[r] * now[c], a[r][4 + c] += weight * now[r] * was[c];
            }
        }
        // `still`: how much it holds that nothing moves, where the objects say nothing (all on one plane).
        bool solve(Camera& out, double still) {
            for (int i = 0; i < 4; i++) a[i][i] += still, a[i][4 + i] += still;
            for (int c = 0; c < 4; c++) {  // Gauss-Jordan
                int top = c;
                for (int r = c + 1; r < 4; r++) top = std::fabs(a[r][c]) > std::fabs(a[top][c]) ? r : top;
                if (std::fabs(a[top][c]) < 1e-15) return false;
                if (top != c) std::swap_ranges(a[c], a[c] + 8, a[top]);
                for (int r = 0; r < 4; r++) {
                    if (r == c) continue;
                    const double k = a[r][c] / a[c][c];
                    for (int x = c; x < 8; x++) a[r][x] -= k * a[c][x];
                }
            }
            for (int r = 0; r < 4; r++) {
                for (int c = 0; c < 4; c++) out.m[r][c] = a[c][4 + r] / a[c][c];
            }
            return true;
        }
    };

    // How far a way is from the ones expected at a place: the scenery's, and the nearest known object's.
    float surprise(uint32_t from, uint32_t to) const {
        const Look &a = old_[from], &b = new_[to];
        const Way w{a.x - b.x, a.y - b.y};
        const Way scenery = expected(b);
        float best = std::hypot(w.x - scenery.x, w.y - scenery.y);
        float nearest = 24;  // native pixels
        for (size_t i = 0; i < firm_; i++) {
            const Look& at = new_[pairs_[i].to];
            const float d = std::hypot(at.x - b.x, at.y - b.y);
            if (!at.placed || d >= nearest) continue;
            nearest = d;
            const Way near = way(pairs_[i]);
            best = std::min(best, std::hypot(w.x - near.x, w.y - near.y));
        }
        return best;
    }

    void match(uint64_t Look::* key, bool only_one) {
        buckets_.clear();
        for (size_t i = 0; i < old_.size(); i++) {
            if (!used_[i] && old_[i].exact) buckets_[old_[i].*key].old_ones.push_back(uint32_t(i));
        }
        for (size_t i = 0; i < new_.size(); i++) {
            if (taken_[i] || !new_[i].exact) continue;
            const auto it = buckets_.find(new_[i].*key);
            if (it != buckets_.end()) it->second.new_ones.push_back(uint32_t(i));
        }
        firm_ = pairs_.size();
        candidates_.clear();
        for (auto& [k, b] : buckets_) {
            if (only_one) {
                if (b.old_ones.size() == 1 && b.new_ones.size() == 1) take(b.old_ones[0], b.new_ones[0]);
                continue;
            }
            if (b.old_ones.size() * b.new_ones.size() > 40000) continue;
            for (uint32_t to : b.new_ones) {
                for (uint32_t from : b.old_ones) {
                    if (!old_[from].placed || !new_[to].placed) continue;
                    const Way w{old_[from].x - new_[to].x, old_[from].y - new_[to].y};
                    if (std::hypot(w.x, w.y) > kObjectJump) continue;
                    const float cost = surprise(from, to);
                    if (cost <= kAlikeReach) candidates_.push_back({cost, from, to});
                }
            }
        }
        std::sort(candidates_.begin(), candidates_.end(), [](const Candidate& a, const Candidate& b) {
            return a.cost != b.cost ? a.cost < b.cost : a.to != b.to ? a.to < b.to : a.from < b.from;
        });
        for (const Candidate& c : candidates_) {
            if (!used_[c.from] && !taken_[c.to]) take(c.from, c.to);
        }
        if (only_one || !exact_) return;
        // Pieces of scenery reaching behind the camera have no place on the screen: the game sends those in
        // the same order, so they go by it when none is missing.
        for (auto& [k, b] : buckets_) {
            std::erase_if(b.old_ones, [&](uint32_t i) { return used_[i] != 0; });
            std::erase_if(b.new_ones, [&](uint32_t i) { return taken_[i] != 0; });
            if (b.old_ones.size() != b.new_ones.size()) continue;
            for (size_t i = 0; i < b.new_ones.size(); i++) {
                if (!old_[b.old_ones[i]].placed || !new_[b.new_ones[i]].placed) take(b.old_ones[i], b.new_ones[i]);
            }
        }
    }

    // The objects following each other that share vertices.
    void models(const Frame& f, const std::vector<Look>& looks, std::vector<Model>& out) {
        out.clear();
        where_.clear();
        for (uint32_t i = 0; i < f.objects.size(); i++) {
            const Object& object = f.objects[i];
            bool joined = false;
            const uint32_t first = object.count ? f.polys[object.first].first : 0;
            const uint32_t last = object.count ? f.polys[object.first + object.count - 1].first + f.polys[object.first + object.count - 1].count : 0;
            const auto spot = [&](uint32_t v) {
                uint64_t h = 1469598103934665603ull;
                for (int c = 0; c < 4; c++) mix(h, uint32_t(f.verts[v].clip[c]));
                return h;
            };
            for (uint32_t v = first; v < last && !joined && !out.empty(); v++) {
                const auto it = where_.find(spot(v));
                joined = it != where_.end() && it->second == out.size() - 1;
            }
            if (!joined) out.push_back({i, 0, 1469598103934665603ull});
            out.back().count++;
            mix(out.back().key, looks[i].exact);
            for (uint32_t v = first; v < last; v++) where_[spot(v)] = out.size() - 1;
        }
    }

    void match_models(const Frame& from, const Frame& to) {
        same_model_.clear();
        for (const Model& m : old_models_) {
            if (m.count > 1) same_model_[m.key].first.push_back(&m);
        }
        for (const Model& m : new_models_) {
            if (m.count < 2) continue;
            const auto it = same_model_.find(m.key);
            if (it != same_model_.end()) it->second.second.push_back(&m);
        }
        for (const Model& m : new_models_) {
            const auto it = m.count < 2 ? same_model_.end() : same_model_.find(m.key);
            if (it == same_model_.end() || it->second.first.size() != 1 || it->second.second.size() != 1) continue;
            const Model& was = *it->second.first[0];
            if (was.count != m.count) continue;
            int32_t turned = -1;
            double centre_was[4], centre[4];
            if (shrink(from, was.first, to, m.first, m.count, centre_was, centre) < kShrink) {
                Turned t;
                for (int c = 0; c < 4; c++) t.shift[c] = centre_was[c] - centre[c];
                t.elsewhere = std::hypot((centre_was[0] / centre_was[3] - centre[0] / centre[3]) * 128,
                                         (centre_was[1] / centre_was[3] - centre[1] / centre[3]) * 96) > kPieceJump;
                turned = int32_t(turned_.size());
                turned_.push_back(t);
            }
            for (uint32_t k = 0; k < m.count; k++) {
                take(was.first + k, m.first + k);
                pairs_.back().turned = turned;
            }
        }
    }

    // How much of its size (squared) a shape keeps halfway, its vertices going straight: 1 when it only moves,
    // 0.5 for a quarter turn. Also its centres. 1 when a part of it is behind the camera.
    static double shrink(const Frame& from, uint32_t a, const Frame& to, uint32_t b, uint32_t count, double* ca, double* cb) {
        double sa[2] = {}, sb[2] = {}, aa = 0, bb = 0, ab = 0;
        size_t n = 0;
        std::fill(ca, ca + 4, 0.0), std::fill(cb, cb + 4, 0.0);
        for (uint32_t i = 0; i < count; i++) {
            const Object &oa = from.objects[a + i], &ob = to.objects[b + i];
            if (oa.count != ob.count) return 1;
            for (uint32_t k = 0; k < ob.count; k++) {
                const Poly &p = from.polys[oa.first + k], &q = to.polys[ob.first + k];
                if (p.count != q.count) return 1;
                for (int v = 0; v < q.count; v++) {
                    const Vertex &va = from.verts[p.first + uint32_t(v)], &vb = to.verts[q.first + uint32_t(v)];
                    if (va.clip[3] <= 0 || vb.clip[3] <= 0) return 1;
                    const double pa[2] = {128.0 * va.clip[0] / va.clip[3], 96.0 * va.clip[1] / va.clip[3]};
                    const double pb[2] = {128.0 * vb.clip[0] / vb.clip[3], 96.0 * vb.clip[1] / vb.clip[3]};
                    for (int c = 0; c < 2; c++) {
                        sa[c] += pa[c], sb[c] += pb[c];
                        aa += pa[c] * pa[c], bb += pb[c] * pb[c], ab += pa[c] * pb[c];
                    }
                    for (int c = 0; c < 4; c++) ca[c] += va.clip[c], cb[c] += vb.clip[c];
                    n++;
                }
            }
        }
        if (!n) return 1;
        for (int c = 0; c < 4; c++) ca[c] /= double(n), cb[c] /= double(n);
        for (int c = 0; c < 2; c++) aa -= sa[c] * sa[c] / double(n), bb -= sb[c] * sb[c] / double(n), ab -= sa[c] * sb[c] / double(n);
        return aa + bb < 4.0 * double(n) ? 1 : 0.5 + ab / (aa + bb);  // smaller than two pixels: no shape to lose
    }

    void take(uint32_t from, uint32_t to) {
        used_[from] = taken_[to] = 1;
        pairs_.push_back({from, to, exact_});
    }

    void move(const Frame& from, const Frame& to, const Pair& pair, Plan& out) {
        Motion& m = out.motions[pair.to];
        const Look &a = old_[pair.from], &b = new_[pair.to];
        const Object &oa = from.objects[pair.from], &ob = to.objects[pair.to];
        if (pair.turned >= 0) {
            const Turned& t = turned_[size_t(pair.turned)];
            if (t.elsewhere) {
                out.jumped++;
                return;
            }
            m.kind = Motion::Shift;
            m.old_object = pair.from;
            std::copy(t.shift, t.shift + 4, m.shift);
            out.shifted++;
            return;
        }
        if (a.placed && b.placed) {
            const Way w = way(pair);
            const Way scenery = expected(b);
            const float off = std::hypot(w.x - scenery.x, w.y - scenery.y);
            const bool piece = pair.exact && b.deep && !camera_.sure;
            if (std::min(off, std::hypot(w.x, w.y)) > (piece ? kPieceJump : kObjectJump)) {
                out.jumped++;
                return;
            }
        }
        m.old_object = pair.from;
        // The same shape, give or take a turn: every vertex on its way. Another picture, or one turned round:
        // moved as it is, never squeezed from one into the other.
        bool same = true, turned = false;
        double size = 0, bend = 0;
        for (uint32_t k = 0; k < ob.count && same; k++) {
            const Poly &p = from.polys[oa.first + k], &q = to.polys[ob.first + k];
            if (p.count != q.count) {
                same = false;
                break;
            }
            for (int v = 0; v < q.count; v++) {
                const Vertex &va = from.verts[p.first + v], &vb = to.verts[q.first + v];
                if (va.clip[3] <= 0 || vb.clip[3] <= 0 || !a.placed || !b.placed) continue;
                const double ax = 128.0 * va.clip[0] / va.clip[3] - a.x, ay = 96.0 * va.clip[1] / va.clip[3] - a.y;
                const double bx = 128.0 * vb.clip[0] / vb.clip[3] - b.x, by = 96.0 * vb.clip[1] / vb.clip[3] - b.y;
                size = std::max({size, std::hypot(ax, ay), std::hypot(bx, by)});
                bend = std::max(bend, std::hypot(ax - bx, ay - by));
            }
            if (a.placed && b.placed && turn(from, p) * turn(to, q) < 0) turned = true;
        }
        double centre_was[4], centre[4];
        if (same && a.placed && b.placed && shrink(from, pair.from, to, pair.to, 1, centre_was, centre) < kShrink) same = false;
        if (same && (pair.exact ? !turned || bend <= size : !turned && bend <= std::max(1.0, size * 0.35))) {
            m.kind = Motion::Vertices;
            out.vertices++;
            return;
        }
        if (!a.placed || !b.placed) return;
        m.kind = Motion::Shift;
        for (int c = 0; c < 4; c++) m.shift[c] = a.clip[c] - b.clip[c];
        out.shifted++;
    }

    // Which way round a polygon is on the screen.
    static double turn(const Frame& f, const Poly& p) {
        double x[3], y[3];
        for (int i = 0; i < 3; i++) {
            const Vertex& v = f.verts[p.first + uint32_t(i)];
            if (v.clip[3] <= 0) return 0;
            x[i] = double(v.clip[0]) / v.clip[3], y[i] = double(v.clip[1]) / v.clip[3];
        }
        return (x[1] - x[0]) * (y[2] - y[0]) - (x[2] - x[0]) * (y[1] - y[0]);
    }

    struct Bucket {
        std::vector<uint32_t> old_ones, new_ones;
    };
    std::vector<Look> old_, new_;
    std::vector<uint8_t> used_, taken_;
    std::vector<Pair> pairs_;
    std::vector<float> ways_;
    bool exact_ = false;
    size_t firm_ = 0;  // the pairs of the steps before
    std::unordered_map<uint64_t, Bucket> buckets_;
    std::vector<Candidate> candidates_;
    std::vector<const Pair*> fit_;
    std::vector<Model> old_models_, new_models_;
    std::vector<Turned> turned_;
    std::unordered_map<uint64_t, size_t> where_;
    std::unordered_map<uint64_t, std::pair<std::vector<const Model*>, std::vector<const Model*>>> same_model_;
    Way median_;
    Camera camera_;
    float speed_ = 0;
};

// How far on the way (1: there) the picture shown `t` DS frames after a 3D frame came is, when that 3D frame
// is `span` DS frames after the one before and the display refreshes every `step` DS frames.
// With a whole number of refreshes per DS frame, the last one before the next 3D frame shows this one itself.
// Otherwise the refreshes fall anywhere, and even steps need a refresh more.
inline double progress(double t, double step, int span) {
    const double each = 1 / step;
    const bool whole = std::fabs(each - std::round(each)) < 0.005 * each;
    return (t + (whole ? step : 0)) / span;
}

// Vertex `v` of polygon `k` of object `i` of the new frame, `t` of the way from the previous one (1: there).
inline Vertex between_vertex(const Frame& from, const Frame& to, const Plan& plan, size_t i, uint32_t k, int v, double t) {
    const Motion& m = plan.motions[i];
    const Object& object = to.objects[i];
    const Camera& camera = plan.camera;
    Vertex out = to.verts[to.polys[object.first + k].first + uint32_t(v)];
    if (m.kind == Motion::Stay) return out;
    double away[4];
    if (m.kind == Motion::Shift) {
        std::copy(m.shift, m.shift + 4, away);
    } else if (m.kind == Motion::Scenery) {
        const double now[4] = {double(out.clip[0]), double(out.clip[1]), double(out.clip[2]), double(out.clip[3])};
        camera.before(now, away);
        for (int c = 0; c < 4; c++) away[c] -= now[c];
    } else {
        const Vertex& was = from.verts[from.polys[from.objects[m.old_object].first + k].first + uint32_t(v)];
        for (int c = 0; c < 4; c++) away[c] = double(was.clip[c]) - double(out.clip[c]);
    }
    for (int c = 0; c < 4; c++) {
        const double at = double(out.clip[c]) + away[c] * (1 - t);
        out.clip[c] = int32_t(std::lround(std::clamp(at, -2147483000.0, 2147483000.0)));
    }
    return out;
}

}  // namespace ntr::between
