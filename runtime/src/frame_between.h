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
// other without shrinking on the way goes round its centre (Turn), or is moved as it is, all its pieces together.
//
// The scenery stands still: seen by a camera that moves or turns, all of it goes through one and the same
// linear map of clip space (Camera), read in the game's projections when the camera is in them, else found from
// the objects there is only one of. It says
// where a new piece of scenery was before it came into view, and whether an object that seems to have
// gone far was elsewhere or is only close to the camera. An object that was elsewhere is drawn where it
// is. When too little is recognized, or everything jumps (another scene, a camera cut), there is no
// picture in between.
// Pure logic, without the engine: tools/tests/cpp/frame_between_test.cpp.
#pragma once

#include <algorithm>
#include <array>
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
    uint8_t piece = 0;  // gpu3d_set_pieces
    uint16_t host_tex = 0;
    uint32_t attr = 0, teximage = 0, palette = 0;
    int vp[4] = {};  // the viewport: x1, y1, x2, y2
};

struct Object {
    uint32_t first = 0, count = 0;  // in Frame::polys
    bool flat = false;        // drawn without perspective: a panel over the picture, not a part of the place
    uint32_t projection = 0;  // one past it in Frame::projections; 0: not known
};

// A projection matrix as the game set it, 20.12: clip = place * m. The games put the camera in it.
using Projection = std::array<int32_t, 16>;

struct Frame {
    std::vector<Vertex> verts;
    std::vector<Poly> polys;
    std::vector<Object> objects;
    std::vector<Projection> projections;  // those of the objects, each once
    int margin = 0;
    bool manual = false, w_depth = false;
    bool open = false;  // the next polygon belongs to the last object
    void clear() {
        verts.clear(), polys.clear(), objects.clear(), projections.clear();
        open = false;
    }
    // Starts an object seen through `m`.
    void begin(const int32_t* m) {
        Object& object = objects.emplace_back();
        object.first = uint32_t(polys.size());
        object.flat = m[3] == 0 && m[7] == 0 && m[11] == 0;
        size_t at = projections.size();  // very few of them, the last one most often
        while (at && !std::equal(m, m + 16, projections[at - 1].begin())) at--;
        if (!at) {
            std::copy(m, m + 16, projections.emplace_back().begin());
            at = projections.size();
        }
        object.projection = uint32_t(at);
    }
};


// Where an object of the new frame was in the previous one.
struct Motion {
    enum Kind : uint8_t {
        Stay,      // new, or in doubt: drawn where it is
        Vertices,  // every vertex on its way from the same one of `old_object`
        Shift,     // the whole object, `shift` away (clip space) in the previous frame
        Scenery,   // new, but part of the scenery: as the camera moved
        Turning,   // every vertex on its way, round the centre of what turns: Plan::turns[turn]
    } kind = Stay;
    uint32_t old_object = 0, turn = 0;
    double shift[4] = {};
};

// Where what stands still was in the previous frame, from where it is in the new one (clip space), and the other way.
struct Camera {
    double m[4][4] = {{1, 0, 0, 0}, {0, 1, 0, 0}, {0, 0, 1, 0}, {0, 0, 0, 1}};
    double back[4][4] = {{1, 0, 0, 0}, {0, 1, 0, 0}, {0, 0, 1, 0}, {0, 0, 0, 1}};  // only when `exact`
    bool sure = false;   // most of the objects agree
    bool exact = false;  // read in the projections of the game, not guessed
    void before(const double* now, double* was) const { through(m, now, was); }
    void after(const double* was, double* now) const { through(back, was, now); }

private:
    static void through(const double (&k)[4][4], const double* in, double* out) {
        for (int r = 0; r < 4; r++) out[r] = k[r][0] * in[0] + k[r][1] * in[1] + k[r][2] * in[2] + k[r][3] * in[3];
    }
};

// A thing that turns, seen by a camera that does not move: the previous frame's. Lengths are the same in every
// direction there, so that a turn is a turn however it is seen.
struct Turn {
    double size[3] = {1, 1, 0};  // of the clip space's x, y and w for one of them (w: 0 without perspective)
    double slope = 0;            // how much z changes with w
    bool camera = false;         // seen by one that moves: Plan::camera
    double now[3] = {}, was[3] = {};  // its centre in the new frame and in the previous one
    double axis[3] = {0, 0, 1};       // from the new one to the previous one: the turn, and how much larger it was
    double angle = 0, scale = 1;

    void place(const double* clip, double* at) const {
        at[0] = clip[0] / size[0], at[1] = clip[1] / size[1], at[2] = size[2] > 0 ? clip[3] / size[2] : 0;
    }
    // `from_centre`, `part` of the way back to the previous frame.
    void turned(const double* from_centre, double part, double* out) const {
        const double c = std::cos(angle * part), s = std::sin(angle * part), grown = std::pow(scale, part);
        const double *a = axis, *v = from_centre;
        const double along = (a[0] * v[0] + a[1] * v[1] + a[2] * v[2]) * (1 - c);
        const double side[3] = {a[1] * v[2] - a[2] * v[1], a[2] * v[0] - a[0] * v[2], a[0] * v[1] - a[1] * v[0]};
        for (int i = 0; i < 3; i++) out[i] = grown * (v[i] * c + side[i] * s + a[i] * along);
    }
};

struct Plan {
    bool usable = false;
    Camera camera;
    std::vector<Motion> motions;  // one per object of the new frame
    std::vector<Turn> turns;
    // What happened, for the logs and the tests: objects by what became of them, the share of the polygons
    // recognized, and how far the objects moved (the median), in native pixels.
    uint32_t vertices = 0, turning = 0, shifted = 0, scenery = 0, stayed = 0, jumped = 0;
    float known = 0, speed = 0;
};

// Native pixels between two 3D frames (a thirtieth of a second).
constexpr float kObjectJump = 40;   // further from the objects around it than this: elsewhere, not moving
constexpr double kShrink = 0.9;     // (the size on the way / the size)^2, below it: moved without its turn
constexpr double kTurnLeast = 0.03;  // radians: a smaller turn goes straight
constexpr double kTurnMost = 1.8;    // a larger one may as well have gone the other way round
constexpr double kTurnShape = 0.3;   // what the turn does not explain, next to the size: more, and it is not one
constexpr float kLeapGrowth = 4;    // a mark over the place, all of a sudden this many times faster than the frame before
constexpr float kPieceJump = 128;   // the same, for the pieces of a cutscene where everything moves by itself
constexpr float kEffectJump = 64;   // the same, for the parts of an effect; or half its size, for a flame that reaches the camera
constexpr float kAlikeReach = 7;    // among several alike, or another picture: no further than this from the way expected
constexpr float kCutSpeed = 14;     // the whole picture moving at least this, all of a sudden: a camera cut
constexpr float kCutGrowth = 3;     // all of a sudden: this many times the frame before
constexpr double kCutTurn = 0.44;   // the camera itself, read in the projections: radians (25 degrees; 10 at most in a shot,
                                    // 40 at least at a cut, in the techniques of the two games)
constexpr double kCutTravel = 0.75; // and how far it went, next to the distance of what it looks at (0.4 at most in a shot)
constexpr float kKnownShare = 0.5f; // less of the polygons recognized: another scene
constexpr float kJumpShare = 0.05f; // more of them elsewhere: the picture moves too fast to follow

class Planner {
public:
    // Forgets how fast the picture and its objects moved (a savestate, a pause).
    void restart() { speed_ = 0, forget(); }
    // A 3D frame that plan() was not given: the objects of the next one's `from` are not the last ones it saw.
    void forget() { gone_.clear(); }

    void plan(const Frame& from, const Frame& to, Plan& out) {
        out = {};
        out.motions.assign(to.objects.size(), {});
        gone_before_.swap(gone_);
        gone_.clear();
        if (from.objects.empty() || to.objects.empty() || from.margin != to.margin) return;
        describe(from, old_);
        describe(to, new_);
        used_.assign(from.objects.size(), 0);
        taken_.assign(to.objects.size(), 0);
        pairs_.clear();
        turned_.clear();
        groups_.clear();
        // 0. The models.
        exact_ = true;
        models(from, old_, old_models_);
        models(to, new_, new_models_);
        for (int i = 0; i < 2; i++) {
            alone_[i].assign((i ? to : from).objects.size(), 0);
            for (const Model& m : i ? new_models_ : old_models_) alone_[i][m.first] = m.count == 1;
        }
        match_models(from, to);
        // 1. The objects there is only one of: the same polygons, texture, palette and picture.
        match(&Look::exact, true);
        median_ = median_way();
        if (!camera_moved(from, to)) fit_camera();
        // 2. Several alike.
        match(&Look::exact, false);
        // 3. Another picture of the same kind (a step of a walk, water that flows).
        exact_ = false;
        match(&Look::loose, false);
        match_effects(from, to);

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
        if (camera_.exact && cut_) return;
        for (const Pair& pair : pairs_) move(from, to, pair, out);
        gone_.assign(to.objects.size(), -1);
        for (const Pair& pair : pairs_) gone_[pair.to] = leapt(to, pair) ? 0 : gone(pair.from, pair.to);  // (it may jump back)
        uint64_t jumped = 0;
        for (const Pair& pair : pairs_) jumped += out.motions[pair.to].kind == Motion::Stay ? to.objects[pair.to].count : 0;
        if (float(jumped) > std::max(8.0f, kJumpShare * float(known))) return;
        out.camera = camera_;
        for (size_t i = 0; i < out.motions.size(); i++) {
            Motion& m = out.motions[i];
            if (m.kind != Motion::Stay) continue;
            // A new puff of a trail or a flash comes with what throws it, not with the place: it is drawn where it is.
            if (camera_.sure && !taken_[i] && new_[i].deep && !new_[i].apart && !see_through(to, to.objects[i])) {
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
        bool apart = false;        // through another projection than the camera's: what the camera does is not for it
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
        int32_t group = -1;   // in groups_: a piece of a model
        bool effect = false;  // match_effects
        bool single = false;  // the only one of its kind
    };
    struct Model {
        uint32_t first, count;  // objects
        uint64_t key;
    };
    struct Group {
        uint32_t from, to, count;  // objects
        int32_t turn = -2;         // in Plan::turns; -1: none, -2: not asked yet
        int32_t elsewhere = -2;    // 1: every piece jumped, 0: not all, -2: not asked yet
    };
    struct Turned {
        double shift[4];
        bool elsewhere;
    };
    struct Point {
        double at[2][3];  // in the new frame, and in the previous one
    };
    struct Candidate {
        float cost;
        uint32_t from, to;
    };

    static bool see_through(const Frame& f, const Object& object) {
        if (!object.count) return false;
        const Poly& p = f.polys[object.first];
        const uint32_t alpha = p.attr >> 16 & 31, format = p.teximage >> 26 & 7;  // 0: lines only; 1 and 6: faint texels
        return (alpha > 0 && alpha < 31) || format == 1 || format == 6;
    }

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
            // The place in the texture tells two pictures of a character apart. On a shape of more than a rectangle it is
            // the texture that slides (flames, wind): told by how it lies.
            const bool sprite = object.count <= 2;
            const float slid[2] = {sprite ? 0 : f.verts[p.first].u, sprite ? 0 : f.verts[p.first].v};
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
                        const float at[2] = {vert.u - slid[0], vert.v - slid[1]};
                        uint32_t uv[2];
                        std::memcpy(uv, at, 8);
                        mix(exact, uint64_t(uv[0]) << 32 | uv[1]);
                    }
                    for (int c = 0; c < 4; c++) sum[c] += vert.clip[c];
                    if (vert.clip[3] <= 0) look.placed = false;
                    if (!object.flat && vert.clip[3] != 4096) look.deep = true;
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
        if (!camera_.sure || !look.deep || look.apart) return median_;
        double was[4];
        camera_.before(look.clip, was);
        if (was[3] <= 0) return median_;
        return {float(was[0] / was[3] * 128) - look.x, float(was[1] / was[3] * 96) - look.y};
    }

    // The camera's map, when the game says where it is: what stands still at a place goes through the projection of one
    // frame, then through that of the other. Nothing to guess, whatever else moves. No: the camera is not in the
    // projection (a plain perspective: it looks along z from 0).
    bool camera_moved(const Frame& from, const Frame& to) {
        const Projection *was = main_projection(from), *now = main_projection(to);
        if (!was || !now || plain(*was) || plain(*now)) return false;
        camera_ = {};
        if (!between_projections(*now, *was, camera_.m) || !between_projections(*was, *now, camera_.back)) return camera_ = {}, false;
        camera_.exact = true;
        camera_.sure = true;
        cut_ = another_shot(*was, *now);
        set_apart(from, *was, old_);
        set_apart(to, *now, new_);
        return true;
    }

    static void set_apart(const Frame& f, const Projection& camera, std::vector<Look>& looks) {
        for (size_t i = 0; i < looks.size(); i++) {
            const uint32_t p = f.objects[i].projection;
            looks[i].apart = p && &f.projections[p - 1] != &camera;
        }
    }

    // Whether the camera is somewhere else, instead of a little further on its way.
    bool another_shot(const Projection& was, const Projection& now) {
        const Eye a = eye(was), b = eye(now);
        if (dot(a.ahead, b.ahead) < std::cos(kCutTurn) || dot(a.right, b.right) < std::cos(kCutTurn)) return true;
        depths_.clear();
        for (const Look& look : new_) {
            if (look.deep && look.placed) depths_.push_back(look.clip[3]);
        }
        if (depths_.empty()) return false;
        const auto mid = depths_.begin() + std::ptrdiff_t(depths_.size() / 2);
        std::nth_element(depths_.begin(), mid, depths_.end());
        const double way[3] = {a.at[0] - b.at[0], a.at[1] - b.at[1], a.at[2] - b.at[2]};
        return std::sqrt(dot(way, way)) * b.w_per_unit > kCutTravel * *mid / 4096;
    }

    // Where a projection is seen from, and which way.
    struct Eye {
        double at[3], ahead[3], right[3];  // the two last of length 1
        double w_per_unit;
    };
    static double dot(const double (&a)[3], const double (&b)[3]) { return a[0] * b[0] + a[1] * b[1] + a[2] * b[2]; }
    static Eye eye(const Projection& m) {
        double x[3], y[3], w[3], away[3];  // each one's row of the place, and what the matrix adds
        for (size_t i = 0; i < 3; i++) x[i] = m[i * 4] / 4096.0, y[i] = m[i * 4 + 1] / 4096.0, w[i] = m[i * 4 + 3] / 4096.0;
        for (size_t i = 0; i < 3; i++) away[i] = m[12 + (i == 2 ? 3 : i)] / 4096.0;
        const auto cross = [](const double (&a)[3], const double (&b)[3], double (&out)[3]) {
            for (int i = 0; i < 3; i++) out[i] = a[(i + 1) % 3] * b[(i + 2) % 3] - a[(i + 2) % 3] * b[(i + 1) % 3];
        };
        double yw[3], wx[3], xy[3];
        cross(y, w, yw), cross(w, x, wx), cross(x, y, xy);
        const double size = dot(x, yw), long_w = std::sqrt(dot(w, w)), long_x = std::sqrt(dot(x, x));
        Eye e;
        e.w_per_unit = long_w;
        for (int i = 0; i < 3; i++) {
            e.at[i] = -(away[0] * yw[i] + away[1] * wx[i] + away[2] * xy[i]) / size;
            e.ahead[i] = w[i] / long_w, e.right[i] = x[i] / long_x;
        }
        return e;
    }

    // out * (a place seen through `a`) = the same place seen through `b`.
    static bool between_projections(const Projection& a, const Projection& b, double (&out)[4][4]) {
        double k[4][8];
        for (int r = 0; r < 4; r++) {
            for (int c = 0; c < 4; c++) k[r][c] = a[size_t(r * 4 + c)] / 4096.0, k[r][4 + c] = b[size_t(r * 4 + c)] / 4096.0;
        }
        if (!reduce(k, 1e-9)) return false;
        for (int r = 0; r < 4; r++) {
            for (int c = 0; c < 4; c++) out[c][r] = k[r][4 + c] / k[r][r];
        }
        return true;
    }

    static bool plain(const Projection& m) { return m[3] == 0 && m[7] == 0 && m[12] == 0 && m[13] == 0; }

    // The one most of the polygons in perspective are seen through.
    static const Projection* main_projection(const Frame& f) {
        std::vector<uint32_t> polys(f.projections.size() + 1);
        for (const Object& object : f.objects) polys[object.flat ? 0 : object.projection] += object.count;
        polys[0] = 0;
        const size_t most = size_t(std::max_element(polys.begin(), polys.end()) - polys.begin());
        return polys[most] ? &f.projections[most - 1] : nullptr;
    }

    // The camera's map, guessed: of many tried, each from four objects, the one most others agree with; then least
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

    // Gauss-Jordan: the left half of `a` made diagonal. No when it has no inverse.
    static bool reduce(double (&a)[4][8], double least) {
        for (int c = 0; c < 4; c++) {
            int top = c;
            for (int r = c + 1; r < 4; r++) top = std::fabs(a[r][c]) > std::fabs(a[top][c]) ? r : top;
            if (std::fabs(a[top][c]) < least) return false;
            if (top != c) std::swap_ranges(a[c], a[c] + 8, a[top]);
            for (int r = 0; r < 4; r++) {
                if (r == c) continue;
                const double k = a[r][c] / a[c][c];
                for (int x = c; x < 8; x++) a[r][x] -= k * a[c][x];
            }
        }
        return true;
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
            if (!reduce(a, 1e-15)) return false;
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
                if (b.old_ones.size() == 1 && b.new_ones.size() == 1) {
                    take(b.old_ones[0], b.new_ones[0]);
                    pairs_.back().single = true;
                }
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

    // How far from its centre an object reaches, in native pixels.
    float half_size(const Frame& f, uint32_t i) const {
        const Look& look = new_[i];
        const Object& object = f.objects[i];
        double most = 0;
        for (uint32_t k = 0; k < object.count; k++) {
            const Poly& p = f.polys[object.first + k];
            for (uint32_t v = p.first; v < p.first + p.count; v++) {
                const int32_t* c = f.verts[v].clip;
                if (c[3] > 0) most = std::max(most, std::hypot(128.0 * c[0] / c[3] - look.x, 96.0 * c[1] / c[3] - look.y));
            }
        }
        return float(most);
    }

    // What is left of an effect (flames, a glow), its texture sliding, faster than anything around it: the game draws
    // its parts in the same order, so they go by it when none is missing. One that ends while another starts elsewhere
    // looks the same: all of them within reach, or none.
    void match_effects(const Frame& from, const Frame& to) {
        buckets_.clear();
        for (size_t i = 0; i < old_.size(); i++) {
            if (!used_[i] && see_through(from, from.objects[i])) buckets_[old_[i].loose].old_ones.push_back(uint32_t(i));
        }
        for (size_t i = 0; i < new_.size(); i++) {
            if (!taken_[i] && see_through(to, to.objects[i])) buckets_[new_[i].loose].new_ones.push_back(uint32_t(i));
        }
        for (auto& [k, b] : buckets_) {
            bool near = b.old_ones.size() == b.new_ones.size();
            for (size_t i = 0; i < b.new_ones.size() && near; i++) {
                const Look &was = old_[b.old_ones[i]], &now = new_[b.new_ones[i]];
                const float gone = std::hypot(was.x - now.x, was.y - now.y);
                near = !was.placed || !now.placed || gone <= kEffectJump || gone <= half_size(to, b.new_ones[i]);
            }
            for (size_t i = 0; i < b.new_ones.size() && near; i++) {
                take(b.old_ones[i], b.new_ones[i]);
                pairs_.back().exact = pairs_.back().effect = true;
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
            const uint32_t group = uint32_t(groups_.size());
            groups_.push_back({was.first, m.first, m.count});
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
                pairs_.back().group = int32_t(group);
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

    // Whether an object is further from where it was than a thing goes in one picture: `reach`, for the pieces of a
    // cutscene the camera says nothing about.
    bool jumped(uint32_t from, uint32_t to, float reach) const {
        return gone(from, to) > (new_[to].deep && !camera_.sure ? reach : kObjectJump);
    }

    // How far an object went by itself, in native pixels (-1: not known).
    float gone(uint32_t from, uint32_t to) const {
        const Look &a = old_[from], &b = new_[to];
        if (!a.placed || !b.placed) return -1;
        const Way w{a.x - b.x, a.y - b.y}, scenery = expected(b);
        return std::min(std::hypot(w.x - scenery.x, w.y - scenery.y), std::hypot(w.x, w.y));
    }

    // Whether a mark drawn over the place (the bubble above the character one can talk to) went from one thing to
    // another: it hardly moved, and is now further away than its own size.
    bool leapt(const Frame& to, const Pair& pair) const {
        if (!pair.single || !new_[pair.to].apart || to.objects[pair.to].count > 2) return false;
        if (pair.from >= gone_before_.size() || gone_before_[pair.from] < 0) return false;
        const float now = gone(pair.from, pair.to);
        return now > kLeapGrowth * gone_before_[pair.from] && now > 2 * half_size(to, pair.to);
    }

    void move(const Frame& from, const Frame& to, const Pair& pair, Plan& out) {
        Motion& m = out.motions[pair.to];
        const Look &a = old_[pair.from], &b = new_[pair.to];
        const Object &oa = from.objects[pair.from], &ob = to.objects[pair.to];
        const auto turning = [&](int32_t turn) {
            if (turn < 0) return false;
            m.kind = Motion::Turning;
            m.old_object = pair.from;
            m.turn = uint32_t(turn);
            out.turning++;
            return true;
        };
        if (pair.turned >= 0 && turned_[size_t(pair.turned)].elsewhere) {
            out.jumped++;
            return;
        }
        if (pair.group >= 0) {
            Group& g = groups_[size_t(pair.group)];
            if (g.turn == -2) g.turn = find_turn(from, g.from, to, g.to, g.count, out);
            if (turning(g.turn)) return;
        }
        if (pair.turned >= 0) {
            const Turned& t = turned_[size_t(pair.turned)];
            m.kind = Motion::Shift;
            m.old_object = pair.from;
            std::copy(t.shift, t.shift + 4, m.shift);
            out.shifted++;
            return;
        }
        // The pieces of a model stay together: elsewhere all of them, or none (a wall that rises close to the camera).
        bool elsewhere = !pair.effect && (jumped(pair.from, pair.to, pair.exact ? kPieceJump : kObjectJump) || leapt(to, pair));
        if (elsewhere && pair.group >= 0) {
            Group& g = groups_[size_t(pair.group)];
            if (g.elsewhere == -2) {
                g.elsewhere = 1;
                for (uint32_t k = 0; k < g.count && g.elsewhere; k++) g.elsewhere = jumped(g.from + k, g.to + k, kPieceJump);
            }
            elsewhere = g.elsewhere;
        }
        if (elsewhere) {
            out.jumped++;
            return;
        }
        if (pair.exact && pair.group < 0 && alone_[0][pair.from] && alone_[1][pair.to] &&
            turning(find_turn(from, pair.from, to, pair.to, 1, out)))
            return;
        m.old_object = pair.from;
        if (pair.group >= 0) {  // and all the same way, or they would come apart
            m.kind = Motion::Vertices;
            out.vertices++;
            return;
        }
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

    // The turn of a thing, by itself, between two frames, if that is what it did (-1: no). Its vertices would go
    // straight and shrink it on the way: a ring, a whirlwind, a wheel would pulse.
    int32_t find_turn(const Frame& from, uint32_t a, const Frame& to, uint32_t b, uint32_t count, Plan& out) {
        const Object &oa = from.objects[a], &ob = to.objects[b];
        if (oa.flat != ob.flat || !oa.projection || !ob.projection) return -1;
        if (!ob.flat && (!camera_.exact || old_[a].apart || new_[b].apart)) return -1;
        Turn t;
        t.camera = !ob.flat;
        const Projection& seen = from.projections[oa.projection - 1];
        const auto dot = [&](int x, int y) {
            double sum = 0;
            for (int r = 0; r < 3; r++) sum += double(seen[size_t(r * 4 + x)]) * seen[size_t(r * 4 + y)];
            return sum;
        };
        for (int c = 0; c < 2; c++) t.size[c] = std::sqrt(dot(c, c));
        t.size[2] = std::sqrt(dot(3, 3));
        if (t.size[0] <= 0 || t.size[1] <= 0) return -1;
        if (t.size[2] > 0) t.slope = dot(2, 3) / dot(3, 3);
        points_.clear();
        double centre[2][3] = {};
        for (uint32_t i = 0; i < count; i++) {
            const Object &was = from.objects[a + i], &now = to.objects[b + i];
            if (was.count != now.count || was.flat != ob.flat || now.flat != ob.flat ||
                was.projection != oa.projection || now.projection != ob.projection)
                return -1;
            for (uint32_t k = 0; k < now.count; k++) {
                const Poly &p = from.polys[was.first + k], &q = to.polys[now.first + k];
                if (p.count != q.count) return -1;
                for (int v = 0; v < q.count; v++) {
                    Point& point = points_.emplace_back();
                    double clip[2][4];
                    for (int c = 0; c < 4; c++) {
                        clip[0][c] = to.verts[q.first + uint32_t(v)].clip[c];
                        clip[1][c] = from.verts[p.first + uint32_t(v)].clip[c];
                    }
                    if (t.camera) {
                        double seen_before[4];
                        camera_.before(clip[0], seen_before);
                        std::copy(seen_before, seen_before + 4, clip[0]);
                    }
                    for (int s = 0; s < 2; s++) {
                        t.place(clip[s], point.at[s]);
                        for (int c = 0; c < 3; c++) centre[s][c] += point.at[s][c];
                    }
                }
            }
        }
        if (points_.size() < 3) return -1;
        // The turn that brings the new ones nearest to the previous ones (Horn, by unit quaternions).
        double h[3][3] = {}, sizes[2] = {};
        for (int s = 0; s < 2; s++) {
            for (int c = 0; c < 3; c++) centre[s][c] /= double(points_.size());
        }
        for (Point& p : points_) {
            for (int s = 0; s < 2; s++) {
                for (int c = 0; c < 3; c++) p.at[s][c] -= centre[s][c], sizes[s] += p.at[s][c] * p.at[s][c];
            }
            for (int x = 0; x < 3; x++) {
                for (int y = 0; y < 3; y++) h[x][y] += p.at[0][x] * p.at[1][y];
            }
        }
        if (sizes[0] <= 0 || sizes[1] <= 0) return -1;
        double n[4][4] = {{h[0][0] + h[1][1] + h[2][2], h[1][2] - h[2][1], h[2][0] - h[0][2], h[0][1] - h[1][0]},
                          {0, h[0][0] - h[1][1] - h[2][2], h[0][1] + h[1][0], h[2][0] + h[0][2]},
                          {0, 0, h[1][1] - h[0][0] - h[2][2], h[1][2] + h[2][1]},
                          {0, 0, 0, h[2][2] - h[0][0] - h[1][1]}};
        double q[4], best, second;
        largest(n, q, best, second);
        // Points on one line turn round it as they like: no turn to find.
        if (best <= 0 || best - second < 0.02 * best) return -1;
        if (q[0] < 0) {
            for (double& c : q) c = -c;
        }
        const double sine = std::sqrt(q[1] * q[1] + q[2] * q[2] + q[3] * q[3]);
        t.angle = 2 * std::atan2(sine, q[0]);
        if (t.angle < kTurnLeast || t.angle > kTurnMost) return -1;
        for (int c = 0; c < 3; c++) t.axis[c] = q[1 + c] / sine;
        t.scale = std::sqrt(sizes[1] / sizes[0]);
        double rest = 0;
        for (const Point& p : points_) {
            double at[3];
            t.turned(p.at[0], 1, at);
            for (int c = 0; c < 3; c++) rest += (at[c] - p.at[1][c]) * (at[c] - p.at[1][c]);
        }
        if (rest > kTurnShape * kTurnShape * sizes[1]) return -1;
        std::copy(centre[0], centre[0] + 3, t.now);
        std::copy(centre[1], centre[1] + 3, t.was);
        out.turns.push_back(t);
        return int32_t(out.turns.size() - 1);
    }

    // The largest eigenvalue of a symmetric matrix (its upper half) and its vector, and the next one (Jacobi).
    static void largest(double (&n)[4][4], double* vector, double& best, double& second) {
        double v[4][4] = {{1, 0, 0, 0}, {0, 1, 0, 0}, {0, 0, 1, 0}, {0, 0, 0, 1}};
        for (int r = 1; r < 4; r++) {
            for (int c = 0; c < r; c++) n[r][c] = n[c][r];
        }
        for (int round = 0; round < 12; round++) {
            double off = 0, on = 0;
            for (int r = 0; r < 4; r++) {
                for (int c = 0; c < 4; c++) (r == c ? on : off) += n[r][c] * n[r][c];
            }
            if (off <= 1e-22 * on) break;
            for (int p = 0; p < 3; p++) {
                for (int q = p + 1; q < 4; q++) {
                    if (n[p][q] == 0) continue;
                    const double theta = (n[q][q] - n[p][p]) / (2 * n[p][q]);
                    const double t = (theta < 0 ? -1 : 1) / (std::fabs(theta) + std::sqrt(theta * theta + 1));
                    const double c = 1 / std::sqrt(t * t + 1), s = t * c;
                    for (int k = 0; k < 4; k++) {
                        const double x = n[k][p], y = n[k][q];
                        n[k][p] = c * x - s * y, n[k][q] = s * x + c * y;
                    }
                    for (int k = 0; k < 4; k++) {
                        const double x = n[p][k], y = n[q][k];
                        n[p][k] = c * x - s * y, n[q][k] = s * x + c * y;
                    }
                    for (int k = 0; k < 4; k++) {
                        const double x = v[k][p], y = v[k][q];
                        v[k][p] = c * x - s * y, v[k][q] = s * x + c * y;
                    }
                }
            }
        }
        int top = 0;
        for (int i = 1; i < 4; i++) top = n[i][i] > n[top][top] ? i : top;
        best = n[top][top], second = -1e300;
        for (int i = 0; i < 4; i++) {
            if (i != top) second = std::max(second, n[i][i]);
            vector[i] = v[i][top];
        }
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
    std::vector<double> depths_;
    bool exact_ = false;
    size_t firm_ = 0;  // the pairs of the steps before
    std::unordered_map<uint64_t, Bucket> buckets_;
    std::vector<Candidate> candidates_;
    std::vector<const Pair*> fit_;
    std::vector<Model> old_models_, new_models_;
    std::vector<Turned> turned_;
    std::vector<Group> groups_;
    std::vector<Point> points_;
    std::vector<uint8_t> alone_[2];  // an object that shares no vertex with those around it
    std::unordered_map<uint64_t, size_t> where_;
    std::unordered_map<uint64_t, std::pair<std::vector<const Model*>, std::vector<const Model*>>> same_model_;
    Way median_;
    Camera camera_;
    bool cut_ = false;  // `camera_` goes from one shot to another
    float speed_ = 0;
    std::vector<float> gone_, gone_before_;  // how far each object of the new frame went, and of the previous one (-1: not known)
};

// How far on the way (1: there) the picture shown `t` DS frames after a 3D frame came is, when that 3D frame
// is `span` DS frames after the one before and the display refreshes every `step` DS frames.
// With a whole number of refreshes per DS frame, the last one before the next 3D frame shows this one itself.
// Otherwise the refreshes fall anywhere, and even steps need a refresh more. No step (0): at any time.
inline double progress(double t, double step, int span) {
    if (step <= 0) return t / span;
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
    if (m.kind == Motion::Turning) {
        const Turn& turn = plan.turns[m.turn];
        const Vertex& was = from.verts[from.polys[from.objects[m.old_object].first + k].first + uint32_t(v)];
        const double part = 1 - t, now[4] = {double(out.clip[0]), double(out.clip[1]), double(out.clip[2]), double(out.clip[3])};
        double a[4], b[4], pa[3], pb[3], whole[3], some[3];
        if (turn.camera) camera.before(now, a);
        else std::copy(now, now + 4, a);
        for (int c = 0; c < 4; c++) b[c] = was.clip[c];
        turn.place(a, pa), turn.place(b, pb);
        for (int c = 0; c < 3; c++) pa[c] -= turn.now[c];
        turn.turned(pa, 1, whole), turn.turned(pa, part, some);
        double seen[4];  // by the camera of the previous frame
        for (int c = 0; c < 4; c++) seen[c] = a[c] + (b[c] - a[c]) * part;
        const double straight = seen[3];
        for (int c = 0; c < 3; c++) {
            // The turn, and what it does not explain, straight.
            some[c] += turn.now[c] + (turn.was[c] - turn.now[c]) * part + (pb[c] - turn.was[c] - whole[c]) * part;
            if (turn.size[c] > 0) seen[c == 2 ? 3 : c] = some[c] * turn.size[c];
        }
        seen[2] += (seen[3] - straight) * turn.slope;
        if (turn.camera) {
            double after[4];
            camera.after(seen, after);
            for (int c = 0; c < 4; c++) seen[c] = after[c] + (seen[c] - after[c]) * part;
        }
        for (int c = 0; c < 4; c++) out.clip[c] = int32_t(std::lround(std::clamp(seen[c], -2147483000.0, 2147483000.0)));
        return out;
    }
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
