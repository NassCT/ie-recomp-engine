// The pictures between two 3D frames (runtime/src/frame_between.h) and when they are shown on a display
// faster than the game (runtime/src/smooth_clock.h). Run by tools/tests/test_frame_between.py.
#include "frame_between.h"
#include "frame_pacer.h"
#include "smooth_clock.h"

#include <cstdio>
#include <cstdlib>
#include <random>

using namespace ntr;
using namespace ntr::between;

namespace {

int g_failed = 0;
#define CHECK(x) \
    do { \
        if (!(x)) std::printf("line %d: %s\n", __LINE__, #x), g_failed++; \
    } while (0)

constexpr int32_t kW = 4096;

// A rectangle around (x, y) in native pixels from the centre of the screen, y up.
void quad(Frame& f, float x, float y, float w, float h, uint32_t texture, float u = 0, bool mirrored = false, float shear = 0) {
    f.objects.push_back({uint32_t(f.polys.size()), 1});
    Poly p;
    p.first = uint32_t(f.verts.size());
    p.count = 4;
    p.attr = 0x1F00C0;
    p.teximage = 3u << 26 | texture;
    p.palette = texture;
    p.vp[2] = 255, p.vp[3] = 191;
    f.polys.push_back(p);
    const float sx[4] = {-1, 1, 1, -1}, sy[4] = {1, 1, -1, -1};
    for (int i = 0; i < 4; i++) {
        Vertex v{};
        const float at = x + sx[i] * w / 2 * (mirrored ? -1 : 1) + sy[i] * shear;
        v.clip[0] = int32_t(at / 128 * kW), v.clip[1] = int32_t((y + sy[i] * h / 2) / 96 * kW), v.clip[3] = kW;
        v.u = u + (sx[i] > 0 ? 32.0f : 0.0f), v.v = sy[i] > 0 ? 0.0f : 32.0f;
        f.verts.push_back(v);
    }
}

float centre(const Frame& from, const Frame& to, const Plan& plan, size_t object, double t) {
    float x = 0;
    for (int v = 0; v < 4; v++) x += float(between_vertex(from, to, plan, object, 0, v, t).clip[0]) / kW * 128 / 4;
    return x;
}

bool near(double a, double b, double by = 0.1) { return std::fabs(a - b) <= by; }

// A place: the ground and its scenery, moved by `dx`.
void place(Frame& f, float dx, uint32_t first = 100) {
    for (int i = 0; i < 8; i++) quad(f, float(i * 30 - 105) + dx, 40, 28, 40, first + uint32_t(i));
}

void test_plan() {
    Planner planner;
    Plan plan;
    {  // the camera moves: everything halfway, at any point of the way
        Frame a, b;
        place(a, 0), place(b, -4);
        planner.plan(a, b, plan);
        CHECK(plan.usable && plan.vertices == 8 && plan.stayed == 0);
        CHECK(near(centre(a, b, plan, 3, 0.25), -15 - 1) && near(centre(a, b, plan, 3, 0.75), -15 - 3) && near(centre(a, b, plan, 3, 1), -19));
    }
    {  // two characters passing each other change places in the list: each keeps its own way
        Frame a, b;
        place(a, 0), place(b, 0);
        quad(a, -3, 0, 16, 24, 1), quad(a, 3, 0, 16, 24, 2);
        quad(b, 1, 0, 16, 24, 2), quad(b, -1, 0, 16, 24, 1);
        planner.plan(a, b, plan);
        CHECK(plan.usable && near(centre(a, b, plan, 8, 0.5), 2) && near(centre(a, b, plan, 9, 0.5), -2));
    }
    {  // alike (their shadows): the nearest ways
        Frame a, b;
        place(a, 0), place(b, -2);
        for (int i = 0; i < 5; i++) quad(a, float(i * 12), 0, 8, 4, 9);
        for (int i = 4; i >= 0; i--) quad(b, float(i * 12) - 2, 0, 8, 4, 9);
        planner.plan(a, b, plan);
        CHECK(plan.usable && plan.stayed == 0);
        for (size_t i = 0; i < 5; i++) CHECK(near(centre(a, b, plan, 8 + i, 0.5), double(4 - int(i)) * 12 - 1));
    }
    {  // a step of the walk: another picture, on the same way; turned round: never squeezed flat
        Frame a, b;
        place(a, 0), place(b, 0);
        quad(a, 0, 0, 16, 24, 1, 0), quad(b, 3, 0, 16, 24, 1, 32);
        quad(a, 40, 0, 16, 24, 2), quad(b, 42, 0, 16, 24, 2, 0, true);
        planner.plan(a, b, plan);
        CHECK(plan.usable && near(centre(a, b, plan, 8, 0.5), 1.5) && near(centre(a, b, plan, 9, 0.5), 41));
        CHECK(plan.motions[9].kind == Motion::Shift);
        const float left = float(between_vertex(a, b, plan, 9, 0, 0, 0.5).clip[0]) / kW * 128;
        CHECK(near(left, 41 + 8));  // still 16 wide
    }
    {  // a new one stays where it is; one that is gone is not drawn; one sent elsewhere does not slide there
        Frame a, b;
        place(a, 0), place(b, 0);
        quad(a, -90, 0, 16, 24, 5), quad(b, 60, 0, 16, 24, 6);
        quad(a, -60, -50, 16, 24, 7), quad(b, 50, 50, 16, 24, 7);
        planner.plan(a, b, plan);
        CHECK(plan.usable && plan.motions.size() == b.objects.size() && near(centre(a, b, plan, 8, 0.5), 60) && near(centre(a, b, plan, 9, 0.5), 50) && plan.jumped == 1);
    }
    {  // another place; a camera cut in the same one
        Frame a, b, c;
        place(a, 0), place(b, 0, 300), place(c, 60);
        planner.plan(a, b, plan);
        CHECK(!plan.usable);
        planner.plan(a, c, plan);
        CHECK(!plan.usable);
    }
    {  // a ball in three pieces that share vertices: a small turn is followed, a big one never tears or shrinks it
        const auto ball = [](Frame& f, float x, double turned) {
            for (int piece = 0; piece < 3; piece++) {
                f.objects.push_back({uint32_t(f.polys.size()), 1});
                Poly& p = f.polys.emplace_back();
                p.first = uint32_t(f.verts.size()), p.count = 3, p.attr = 0x1F0080, p.teximage = 0x2A330000, p.palette = 7;
                p.vp[2] = 255, p.vp[3] = 191;
                for (int v = 0; v < 3; v++) {
                    const double at = turned + (piece + (v == 2 ? 1 : 0)) * 2.0943951;
                    Vertex& vert = f.verts.emplace_back();
                    const double out = v == 0 ? 0 : 20;
                    vert.clip[0] = int32_t(std::lround((x + out * std::cos(at)) / 128 * kW));
                    vert.clip[1] = int32_t(std::lround(out * std::sin(at) / 96 * kW));
                    vert.clip[3] = int32_t(kW);
                }
            }
        };
        Frame a, b, c;
        place(a, 0), place(b, 0), place(c, 0);
        ball(a, 10, 0), ball(b, 14, 0.2), ball(c, 14, 1.9);
        planner.plan(a, b, plan);
        CHECK(plan.usable && plan.motions[8].kind == Motion::Vertices && plan.motions[10].kind == Motion::Vertices);
        planner.plan(a, c, plan);
        CHECK(plan.usable);
        for (size_t i = 8; i < 11; i++) {
            CHECK(plan.motions[i].kind == Motion::Shift);
            const Vertex hub = between_vertex(a, c, plan, i, 0, 0, 0.5), rim = between_vertex(a, c, plan, i, 0, 1, 0.5);
            CHECK(near(double(hub.clip[0]) / kW * 128, 12));  // together, halfway
            CHECK(std::fabs(std::hypot(double(rim.clip[0] - hub.clip[0]) / kW * 128, double(rim.clip[1] - hub.clip[1]) / kW * 96) - 20) < 0.1);
        }
    }
    {  // the parts of a glow, its texture sliding: followed in their order, faster than the place; one that ends while
       // another starts far away is not the same one
        const auto glow = [](Frame& f, float x, float y, float u) {
            quad(f, x, y, 10, 10, 7, u);
            f.polys.back().attr = 10u << 16 | 0xC0;
        };
        for (const float gone : {50.0f, 100.0f}) {
            Frame a, b;
            place(a, 0), place(b, 0);
            glow(a, -50, 0, 0), glow(a, -50, 20, 0), glow(b, -50 + gone, 0, 32), glow(b, -50 + gone, 20, 32);
            planner.restart();
            planner.plan(a, b, plan);
            const double half = gone > 64 ? -50 + gone : -50 + gone / 2;
            CHECK(plan.usable && near(centre(a, b, plan, 8, 0.5), half) && near(centre(a, b, plan, 9, 0.5), half));
        }
    }
    {  // two projections by turns, the camera in the one most is seen through: what the other shows does not follow it
        const auto shot = [](Frame& f, double turned, bool more, double mark = 0) {
            const double c = std::cos(turned), s = std::sin(turned), far = 200;
            const double view[4][4] = {{c, 0, -s, -s}, {0, 4.0 / 3, 0, 0}, {-s, 0, -c, -c}, {0, 0, far - 2, far}};
            const double still[4][4] = {{1, 0, 0, 0}, {0, 4.0 / 3, 0, 0}, {0, 0, -1, -1}, {0, 0, -2, 0}};
            const auto card = [&f](const double (&m)[4][4], double x, double y, double z, uint32_t texture) {
                int32_t seen[16];
                for (int i = 0; i < 16; i++) seen[i] = int32_t(std::lround(m[i / 4][i % 4] * 4096));
                f.begin(seen);
                const Object object{f.objects.back()};
                f.objects.pop_back();
                quad(f, 0, 0, 0, 0, texture);
                f.objects.back() = {object.first, 1, object.flat, object.projection};
                const double corner[4][2] = {{0, 0}, {8, 0}, {8, 12}, {0, 12}};
                for (int v = 0; v < 4; v++) {
                    const double place[4] = {x + corner[v][0], y + corner[v][1], z, 1};
                    for (int c2 = 0; c2 < 4; c2++) {
                        double sum = 0;
                        for (int r = 0; r < 4; r++) sum += place[r] * m[r][c2];
                        f.verts[f.verts.size() - 4 + size_t(v)].clip[c2] = int32_t(std::lround(sum * 4096));
                    }
                }
            };
            for (int i = 0; i < 12; i++) {
                card(view, i * 14 - 80, i % 3 * 12 - 10, i % 4 * 9, 100 + uint32_t(i));
                if (i % 2) card(still, i * 8 - 60, 30, -100, 200 + uint32_t(i));
            }
            for (int i = 0; i < 4 + more; i++) card(still, i * 10 - 20, -30, -100, 300 + uint32_t(i));
            if (mark != 0) card(still, mark, 0, -100, 400);
        };
        Frame a, b;
        shot(a, 0.1, false), shot(b, 0.2, true);
        planner.restart();
        planner.plan(a, b, plan);
        CHECK(b.projections.size() == 2 && plan.usable && plan.camera.exact);
        for (size_t i = 0; i < b.objects.size(); i++) {
            if (b.objects[i].projection == 1) continue;
            const Vertex half = between_vertex(a, b, plan, i, 0, 0, 0.5);
            const Vertex& now = b.verts[b.polys[b.objects[i].first].first];
            CHECK(near(128.0 * half.clip[0] / half.clip[3], 128.0 * now.clip[0] / now.clip[3], 0.05));
        }
        // A mark over the place that went from one character to another jumps, it does not slide. One that starts to
        // move or that was already fast is followed.
        const auto kind = [&](std::initializer_list<double> marks, bool gap = false) {
            std::vector<Frame> f;
            for (const double mark : marks) shot(f.emplace_back(), 0.1 + 0.02 * double(f.size()), false, mark);
            planner.restart();
            for (size_t i = 1; i < f.size(); i++) {
                if (gap && i + 1 == f.size()) planner.forget();  // the frame before came without a plan
                planner.plan(f[i - 1], f[i], plan);
                CHECK(plan.usable && plan.camera.exact);
            }
            return plan.motions.back().kind;
        };
        CHECK(kind({1, 2, 22}) == Motion::Stay && plan.jumped == 1);
        CHECK(kind({1, 2, 22, 2}) == Motion::Stay);  // and back at once
        CHECK(kind({1, 1, 7}) != Motion::Stay && kind({1, 16, 36}) != Motion::Stay && kind({1, 2, 22}, true) != Motion::Stay);
    }
    {  // seen through the game's projections, camera in them: a new piece of scenery comes from where it was, a panel that
       // appears over the picture does not, a wheel turns round its centre, its texture sliding
        const auto shot = [](Frame& f, double turned, double wheel, bool more) {
            const double c = std::cos(turned), s = std::sin(turned), far = 200;  // a camera that turns round y, 200 before z = 0
            const double view[4][4] = {{c, 0, -s, -s}, {0, 4.0 / 3, 0, 0}, {-s, 0, -c, -c}, {0, 0, far - 2, far}};
            const int32_t panel[16] = {48, 0, 0, 0, 0, 64, 0, 0, 0, 0, -3, 0, -6144, 6144, -6144, 6144};
            int32_t m[16];
            for (int i = 0; i < 16; i++) m[i] = int32_t(std::lround(view[i / 4][i % 4] * 4096));
            const auto piece = [&f](const int32_t* seen, std::initializer_list<std::array<double, 3>> at, uint32_t texture, float slid) {
                Poly p;
                p.first = uint32_t(f.verts.size()), p.count = uint8_t(at.size());
                p.attr = 0x1F00C0, p.teximage = 3u << 26 | texture, p.palette = texture, p.vp[2] = 255, p.vp[3] = 191;
                f.polys.push_back(p);
                f.objects.back().count++;
                for (const auto& v : at) {
                    Vertex& vert = f.verts.emplace_back();
                    const double place[4] = {v[0], v[1], v[2], 1};
                    for (int x = 0; x < 4; x++) {
                        double sum = 0;
                        for (int r = 0; r < 4; r++) sum += place[r] * seen[r * 4 + x];
                        vert.clip[x] = int32_t(std::lround(sum));
                    }
                    vert.u = float(v[0]) + slid, vert.v = float(v[1]);
                }
            };
            for (int i = 0; i < 10; i++) {
                const double x = i * 20 - 90, z = i % 3 * 15;
                if (i == 9 && !more) continue;
                f.begin(m), piece(m, {{x, 0, z}, {x + 10, 0, z}, {x + 10, 30, z}, {x, 30, z}}, 50 + uint32_t(i), 0);
            }
            f.begin(m);
            for (int i = 0; i < 6; i++) {  // flat on the ground, seen from the side
                const double a = wheel + i * 1.0471976, b = a + 1.0471976;
                piece(m, {{0, 20, 0}, {30 * std::cos(a), 20, 30 * std::sin(a)}, {30 * std::cos(b), 20, 30 * std::sin(b)}}, 90, 0);
                for (int v = 0; v < 3; v++) f.verts[f.verts.size() - 3 + size_t(v)].u = float(i * 3 + v) + float(wheel * 10);
            }
            if (more) f.begin(panel), piece(panel, {{0, 0, 0}, {256, 0, 0}, {256, 192, 0}, {0, 192, 0}}, 99, 0);
        };
        Frame a, b, half;
        shot(a, 0.10, 0, false), shot(b, 0.14, 0.8, true), shot(half, 0.12, 0.4, true);
        planner.restart();
        planner.plan(a, b, plan);
        CHECK(plan.usable && plan.camera.exact && plan.motions[9].kind == Motion::Scenery);
        CHECK(plan.motions[10].kind == Motion::Turning && plan.motions[11].kind == Motion::Stay);
        for (size_t i = 0; i < 12; i++) {
            for (uint32_t k = 0; k < b.objects[i].count; k++) {
                for (int v = 0; v < 3; v++) {
                    const Vertex mid = between_vertex(a, b, plan, i, k, v, 0.5), there = between_vertex(a, b, plan, i, k, v, 1);
                    const Vertex& real = half.verts[half.polys[half.objects[i].first + k].first + uint32_t(v)];
                    const Vertex& last = b.verts[b.polys[b.objects[i].first + k].first + uint32_t(v)];
                    for (int c = 0; c < 2; c++) {
                        const double size = c ? 96 : 128;
                        CHECK(near(mid.clip[c] * size / mid.clip[3], real.clip[c] * size / real.clip[3], 0.15));
                        CHECK(near(there.clip[c] * size / there.clip[3], last.clip[c] * size / last.clip[3], 0.05));
                    }
                }
            }
        }
        const Vertex rim = between_vertex(a, b, plan, 10, 2, 1, 0);
        const Vertex& was = a.verts[a.polys[a.objects[9].first + 2].first + 1];
        CHECK(near(rim.clip[0] * 128.0 / rim.clip[3], was.clip[0] * 128.0 / was.clip[3], 0.05));
        // A camera that already moved fast: further on its way, then somewhere else.
        Frame first, second, on, elsewhere;
        shot(first, 0, 0, false), shot(second, 0.2, 0, false), shot(on, 0.55, 0, false), shot(elsewhere, 0.7, 0, false);
        for (const bool cut : {false, true}) {
            planner.restart();
            planner.plan(first, second, plan);
            planner.plan(second, cut ? elsewhere : on, plan);
            CHECK(plan.usable == !cut);
        }
    }
    {  // a fast camera that was already fast is followed
        Planner running;
        Frame f[4];
        for (int i = 0; i < 4; i++) place(f[i], float(i * (i + 1)) * 2.5f);  // 5, 10, 15 pixels
        for (int i = 0; i < 3; i++) {
            running.plan(f[i], f[i + 1], plan);
            CHECK(plan.usable);
        }
    }
    {  // nothing, and behind the camera: no division, nothing out of place
        Frame a, b;
        planner.plan(a, b, plan);
        CHECK(!plan.usable);
        place(a, 0), place(b, 0);
        quad(a, 0, 0, 16, 24, 1), quad(b, 0, 0, 16, 24, 1);
        a.verts[a.verts.size() - 2].clip[3] = 0;
        b.verts[b.verts.size() - 2].clip[3] = -5;
        planner.plan(a, b, plan);
        CHECK(plan.usable && between_vertex(a, b, plan, 8, 0, 3, 1).clip[0] == b.verts.back().clip[0]);
    }
}

// A display of `true_hz` that says `hz`, a game whose frames take `work_ms` and whose pictures in between take
// `extra_ms`, both a little irregular. The display queues one picture.
struct Run {
    uint64_t frames = 0, unseen = 0, refreshes = 0, repeated = 0;
    double worst_step = 0;  // how far from even the motion on two refreshes in a row is, in DS frames of motion
    bool kept = true;
};
Run play(double hz, double true_hz, uint64_t period, double work_ms, double extra_ms, double seconds, double hiccup_ms = 0) {
    std::mt19937 rng(7);
    std::uniform_real_distribution<double> noise(0.8, 1.2);
    const double refresh = 1e9 / true_hz;
    SmoothClock clock;
    double now = 1e9, free_at = now;
    clock.configure(uint64_t(now), period, hz);
    Run r;
    double last_shown = -1, last_refresh = -1, game = 0;
    const double end = now + seconds * 1e9, settled = now + 0.5e9;
    double work = 0;
    // Something moving evenly, drawn by the game at every second DS frame: where it is shown.
    auto place = [&](double offset) {
        const double came = std::floor(game / 2) * 2;
        return came - 2 + 2 * std::min(1.0, progress(game + offset - came, clock.step(), 2));
    };
    auto present = [&](double moment) {
        now += double(clock.hold_ns(uint64_t(now)));
        const double before = now;
        now = std::max(now, free_at);  // the queue holds one: waits until the one before is on screen
        const double on = std::floor(now / refresh + 1 + 1e-6) * refresh;
        free_at = on;
        if (now > settled) {
            if (last_refresh >= 0) {
                const double gone = std::round((on - last_refresh) / refresh);
                r.refreshes += uint64_t(gone);
                r.repeated += uint64_t(gone) - 1;
                if (gone == 1) r.worst_step = std::max(r.worst_step, std::fabs(moment - last_shown - clock.step()));
            }
            last_refresh = on;
        }
        last_shown = moment;
        return clock.shown(uint64_t(now), uint64_t(now - before));
    };
    SmoothClock::Next next = clock.next();
    while (now < end && r.kept) {
        const bool unseen = next.what == SmoothClock::Next::RunUnseen;
        const double offset = next.offset, start = now;
        double cost = work_ms * 1e6 * noise(rng);
        if (hiccup_ms > 0 && r.frames % 300 == 299) cost += hiccup_ms * 1e6;
        now += cost;
        work = cost;
        r.frames++;
        if (unseen) {
            r.unseen++;
            next = clock.unseen(uint64_t(now));
        } else {
            next = present(place(offset));
            while (next.what == SmoothClock::Next::Between) {
                const double extra = extra_ms * 1e6 * noise(rng);
                now += extra;
                work += extra;
                next = present(place(next.offset));
            }
        }
        game += 1;
        r.kept = clock.keep(uint64_t(now), uint64_t(work));
        (void)start;
    }
    r.refreshes = std::max<uint64_t>(r.refreshes, 1);
    return r;
}

void test_clock() {
    const struct {
        double hz;
        uint64_t period;
    } displays[] = {{120, uint64_t(2e9 / 120)}, {144, kDsFrameNs}, {165, kDsFrameNs}, {75, kDsFrameNs}, {90, kDsFrameNs}, {240, uint64_t(4e9 / 240)}};
    for (const auto& d : displays) {
        for (double off : {1.0, 1.0007, 0.9993}) {
            const Run r = play(d.hz, d.hz * off, d.period, 4, 0.5, 60);
            const double rate = double(r.frames) / 60, wanted = 1e9 / double(d.period) * off;
            if (!r.kept || !near(rate, wanted, 0.3) || r.repeated > 3 || r.worst_step > 1e-3)
                std::printf("%.0f Hz (x%.4f): kept %d, %.2f frames/s, %llu refreshes, %llu repeated, step off by %.4f\n", d.hz, off, r.kept, rate,
                            (unsigned long long)r.refreshes, (unsigned long long)r.repeated, r.worst_step), g_failed++;
        }
    }
    {  // hiccups: the time is made up, nothing is left behind
        const Run r = play(120, 120, uint64_t(2e9 / 120), 4, 0.5, 60, 40);
        CHECK(r.kept && near(double(r.frames) / 60, 60, 0.3));
    }
    {  // too slow for the pictures in between
        CHECK(!play(120, 120, uint64_t(2e9 / 120), 11, 6, 20).kept);
        CHECK(!play(144, 144, kDsFrameNs, 15, 2, 20).kept);
    }
    {  // it rests longer each time
        SmoothClock c;
        c.configure(0, kDsFrameNs, 144);
        uint64_t now = 0, rest[3] = {};
        for (uint64_t& r : rest) {
            while (c.keep(now, kDsFrameNs)) now += kDsFrameNs;
            CHECK(c.resting(now));
            r = c.rest_ns();
            now += r;
            CHECK(!c.resting(now));
            c.configure(now, kDsFrameNs, 144);
        }
        CHECK(rest[0] == SmoothClock::kFirstRestNs && rest[1] == 2 * rest[0] && rest[2] == 2 * rest[1]);
        while (c.keep(now, kDsFrameNs)) now += kDsFrameNs;
        CHECK(c.resting(now) && c.rest_ns() == 2 * rest[2]);
        c.forget();  // another setting: at once, and the next rest is short again
        CHECK(!c.resting(now));
        c.configure(now, kDsFrameNs, 144);
        while (c.keep(now, kDsFrameNs)) now += kDsFrameNs;
        CHECK(c.rest_ns() == SmoothClock::kFirstRestNs);
    }
    // No limit: the game keeps its pace whatever a picture takes, each picture is later than the one before, and
    // there are as many as fit.
    for (const double picture_ms : {0.2, 1.0, 3.0, 12.0}) {
        SmoothClock c;
        c.configure(0, kDsFrameNs, 0);
        std::mt19937 random(7);
        uint64_t now = 0, runs = 0, pictures = 0;
        double latest = -1;
        const uint64_t frame = 4000000;
        const auto take = [&](double ms) { now += uint64_t(ms * 1e6 * (0.8 + 0.4 * double(random() % 1000) / 1000)); };
        SmoothClock::Next next = c.next();
        while (now < 20 * SmoothClock::kSecondNs) {
            now += c.wait_ns(now);
            c.started(now);
            runs++;
            now += frame;
            if (next.what == SmoothClock::Next::RunUnseen) {
                next = c.unseen(now);
                continue;
            }
            do {
                const double at = double(runs - 1) + next.offset;
                if (next.offset < 0 || next.offset > 1 || at < latest - 1e-9) std::printf("%.1f ms: %.4f after %.4f\n", picture_ms, at, latest), g_failed++;
                latest = at;
                pictures++;
                take(next.what == SmoothClock::Next::Run ? 0.3 : picture_ms);
                next = c.shown(now, 0);
                if (next.what == SmoothClock::Next::Between && pictures % 50 == 0) next = c.still();  // nothing more moves
            } while (next.what == SmoothClock::Next::Between);
            CHECK(c.keep(now, frame));
        }
        const double fps = double(pictures) / 20, fit = kDsFrameHz * std::max(1.0, (1e3 / kDsFrameHz - 4.3) / picture_ms);
        if (!near(double(runs) / 20, kDsFrameHz, 0.1) || fps < 0.75 * fit || fps > 1.1 * fit + kDsFrameHz)
            std::printf("%.1f ms: %.2f frames/s, %.0f pictures/s of about %.0f\n", picture_ms, double(runs) / 20, fps, fit), g_failed++;
    }
    // No limit: after one hitch the pictures in between come back; very short ones still move on.
    for (const double picture_ns : {1e6, 5e4}) {
        SmoothClock c;
        c.configure(0, kDsFrameNs, 0);
        uint64_t now = 0;
        int second[4] = {};
        double at = -1;
        SmoothClock::Next next = c.next();
        for (int frame = 0; frame < 240; frame++) {
            now += c.wait_ns(now);
            c.started(now);
            now += 3000000;
            if (next.what == SmoothClock::Next::RunUnseen) {
                next = c.unseen(now);
                continue;
            }
            next = c.shown(now, 0);
            while (next.what == SmoothClock::Next::Between) {
                if (next.offset < 1 && !(next.offset > at + 0.01)) std::printf("%.4f after %.4f\n", next.offset, at), g_failed++;
                at = next.offset;
                now += uint64_t(frame == 60 && !second[1] ? 15e6 : picture_ns);
                second[frame / 60]++;
                next = c.shown(now, 0);
            }
            at = -1;
        }
        if (second[1] < 0.8 * second[0] || second[3] < 0.95 * second[0]) std::printf("%d %d %d %d\n", second[0], second[1], second[2], second[3]), g_failed++;
    }
    {  // where the first picture of the next frame falls is known a frame before
        SmoothClock c;
        c.configure(0, kDsFrameNs, 144);
        SmoothClock::Next next = c.next();
        for (int i = 0; i < 200; i++) {
            CHECK(next.what == SmoothClock::Next::Run && next.offset >= 0 && next.offset < c.step() + 1e-6);
            const double after = next.next_offset;
            do next = c.shown(c.due(), SmoothClock::kWaitedNs);
            while (next.what == SmoothClock::Next::Between);
            CHECK(near(next.offset, after, 1e-4));
        }
    }
}

}  // namespace

int main() {
    test_plan();
    test_clock();
    if (g_failed) return std::printf("%d checks failed\n", g_failed), 1;
    std::puts("ok");
    return 0;
}
