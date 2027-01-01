// runtime/src/second_window.h on its own: compiled and run by tools/tests/test_second_window.py.
#include <cmath>
#include <cstdio>
#include <cstdlib>

#include "second_window.h"

using namespace ntr::second_win;

namespace {

int g_failures = 0;

void expect(bool ok, const char* what, int line) {
    if (ok) return;
    std::fprintf(stderr, "FAIL line %d: %s\n", line, what);
    g_failures++;
}

bool near(float a, float b, float eps = 0.01f) { return std::fabs(a - b) <= eps; }

#define CHECK(cond) expect((cond), #cond, __LINE__)

void test_screen_assignment() {
    // Default: bottom screen (1) in primary window, top screen (0) in second window.
    CHECK(primary_screen(false) == 1);
    CHECK(secondary_screen(false) == 0);
    // Swapped: top screen (0) in primary window, bottom screen (1) in second window.
    CHECK(primary_screen(true) == 0);
    CHECK(secondary_screen(true) == 1);
}

void test_fit_screen_letterbox() {
    // Exact 2x 4:3 window.
    Rect r = fit_screen(512, 384, 0, false);
    CHECK(near(r.x, 0) && near(r.y, 0) && near(r.w, 512) && near(r.h, 384));

    // Wide window: pillarboxed centered.
    r = fit_screen(800, 384, 0, false);
    CHECK(near(r.x, 144) && near(r.y, 0) && near(r.w, 512) && near(r.h, 384));

    // Tall window: letterboxed centered.
    r = fit_screen(512, 600, 0, false);
    CHECK(near(r.x, 0) && near(r.y, 108) && near(r.w, 512) && near(r.h, 384));

    // Widescreen 16:9 (margin 42 -> 340x192) and 21:9 (margin 96 -> 448x192).
    r = fit_screen(680, 384, 42, false);
    CHECK(near(r.x, 0) && near(r.y, 0) && near(r.w, 680) && near(r.h, 384));
    r = fit_screen(1920, 1080, 42, false);  // 340 x 192 is a hair under 16:9: no black line left and right
    CHECK(r.x == 0 && r.y == 0 && r.w == 1920 && r.h == 1080);
    r = fit_screen(2560, 1600, 26, false);  // 308 x 192, a hair over 16:10
    CHECK(r.x == 0 && r.y == 0 && r.w == 2560 && r.h == 1600);
    r = fit_screen(2560, 1080, 96, false);  // a real difference keeps its bars
    CHECK(r.x > 15 && r.h == 1080);
    r = fit_screen(896, 384, 96, false);
    CHECK(near(r.x, 0) && near(r.y, 0) && near(r.w, 896) && near(r.h, 384));

    // Main window in widescreen keeps the same height between 3D (margin 42) and 2D (margin 0) frames.
    const Rect r3d = fit_screen(1024, 1024, 42, false, 42);
    const Rect r2d = fit_screen(1024, 1024, 0, false, 42);
    CHECK(near(r3d.h, r2d.h));
    CHECK(near(r2d.w / r2d.h, 256.0f / 192.0f));
    CHECK(r2d.x > 0 && near(r2d.y, r3d.y));
}

void test_fit_screen_integer_scale() {
    // Between 2x (512x384) and 3x (768x576): snaps to exact 2x, centered.
    Rect r = fit_screen(700, 550, 0, true);
    CHECK(near(r.w, 512) && near(r.h, 384));
    CHECK(near(r.x, 94) && near(r.y, 83));

    // 1200x900 fits 4x (1024x768).
    r = fit_screen(1200, 900, 0, true);
    CHECK(near(r.w, 1024) && near(r.h, 768));
    CHECK(near(r.x, 88) && near(r.y, 66));

    // Widescreen 16:9 (340x192) in 1024x768 fits 3x (1020x576).
    r = fit_screen(1024, 768, 42, true);
    CHECK(near(r.w, 1020) && near(r.h, 576));
    CHECK(near(r.x, 2) && near(r.y, 96));

    // Smaller than 1x falls back to aspect-preserving fit rather than collapsing to 0.
    r = fit_screen(200, 150, 0, true);
    CHECK(near(r.x, 0) && near(r.y, 0) && near(r.w, 200) && near(r.h, 150));
}

void test_initial_size() {
    int w = 0, h = 0;
    initial_size(2, 1920, 1080, w, h);
    CHECK(w == 512 && h == 384);

    initial_size(3, 1920, 1080, w, h);
    CHECK(w == 768 && h == 576);

    // Clamped to 80% of usable bounds while staying 4:3.
    initial_size(10, 1000, 800, w, h);
    CHECK(w <= 800 && h <= 640);
    CHECK(w * 3 == h * 4);
}

void test_touch_mapping() {
    int tx = -999, ty = -999;

    // Pillarboxed 800x384 window -> active rect is [144, 656) x [0, 384).
    const Rect pillar = fit_screen(800, 384, 0, false);
    CHECK(!map_point(pillar, 0, 143.9f, 100.0f, tx, ty));  // left black bar
    CHECK(!map_point(pillar, 0, 656.0f, 100.0f, tx, ty));  // right black bar
    CHECK(map_point(pillar, 0, 144.0f, 0.0f, tx, ty) && tx == 0 && ty == 0);
    CHECK(map_point(pillar, 0, 144.0f + 98 * 2 + 1, 71 * 2 + 1, tx, ty) && tx == 98 && ty == 71);
    CHECK(map_point(pillar, 0, 655.5f, 383.5f, tx, ty) && tx == 255 && ty == 191);

    // Integer-scaled 700x550 window -> active rect is [94, 606) x [83, 467).
    const Rect integer = fit_screen(700, 550, 0, true);
    CHECK(!map_point(integer, 0, 50.0f, 50.0f, tx, ty));
    CHECK(!map_point(integer, 0, 94.0f, 82.9f, tx, ty));
    CHECK(map_point(integer, 0, 94.0f, 83.0f, tx, ty) && tx == 0 && ty == 0);
    CHECK(map_point(integer, 0, 94.0f + 128 * 2, 83.0f + 96 * 2, tx, ty) && tx == 128 && ty == 96);
    CHECK(map_point(integer, 0, 605.9f, 466.9f, tx, ty) && tx == 255 && ty == 191);

    // Widescreen bottom screen (margin 42 -> 340x192 at 2x = 680x384).
    const Rect wide = fit_screen(680, 384, 42, false);
    CHECK(map_point(wide, 42, 0.0f, 0.0f, tx, ty) && tx == -42 && ty == 0);
    CHECK(map_point(wide, 42, 84.0f, 0.0f, tx, ty) && tx == 0 && ty == 0);
    CHECK(map_point(wide, 42, 84.0f + 128 * 2, 96 * 2, tx, ty) && tx == 128 && ty == 96);
    CHECK(map_point(wide, 42, 679.5f, 383.5f, tx, ty) && tx == 255 + 42 && ty == 191);
}

void test_focus_state() {
    FocusState f;
    // Single window open by default.
    CHECK(f.any());
    f.set_primary(false);
    CHECK(!f.any());
    f.set_primary(true);
    CHECK(f.any());

    // Open second window: mute_unfocused stays unmuted when either window has focus.
    f.set_secondary_open(true);
    CHECK(f.any());
    // Focus moves from primary window to second window (e.g. clicking the touch screen).
    f.set_primary(false);
    f.set_secondary(true);
    CHECK(f.any());
    // Focus moves away from both windows (another application).
    f.set_secondary(false);
    CHECK(!f.any());
    // Focus returns to primary window.
    f.set_primary(true);
    CHECK(f.any());
    // Closing the second window while it had focus clears secondary focus.
    f.set_primary(false);
    f.set_secondary(true);
    CHECK(f.any());
    f.set_secondary_open(false);
    CHECK(!f.secondary);
    CHECK(!f.any());
    f.set_primary(true);
    CHECK(f.any());
}

}  // namespace

int main() {
    test_screen_assignment();
    test_fit_screen_letterbox();
    test_fit_screen_integer_scale();
    test_initial_size();
    test_touch_mapping();
    test_focus_state();
    if (g_failures) return 1;
    std::printf("ok\n");
    return 0;
}
