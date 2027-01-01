// What is around a 4:3 page in a wide window (runtime/src/page_surround.h).
#include "page_surround.h"

#include <cmath>
#include <cstdio>

using namespace ntr;

static int failures = 0;
#define CHECK(x) \
    do { \
        if (!(x)) std::printf("%d: %s\n", __LINE__, #x), failures++; \
    } while (0)

static bool near(float a, float b) { return std::fabs(a - b) < 0.01f; }

static void bands() {
    // Moved to the left of a wide area: a band on the right only, from the middle of the last column's texel.
    int drawn = 0;
    for (const SurroundQuad& q : page_surround({0, 0, 256, 192}, 340, 192, {0, 0, 2, 192}, 2, 192)) {
        if (q[1].x <= q[0].x) continue;
        drawn++;
        CHECK(near(q[0].x, 256) && near(q[2].x, 340) && near(q[0].y, 0) && near(q[2].y, 192));
        for (const SurroundPoint& p : q) CHECK(near(p.u, 0.75f));
        CHECK(near(q[0].light, 1) && q[1].light < 1 && q[1].light >= kSurroundFar - 0.001f);
    }
    CHECK(drawn == 1);
    // Smaller, in the middle: all around it, no hole and nothing over it (the areas add up).
    float area = 200 * 150;
    for (const SurroundQuad& q : page_surround({70, 21, 200, 150}, 340, 192, {42, 0, 256, 192}, 340, 192)) {
        area += (q[1].x - q[0].x) * (q[2].y - q[1].y);
        for (const SurroundPoint& p : q) CHECK(p.u * 340 > 42 && p.u * 340 < 298 && p.v > 0 && p.v < 1);
    }
    CHECK(near(area, 340 * 192));
    // Filling the area: nothing.
    for (const SurroundQuad& q : page_surround({0, 0, 340, 192}, 340, 192, {0, 0, 2, 192}, 2, 192)) CHECK(q[1].x <= q[0].x);
}

static PageEdges page(size_t rows, uint32_t left, uint32_t right) {
    PageEdges e;
    e.left.assign(rows, left), e.right.assign(rows, right);
    return e;
}

static void edges() {
    const uint32_t kTeal = 0x30A0B8, kBlack = 0x101010, kWhite = 0xF8F8F8, kNavy = 0x283060;
    // "Quitter", bottom right: gone, its outline too.
    PageEdges e = page(192, kTeal, kTeal);
    for (size_t y = 170; y < 188; y++) e.right[y] = y == 170 || y == 187 ? kWhite : kBlack;
    e.clean();
    CHECK(e.right == page(192, kTeal, kTeal).right && e.left == page(192, kTeal, kTeal).left);
    // The same down to the last row, and on the left.
    e = page(192, kTeal, kTeal);
    for (size_t y = 170; y < 192; y++) e.left[y] = kBlack;
    e.clean();
    CHECK(e.left == page(192, kTeal, kTeal).left);
    // A page whose two sides differ keeps both, and so does a line across it.
    e = page(192, kTeal, kNavy);
    for (size_t y = 0; y < 14; y++) e.left[y] = e.right[y] = kBlack;
    const PageEdges was = e;
    e.clean();
    CHECK(e.left == was.left && e.right == was.right);
    // White letters with a black outline that slide over a dark green board: nothing of them is left.
    const uint32_t kBoard = 0x183828;
    e = page(192, kBoard, kBoard);
    for (size_t y = 90; y < 104; y++) e.left[y] = y < 92 || y > 101 ? kBlack : kWhite;
    e.clean();
    CHECK(e.left == page(192, kBoard, kBoard).left);
    // The sea of a map, a little lighter on one side: no part of it goes over to the other.
    e = page(192, 0x3078B8, 0x4088C8);
    for (size_t y = 60; y < 90; y++) e.right[y] = 0x4890D0;
    const PageEdges sea = e;
    e.clean();
    CHECK(e.left == sea.left && e.right == sea.right);
    // Half of an edge is no button.
    e = page(192, kTeal, kTeal);
    for (size_t y = 90; y < 192; y++) e.right[y] = kNavy;
    const PageEdges half = e;
    e.clean();
    CHECK(e.right == half.right && e.left == half.left);
    // An edge faded to almost black, its last dots here and there: black. One dark colour, or a dark edge with something
    // in the light, stays.
    e = page(192, 0x081010, 0x000000);
    for (size_t y = 0; y < 192; y += 3) e.left[y] = 0x080810;
    e.clean();
    CHECK(e.left == page(192, 0, 0).left);
    e = page(192, 0x081010, 0x081010);
    e.clean();
    CHECK(e.left == page(192, 0x081010, 0).left);
    e = page(192, 0x081010, 0x081010);
    for (size_t y = 60; y < 150; y++) e.left[y] = e.right[y] = 0x3078B8;
    const PageEdges lit = e;
    e.clean();
    CHECK(e.left == lit.left && e.right == lit.right);
    PageEdges none;
    none.clean();
    CHECK(none.left.empty());
}

static void verdict() {
    // The card of the two teams: a few stretches. The town map: something else on nearly every row.
    PageEdges e = page(192, 0x000048, 0x000048);
    for (size_t y = 120; y < 160; y++) e.left[y] = e.right[y] = y == 120 || y == 159 ? 0xF8F8F8 : 0x101010;
    CHECK(e.plain());
    for (size_t y = 0; y < 192; y += 6) e.right[y] = 0xC08040;
    CHECK(!e.plain());
    // The first looks count at once: a map that comes out of a fade.
    PageVerdict map;
    CHECK(map.plain(true));
    CHECK(!map.plain(false));
    for (int i = 0; i < 60; i++) CHECK(!map.plain(false));
    CHECK(!map.plain(true));  // a plain place it scrolls past
    // A face that slides in through the edge of a formation, then a page that is really another.
    PageVerdict card;
    for (int i = 0; i < 40; i++) CHECK(card.plain(true));
    for (int i = 0; i < 20; i++) CHECK(card.plain(false));
    CHECK(card.plain(true));
    for (int i = 0; i < 29; i++) CHECK(card.plain(false));
    CHECK(!card.plain(false));
}

int main() {
    bands();
    edges();
    verdict();
    if (!failures) std::puts("ok");
    return failures != 0;
}
