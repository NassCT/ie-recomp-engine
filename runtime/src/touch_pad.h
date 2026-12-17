// Phones and tablets: where the two DS screens go on a touch screen (the "phone" layout) and the
// virtual gamepad drawn over or below them, with the fingers that press it.
//
// Header-only and free of SDL, so the geometry and the finger tracking are tested on any PC
// (tools/tests/cpp/touch_pad_test.cpp). host.cpp feeds the fingers; ui.cpp (touch_controls) draws
// the controls in the launcher's style.
//
// The phone layout (video.layout = phone, the default on Android) follows the shape of the
// screen, or the player's choice (video.phone_screens):
//   - auto: in portrait the screens are stacked at the top and the controls fill the space
//     below them; in landscape they are side by side, with the controls over them;
//   - stacked: one above the other (in landscape, in the middle with the controls on both
//     sides, where they cover nothing);
//   - side-by-side: next to each other.
// The layout button of the controls switches between stacked and side by side.
//
// The controls are sized from the screen's short side (`unit`, a tenth of it, times
// touch.size), so they keep the same size on the thumb whatever the phone. A finger that lands
// on a control holds it until it is lifted; the D-pad follows the finger's direction (eight
// ways) and the face buttons follow it from one to the next. A finger anywhere else on the
// bottom screen is the stylus.
//
// Fast forward is a switch (on at one tap, off at the next). The button with the eye hides the
// controls by hand: only a small handle stays, at its place, to bring them back. With
// touch.autohide, they fade out after that many seconds without a touch and come back at the
// next touch anywhere (AutoHide); that touch only brings them back, unless it lands on the
// bottom screen, where it is the stylus as always.
#pragma once

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <map>
#include <utility>
#include <vector>

namespace ntr::touch {

struct Rect {
    float x = 0, y = 0, w = 0, h = 0;
    float right() const { return x + w; }
    float bottom() const { return y + h; }
    bool contains(float px, float py) const { return px >= x && px < x + w && py >= y && py < y + h; }
};

// video.phone_screens.
enum class Arrangement { Auto, Stacked, SideBySide };

// Where the screens and the controls go in a window of w x h pixels.
struct PhoneLayout {
    Rect first, second;  // the upper (or left) screen and the other one, 4:3 each
    Rect controls;       // the room for the controls (the whole window when they go over the screens)
    bool stacked = true;
    bool portrait = true;
    bool controls_below = false;  // portrait with room left under the screens
};

// The arrangement actually used. Auto: stacked when the phone is upright; lying flat, side by
// side for a controller, stacked in the middle with the touch controls beside the screens
// (side by side, they would cover the bottom screen, which the stylus needs).
inline bool use_stacked(Arrangement a, float w, float h, bool controls) {
    if (a == Arrangement::Stacked) return true;
    if (a == Arrangement::SideBySide) return false;
    return h >= w || controls;
}

// The phone layout of a w x h window. `controls`: the virtual gamepad is shown.
inline PhoneLayout phone_layout(float w, float h, Arrangement arrangement, bool controls) {
    PhoneLayout out;
    if (w <= 0.0f || h <= 0.0f) return out;
    out.portrait = h >= w;
    out.stacked = use_stacked(arrangement, w, h, controls);
    const float aspect = out.stacked ? 256.0f / 384.0f : 512.0f / 192.0f;  // both screens together
    float bw = w, bh = w / aspect;
    if (bh > h) {
        bh = h;
        bw = bh * aspect;
    }
    // In portrait the controls want 0.72 times the width below the screens: the screens leave
    // it when that costs them at most 30 % of their size; otherwise the controls go over them.
    bool below = false;
    if (out.portrait && controls && bh > 0.0f) {
        const float room = h - std::round(w * 0.72f);
        if (bh <= room) {
            below = true;
        } else if (room > 0.0f && room / bh >= 0.7f) {
            bh = room;
            bw = bh * aspect;
            below = true;
        }
    }
    bw = std::floor(bw);
    bh = std::floor(bh);
    float x = std::floor((w - bw) / 2);
    float y = std::floor((h - bh) / 2);
    if (below) y = 0;  // at the top, the controls below
    if (out.stacked) {
        out.first = {x, y, bw, std::floor(bh / 2)};
        out.second = {x, y + std::floor(bh / 2), bw, bh - std::floor(bh / 2)};
    } else {
        out.first = {x, y, std::floor(bw / 2), bh};
        out.second = {x + std::floor(bw / 2), y, bw - std::floor(bw / 2), bh};
    }
    out.controls_below = below;
    out.controls = below ? Rect{0, y + bh, w, h - (y + bh)} : Rect{0, 0, w, h};
    return out;
}

// The controls. Bits follow host.cpp's Bind numbers for the DS buttons (KEYINPUT order, X and Y
// at 10 and 11); the others are front-end actions handled by host.cpp.
enum Control : int {
    kDpad,
    kA,
    kB,
    kX,
    kY,
    kL,
    kR,
    kStart,
    kSelect,
    kMenu,
    kLayout,       // stacked <-> side by side
    kFastForward,  // a switch: on at one tap, off at the next (host.cpp)
    kHide,         // hides the controls by hand; the small handle left at its place shows them
    kControlCount
};

constexpr uint32_t kBitA = 1u << 0, kBitB = 1u << 1, kBitSelect = 1u << 2, kBitStart = 1u << 3, kBitRight = 1u << 4,
                   kBitLeft = 1u << 5, kBitUp = 1u << 6, kBitDown = 1u << 7, kBitR = 1u << 8, kBitL = 1u << 9,
                   kBitX = 1u << 10, kBitY = 1u << 11;

enum class Shape { Circle, Pill, Cross };

struct Button {
    Control control;
    Shape shape;
    float cx, cy;   // centre
    float rx, ry;   // half width and half height (radius for a circle)
    const char* label;
};

// What a finger is doing.
struct Finger {
    int control = -1;  // a Control, or -1 for the stylus
    float x = 0, y = 0;
};

class Pad {
public:
    // Places the controls for this layout; `size` is touch.size / 100 (0.6 to 1.6).
    void place(const PhoneLayout& layout, float w, float h, float size) {
        buttons_.clear();
        if (w <= 0.0f || h <= 0.0f) {
            unit_ = 1.0f;
            return;
        }
        const float u = std::max(1.0f, std::round(std::min(w, h) / 10.0f * std::clamp(size, 0.5f, 2.0f)));
        unit_ = u;
        const Rect& a = layout.controls;
        float cy_main, top_row, side_row;
        float cxl = a.x + 2.7f * u, cxr = a.right() - 2.7f * u;
        if (layout.controls_below) {
            // Portrait, below the screens: L R and the small buttons on top, the D-pad and the
            // face buttons in the middle, Select and Start at the bottom between them.
            top_row = a.y + 0.75f * u;
            cy_main = a.y + std::max(3.3f * u, std::min(a.h * 0.5f + 0.1f * u, a.h - 3.0f * u));
            side_row = a.bottom() - 0.75f * u;
            const float cx = a.x + a.w / 2;
            add(kSelect, Shape::Pill, cx - 1.25f * u, side_row, 1.0f * u, 0.34f * u, "SELECT");
            add(kStart, Shape::Pill, cx + 1.25f * u, side_row, 1.0f * u, 0.34f * u, "START");
            add(kHide, Shape::Circle, cx - 1.725f * u, top_row, 0.45f * u, 0.45f * u, "");
            add(kLayout, Shape::Circle, cx - 0.575f * u, top_row, 0.45f * u, 0.45f * u, "");
            add(kMenu, Shape::Circle, cx + 0.575f * u, top_row, 0.45f * u, 0.45f * u, "");
            add(kFastForward, Shape::Circle, cx + 1.725f * u, top_row, 0.45f * u, 0.45f * u, ">>");
        } else {
            // Over the screens (landscape, or a portrait screen without room): everything in
            // two columns at the sides, the D-pad and the face buttons low, for the thumbs.
            top_row = a.y + 0.75f * u;
            cy_main = a.bottom() - 2.9f * u;
            side_row = top_row + 1.45f * u;
            add(kMenu, Shape::Circle, cxl - 0.75f * u, side_row, 0.45f * u, 0.45f * u, "");
            add(kLayout, Shape::Circle, cxl + 0.75f * u, side_row, 0.45f * u, 0.45f * u, "");
            add(kFastForward, Shape::Circle, cxr - 0.75f * u, side_row, 0.45f * u, 0.45f * u, ">>");
            add(kHide, Shape::Circle, cxr + 0.75f * u, side_row, 0.45f * u, 0.45f * u, "");
            const float pills = std::min(side_row + 1.3f * u, cy_main - 2.55f * u);
            add(kSelect, Shape::Pill, cxl, std::max(pills, side_row + 0.9f * u), 0.95f * u, 0.32f * u, "SELECT");
            add(kStart, Shape::Pill, cxr, std::max(pills, side_row + 0.9f * u), 0.95f * u, 0.32f * u, "START");
        }
        const float lx = layout.controls_below ? a.x + 1.5f * u : cxl;
        const float rx = layout.controls_below ? a.right() - 1.5f * u : cxr;
        add(kL, Shape::Pill, lx, top_row, 1.0f * u, 0.42f * u, "L");
        add(kR, Shape::Pill, rx, top_row, 1.0f * u, 0.42f * u, "R");
        add(kDpad, Shape::Cross, cxl, cy_main, 1.9f * u, 1.9f * u, "");
        const float r = 0.62f * u, d = 1.2f * u;
        add(kA, Shape::Circle, cxr + d, cy_main, r, r, "A");
        add(kB, Shape::Circle, cxr, cy_main + d, r, r, "B");
        add(kX, Shape::Circle, cxr, cy_main - d, r, r, "X");
        add(kY, Shape::Circle, cxr - d, cy_main, r, r, "Y");
    }

    const std::vector<Button>& buttons() const { return buttons_; }
    float unit() const { return unit_; }

    // The control under a point, -1 for none. The targets are a little larger than drawn.
    int hit(float x, float y) const {
        for (const Button& b : buttons_) {
            const float dx = x - b.cx, dy = y - b.cy;
            switch (b.shape) {
                case Shape::Cross:
                    if (dx * dx + dy * dy <= (b.rx * 1.2f) * (b.rx * 1.2f)) return b.control;
                    break;
                case Shape::Circle: {
                    const float r = std::max(b.rx * 1.3f, unit_ * 0.5f);
                    if (dx * dx + dy * dy <= r * r) return b.control;
                    break;
                }
                case Shape::Pill:
                    if (std::fabs(dx) <= b.rx + unit_ * 0.15f && std::fabs(dy) <= b.ry + unit_ * 0.2f) return b.control;
                    break;
            }
        }
        return -1;
    }

    // Fingers. `down` returns true when the finger took a control (else it may be the stylus:
    // the caller then calls stylus()).
    // Hidden by hand, only the handle (kHide) is a control.
    bool down(uint64_t id, float x, float y) {
        const int c = hit(x, y);
        if (c < 0 || (hidden_ && c != kHide)) return false;
        fingers_[id] = Finger{c, x, y};
        if (c == kLayout) layout_presses_++;
        if (c == kMenu) menu_presses_++;
        if (c == kHide) set_hidden(!hidden_);
        return true;
    }
    // Hidden by hand: what the other fingers held is let go (the stylus stays).
    void set_hidden(bool hidden) {
        hidden_ = hidden;
        if (!hidden) return;
        for (auto it = fingers_.begin(); it != fingers_.end();) {
            if (it->second.control >= 0 && it->second.control != kHide) it = fingers_.erase(it);
            else ++it;
        }
    }
    bool hidden() const { return hidden_; }
    bool has(uint64_t id) const { return fingers_.count(id) != 0; }
    // A finger holds a control (not the stylus): the controls stay shown meanwhile.
    bool holding() const {
        return std::any_of(fingers_.begin(), fingers_.end(), [](const auto& f) { return f.second.control >= 0; });
    }
    void stylus(uint64_t id, float x, float y) { fingers_[id] = Finger{-1, x, y}; }
    // A finger moved: a face button follows it to another face button.
    void move(uint64_t id, float x, float y) {
        auto it = fingers_.find(id);
        if (it == fingers_.end()) return;
        it->second.x = x;
        it->second.y = y;
        if (is_face(it->second.control)) {
            const int c = hit(x, y);
            if (is_face(c)) it->second.control = c;
        }
    }
    void up(uint64_t id) { fingers_.erase(id); }
    void clear() { fingers_.clear(); }
    bool is_stylus(uint64_t id) const {
        auto it = fingers_.find(id);
        return it != fingers_.end() && it->second.control < 0;
    }
    bool has_stylus() const {
        return std::any_of(fingers_.begin(), fingers_.end(), [](const auto& f) { return f.second.control < 0; });
    }

    // DS buttons held by the fingers (KEYINPUT order, X and Y at bits 10 and 11).
    uint32_t ds_bits() const {
        uint32_t bits = 0;
        for (const auto& [id, f] : fingers_) {
            switch (f.control) {
                case kA: bits |= kBitA; break;
                case kB: bits |= kBitB; break;
                case kX: bits |= kBitX; break;
                case kY: bits |= kBitY; break;
                case kL: bits |= kBitL; break;
                case kR: bits |= kBitR; break;
                case kStart: bits |= kBitStart; break;
                case kSelect: bits |= kBitSelect; break;
                case kDpad: bits |= dpad_bits(f.x, f.y); break;
                default: break;
            }
        }
        return bits;
    }
    bool held(Control c) const {
        return std::any_of(fingers_.begin(), fingers_.end(), [c](const auto& f) { return f.second.control == c; });
    }
    // Presses of the menu and layout buttons since the last call (acted on once each).
    int take_menu_presses() { return std::exchange(menu_presses_, 0); }
    int take_layout_presses() { return std::exchange(layout_presses_, 0); }

    // The D-pad's directions for a finger at (x, y): eight ways, none in the middle.
    uint32_t dpad_bits(float x, float y) const {
        const Button* pad = find(kDpad);
        if (!pad) return 0;
        const float dx = x - pad->cx, dy = y - pad->cy;
        if (dx * dx + dy * dy < (pad->rx * 0.2f) * (pad->rx * 0.2f)) return 0;
        const float angle = std::atan2(-dy, dx);  // 0 = right, counter-clockwise, screen y down
        const int sector = int(std::lround(angle / (3.14159265f / 4))) & 7;
        static constexpr uint32_t kWays[8] = {kBitRight,          kBitRight | kBitUp, kBitUp,   kBitUp | kBitLeft,
                                              kBitLeft,           kBitLeft | kBitDown, kBitDown, kBitDown | kBitRight};
        return kWays[sector];
    }

    const Button* find(Control c) const {
        for (const Button& b : buttons_) {
            if (b.control == c) return &b;
        }
        return nullptr;
    }

private:
    static bool is_face(int c) { return c == kA || c == kB || c == kX || c == kY; }
    void add(Control c, Shape s, float cx, float cy, float rx, float ry, const char* label) {
        buttons_.push_back(Button{c, s, cx, cy, rx, ry, label});
    }

    std::vector<Button> buttons_;
    std::map<uint64_t, Finger> fingers_;
    float unit_ = 1;
    int menu_presses_ = 0, layout_presses_ = 0;
    bool hidden_ = false;
};

// touch.autohide: the controls fade out `delay` seconds after the last touch (over kFade
// seconds) and come back at the next one. 0: always shown. Times in seconds, from any clock.
class AutoHide {
public:
    static constexpr double kFade = 0.4;
    void set_delay(double seconds) { delay_ = std::max(0.0, seconds); }
    double delay() const { return delay_; }
    void touched(double now) { last_ = now; }
    // 1 shown, 0 gone, in between while fading. The clock starts at the first call.
    float alpha(double now) {
        if (last_ < 0) last_ = now;
        if (delay_ <= 0) return 1;
        const double idle = now - last_ - delay_;
        if (idle <= 0) return 1;
        return float(std::max(0.0, 1.0 - idle / kFade));
    }
    // Gone: the next touch only brings them back.
    bool gone(double now) { return alpha(now) <= 0; }

private:
    double delay_ = 0;
    double last_ = -1;
};

}  // namespace ntr::touch
