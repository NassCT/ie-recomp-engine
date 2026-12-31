#include "figure3d.h"

#include <algorithm>
#include <cmath>
#include <cstring>

namespace ntr::figure {
namespace {

using Bytes = std::vector<uint8_t>;
constexpr Matrix kStill = {{{1, 0, 0}, {0, 1, 0}, {0, 0, 1}, {0, 0, 0}}};
constexpr size_t kStack = 32;
constexpr size_t kMostCorners = 20000, kMostTexels = 1 << 18;  // far more than a character has

// Reads of a file: one past its end gives 0 and is remembered.
struct Reader {
    const Bytes& d;
    mutable bool bad = false;
    bool has(size_t at, size_t n) const {
        if (at <= d.size() && n <= d.size() - at) return true;
        bad = true;
        return false;
    }
    uint32_t u8(size_t at) const { return has(at, 1) ? d[at] : 0; }
    uint32_t u16(size_t at) const { return has(at, 2) ? uint32_t(d[at] | d[at + 1] << 8) : 0; }
    uint32_t u32(size_t at) const { return has(at, 4) ? u16(at) | u16(at + 2) << 16 : 0; }
    float fixed(size_t at) const { return float(int32_t(u32(at))) / 4096.f; }
    float half(size_t at) const { return float(int16_t(u16(at))) / 4096.f; }
    // The start of a section; 0: none.
    size_t section(const char* name) const {
        const uint32_t n = std::min(u16(14), 16u);
        for (uint32_t i = 0; i < n; i++) {
            const size_t at = u32(16 + 4 * i);
            if (at && has(at, 4) && !std::memcmp(&d[at], name, 4)) return at;
        }
        return 0;
    }
    // The records of a list: their names and where their data is.
    std::vector<std::pair<std::string, size_t>> records(size_t at) const {
        std::vector<std::pair<std::string, size_t>> out;
        const size_t rows = at + u16(at + 6), unit = u16(rows), names = rows + u16(rows + 2);
        for (uint32_t i = 0, n = u8(at + 1); i < n; i++) {
            if (!has(names + 16 * i, 16)) return {};
            const char* name = reinterpret_cast<const char*>(&d[names + 16 * i]);
            out.emplace_back(std::string(name, strnlen(name, 16)), rows + 4 + i * unit);
        }
        return out;
    }
};

Vec3 turned(const Vec3& v, const Matrix& m) {
    Vec3 out;
    for (int j = 0; j < 3; j++) out[j] = v[0] * m[0][j] + v[1] * m[1][j] + v[2] * m[2][j];
    return out;
}
Vec3 moved(const Vec3& v, const Matrix& m) {
    Vec3 out = turned(v, m);
    for (int j = 0; j < 3; j++) out[j] += m[3][j];
    return out;
}
Matrix then(const Matrix& a, const Matrix& b) { return {turned(a[0], b), turned(a[1], b), turned(a[2], b), moved(a[3], b)}; }
float length(const Vec3& v) { return std::sqrt(v[0] * v[0] + v[1] * v[1] + v[2] * v[2]); }
Vec3 times(const Vec3& v, float k) { return {v[0] * k, v[1] * k, v[2] * k}; }
Vec3 cross(const Vec3& a, const Vec3& b) {
    return {a[1] * b[2] - a[2] * b[1], a[2] * b[0] - a[0] * b[2], a[0] * b[1] - a[1] * b[0]};
}

using Turn = std::array<Vec3, 3>;
constexpr Turn kNoTurn = {{{1, 0, 0}, {0, 1, 0}, {0, 0, 1}}};

// The turn kept as two numbers: one axis stays.
Turn pivot(const Reader& r, size_t at, uint32_t axis, bool one, bool c, bool d) {
    const float a = r.half(at), b = r.half(at + 2);
    const int row = int(axis / 3), col = int(axis % 3);
    if (row > 2) {
        r.bad = true;
        return kNoTurn;
    }
    const int rows[2] = {row == 0 ? 1 : 0, row == 2 ? 1 : 2}, cols[2] = {col == 0 ? 1 : 0, col == 2 ? 1 : 2};
    Turn m{};
    m[row][col] = one ? -1.f : 1.f;
    m[rows[0]][cols[0]] = a, m[rows[0]][cols[1]] = b;
    m[rows[1]][cols[0]] = c ? -b : b, m[rows[1]][cols[1]] = d ? -a : a;
    return m;
}

Matrix matrix(const Vec3& scale, const Turn& turn, const Vec3& place) {
    return {times(turn[0], scale[0]), times(turn[1], scale[1]), times(turn[2], scale[2]), place};
}

// Where a node stands from the one above it, as the model was made.
Matrix rest(const Reader& r, size_t at) {
    const uint32_t flags = r.u16(at);
    size_t p = at + 4;
    const auto three = [&](bool there, Vec3 v) {
        if (!there) return v;
        for (float& x : v) x = r.fixed(p), p += 4;
        return v;
    };
    const Vec3 place = three(!(flags & 1), {});
    Turn turn = kNoTurn;
    if (!(flags & 2)) {
        if (flags & 8) {
            turn = pivot(r, p, flags >> 4 & 15, flags & 0x100, flags & 0x200, flags & 0x400);
            p += 4;
        } else {
            turn[0][0] = r.half(at + 2);
            for (size_t i = 1; i < 9; i++) turn[i / 3][i % 3] = r.half(p + 2 * (i - 1));
            p += 16;
        }
    }
    const Vec3 scale = three(!(flags & 4), {1, 1, 1});
    return matrix(scale, turn, place);
}

// A place of the script, and the scales above it: the games' models keep both apart, a scale stretches what is below it
// along that one's own axes.
struct Held {
    Matrix m = kStill;
    Vec3 s = {1, 1, 1};
    Matrix whole() const { return {times(m[0], s[0]), times(m[1], s[1]), times(m[2], s[2]), m[3]}; }
};
Held split(const Matrix& m) {
    Held out{m, {}};
    for (int i = 0; i < 3; i++) out.s[i] = length(m[i]), out.m[i] = times(m[i], out.s[i] > 1e-6f ? 1 / out.s[i] : 0);
    return out;
}

// The words that follow each command of a drawing list; -1: none of them.
int words(uint32_t c) {
    switch (c) {
        case 0x00: case 0x11: case 0x15: case 0x41: return 0;
        case 0x23: case 0x71: return 2;
        case 0x1B: case 0x1C: case 0x70: return 3;
        case 0x1A: return 9;
        case 0x17: case 0x19: return 12;
        case 0x16: case 0x18: return 16;
        case 0x34: return 32;
        case 0x10: case 0x12: case 0x13: case 0x14: case 0x40: case 0x50: case 0x60: case 0x72: return 1;
        default: return (c >= 0x20 && c <= 0x2B) || (c >= 0x30 && c <= 0x33) ? 1 : -1;
    }
}

// Follows a drawing list: the triangles it makes are added to `out`.
bool draw(const Reader& r, size_t p, size_t end, std::vector<std::pair<uint16_t, Corner>>& out,
          const std::function<uint16_t(int)>& joint) {
    int slot = -1;
    uint32_t kind = 0;
    Corner now;
    now.normal = {0, 0, 1};
    std::vector<std::pair<uint16_t, Corner>> run;
    const auto ten = [](uint32_t w, int i) { return float((int32_t(w >> (10 * i) & 1023) ^ 512) - 512); };
    const auto low = [](uint32_t w) { return float(int16_t(w)); };
    const auto high = [](uint32_t w) { return float(int16_t(w >> 16)); };
    while (p + 4 <= end) {
        const uint32_t commands = r.u32(p);
        p += 4;
        for (int k = 0; k < 4; k++) {
            const uint32_t c = commands >> (8 * k) & 255;
            const int count = words(c);
            if (count < 0 || (count && !r.has(p, size_t(count) * 4))) return false;
            const uint32_t w = count ? r.u32(p) : 0;
            Vec3& at = now.at;
            bool corner = true;
            switch (c) {
                case 0x23: at = {low(w) / 4096, high(w) / 4096, low(r.u32(p + 4)) / 4096}; break;
                case 0x24: at = {ten(w, 0) / 64, ten(w, 1) / 64, ten(w, 2) / 64}; break;
                case 0x25: at[0] = low(w) / 4096, at[1] = high(w) / 4096; break;
                case 0x26: at[0] = low(w) / 4096, at[2] = high(w) / 4096; break;
                case 0x27: at[1] = low(w) / 4096, at[2] = high(w) / 4096; break;
                case 0x28: for (int i = 0; i < 3; i++) at[i] += ten(w, i) / 4096; break;
                default: corner = false;
            }
            if (corner) {
                if (run.size() >= kMostCorners) return false;
                run.emplace_back(joint(slot), now);
            }
            if (c == 0x14) slot = int(w & 31);
            if (c == 0x21) now.normal = {ten(w, 0) / 512, ten(w, 1) / 512, ten(w, 2) / 512};
            if (c == 0x22) now.u = low(w) / 16, now.v = high(w) / 16;
            if (c == 0x40) kind = w & 3, run.clear();
            if (c == 0x41) {
                const size_t n = run.size();
                const auto add = [&](size_t a, size_t b, size_t e) { out.insert(out.end(), {run[a], run[b], run[e]}); };
                if (kind == 0) for (size_t i = 0; i + 2 < n; i += 3) add(i, i + 1, i + 2);
                if (kind == 1) for (size_t i = 0; i + 3 < n; i += 4) add(i, i + 1, i + 2), add(i, i + 2, i + 3);
                if (kind == 2) for (size_t i = 0; i + 2 < n; i++) i & 1 ? add(i + 1, i, i + 2) : add(i, i + 1, i + 2);
                if (kind == 3) for (size_t i = 0; i + 3 < n; i += 2) add(i, i + 1, i + 3), add(i, i + 3, i + 2);
                run.clear();
                if (out.size() > kMostCorners) return false;
            }
            p += size_t(count) * 4;
        }
    }
    return true;
}

// A texture in the colours of a palette. Not those made of blocks: these models have none.
bool picture(const Reader& r, size_t tex, uint32_t word, size_t palette, Picture& out) {
    const uint32_t kind = word >> 26 & 7;
    const int bits = kind == 2 ? 2 : kind == 3 ? 4 : kind == 7 ? 16 : kind == 1 || kind == 4 || kind == 6 ? 8 : 0;
    if (!bits) return false;
    out.width = 8 << (word >> 20 & 7), out.height = 8 << (word >> 23 & 7);
    const size_t n = size_t(out.width) * size_t(out.height), from = tex + r.u32(tex + 0x14) + size_t(word & 0xFFFF) * 8;
    if (n > kMostTexels || !r.has(from, n * size_t(bits) / 8)) return false;
    const size_t colours = kind == 7 ? 0 : tex + r.u32(tex + 0x38) + size_t(r.u16(palette)) * 8;
    out.rgba5.resize(n * 4);
    for (size_t i = 0; i < n; i++) {
        uint32_t c, a = 31;
        if (kind == 7) {
            c = r.u16(from + 2 * i), a = c >> 15 ? 31 : 0;
        } else {
            uint32_t v = r.d[from + i * size_t(bits) / 8] >> (i * size_t(bits) % 8) & ((1u << bits) - 1);
            if (kind == 1) a = (v >> 5) * 31 / 7, v &= 31;
            else if (kind == 6) a = v >> 3, v &= 7;
            else if (!v && word >> 29 & 1) a = 0;
            const size_t at = colours + 2 * v;
            c = at + 2 <= r.d.size() ? uint32_t(r.d[at] | r.d[at + 1] << 8) : 0;  // a short palette: black
        }
        out.rgba5[4 * i] = c & 31, out.rgba5[4 * i + 1] = c >> 5 & 31, out.rgba5[4 * i + 2] = c >> 10 & 31;
        out.rgba5[4 * i + 3] = uint8_t(a);
    }
    return true;
}

}  // namespace

Picture finer(const Picture& from) {
    Picture now = from;
    if (now.rgba5.empty()) return now;
    for (int turn = 0; turn < 2; turn++) {
        // Each texel becomes four; one of them takes its neighbours' colour where those two agree: a stair becomes a slope.
        const int w = now.width, h = now.height;
        Picture to{w * 2, h * 2, std::vector<uint8_t>(size_t(w) * size_t(h) * 16)};
        const auto at = [&](int x, int y) { return &now.rgba5[4 * (size_t(std::clamp(y, 0, h - 1)) * size_t(w) + size_t(std::clamp(x, 0, w - 1)))]; };
        const auto same = [](const uint8_t* a, const uint8_t* b) { return !std::memcmp(a, b, 4); };
        for (int y = 0; y < h; y++) {
            for (int x = 0; x < w; x++) {
                const uint8_t *up = at(x, y - 1), *down = at(x, y + 1), *left = at(x - 1, y), *right = at(x + 1, y), *own = at(x, y);
                const bool slopes = !same(up, down) && !same(left, right);
                const uint8_t* four[4] = {slopes && same(left, up) ? up : own, slopes && same(up, right) ? right : own,
                                          slopes && same(left, down) ? left : own, slopes && same(down, right) ? right : own};
                for (int k = 0; k < 4; k++) {
                    std::copy_n(four[k], 4, &to.rgba5[4 * (size_t(2 * y + k / 2) * size_t(2 * w) + size_t(2 * x + k % 2))]);
                }
            }
        }
        now = std::move(to);
    }
    for (size_t i = 0; i < now.rgba5.size(); i++) {
        if (i % 4 != 3) now.rgba5[i] = uint8_t(std::lround(31 * std::pow(float(now.rgba5[i]) / 31, 0.80f)));
    }
    return now;
}

bool Moves::read(std::vector<uint8_t> data) {
    d_ = std::move(data);
    const Reader r{d_};
    const size_t joints = r.section("JNT0");
    if (!joints) return false;
    const auto all = r.records(joints + 8);
    if (all.empty()) return false;
    at_ = joints + r.u32(all[0].second);
    frames_ = int(r.u16(at_ + 4)), nodes_ = int(r.u16(at_ + 6));
    std::vector<Matrix> first;
    return !r.bad && frames_ > 0 && nodes_ > 0 && nodes_ <= 64 && pose(0, first) && pose(frames_ - 1, first);
}

bool Moves::pose(int frame, std::vector<Matrix>& out) const {
    const Reader r{d_};
    const size_t at = at_, three = at + r.u32(at + 12), five = at + r.u32(at + 16);
    // Which two of the values kept a frame is between, and how far from the first: one in 1, 2 or 4 is kept, then each
    // of the last.
    const auto between = [&](uint32_t info, size_t& a, size_t& b) {
        const uint32_t step = info >> 30, last = info >> 16 & 0x1FFF, f = uint32_t(frame);
        a = b = f;
        if (!step) return 0.f;
        a = b = f >= last ? (last >> step) + f - last : f >> step;
        if (f >= last) return 0.f;
        b++;
        return float(f & ((1u << step) - 1)) / float(1u << step);
    };
    const auto number = [&](size_t p, size_t wide) {
        const uint32_t info = r.u32(p);
        const size_t from = at + r.u32(p + 4);
        const auto one = [&](size_t i) { return info & 0x20000000 ? r.half(from + 2 * wide * i) : r.fixed(from + 4 * wide * i); };
        size_t a, b;
        const float far = between(info, a, b);
        return far == 0 ? one(a) : one(a) * (1 - far) + one(b) * far;
    };
    const auto turn = [&](uint32_t index) -> Turn {
        const size_t i = index & 0x7FFF;
        if (index & 0x8000) {
            const uint32_t w = r.u16(three + 6 * i);
            return pivot(r, three + 6 * i + 2, w & 15, w & 0x10, w & 0x20, w & 0x40);
        }
        uint16_t v[5];
        for (size_t k = 0; k < 5; k++) v[k] = uint16_t(r.u16(five + 10 * i + 2 * k));
        uint16_t left = 0;
        for (const uint16_t w : {v[4], v[0], v[1], v[2], v[3]}) left = uint16_t(left << 3 | (w & 7));
        const auto long_ = [](uint16_t w) { return float(int16_t(w) >> 3) / 4096.f; };
        const Vec3 a = {long_(v[0]), long_(v[1]), long_(v[2])}, b = {long_(v[3]), long_(v[4]), long_(uint16_t(left << 3))};
        return {a, b, cross(a, b)};
    };
    out.assign(size_t(nodes_), kStill);
    for (int i = 0; i < nodes_; i++) {
        size_t p = at + r.u16(at + 20 + 2 * size_t(i));
        const uint32_t tag = r.u32(p);
        p += 4;
        // A node partly moved, the rest as the model was made: no movement read here has one.
        if (r.bad || tag >> 24 >= out.size() || tag & (4 | 0x80 | 0x400)) return false;
        if (tag & 1) continue;
        Vec3 place{}, scale = {1, 1, 1};
        Turn turned = kNoTurn;
        if (!(tag & 2)) {
            for (int k = 0; k < 3; k++) {
                const bool still = tag & (8u << k);
                place[k] = still ? r.fixed(p) : number(p, 1);
                p += still ? 4 : 8;
            }
        }
        if (!(tag & 0x40)) {
            if (tag & 0x100) {
                turned = turn(r.u16(p));
                p += 4;
            } else {
                const size_t from = at + r.u32(p + 4);
                size_t a, b;
                const float far = between(r.u32(p), a, b);
                turned = turn(r.u16(from + 2 * a));
                if (far != 0) {
                    const Turn to = turn(r.u16(from + 2 * b));
                    for (int k = 0; k < 3; k++) {
                        for (int j = 0; j < 3; j++) turned[k][j] = turned[k][j] * (1 - far) + to[k][j] * far;
                        turned[k] = times(turned[k], 1 / std::max(length(turned[k]), 1e-6f));
                    }
                }
                p += 8;
            }
        }
        if (!(tag & 0x200)) {
            for (int k = 0; k < 3; k++, p += 8) scale[k] = tag & (0x800u << k) ? r.fixed(p) : number(p, 2);
        }
        out[tag >> 24] = matrix(scale, turned, place);
    }
    return !r.bad;
}

void mix(std::vector<Matrix>& pose, const std::vector<Matrix>& to, float share) {
    for (size_t i = 0; i < std::min(pose.size(), to.size()); i++) {
        for (int k = 0; k < 4; k++) {
            const float want = length(pose[i][k]) * (1 - share) + length(to[i][k]) * share;
            for (int j = 0; j < 3; j++) pose[i][k][j] = pose[i][k][j] * (1 - share) + to[i][k][j] * share;
            if (k < 3) pose[i][k] = times(pose[i][k], want / std::max(length(pose[i][k]), 1e-6f));
        }
    }
}

bool Model::read(const std::vector<uint8_t>& model, const std::vector<uint8_t>& textures) {
    d_ = model;
    const Reader r{d_}, t{textures};
    const size_t models = r.section("MDL0"), tex = t.section("TEX0");
    if (!models || !tex) return false;
    const auto first = r.records(models + 8);
    if (first.empty()) return false;
    const size_t at = models + r.u32(first[0].second);
    script_ = at + r.u32(at + 4), envelopes_ = at + r.u32(at + 16);
    const size_t paints = at + r.u32(at + 8), shapes = at + r.u32(at + 12);
    grow_ = r.fixed(at + 0x1C);
    for (const auto& [name, row] : r.records(at + 0x40)) names_.push_back(name), nodes_.push_back(at + 0x40 + r.u32(row));

    struct Paint {
        std::string texture, palette;
    };
    std::vector<Paint> painted;
    for (const auto& [name, row] : r.records(paints + 4)) {
        const size_t m = paints + r.u32(row);
        Mesh& mesh = meshes_.emplace_back();
        mesh.repeat = r.u32(m + 20) & 0xF0000;
        mesh.sides = r.u32(m + 12) & 0xC0;
        painted.emplace_back();
    }
    for (const bool palette : {false, true}) {
        for (const auto& [name, row] : r.records(paints + r.u16(paints + (palette ? 2 : 0)))) {
            const size_t list = paints + r.u16(row);
            for (uint32_t i = 0, n = r.u8(row + 2); i < n; i++) {
                const uint32_t m = r.u8(list + i);
                if (m >= painted.size()) return false;
                (palette ? painted[m].palette : painted[m].texture) = name;
            }
        }
    }
    const auto pictures = t.records(tex + t.u16(tex + 0x0E)), palettes = t.records(tex + t.u32(tex + 0x34));
    const auto of = [](const auto& list, const std::string& name) -> size_t {
        for (const auto& [n, row] : list) if (n == name) return row;
        return 0;
    };
    for (size_t i = 0; i < meshes_.size(); i++) {
        const size_t p = of(pictures, painted[i].texture), c = of(palettes, painted[i].palette);
        // The number of the shirt is a texture of its own: some kits have none.
        if (!p || !picture(t, tex, t.u32(p), c, meshes_[i].picture)) meshes_[i].picture = {};
    }

    const auto lists = r.records(shapes);
    std::vector<std::pair<int, int>> drawn;
    std::vector<Matrix> world;
    if (!follow(nullptr, world, [&](int shape, int paint, const Matrix&, const std::vector<Matrix>&) {
            drawn.emplace_back(shape, paint);
            return drawn.size() < 256;
        })) return false;
    for (size_t n = 0; n < drawn.size(); n++) {
        const auto [shape, paint] = drawn[n];
        if (size_t(shape) >= lists.size() || size_t(paint) >= meshes_.size()) return false;
        const size_t s = shapes + r.u32(lists[size_t(shape)].second), from = s + r.u32(s + 8), size = r.u32(s + 12);
        if (!r.has(from, size)) return false;
        const auto joint = [&](int slot) {
            for (size_t i = 0; i < joints_.size(); i++) if (joints_[i].shape == int(n) && joints_[i].slot == slot) return uint16_t(i);
            joints_.push_back({int(n), slot});
            return uint16_t(joints_.size() - 1);
        };
        if (!draw(r, from, from + size, meshes_[size_t(paint)].corners, joint)) return false;
    }
    return !r.bad && !t.bad;
}

bool Model::stand(const std::vector<Matrix>* pose, std::vector<Matrix>& joints, const char* node, Matrix* named) const {
    joints.assign(joints_.size(), kStill);
    int n = 0;
    size_t next = 0;
    std::vector<Matrix> world;
    const Matrix grown = {{{grow_, 0, 0}, {0, grow_, 0}, {0, 0, grow_}, {0, 0, 0}}};
    if (!follow(pose, world, [&](int, int, const Matrix& now, const std::vector<Matrix>& stack) {
            for (; next < joints_.size() && joints_[next].shape == n; next++) {
                const int slot = joints_[next].slot;
                joints[next] = slot < 0 ? now : then(grown, stack[size_t(slot)]);
            }
            n++;
            return true;
        })) return false;
    if (!node) return true;
    for (size_t i = 0; i < names_.size(); i++) {
        if (names_[i] != node) continue;
        *named = world[i];
        return true;
    }
    return false;
}

// The script that draws the model: which node, which material, which shape.
bool Model::follow(const std::vector<Matrix>* pose, std::vector<Matrix>& world, const OnShape& shape) const {
    const Reader r{d_};
    world.assign(nodes_.size(), kStill);
    std::array<Held, kStack> stack{};
    std::vector<Matrix> whole(kStack, kStill);
    Held now;
    int paint = 0;
    bool seen = true;
    size_t p = script_;
    const auto slot = [&](uint32_t i) {
        if (i >= kStack) r.bad = true;
        return size_t(i % kStack);
    };
    const auto keep = [&](uint32_t i) { stack[slot(i)] = now, whole[slot(i)] = now.whole(); };
    for (int steps = 0; !r.bad && steps < 4096; steps++) {
        const uint32_t op = r.u8(p), option = op >> 5;
        const auto a = [&](size_t i) { return r.u8(p + 1 + i); };
        switch (op & 31) {
            case 0: p += 1; break;
            case 1: return true;
            case 2: seen = a(1) != 0, p += 3; break;
            case 3: now = stack[slot(a(0))], p += 2; break;
            case 4: paint = int(a(0)), p += 2; break;
            case 5:
                if (seen && !shape(int(a(0)), paint, now.whole(), whole)) return false;
                p += 2;
                break;
            case 6: {
                const uint32_t node = a(0);
                if (node >= nodes_.size()) return false;
                if (option == 2) now = stack[slot(a(3))];
                if (option == 3) now = stack[slot(a(4))];
                Held own = split(pose && node < pose->size() ? (*pose)[node] : rest(r, nodes_[node]));
                for (int i = 0; i < 3; i++) own.m[3][i] *= now.s[i];
                now.m = then(own.m, now.m);
                for (int i = 0; i < 3; i++) now.s[i] *= own.s[i];
                world[node] = now.whole();
                if (option & 1) keep(a(3));
                static constexpr size_t kSize[] = {4, 5, 5, 6};
                p += kSize[option & 3];
                break;
            }
            case 7: case 8: {  // a part that faces the camera: no player has one
                if (option & 2) now = stack[slot(a(option == 3 ? 2 : 1))];
                if (option & 1) keep(a(1));
                static constexpr size_t kSize[] = {2, 3, 3, 4};
                p += kSize[option & 3];
                break;
            }
            case 9: {  // a joint: several nodes, each with its share
                const uint32_t count = a(1);
                Matrix mixed{};
                for (uint32_t i = 0; i < count; i++) {
                    const size_t from = slot(a(2 + 3 * i));
                    const uint32_t node = a(3 + 3 * i);
                    const float share = float(a(4 + 3 * i)) / 256.f;
                    Matrix back;
                    for (size_t k = 0; k < 12; k++) back[k / 3][k % 3] = r.fixed(envelopes_ + size_t(node) * 84 + 4 * k);
                    const Matrix part = then(back, whole[from]);
                    for (int k = 0; k < 4; k++) for (int j = 0; j < 3; j++) mixed[k][j] += part[k][j] * share;
                }
                now = {mixed, {1, 1, 1}};
                keep(a(0));
                p += 3 + 3 * count;
                break;
            }
            case 10: p += 9; break;
            case 11:
                now.s = times(now.s, option == 0 ? grow_ : 1 / grow_);
                p += 1;
                break;
            case 12: case 13: p += 3; break;
            default: return false;
        }
    }
    return false;
}

std::unique_ptr<Figure> Figure::read(const Look& look, const std::vector<uint8_t>& skins, const Packed& packed) {
    auto out = std::make_unique<Figure>();
    // The skin: eight colours. The textures hold those of the first line, the game puts the character's own there.
    const auto tanned = [&](Bytes d) {
        constexpr size_t kSkin = 16;
        if (skins.size() < kSkin * (look.skin + 1)) return d;
        for (auto at = d.begin(); (at = std::search(at, d.end(), skins.begin(), skins.begin() + kSkin)) != d.end(); at += kSkin) {
            std::copy_n(skins.begin() + kSkin * look.skin, kSkin, at);
        }
        return d;
    };
    const uint32_t shape = look.wear[8] * 10000u;
    uint32_t skeleton = look.skeleton;
    Bytes body = packed("psb", shape + skeleton * 100 + look.build);
    if (body.empty()) body = packed("psb", shape + skeleton * 100);
    if (body.empty()) body = packed("psb", shape), skeleton = 0;
    const Bytes cloth = tanned(packed("ptb", look.wear[0] * 100u + look.wear[9]));
    const Bytes head = tanned(packed("psh", look.head * 100)), face = tanned(packed("psf", look.head * 100));
    if (body.empty() || cloth.empty() || head.empty() || face.empty()) return nullptr;
    // The file of a movement holds six parts (start, size): the third is the skeleton's.
    const auto movement = [&](uint32_t number, int frames, Moves& to) {
        const Bytes all = packed("pcm", number + skeleton);
        const Reader r{all};
        const size_t from = r.u32(20), size = r.u32(24);
        if (r.bad || !r.has(from, size)) return false;
        return to.read(Bytes(all.begin() + ptrdiff_t(from), all.begin() + ptrdiff_t(from + size))) && to.frames() > frames + 1;
    };
    if (!movement(6000000, kRunFrames, out->run_) || !movement(99999900, kStandFrames, out->stand_)) return nullptr;

    out->models_.resize(3);
    if (!out->models_[0].read(body, cloth) || !out->models_[1].read(head, head) || !out->models_[2].read(face, face)) return nullptr;
    Bytes boots = packed("pss", 1 + skeleton * 100);
    if (Model m; !boots.empty() && m.read(boots, boots)) out->models_.push_back(std::move(m));
    for (const Model& m : out->models_) for (const Mesh& mesh : m.meshes()) out->meshes_.push_back(&mesh);

    std::vector<std::vector<Corner>> all;
    if (!out->pose(0, 0, 0, all)) return nullptr;
    float top = 0;
    for (const auto& mesh : all) for (const Corner& c : mesh) top = std::max(top, c.at[1]);
    if (!(top > 1e-3f)) return nullptr;
    out->height_ = top;
    return out;
}

bool Figure::pose(float run, float wait, float effort, std::vector<std::vector<Corner>>& out, float head, float up) const {
    // Between two frames of a clip that goes round: its last frame is its first again.
    const auto at = [](const Moves& moves, int frames, float share, std::vector<Matrix>& to) {
        const float here = (share - std::floor(share)) * float(frames);
        const int f = std::min(int(here), frames - 1);
        std::vector<Matrix> next;
        if (!moves.pose(1 + f, to) || !moves.pose(2 + f, next)) return false;
        mix(to, next, here - float(f));
        return true;
    };
    const float c_up = std::cos(up), s_up = std::sin(up);
    std::vector<Matrix> pose, running;
    if (!at(stand_, kStandFrames, wait, pose)) return false;
    if (effort > 0) {
        if (!at(run_, kRunFrames, run, running)) return false;
        mix(pose, running, std::min(effort, 1.f));
    }
    out.resize(meshes_.size());
    size_t n = 0;
    Matrix hold = kStill;
    std::vector<Matrix> joints;
    for (size_t i = 0; i < models_.size(); i++) {
        const Model& m = models_[i];
        // The face has no skeleton: the head of the body carries it.
        const bool face = int(i) == face_;
        if (!m.stand(face ? nullptr : &pose, joints, i == 0 ? "head" : nullptr, &hold)) return false;
        if (face) for (Matrix& j : joints) j = then(j, hold);
        for (const Mesh& mesh : m.meshes()) {
            std::vector<Corner>& to = out[n++];
            to.clear();
            if (mesh.picture.rgba5.empty()) continue;
            to.reserve(mesh.corners.size());
            for (const auto& [joint, c] : mesh.corners) {
                Corner& now = to.emplace_back(c);
                now.at = moved(c.at, joints[joint]), now.normal = turned(c.normal, joints[joint]);
                now.normal = times(now.normal, 1 / std::max(length(now.normal), 1e-6f));
                if ((i != 1 && !face) || (head == 1 && up == 0)) continue;
                const auto raised = [&](const Vec3& v) { return Vec3{v[0], v[1] * c_up + v[2] * s_up, v[2] * c_up - v[1] * s_up}; };
                Vec3 from;
                for (int k = 0; k < 3; k++) from[k] = head * (now.at[k] - hold[3][k]);
                from = raised(from), now.normal = raised(now.normal);
                for (int k = 0; k < 3; k++) now.at[k] = hold[3][k] + from[k];
            }
        }
    }
    return true;
}

}  // namespace ntr::figure
