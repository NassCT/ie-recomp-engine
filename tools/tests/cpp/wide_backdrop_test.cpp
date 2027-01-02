// The sky of a set that ends in the extra columns (wide_backdrop.h), with the numbers of IE2's Parliament.
#include "wide_backdrop.h"

#include <cstdio>
#include <cstdlib>

struct Vertex {
    float rgb[3] = {31, 31, 31};
    float u = 0, v = 0, x = 0, y = 0, z = 0, w = 1;
};
struct Polygon {
    Vertex vert[10];
    int count = 4;
    uint32_t attr = 31u << 16 | 0x80, teximage = 3u << 26;
    bool translucent = false;
    float y_top = 0, y_bottom = 192;
};

#define CHECK(x) do { if (!(x)) { std::printf("line %d: %s\n", __LINE__, #x); std::exit(1); } } while (0)

static Vertex at(float x, float y, float z, float w, float u, float v) {
    Vertex o;
    o.x = x, o.y = y, o.z = z, o.w = w, o.u = u, o.v = v;
    return o;
}

// u at a point of the screen, by the plane of the corners 0, 1, 2.
static float u_at(const Polygon& p, float x, float y) {
    const Vertex &a = p.vert[0], &b = p.vert[1], &c = p.vert[2];
    const float det = (b.x - a.x) * (c.y - a.y) - (c.x - a.x) * (b.y - a.y);
    const float s = ((x - a.x) * (c.y - a.y) - (c.x - a.x) * (y - a.y)) / det, t = ((b.x - a.x) * (y - a.y) - (x - a.x) * (b.y - a.y)) / det;
    const auto mix = [&](float fa, float fb, float fc) { return fa + s * (fb - fa) + t * (fc - fa); };
    return mix(a.u / a.w, b.u / b.w, c.u / c.w) / mix(1 / a.w, 1 / b.w, 1 / c.w);
}

static std::vector<Polygon> parliament() {
    Polygon sky, house, cloud;
    sky.vert[0] = at(31, 0, 0.9953f, 941798, 0, -70), sky.vert[1] = at(27, 181, 0.9951f, 916080, 0, -70);
    sky.vert[2] = at(340, 184, 0.9930f, 741731, 31, -70), sky.vert[3] = at(340, 0, 0.9932f, 760673, 31, -70);
    house.vert[0] = at(242, 186, 0.9931f, 750190, 512, 64), house.vert[1] = at(241, 148, 0.9931f, 754450, 512, 0);
    house.vert[2] = at(15, 167, 0.9947f, 881320, 0, 0), house.vert[3] = at(15, 183, 0.9947f, 879190, 0, 64);
    cloud.count = 3, cloud.translucent = true, cloud.teximage |= 3u << 16;
    cloud.vert[0] = at(20, 6, 0.9950f, 918204, 64, 0), cloud.vert[1] = at(16, 165, 0.9948f, 896052, 64, 64);
    cloud.vert[2] = at(122, 55, 0.9942f, 843890, 128, 0);
    return {sky, house, cloud};
}

int main() {
    const auto before = parliament();
    auto list = before;
    ntr::widen_backdrop(list, 42, 256, 192);
    CHECK(list[0].vert[0].x == 0 && list[0].vert[1].x == 0 && list[0].vert[0].w > 941798 && list[0].vert[0].u < 0);
    CHECK(list[0].vert[2].x == 340 && list[0].vert[2].w == 741731);
    for (const float x : {60.0f, 170.0f, 300.0f}) CHECK(std::fabs(u_at(list[0], x, 90) - u_at(before[0], x, 90)) < 0.05f);  // the same picture
    CHECK(list[1].vert[2].x == 15 && list[1].vert[3].x == 15);
    for (int k = 0; k < 3; k++) CHECK(list[2].vert[k].x == before[2].vert[k].x && list[2].vert[k].y == before[2].vert[k].y);
    CHECK(list.size() == 4 && list[3].translucent && list[3].y_top == 6 && list[3].y_bottom == 165);  // the strip beside the cloud
    CHECK(list[3].vert[0].x == 16 && list[3].vert[1].x == 20 && list[3].vert[2].x == 0 && list[3].vert[3].x == 0);
    CHECK(list[3].vert[2].u < 64 && std::fabs(list[3].vert[2].u - u_at(before[2], 0, 6)) < 0.05f);
    auto again = list;
    ntr::widen_backdrop(again, 42, 256, 192);  // the same picture drawn once more
    CHECK(again.size() == 4);

    // A slanted edge goes on in its own line: the DS's screen keeps the same outline.
    auto slanted = before;
    slanted[0].vert[1].y = 170, slanted.pop_back();
    ntr::widen_backdrop(slanted, 42, 256, 192);
    CHECK(std::fabs(slanted[0].vert[1].y - (170 - 14.0f / 313 * 27)) < 0.01f);

    // The same, the other way round.
    auto turned = before;
    for (auto& p : turned)
        for (auto& v : p.vert) v.x = 340 - v.x;
    ntr::widen_backdrop(turned, 42, 256, 192);
    CHECK(turned[0].vert[0].x == 340 && turned[0].vert[1].x == 340 && turned.size() == 4 && turned[3].vert[2].x == 340);

    // Its lower edge cut by the bottom of the screen: five corners.
    auto cut = before;
    Polygon& five = cut[0];
    five.count = 5, five.vert[4] = at(340, 0, 0.9918f, 671476, 30, -70), five.vert[3] = at(340, 192, 0.9915f, 654030, 29, -70);
    five.vert[0] = at(14, 0, 0.9943f, 842047, 0, -70), five.vert[1] = at(10, 191, 0.9940f, 817795, 0, -70), five.vert[2] = at(72, 192, 0.9936f, 780834, 7, -70);
    cut.erase(cut.begin() + 1);
    ntr::widen_backdrop(cut, 42, 256, 192);
    CHECK(cut[0].vert[0].x == 0 && cut[0].vert[1].x == 0 && cut[0].vert[2].x == 72 && cut[0].vert[3].x == 340);

    // Left alone: on the DS's screen, a wall with something behind it, one that stops halfway down, one that ends at neither side.
    const auto still = [](std::vector<Polygon> set, int margin) {
        const auto was = set;
        ntr::widen_backdrop(set, margin, 256, 192);
        for (size_t i = 0; i < set.size(); i++)
            for (int k = 0; k < set[i].count; k++) CHECK(set[i].vert[k].x == was[i].vert[k].x);
    };
    still(before, 0);
    auto set = before;
    set[1].vert[2].w = 990000;
    still(set, 42);
    set = before, set[0].vert[1].y = 100;
    still(set, 42);
    set = before, set[0].vert[2].x = set[0].vert[3].x = 320;
    still(set, 42);
    set = before, set[0].translucent = true;
    still(set, 42);
    std::printf("ok\n");
}
