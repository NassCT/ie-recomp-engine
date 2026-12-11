// Checks runtime/src/touch_pad.h: the phone layout on portrait and landscape screens, the
// controls inside the window and apart from each other, and the fingers (D-pad directions,
// face buttons followed by a sliding finger, the stylus). Prints "ok".
#include <cstdio>
#include <cstdlib>

#include "touch_pad.h"

using namespace ntr::touch;

namespace {

int g_failures = 0;

void check(bool ok, const char* what) {
    if (!ok) {
        std::printf("FAIL: %s\n", what);
        g_failures++;
    }
}

bool overlaps(const Button& a, const Button& b) {
    if (a.shape != Shape::Pill && b.shape != Shape::Pill) {
        const float dx = a.cx - b.cx, dy = a.cy - b.cy;
        return std::sqrt(dx * dx + dy * dy) < a.rx + b.rx;
    }
    return std::fabs(a.cx - b.cx) < a.rx + b.rx && std::fabs(a.cy - b.cy) < a.ry + b.ry;
}

void check_controls(const Pad& pad, float w, float h, const char* name) {
    char what[160];
    for (const Button& b : pad.buttons()) {
        std::snprintf(what, sizeof what, "%s: control %d inside the window", name, int(b.control));
        check(b.cx - b.rx >= 0 && b.cy - b.ry >= 0 && b.cx + b.rx <= w && b.cy + b.ry <= h, what);
        for (const Button& o : pad.buttons()) {
            if (&o == &b) continue;
            std::snprintf(what, sizeof what, "%s: controls %d and %d apart", name, int(b.control), int(o.control));
            check(!overlaps(b, o), what);
        }
        std::snprintf(what, sizeof what, "%s: control %d hit at its centre", name, int(b.control));
        check(pad.hit(b.cx, b.cy) == int(b.control), what);
    }
}

}  // namespace

int main() {
    // A 20:9 phone in portrait: stacked at the top, full width, the controls below.
    {
        const float w = 1080, h = 2400;
        const PhoneLayout l = phone_layout(w, h, Arrangement::Auto, true);
        check(l.stacked && l.portrait && l.controls_below, "portrait: stacked, controls below");
        check(l.first.y == 0 && l.first.w == 1080 && l.first.h == 810, "portrait: top screen 1080x810 at the top");
        check(l.second.y == 810 && l.second.h == 810, "portrait: bottom screen right under it");
        check(l.controls.y == 1620 && l.controls.h == 780, "portrait: controls below the screens");
        Pad pad;
        pad.place(l, w, h, 1);
        check_controls(pad, w, h, "portrait");
        for (const Button& b : pad.buttons()) check(b.cy - b.ry >= l.controls.y, "portrait: controls under the screens");
    }
    // Without controls (a gamepad): centred.
    {
        const PhoneLayout l = phone_layout(1080, 2400, Arrangement::Auto, false);
        check(l.first.y == 390 && !l.controls_below, "portrait without controls: centred");
    }
    // A 16:9 phone: the screens shrink a little to leave room for the controls.
    {
        const PhoneLayout l = phone_layout(1080, 1920, Arrangement::Auto, true);
        check(l.controls_below && l.second.bottom() == 1920 - 778, "16:9: room left for the controls");
        check(l.first.x > 0 && l.first.w >= 1080 * 0.7f, "16:9: screens centred, at least 70 % wide");
        Pad pad;
        pad.place(l, 1080, 1920, 1);
        check_controls(pad, 1080, 1920, "16:9");
    }
    // A 4:3 tablet in portrait: no room below, the controls go over the screens.
    {
        const PhoneLayout l = phone_layout(1536, 2048, Arrangement::Auto, true);
        check(!l.controls_below && l.first.h == 1024, "tablet: full size, controls over");
        Pad pad;
        pad.place(l, 1536, 2048, 1);
        check_controls(pad, 1536, 2048, "tablet");
    }
    // Landscape: side by side, centred; the controls over them, low at the sides. Auto picks
    // that for a controller, and stacked between the touch controls when they show.
    {
        const float w = 2400, h = 1080;
        check(!phone_layout(w, h, Arrangement::Auto, false).stacked, "landscape auto, controller: side by side");
        check(phone_layout(w, h, Arrangement::Auto, true).stacked, "landscape auto, touch: stacked");
        const PhoneLayout l = phone_layout(w, h, Arrangement::SideBySide, true);
        check(!l.stacked && !l.portrait && !l.controls_below, "landscape: side by side, controls over");
        check(l.first.w == 1200 && l.first.h == 900 && l.first.y == 90, "landscape: 1200x900 each, centred");
        Pad pad;
        pad.place(l, w, h, 1);
        check_controls(pad, w, h, "landscape");
        // Stacked in landscape: in the middle, the controls beside it cover nothing.
        const PhoneLayout s = phone_layout(w, h, Arrangement::Stacked, true);
        check(s.stacked && s.first.h == 540 && s.first.w == 720 && s.first.x == 840, "landscape stacked: 720 wide");
        pad.place(s, w, h, 1);
        check_controls(pad, w, h, "landscape stacked");
        for (const Button& b : pad.buttons()) {
            const bool clear = b.cx + b.rx <= s.first.x || b.cx - b.rx >= s.first.right();
            check(clear, "landscape stacked: no control over the screens");
        }
    }
    // Fingers.
    {
        const PhoneLayout l = phone_layout(1080, 2400, Arrangement::Auto, true);
        Pad pad;
        pad.place(l, 1080, 2400, 1);
        const Button* dpad = pad.find(kDpad);
        const Button* a = pad.find(kA);
        const Button* b = pad.find(kB);
        const float u = pad.unit();
        check(pad.down(1, dpad->cx + u, dpad->cy), "D-pad taken");
        check(pad.ds_bits() == kBitRight, "D-pad right");
        pad.move(1, dpad->cx + u, dpad->cy - u);
        check(pad.ds_bits() == (kBitRight | kBitUp), "D-pad up-right");
        pad.move(1, dpad->cx, dpad->cy + u);
        check(pad.ds_bits() == kBitDown, "D-pad down");
        pad.move(1, dpad->cx, dpad->cy);
        check(pad.ds_bits() == 0, "D-pad middle: nothing");
        check(pad.down(2, a->cx, a->cy), "A taken");
        pad.move(2, dpad->cx, dpad->cy - u);  // still the D-pad held by finger 1 (middle: nothing)
        check(pad.ds_bits() == kBitA, "A stays held off the button");
        pad.move(2, b->cx, b->cy);
        check(pad.ds_bits() == kBitB, "sliding to B");
        pad.up(1);
        pad.up(2);
        check(pad.ds_bits() == 0, "all released");
        check(!pad.down(3, l.second.x + 100, l.second.y + 100), "the bottom screen is no control");
        pad.stylus(3, l.second.x + 100, l.second.y + 100);
        check(pad.has_stylus() && pad.is_stylus(3), "stylus finger");
        pad.up(3);
        check(!pad.has_stylus(), "stylus lifted");
        const Button* menu = pad.find(kMenu);
        pad.down(4, menu->cx, menu->cy);
        check(pad.take_menu_presses() == 1 && pad.take_menu_presses() == 0, "menu pressed once");
    }
    if (g_failures) return 1;
    std::printf("ok\n");
    return 0;
}
