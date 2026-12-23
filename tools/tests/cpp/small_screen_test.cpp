// The small screen of the widescreen layout (runtime/src/small_screen.h): what it leaves free, and how it
// moves and fades from frame to frame. Prints "ok", or one FAIL line per failed check and exits with 1.
#include "small_screen.h"

#include <cstdio>
#include <vector>

using namespace ntr::small_screen;

namespace {

int g_failed = 0;
#define CHECK(x) \
    do { \
        if (!(x)) g_failed++, std::printf("FAIL line %d: %s\n", __LINE__, #x); \
    } while (0)

constexpr float kFrame = 1 / 60.0f;

// `seconds` of the same thing on the screen; false when the small screen jumped on the way.
bool run(Motion& m, float seconds, const Seen& seen, bool automatic = true) {
    bool smooth = true;
    for (float t = 0; t < seconds; t += kFrame) {
        const float shown = m.shown(), up = m.up();
        m.frame(kFrame, seen, automatic);
        smooth = smooth && std::abs(m.shown() - shown) < 0.15f && std::abs(m.up() - up) < 0.15f;
    }
    return smooth;
}

void places() {
    // 1280 x 720, the default place and size.
    const Rect home = {981, 493, 288, 216}, menu = {160, 0, 960, 720};
    const float pad = 11;
    const Rect top = raised(home, pad, 446);
    CHECK(top.y == pad && top.x == home.x && top.w == home.w && top.h == home.h);
    const Rect low = raised(home, pad, 120);  // little room: smaller, still against its side
    CHECK(low.y + low.h <= 120 && low.x + low.w == home.x + home.w);
    CHECK(raised(home, pad, 0).h >= home.h * 0.34f);
    CHECK(between(home, top, 0).y == home.y && between(home, top, 1).y == top.y);

    const Rect moved = beside(menu, home, 1280, pad);  // 16:9: all of it fits on the left
    CHECK(!overlap(moved, home) && moved.x >= 0 && moved.w == menu.w && moved.h == menu.h);
    const Rect left = beside(menu, {11, 493, 288, 216}, 1280, pad);
    CHECK(left.x >= 299 && left.x + left.w <= 1280 && left.w == menu.w);
    // 16:10: a little smaller, in the same shape.
    const Rect tall_home = {1280 - 300 - 12, 800 - 225 - 12, 300, 225}, tall = {107, 0, 1066, 800};
    const Rect fit = beside(tall, tall_home, 1280, 12);
    CHECK(!overlap(fit, tall_home) && fit.x >= 0 && fit.w < tall.w && fit.w > tall.w * kSmallest);
    CHECK(std::abs(fit.w / fit.h - tall.w / tall.h) < 0.01f);
    // 21:9: nothing to do. In the middle: no room on either side, the picture stays.
    const Rect wide = {480, 0, 960, 720};
    CHECK(beside(wide, {1621, 493, 288, 216}, 1920, pad).x == wide.x);
    CHECK(beside(menu, {500, 250, 288, 216}, 1280, pad).x == menu.x);
}

void empty_picture() {
    std::vector<uint32_t> picture(256 * 192, 0xFF000000u);
    CHECK(one_colour(picture.data(), picture.size()));
    picture[5] = 0x00000000u;  // the alpha is a mask, not a colour
    CHECK(one_colour(picture.data(), picture.size()));
    picture.back() = 0xFF000001u;
    CHECK(!one_colour(picture.data(), picture.size()));

    const Seen map = {}, nothing = {.empty = true};
    Motion m;
    m.frame(kFrame, map, true);
    CHECK(m.shown() == 1);
    CHECK(run(m, 0.2f, nothing) && m.shown() == 1);  // a short black: nothing moves
    CHECK(run(m, 0.2f, map) && m.shown() == 1);
    CHECK(run(m, 1, nothing) && m.shown() == 0 && !m.visible());
    CHECK(run(m, 0.03f, map) && m.shown() == 0);  // one picture in a film's black
    CHECK(run(m, 0.5f, nothing) && m.shown() == 0);
    CHECK(run(m, 1, map) && m.shown() == 1 && m.visible());

    Motion loaded;  // a film from the first frame: no small screen that fades for nothing
    loaded.frame(kFrame, nothing, true);
    CHECK(loaded.shown() == 0);
    loaded.frame(10, map, true);  // a pause is no jump
    loaded.frame(10, map, true);
    CHECK(loaded.shown() < 0.5f);
}

void dialogue() {
    const Seen line = {.covers = true, .goes_on = true, .limit = 446}, between_lines = {.goes_on = true}, street = {};
    Motion m;
    m.frame(kFrame, street, true);
    CHECK(run(m, 0.5f, line) && m.up() == 1);
    CHECK(run(m, 3, between_lines) && m.up() == 1);  // the script walks somebody: still the same scene
    CHECK(run(m, 1, line) && m.up() == 1);
    CHECK(run(m, 0.5f, street) && m.up() == 1);  // the next scene may start at once
    CHECK(run(m, 1, street) && m.up() == 0);

    Motion loaded;  // a savestate in the middle of a line
    loaded.frame(kFrame, line, true);
    CHECK(loaded.up() == 1);

    run(m, 1, line, false);  // a place the player chose
    CHECK(m.up() == 0);

    run(m, 1, line);
    m.keep_here();  // held by the player, dropped at the default place
    CHECK(m.up() == 0);
    run(m, 1, line);
    CHECK(m.up() == 0);
    m.let_go();  // put back by a double click
    run(m, 1, line);
    CHECK(m.up() == 1);
    m.keep_here();
    run(m, 1, street);
    run(m, 1, line);  // the next dialogue
    CHECK(m.up() == 1);

    // The answers come over the window: the limit goes up without a jump.
    float before = m.limit();
    bool smooth = true;
    for (int i = 0; i < 60; i++) {
        m.frame(kFrame, {.covers = true, .goes_on = true, .limit = 200}, true);
        smooth = smooth && before - m.limit() < 60;
        before = m.limit();
    }
    CHECK(smooth && m.limit() == 200);

    Motion hidden;  // hidden, it is at its new place when it comes back
    hidden.frame(kFrame, {.empty = true}, true);
    hidden.frame(kFrame, {.empty = true, .covers = true, .goes_on = true, .limit = 446}, true);
    CHECK(hidden.shown() == 0 && hidden.up() == 1);
}

}  // namespace

int main() {
    places();
    empty_picture();
    dialogue();
    if (!g_failed) std::printf("ok\n");
    return g_failed != 0;
}
