// Checks runtime/src/touch_pad.h: the phone layout on portrait and landscape screens, the
// controls inside the window and apart from each other, and the fingers (D-pad directions,
// face buttons followed by a sliding finger, the stylus), hiding them by hand, the face buttons'
// diamond and touch.autohide's timing. Prints "ok".
#include <array>
#include <cstdio>
#include <cstdlib>

#include "touch_pad.h"
#include "android_haptic.h"
#include "quick_press.h"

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
    {
        using Does = PageFinger::Does;
        PageFinger f;
        check(f.drawn(false), "no finger: nothing is lit");
        f.down(100, 100);
        check(!f.drawn(false) && f.move(104, 97, 10, 30) == 0 && f.does == Does::Tap, "a finger that trembles is a click");
        check(f.move(104, 60, 10, 30) == 0 && f.does == Does::Ask && f.along, "it moves: the page is asked");
        check(f.move(104, 40, 10, 30) == 0 && f.drawn(false) && f.does == Does::Scroll, "nothing to drag: the list goes along");
        check(f.move(104, 40, 10, 30) == -2 && f.move(104, 41, 10, 30) == 0 && f.move(104, 9, 10, 30) == -1, "all the way from where it was put down");
        check(f.move(104, 130, 10, 30) == 4, "and back");
        f.up();
        check(f.does == Does::Away && f.move(0, 0, 10, 30) == 0 && f.does == Does::Away, "a late move of a finger that is gone");
        f.down(100, 100);
        check(f.move(130, 104, 10, 30) == 0 && !f.along && !f.drawn(true) && f.does == Does::Drag && f.move(130, 300, 10, 30) == 0, "what is carried does not move the list");
    }
    {
        android_haptic::Limiter gate;
        check(!gate.allow(false,0),"haptic disabled by default");
        check(gate.allow(true,0),"first haptic allowed");
        check(!gate.allow(true,20),"duplicate haptic throttled");
        check(!gate.allow(false,50),"disabled haptic does not consume quota");
        check(gate.allow(true,50),"haptic allowed after cooldown");
        check(!gate.allow(true,99) && gate.allow(true,100),"haptic cooldown boundary");
        check(!android_haptic::available(),"desktop has no Android system haptic");
    }

    {
        NoticeHit hit;
        hit.update({100,20,180,60},.2f);
        check(!hit.hit(150,40),"faded replay offer not clickable");
        hit.update({100,20,180,60},1.f);
        check(hit.hit(150,40) && !hit.hit(99,40) && !hit.hit(280,40),"visible replay offer hit bounds");
        hit.clear();
        check(!hit.hit(150,40),"expired replay offer not clickable");
    }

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
    // Every advertised size must leave all controls on screen and individually
    // reachable, including a square tablet and landscape with large controls.
    for (auto [w,h] : {std::pair{1080.f,2400.f}, std::pair{2400.f,1080.f},
                       std::pair{360.f,640.f}, std::pair{640.f,360.f},
                       std::pair{800.f,800.f}, std::pair{1536.f,2048.f}}) {
        for (auto a : {Arrangement::Auto, Arrangement::Stacked, Arrangement::SideBySide}) {
            const auto l = phone_layout(w,h,a,true);
            for (float scale : {.5f,1.f,1.5f,2.f}) {
                Pad pad;
                pad.place(l,w,h,scale);
                check_controls(pad,w,h,"touch size matrix");
                if (l.controls_below) for (const Button &b : pad.buttons())
                    check(b.cy-b.ry >= l.controls.y, "touch size matrix: no control above reserved area");
            }
        }
    }
    // On Android the lower screen must be available to the stylus, even
    // in the short/tablet and explicit side-by-side layouts which overlapped
    // before. Test the actual enlarged hit bounds, not only painted shapes.
    for (const Rect safe : {Rect{0,0,360,540}, Rect{24,18,800,360}, Rect{0,0,360,640},
                            Rect{35,50,1466,1948}, Rect{32,20,1000,725}, Rect{12,18,800,800},
                            Rect{20,40,1040,2300}, Rect{80,0,2240,1080}, Rect{0,0,320,280}}) {
        for (auto arrangement : {Arrangement::Auto, Arrangement::Stacked, Arrangement::SideBySide}) {
            const auto l = phone_layout_in_area(safe, arrangement, true, true);
            const auto old_controller = phone_layout_in_area(safe, arrangement, false);
            const auto controller = phone_layout_in_area(safe, arrangement, false, true);
            check(controller.first.x == old_controller.first.x && controller.first.y == old_controller.first.y &&
                  controller.first.w == old_controller.first.w && controller.first.h == old_controller.first.h,
                  "no touch: Android keeps the old screen sizes");
            check(l.first.w > 0 && l.first.h > 0 && l.second.w > 0 && l.second.h > 0, "Android both pictures fit");
            for (float scale : {.5f, 1.f, 1.5f, 2.f}) for (bool left : {false,true}) {
                Pad pad;
                pad.place(l,safe.right(),safe.bottom(),scale,true,true,left);
                check_controls(pad,safe.right(),safe.bottom(),"Android separated controls");
                for (const auto &b : pad.buttons()) {
                    float rx, ry;
                    if (b.shape == Shape::Pill) rx = b.rx + pad.unit()*.15f, ry = b.ry + pad.unit()*.2f;
                    else rx = ry = b.shape == Shape::Cross ? b.rx*1.2f : std::max(b.rx*1.3f,pad.unit()*.5f);
                    check(b.cx-rx >= safe.x-.01f && b.cx+rx <= safe.right()+.01f &&
                          b.cy-ry >= safe.y-.01f && b.cy+ry <= safe.bottom()+.01f, "enlarged hit bounds safe");
                    for (const auto &r : {l.first,l.second})
                        check(b.cx+rx <= r.x+.01f || b.cx-rx >= r.right()-.01f ||
                              b.cy+ry <= r.y+.01f || b.cy-ry >= r.bottom()-.01f, "no enlarged hit overlaps either screen");
                }
                // Swap only the picture mapping; both physical pictures have
                // no target stealing the stylus. Sample the full picture,
                // including the edges, with another finger holding A.
                const auto a = *pad.find(kA);
                pad.down(1,a.cx,a.cy);
                for (const Rect r : {l.first,l.second}) for (float fx : {.001f,.25f,.5f,.75f,.999f})
                    for (float fy : {.001f,.25f,.5f,.75f,.999f}) {
                        const float x=r.x+r.w*fx,y=r.y+r.h*fy;
                        check(pad.hit(x,y)<0 && !pad.down(2,x,y),"screen point not stolen by controls");
                        pad.stylus(2,x,y);
                        check(pad.is_stylus(2) && (pad.ds_bits()&kBitA),"stylus and A simultaneous");
                        pad.up(2);
                    }
                pad.up(1);
            }
        }
    }
    // Folding the Android pad expands the pictures (or keeps already full
    // size pictures), and leaves one visible, safe return target. No held
    // gesture is remapped, even when Auto changes landscape arrangement.
    for (const Rect safe : {Rect{0,0,360,540}, Rect{24,18,800,360}, Rect{0,0,360,640},
                            Rect{35,50,1466,1948}, Rect{32,20,1000,725}, Rect{12,18,800,800},
                            Rect{20,40,1040,2300}, Rect{80,0,2240,1080}, Rect{0,0,320,280}}) {
        for (auto arrangement : {Arrangement::Auto, Arrangement::Stacked, Arrangement::SideBySide}) for (bool left : {false,true}) {
            const auto open = phone_layout_in_area(safe,arrangement,true,true,false);
            const auto closed = phone_layout_in_area(safe,arrangement,true,true,true);
            check(closed.folded && closed.foldable && closed.first.w >= open.first.w-1 &&
                  closed.first.h >= open.first.h-1, "fold: no picture gets smaller");
            check(closed.stacked == (arrangement == Arrangement::Stacked ||
                  (arrangement == Arrangement::Auto && safe.h >= safe.w)), "fold: arrangement kept or Auto adapts to full space");
            Pad pad;
            pad.place(open,safe.right(),safe.bottom(),1,true,true,left);
            const auto a=*pad.find(kA), eye=*pad.find(kHide);
            pad.down(1,a.cx,a.cy); pad.stylus(2,open.second.x+1,open.second.y+1);
            check(pad.down(3,eye.cx,eye.cy) && pad.hidden() && !pad.holding() &&
                  !pad.has_stylus() && !pad.ds_bits(),"fold: cancel held A and stylus");
            pad.place(closed,safe.right(),safe.bottom(),2,true,true,left);
            pad.move(1,a.cx,a.cy); pad.move(2,0,0); pad.up(3);
            check(pad.buttons().size()==1 && !pad.has_stylus() && !pad.ds_bits(),"fold: old motion/up does nothing");
            const auto handle=*pad.find(kHide);
            const float reach=handle.rx*1.3f;
            check(handle.cx-reach>=safe.x-.01f && handle.cx+reach<=safe.right()+.01f &&
                  handle.cy-reach>=safe.y-.01f && handle.cy+reach<=safe.bottom()+.01f,"fold: return within safe area");
            for (const auto &r : {closed.first,closed.second}) {
                check(handle.cx+reach<=r.x+.01f || handle.cx-reach>=r.right()-.01f ||
                      handle.cy+reach<=r.y+.01f || handle.cy-reach>=r.bottom()-.01f,"fold: return not over either picture");
                check(!pad.down(4,r.x+r.w/2,r.y+r.h/2),"fold: picture available to stylus");
            }
            pad.stylus(5,closed.second.x+1,closed.second.y+1);
            check(pad.down(6,handle.cx,handle.cy) && !pad.hidden() && !pad.has_stylus() &&
                  !pad.holding() && !pad.ds_bits(),"unfold: cancel old stylus and return touch");
            pad.place(open,safe.right(),safe.bottom(),1,true,true,left);
            pad.move(5,open.second.x+1,open.second.y+1); pad.up(6);
            const auto b=*pad.find(kB);
            check(pad.down(7,b.cx,b.cy) && (pad.ds_bits()&kBitB),"unfold: fresh control press immediately works");
        }
    }
    {
        // Only touch-origin bits cancelled by a moved layout. A held
        // physical button and a preexisting short-release tail survive.
        ntr::QuickPress q;
        check(q.held(kBitB,1)==kBitB,"controller fixture press");
        check(q.held(kBitA|kBitR,2)==(kBitA|kBitR|kBitB),"touch A/controller R, B quick tail");
        q.cancel(kBitA);
        check(q.held(kBitR,2)==(kBitR|kBitB),"fold removes touch pulse without physical held/tail");
        check(q.tick(4)==kBitR,"controller tail expires normally");
    }
    // Safe-area offsets must shift both rendered screens and hit targets.
    {
        const Rect safe{45,76,990,2200};
        const auto l = phone_layout_in_area(safe,Arrangement::Auto,true);
        Pad pad;
        pad.place(l,1080,2400,2);
        for (const Rect &r : {l.first,l.second,l.controls})
            check(r.x >= safe.x && r.y >= safe.y && r.right() <= safe.right() && r.bottom() <= safe.bottom(), "safe area screens");
        for (const Button &b : pad.buttons())
            check(b.cx-b.rx >= safe.x && b.cx+b.rx <= safe.right() && b.cy-b.ry >= safe.y && b.cy+b.ry <= safe.bottom(), "safe area controls");
        const auto replay = replay_buttons(l);
        check(replay.size()==5, "five replay touch actions");
        for (size_t i=0; i<replay.size(); ++i) {
            const auto &b=replay[i].rect;
            check(b.x>=safe.x && b.y>=safe.y && b.right()<=safe.right() && b.bottom()<=safe.bottom(), "replay safe area");
            for (size_t j=0; j<i; ++j) check(replay[j].rect.right() < b.x, "replay controls apart");
        }
        check_controls(pad,1080,2400,"safe area");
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
        pad.up(4);
        // Hidden by hand: only the handle (the eye's place) is a control; it shows them again.
        const Button* hide = pad.find(kHide);
        check(pad.down(5, a->cx, a->cy) && pad.holding(), "A held before hiding");
        check(pad.down(6, hide->cx, hide->cy) && pad.hidden(), "the eye hides the controls");
        check(pad.ds_bits() == 0, "hiding lets go of A");
        pad.up(5);
        pad.up(6);
        check(!pad.holding(), "nothing held");
        check(!pad.down(7, a->cx, a->cy) && !pad.down(7, dpad->cx + u, dpad->cy), "hidden: A and the D-pad are no controls");
        check(pad.down(8, hide->cx, hide->cy) && !pad.hidden(), "the handle shows them again");
        pad.up(8);
        check(pad.down(9, a->cx, a->cy) && pad.ds_bits() == kBitA, "shown again: A works");
        pad.up(9);
    }
    // The face buttons: a diamond centred on the D-pad's level, the same distance each way.
    for (const bool portrait : {true, false}) {
        const float w = portrait ? 720 : 1600, h = portrait ? 1600 : 720;
        Pad pad;
        pad.place(phone_layout(w, h, Arrangement::Auto, true), w, h, 1);
        const Button *a = pad.find(kA), *b = pad.find(kB), *x = pad.find(kX), *y = pad.find(kY), *d = pad.find(kDpad);
        const float cx = (a->cx + y->cx) / 2, cy = (x->cy + b->cy) / 2;
        check(std::fabs(b->cx - cx) < 0.01f && std::fabs(x->cx - cx) < 0.01f, "face buttons: X and B in the middle column");
        check(std::fabs(a->cy - cy) < 0.01f && std::fabs(y->cy - cy) < 0.01f, "face buttons: Y and A in the middle row");
        check(std::fabs((a->cx - cx) - (cy - x->cy)) < 0.01f, "face buttons: a square diamond");
        check(std::fabs(cy - d->cy) < 0.01f, "face buttons level with the D-pad");
        check(pad.find(kHide) && pad.find(kFastForward), "the eye and fast forward placed");
    }
    // Solo-only shortcuts must not reserve hidden hit areas in online games.
    {
        const auto l = phone_layout(1080,2400,Arrangement::Auto,true);
        Pad pad;
        pad.place(l,1080,2400,1);
        const auto turbo = *pad.find(kTurbo), rewind = *pad.find(kRewind);
        check(pad.down(1,turbo.cx,turbo.cy) && pad.held(kTurbo), "Auto-A touch held");
        check(pad.down(2,rewind.cx,rewind.cy) && pad.held(kRewind), "rewind touch held");
        check(pad.ds_bits()==0, "shortcuts are not DS buttons");
        pad.clear();
        pad.place(l,1080,2400,1,false);
        check(!pad.find(kFastForward) && !pad.find(kTurbo) && !pad.find(kRewind), "no Solo shortcuts online");
        check(!pad.down(3,turbo.cx,turbo.cy) && !pad.down(4,rewind.cx,rewind.cy), "hidden shortcuts do not capture touches");
        pad.place(l,1080,2400,1,true,false);
        check(!pad.find(kRewind) && pad.find(kTurbo), "rewind disabled only");
    }
    {
        MenuGesture g;
        g.begin(50,50);
        check(g.move(52,54,10)==Gesture::Tap,"small motion still a tap");
        check(g.move(51,30,10)==Gesture::Vertical,"vertical swipe");
        check(g.scroll(30,40)==-.5f && g.scroll(20,40)==-.25f,"scroll movement per segment");
        check(g.move(100,30,10)==Gesture::Vertical,"swipe stays vertical");
        g.begin(50,50);
        check(g.move(80,51,10)==Gesture::Horizontal,"horizontal setting drag");
        Pad pad;
        const auto l=phone_layout(720,1600,Arrangement::Auto,true);
        pad.place(l,720,1600,1);
        auto m=*pad.find(kMenu);
        pad.down(1,m.cx,m.cy);
        pad.clear();
        check(!pad.holding() && !pad.take_menu_presses(),"clearing drops hold and queued menu");
    }
    // Left-handed placement only mirrors the safe-region targets. The
    // conventional diamond, shoulder order and directional bits stay the
    // same; the stylus is still independent of simultaneous buttons.
    {
        const std::pair<int,int> sizes[] = {{1080,2340},{2340,1080},{1536,2048},{2048,1536},{360,640},{640,360},{300,300}};
        for (auto [w,h] : sizes) for (auto arrangement : {Arrangement::Auto,Arrangement::Stacked,Arrangement::SideBySide})
            for (float scale : {.5f,1.f,2.f}) {
                const Rect safe{w*.03f,h*.04f,w*.91f,h*.92f};
                const auto l=phone_layout_in_area(safe,arrangement,true);
                Pad standard,left;
                standard.place(l,w,h,scale);
                left.place(l,w,h,scale,true,true,true);
                check_controls(left,w,h,"left-handed");
                check(standard.buttons().size()==left.buttons().size(),"left-handed: same controls");
                for(const auto& b:left.buttons()) {
                    check(b.cx-b.rx>=safe.x-.02f && b.cx+b.rx<=safe.right()+.02f &&
                          b.cy-b.ry>=safe.y-.02f && b.cy+b.ry<=safe.bottom()+.02f,"left-handed: safe area");
                    // Mirror the same occupied targets, even where we keep
                    // the physical button names in their usual order.
                    check(std::any_of(standard.buttons().begin(),standard.buttons().end(),[&](const Button& old) {
                        return b.shape==old.shape && std::abs(b.cx-(l.controls.x+l.controls.right()-old.cx))<.02f &&
                               std::abs(b.cy-old.cy)<.02f && std::abs(b.rx-old.rx)<.02f && std::abs(b.ry-old.ry)<.02f;
                    }),"left-handed: exact mirrored target");
                }
                const auto d=*left.find(kDpad), a=*left.find(kA), y=*left.find(kY);
                check(d.cx>safe.x+safe.w*.5f && a.cx<d.cx && a.cx>y.cx,"left-handed: move right, A/Y on left in order");
                check(left.find(kL)->cx<left.find(kR)->cx && left.find(kSelect)->cx<left.find(kStart)->cx,
                      "left-handed: physical shoulder and start/select order");
                left.down(1,d.cx+d.rx*.55f,d.cy);
                left.down(2,a.cx,a.cy);
                left.stylus(3,l.second.x+l.second.w*.4f,l.second.y+l.second.h*.55f);
                check((left.ds_bits()&(kBitA|kBitRight))==(kBitA|kBitRight) && left.is_stylus(3),
                      "left-handed: right direction and A with simultaneous stylus");
                left.move(1,d.cx-d.rx*.55f,d.cy);
                check((left.ds_bits()&kBitLeft) && !(left.ds_bits()&kBitRight),"left-handed: direction not inverted");
                left.move(2,y.cx,y.cy);
                check((left.ds_bits()&kBitY) && !(left.ds_bits()&kBitA) && left.is_stylus(3),"left-handed: sliding face/stylus");
                left.place(l,w,h,scale,true,true,false);
                check(!left.holding() && !left.has_stylus() && !left.ds_bits(),"handedness change releases old route");
            }
    }
    // Interrupted menu pointer: the first finger owns the gesture until
    // cancel/up. A missed Android up cannot strand a slider or eat later taps.
    {
        using Id = std::pair<uint64_t,uint64_t>;
        MenuPointer<Id> pointer;
        MenuGesture gesture;
        const Id a{7,1}, b{7,2}, other_device{8,1};
        check(pointer.accept(a,true), "first menu finger owns tap");
        gesture.begin(50,50);
        check(!pointer.accept(b,true) && !pointer.accept(other_device,false), "other fingers cannot interfere");
        check(gesture.move(82,51,10)==Gesture::Horizontal,"slider starts horizontal drag");
        pointer.press();
        check(pointer.finish() && !pointer.finish(), "focus loss releases held slider exactly once");
        check(!pointer.accept(a,false) && !pointer.accept(b,true,false), "orphan and background touches ignored");
        check(!pointer.accept(b,false,true), "background motion after foreground still cannot claim");
        check(pointer.accept(b,true,true) && !pointer.finish(), "fresh tap after foreground is not a held button");
        check(pointer.accept(a,true), "tap before focus loss");
        check(!pointer.finish(), "interrupted tap never sends click/release");
        check(pointer.accept(a,true), "next tap can use a reused finger ID");
        gesture.begin(30,80);
        check(gesture.move(31,40,10)==Gesture::Vertical, "scroll starts");
        check(!pointer.finish(), "rotation during vertical swipe has no synth button");
        check(!pointer.accept(a,false), "late up after rotation rejected");
        check(pointer.accept(other_device,true), "another device can now own gesture");
        pointer.press();
        check(pointer.accept(other_device,false) && pointer.finish(), "normal release uses same owner");
    }
    // High-contrast artwork uses the same geometry and the requested opacity.
    // Check the actual palette after source-over compositing at the default
    // 60% opacity on the engine's navy reserved area, not at arbitrary fade.
    {
        auto linear = [](float v) { return v <= .04045f ? v / 12.92f : std::pow((v+.055f)/1.055f,2.4f); };
        auto luma = [&](const std::array<float,3>& v) { return .2126f*linear(v[0])+.7152f*linear(v[1])+.0722f*linear(v[2]); };
        auto blend = [](float v, std::array<float,3> behind) {
            for (float& x : behind) x = v / 255.0f * .6f + x * .4f;
            return behind;
        };
        const auto body = blend(ContrastInk::body, {5/255.f,12/255.f,27/255.f});
        const auto ink = blend(ContrastInk::ink, body);
        check((luma(ink)+.05f)/(luma(body)+.05f)>4.5f, "contrast symbols at default opacity on navy");
        for(float r : {2.f,8.f,20.f,100.f}) {
            const float idle=ContrastInk::edge_width(r,1.5f,false), held=ContrastInk::edge_width(r,1.5f,true);
            check(held>idle*1.5f && held<r*.30f,"held outline differs without colour, stays inside small target");
        }
        const float half=.33f,len=.94f,ring=half*.42f*ContrastInk::direction_mark,edge=half*.20f/2;
        check(ring+edge<half && len*.69f+ring+edge<len, "direction ring stays inside cross arm");
    }
    // touch.autohide: shown for `delay` seconds after a touch, then faded out over kFade.
    {
        AutoHide hide;
        check(hide.alpha(100) == 1, "autohide off: shown");
        check(hide.alpha(1e6) == 1, "autohide off: always shown");
        hide.set_delay(5);
        hide.touched(10);
        check(hide.alpha(14.9) == 1 && !hide.gone(14.9), "shown 5 s after a touch");
        const float half = hide.alpha(15 + AutoHide::kFade / 2);
        check(half > 0.4f && half < 0.6f, "fading out");
        check(hide.gone(15 + AutoHide::kFade + 0.01), "gone after the fade");
        hide.touched(30);
        check(hide.alpha(30) == 1 && !hide.gone(31), "a touch brings them back");
        AutoHide fresh;
        fresh.set_delay(2);
        check(fresh.alpha(500) == 1 && fresh.gone(503), "the clock starts at the first look");
    }
    if (g_failures) return 1;
    std::printf("ok\n");
    return 0;
}
