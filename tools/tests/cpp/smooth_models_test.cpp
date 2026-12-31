// Rounder models (runtime/src/smooth_models.h), cleaner textures (clean_texture.h) and soft shadows (scene_light.h), on made-up shapes and pictures.
// Run by tools/tests/test_smooth_models.py.
#include "clean_texture.h"
#include "scene_light.h"
#include "smooth_models.h"

#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <map>
#include <set>
#include <string>
#include <tuple>

using namespace ntr;

namespace {

int g_failed = 0;
#define CHECK(x) \
    do { \
        if (!(x)) std::printf("line %d: %s\n", __LINE__, #x), g_failed++; \
    } while (0)

using smooth::Corner;
using smooth::Vec;

// A plain perspective, 20.12, row vectors: x and y as they are, w = -z.
const std::array<int32_t, 16> kProj = {4096, 0, 0, 0, 0, 4096, 0, 0, 0, 0, -4100, -4096, 0, 0, -800, 0};

void corner(smooth::Frame& f, const Vec& p) {
    Corner c = {};
    const double in[4] = {p.x, p.y, p.z, 4096};
    for (int col = 0; col < 4; col++) {
        double v = 0;
        for (int r = 0; r < 4; r++) v += in[r] * kProj[size_t(r * 4 + col)];
        c.clip[col] = int32_t(std::floor(v / 4096 + 0.5));
    }
    c.u = float(p.x), c.v = float(p.y);
    f.corners.push_back(c);
}
void poly(smooth::Frame& f, std::initializer_list<Vec> corners) {
    smooth::Poly& p = f.polys.emplace_back();
    p.first = uint32_t(f.corners.size());
    p.count = uint8_t(corners.size());
    p.attr = 0x1F0080;
    for (const Vec& c : corners) corner(f, c);
}
// The sides of an upright column of `sides` sides, 4 units wide, seen from 20 units; or all of it `times` larger.
smooth::Frame column(int sides, double times = 1) {
    smooth::Frame f;
    f.projs.push_back(kProj);
    const auto at = [&](int i, double y) {
        const double a = 2 * smooth::kPi * i / sides;
        return Vec{std::sin(a) * 2, y, std::cos(a) * 2 - 20} * (4096 * times);
    };
    for (int i = 0; i < sides; i++) poly(f, {at(i, 2), at(i, -2), at(i + 1, -2), at(i + 1, 2)});
    return f;
}
// A ball of the same size, `away` from the viewer: its sides go from long ones around the middle to short ones near its two ends.
smooth::Frame ball(double away = 20) {
    smooth::Frame f;
    f.projs.push_back(kProj);
    const auto at = [&](int around, int down) {
        const double a = 2 * smooth::kPi * (around % 10) / 10, b = smooth::kPi * down / 9;
        return Vec{std::sin(a) * std::sin(b) * 2, std::cos(b) * 2, std::cos(a) * std::sin(b) * 2 - away} * 4096;
    };
    for (int i = 0; i < 10; i++) {
        poly(f, {at(i, 0), at(i, 1), at(i + 1, 1)});
        for (int j = 1; j < 8; j++) poly(f, {at(i, j), at(i, j + 1), at(i + 1, j + 1), at(i + 1, j)});
        poly(f, {at(i, 8), at(i, 9), at(i + 1, 8)});
    }
    return f;
}
double radius(const Corner& c) {
    const double x = c.clip[0] / 4096.0, z = -c.clip[3] / 4096.0 + 20;
    return std::hypot(x, z);
}

void shapes() {
    smooth::Smoother s;
    std::vector<smooth::Smoother::Piece> pieces;

    // A box stays a box, and so does a flat floor of several polygons.
    const smooth::Frame box = column(4);
    s.prepare(box, 768);
    for (size_t i = 0; i < box.polys.size(); i++) CHECK(!s.pieces(i, pieces));
    smooth::Frame floor;
    floor.projs.push_back(kProj);
    for (int x = -3; x < 3; x++) {
        for (int z = 0; z < 3; z++) {
            const double k = 4096;
            poly(floor, {{x * k, -k, (-10 - z) * k}, {x * k, -k, (-9 - z) * k}, {(x + 1) * k, -k, (-9 - z) * k}, {(x + 1) * k, -k, (-10 - z) * k}});
        }
    }
    s.prepare(floor, 768);
    for (size_t i = 0; i < floor.polys.size(); i++) CHECK(!s.pieces(i, pieces));

    // Nor a tower: its sides are too long to be a character's.
    const smooth::Frame tower = column(8, 6);
    s.prepare(tower, 768);
    for (size_t i = 0; i < tower.polys.size(); i++) CHECK(!s.pieces(i, pieces));

    // A column of eight sides becomes round, in finer pieces when it is larger on the screen. Its upright sides are straight.
    const smooth::Frame eight = column(8);
    size_t before = 2;
    for (const int height : {200, 768, 4000}) {
        s.prepare(eight, height);
        size_t all = 0;
        double least = 9, most = 0;
        std::map<std::pair<std::array<int32_t, 3>, std::array<int32_t, 3>>, int> sides;  // of the pieces, on the screen
        for (size_t i = 0; i < eight.polys.size(); i++) {
            pieces.clear();
            CHECK(s.pieces(i, pieces));
            all += pieces.size();
            std::set<std::array<int32_t, 4>> places;
            for (const auto& piece : pieces) {
                for (int k = 0; k < 3; k++) {
                    const Corner &c = piece.corner[k], &d = piece.corner[(k + 1) % 3];
                    least = std::min(least, radius(c)), most = std::max(most, radius(c));
                    places.insert({c.clip[0], c.clip[1], c.clip[2], c.clip[3]});
                    std::array<int32_t, 3> a = {c.clip[0], c.clip[1], c.clip[3]}, b = {d.clip[0], d.clip[1], d.clip[3]};
                    if (b < a) std::swap(a, b);
                    sides[{a, b}]++;
                }
            }
            // The corners of the game are among them, as they came.
            for (int k = 0; k < 4; k++) {
                const Corner& c = eight.corners[eight.polys[i].first + size_t(k)];
                CHECK(places.count({c.clip[0], c.clip[1], c.clip[2], c.clip[3]}));
            }
        }
        CHECK(all >= before && all > 16);
        before = all;
        CHECK(least > (height == 200 ? 1.95 : 1.98) && most < 2.01);  // the flat sides are at 1.85 in their middle
        // No gap: each side is in two pieces, but for the open top and bottom.
        for (const auto& [side, times] : sides) {
            const auto rim = [](const std::array<int32_t, 3>& p) { return std::abs(std::abs(p[1]) - 2 * 4096) <= 200; };
            CHECK(times == 2 || (times == 1 && rim(side.first) && rim(side.second)));
        }
        if (g_failed) std::printf("at %d, %zu pieces, %f to %f\n", height, all, least, most);
    }

    // A ball, whose sides are not all cut as finely: no hole at any size, where polygons cut in 1, 4 and 16 meet.
    const smooth::Frame round = ball();
    bool mixed[2] = {};  // 1 beside 4, 4 beside 16
    for (int height = 40; height < 4000; height += height / 4) {
        s.prepare(round, height);
        std::map<std::pair<std::array<int32_t, 3>, std::array<int32_t, 3>>, int> sides;
        std::set<size_t> counts;
        for (size_t i = 0; i < round.polys.size(); i++) {
            pieces.clear();
            const bool cut = s.pieces(i, pieces);
            counts.insert(cut ? pieces.size() * 2 / (round.polys[i].count - 2) : 2);
            const auto side = [&](const Corner& c, const Corner& d) {
                std::array<int32_t, 3> a = {c.clip[0], c.clip[1], c.clip[3]}, b = {d.clip[0], d.clip[1], d.clip[3]};
                if (b < a) std::swap(a, b);
                sides[{a, b}]++;
            };
            if (!cut) {
                for (int k = 0; k < round.polys[i].count; k++) side(round.corners[round.polys[i].first + size_t(k)], round.corners[round.polys[i].first + size_t((k + 1) % round.polys[i].count)]);
            }
            for (const auto& piece : pieces) {
                for (int k = 0; k < 3; k++) side(piece.corner[k], piece.corner[(k + 1) % 3]);
            }
        }
        int gaps = 0;
        for (const auto& [side, times] : sides) gaps += times != 2;
        CHECK(gaps == 0);
        if (gaps) std::printf("at %d: %d sides\n", height, gaps);
        mixed[0] |= *counts.begin() == 2 && counts.size() > 1 && *counts.rbegin() <= 8;
        mixed[1] |= *counts.begin() <= 8 && *counts.rbegin() > 16;
    }
    CHECK(mixed[0] && mixed[1]);

    // A ball around the viewer: the sides that go behind are straight, and what is cut keeps a depth that goes with its
    // distance, or a piece that should be cut off would cover the picture.
    const smooth::Frame around = ball(1);
    s.prepare(around, 768);
    int beside = 0;
    for (size_t i = 0; i < around.polys.size(); i++) {
        pieces.clear();
        if (!s.pieces(i, pieces)) continue;
        bool behind = false;
        for (int k = 0; k < around.polys[i].count; k++) behind |= around.corners[around.polys[i].first + size_t(k)].clip[3] <= 0;
        beside += behind;
        for (const auto& piece : pieces) {
            for (const Corner& c : piece.corner) CHECK(std::abs(c.clip[2] - (c.clip[3] * (4100 / 4096.0) - 800)) < 400);
        }
    }
    CHECK(beside > 0);

    // Far away nothing of it could be seen: left as it is.
    s.prepare(eight, 4);
    for (size_t i = 0; i < eight.polys.size(); i++) CHECK(!s.pieces(i, pieces));

    // A flat drawing (no perspective) and a shadow stay.
    smooth::Frame flat = column(8);
    flat.projs[0][11] = 0, flat.projs[0][15] = 4096;
    s.prepare(flat, 768);
    for (size_t i = 0; i < flat.polys.size(); i++) CHECK(!s.pieces(i, pieces));
    smooth::Frame shadow = column(8);
    for (auto& p : shadow.polys) p.attr |= 0x30;
    s.prepare(shadow, 768);
    for (size_t i = 0; i < shadow.polys.size(); i++) CHECK(!s.pieces(i, pieces));
}

double apart(const clean::Pixel& a, const clean::Pixel& b) { return std::abs(a.r - b.r) + std::abs(a.g - b.g) + std::abs(a.b - b.b); }

void pictures() {
    const clean::Pixel red = {28, 4, 3, 31}, blue = {3, 5, 24, 31}, none = {};
    // One color stays that color.
    clean::Picture plain(16, 8);
    for (auto& p : plain.px) p = red;
    for (const auto& p : clean::clean(plain, {}).px) CHECK(apart(p, red) < 0.01 && p.a > 30.99f);

    // A slanted side: every pixel but those along it keeps its color exactly, and the staircase goes.
    clean::Picture slanted(32, 32);
    for (int y = 0; y < 32; y++)
        for (int x = 0; x < 32; x++) slanted.at(x, y) = x * 2 > y + 16 ? red : blue;
    const clean::Picture out = clean::clean(slanted, {});
    int between = 0;
    for (int y = 16; y < 112; y++) {
        for (int x = 0; x < 128; x++) {
            const double from = (x + 0.5) / 4 * 2 - ((y + 0.5) / 4 + 16);  // over 0: red
            const auto& p = out.at(x, y);
            if (from > 4) CHECK(apart(p, red) < 2);
            if (from < -4) CHECK(apart(p, blue) < 2);
            between += apart(p, red) > 8 && apart(p, blue) > 8;
        }
    }
    CHECK(between < 96 * 5);  // the side is a few new pixels wide, not one of the game's on each side

    // A dot of one pixel is still there; a speckle of one step is not.
    clean::Picture dot(16, 16);
    for (auto& p : dot.px) p = red;
    dot.at(8, 8) = blue;
    dot.at(3, 3).r -= 0.7f;
    const clean::Picture dotted = clean::clean(dot, {});
    CHECK(apart(dotted.at(34, 34), blue) < 12);
    CHECK(apart(dotted.at(14, 14), red) < 0.6);

    // What is empty lends no color to what is drawn beside it.
    clean::Picture cut(16, 16);
    for (int y = 0; y < 16; y++)
        for (int x = 0; x < 16; x++) cut.at(x, y) = x < 8 ? red : none;
    for (const auto& p : clean::clean(cut, {}).px) CHECK(p.a <= 0 || apart(p, red) < 0.01);

    // A texture that repeats has no side of its own: moved by half its width, its clean picture is moved as much.
    clean::Picture waves(16, 16), moved(16, 16);
    for (int y = 0; y < 16; y++)
        for (int x = 0; x < 16; x++) waves.at(x, y) = {float((x * 7 + y * 3) % 16 + 8), float(x * y % 16), 10, 31};
    for (int y = 0; y < 16; y++)
        for (int x = 0; x < 16; x++) moved.at((x + 8) % 16, y) = waves.at(x, y);
    const clean::Wrap repeats = {true, true, false, false};
    const clean::Picture one = clean::clean(waves, repeats), two = clean::clean(moved, repeats);
    for (int y = 0; y < 64; y++)
        for (int x = 0; x < 64; x++) CHECK(apart(one.at(x, y), two.at((x + 32) % 64, y)) < 0.05);
}

}  // namespace

// A floor eight units under the eye, and a wall that stands on it 20 units away (`wall`: or the floor alone).
void corners() {
    constexpr int kWidth = 512, kHeight = 384;
    constexpr uint32_t kEmpty = 0xFFFFFF;
    constexpr uint16_t kGray = 20 | 20 << 5 | 20 << 10;
    smooth::Frame scene;
    scene.projs.push_back(kProj);
    for (int i = 0; i < 20; i++) poly(scene, {{0, 0, -4096}, {4096, 0, -4096}, {0, 4096, -4096}});
    std::vector<uint8_t> sprite(size_t(kWidth * kHeight), 0);
    const auto draw = [&](bool wall, std::vector<uint32_t>& depth, bool economy = false, double* elapsed = nullptr) {
        depth.assign(size_t(kWidth * kHeight), kEmpty);
        std::vector<uint16_t> colors(depth.size(), kGray);
        for (int y = 0; y < kHeight; y++) {
            const double up = 1 - (y + 0.5) * 2 / kHeight;  // y / w on the screen
            double away = up < 0 ? -8 / up : 1e9;
            if (wall) away = std::min(away, 20.0);
            if (away > 90) continue;
            const double nz = (away * 4100 / 4096 - 800 / 4096.0) / away;
            for (int x = 0; x < kWidth; x++) depth[size_t(y * kWidth + x)] = uint32_t((nz * 0x4000 + 0x3FFF) * 0x200);
        }
        light::SceneLight light;
        const auto start = std::chrono::steady_clock::now();
        CHECK(light.begin(scene, {depth.data(), sprite.data(), kWidth, kHeight, 2, false, kEmpty}, economy));
        CHECK(light.rows() == (economy ? kHeight / 2 : kHeight));
        light.places(0, light.rows()), light.shade(0, light.rows()), light.soften(0, light.rows());
        for (int y = 0; y < kHeight; y++) {
            const size_t row = size_t(y * kWidth);
            light.apply(y, [&](int x) { return sprite[row + size_t(x)] ? ~0u : depth[row + size_t(x)]; }, [&](int x) -> uint16_t& { return colors[row + size_t(x)]; });
        }
        if (elapsed) *elapsed = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now()-start).count();
        return colors;
    };
    const auto mean = [&](const std::vector<uint16_t>& colors, int y) {
        double sum = 0;
        for (int j = 0; j < 4; j++) {
            for (int x = 100; x < 400; x++) sum += colors[size_t((y + j) * kWidth + x)] & 31;
        }
        return sum / 1200;
    };
    std::vector<uint32_t> depth;
    // Nothing stands on the floor: it keeps its color, and so does the empty sky.
    for (uint16_t c : draw(false, depth)) CHECK(c == kGray);
    // The foot of the wall is at 8/20 of half the height under the middle. Dark there, as before farther away.
    const auto colors = draw(true, depth);
    const int foot = kHeight / 2 + kHeight / 2 * 8 / 20;
    CHECK(mean(colors, foot) < 18.5);
    CHECK(mean(colors, foot + 60) == 20);
    CHECK(mean(colors, foot - 100) == 20);
    // Mobile's coarser geometry still finds the wall contact, leaves flat
    // planes/sky untouched, and cannot shade a sprite or a non-perspective UI.
    const auto coarse = draw(true, depth, true);
    std::printf("contact intensity: quality %.3f, economy %.3f (unshaded 20)\n", mean(colors, foot), mean(coarse, foot));
    CHECK(mean(coarse, foot) < 19.0);
    CHECK(mean(coarse, foot + 60) == 20);
    CHECK(mean(coarse, foot - 100) == 20);
    for (uint16_t c : draw(false, depth, true)) CHECK(c == kGray);
    if (std::getenv("NTR_LIGHT_BENCH")) {
        // A voluntary diagnostic on the same depth geometry, no game files.
        // Interleave profiles to limit effects of CPU temperature/other work.
        std::vector<double> times[2];
        for (int i=0; i<10; ++i) for (int p=0; p<2; ++p) {
            double ms = 0;
            draw(true, depth, p != 0, &ms);
            times[p].push_back(ms);
        }
        for (auto &t : times) std::sort(t.begin(), t.end());
        std::printf("AO passes at x2, median quality %.2f ms, economy %.2f ms (%.2fx)\n",
                    times[0][5], times[1][5], times[0][5]/times[1][5]);
    }
    if (const char* prefix = std::getenv("NTR_LIGHT_DIAGNOSTIC")) {
        auto write = [&](const char* suffix, const std::vector<uint16_t>& data) {
            const std::string path=std::string(prefix)+suffix+".ppm";
            if (FILE* f=std::fopen(path.c_str(),"wb")) {
                std::fprintf(f,"P6\n%d %d\n255\n",kWidth,kHeight);
                for (uint16_t c : data) {
                    const unsigned char rgb[]={static_cast<unsigned char>((c&31)*255/31),
                        static_cast<unsigned char>(((c>>5)&31)*255/31),static_cast<unsigned char>(((c>>10)&31)*255/31)};
                    std::fwrite(rgb,1,3,f);
                }
                std::fclose(f);
            }
        };
        write("-off", std::vector<uint16_t>(size_t(kWidth*kHeight),kGray));
        write("-quality", colors);
        write("-economy", coarse);
    }


    // What is drawn flat stays as it is.
    std::fill(sprite.begin(), sprite.end(), uint8_t(1));
    for (uint16_t c : draw(true, depth)) CHECK(c == kGray);
    for (uint16_t c : draw(true, depth, true)) CHECK(c == kGray);
    // A menu has no camera.
    smooth::Frame flat = scene;
    flat.projs[0] = {4096, 0, 0, 0, 0, 4096, 0, 0, 0, 0, 4096, 0, 0, 0, 0, 4096};
    light::SceneLight none;
    CHECK(!none.begin(flat, {depth.data(), sprite.data(), kWidth, kHeight, 2, false, kEmpty}));
}

int main() {
    shapes();
    pictures();
    corners();
    if (!g_failed) std::puts("ok");
    return g_failed ? 1 : 0;
}
