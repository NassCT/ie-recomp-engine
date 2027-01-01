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
#include <optional>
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
    bool controls_below = false;  // room left under the screens
    float control_flank = 0;      // Android: maximum width of each reserved side panel
    bool foldable = false;       // changing visibility moves the pictures
    bool folded = false;         // only the return handle in its reserved strip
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
inline PhoneLayout phone_layout(float w, float h, Arrangement arrangement, bool controls,
                                bool separate_controls = false, bool folded = false) {
    PhoneLayout out;
    if (w <= 0.0f || h <= 0.0f) return out;
    out.portrait = h >= w;
    out.foldable = separate_controls && controls;
    out.folded = out.foldable && folded;
    if (out.folded) {
        // The small return handle has a strip of its own. Auto can now use
        // the wider landscape arrangement, just as when using a controller.
        // Explicit stacked/side-by-side choices remain exactly those choices.
        const float strip = std::floor(std::min(w, h) * .126f);
        const Arrangement picture_order = arrangement != Arrangement::Auto ? arrangement
                                           : out.portrait ? Arrangement::Stacked : Arrangement::SideBySide;
        auto expanded = phone_layout(w, h, picture_order, false);
        // Keep native-size pictures if the ordinary letterbox already gives
        // the return button a corner. Otherwise reserve a real top strip.
        const float side = std::min({expanded.first.x, expanded.second.x,
                                     w - expanded.first.right(), w - expanded.second.right()});
        const float top = std::min(expanded.first.y, expanded.second.y);
        if (side < strip && top < strip) {
            expanded = phone_layout(w, h - strip, picture_order, false);
            expanded.first.y += strip;
            expanded.second.y += strip;
        }
        out.stacked = expanded.stacked;
        out.first = expanded.first;
        out.second = expanded.second;
        out.controls = {0, 0, w, strip};
        return out;
    }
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
    // The historical PC layout can overlay the pictures. On Android a
    // finger on a control wins over the stylus, so always leave BOTH screens
    // clear of even enlarged hit targets. Keep the existing roomy portrait
    // layout; otherwise reserve symmetric flanks or a bounded lower panel.
    if (separate_controls && controls && !below) {
        if (out.stacked && w / h > 1.35f) {
            out.control_flank = std::floor(std::min(w * .29f, h * .60f));
            const float middle = w - 2 * out.control_flank;
            if (bw > middle) bw = middle, bh = bw / aspect;
        } else {
            const float panel = std::floor(std::min(h * .46f, w * .72f));
            const float room = h - panel;
            if (bh > room) bh = room, bw = bh * aspect;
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

// Window decorations, display cut-outs and the Android gesture strip are
// outside the returned content area. Keep all coordinates in render pixels.
inline PhoneLayout phone_layout_in_area(Rect area, Arrangement arrangement, bool controls,
                                        bool separate_controls = false, bool folded = false) {
    auto out = phone_layout(area.w, area.h, arrangement, controls, separate_controls, folded);
    for (Rect *r : {&out.first, &out.second, &out.controls}) {
        r->x += area.x;
        r->y += area.y;
    }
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
    kRewind,       // hold in Solo
    kTurbo,        // Auto-A toggle in Solo
    kHide,         // hides the controls by hand; the small handle left at its place shows them
    kControlCount
};

constexpr uint32_t kBitA = 1u << 0, kBitB = 1u << 1, kBitSelect = 1u << 2, kBitStart = 1u << 3, kBitRight = 1u << 4,
                   kBitLeft = 1u << 5, kBitUp = 1u << 6, kBitDown = 1u << 7, kBitR = 1u << 8, kBitL = 1u << 9,
                   kBitX = 1u << 10, kBitY = 1u << 11;

// High contrast is the existing accessibility setting, not a new layout.
// Dark neutral bodies and white symbols preserve the chosen alpha; a wider
// outline (and a directional mark) indicates a press without colour.
struct ContrastInk {
    static constexpr int body = 8, ink = 255;
    static constexpr float edge_scale(bool held) { return held ? 2.6f : 1.4f; }
    static constexpr float edge_width(float radius, float nominal, bool held) {
        // Cap the idle border first so a tiny button still visibly thickens
        // when held, without its outline crossing its target's edge.
        const float idle = std::min(radius * .14f, nominal * edge_scale(false));
        return idle * edge_scale(held) / edge_scale(false);
    }
    static constexpr float direction_mark = 1.6f;
};

enum class Shape { Circle, Pill, Cross };

struct Button {
    Control control;
    Shape shape;
    float cx, cy;   // centre
    float rx, ry;   // half width and half height (radius for a circle)
    const char* label;
};

// A replay offer is tappable only where its last visible card was drawn.
struct NoticeHit {
    Rect rect{};
    void clear() { rect = {}; }
    void update(Rect r, float opacity) { rect = opacity > .35f ? r : Rect{}; }
    bool hit(float x,float y) const {
        return rect.w > 0 && rect.h > 0 && x >= rect.x && x < rect.x+rect.w && y >= rect.y && y < rect.y+rect.h;
    }
};

// Own one UI finger, including a synthetic mouse button. An interrupted drag
// must release the button exactly once; a cancelled tap must never click. Old
// motion/up events cannot acquire ownership after a focus or layout change.
template <class Id> struct MenuPointer {
    std::optional<Id> owner;
    bool mouse_down = false;
    bool accept(Id id, bool down, bool enabled = true) {
        if (!enabled) return false;
        if (down) {
            if (owner) return false;
            owner = id;
            mouse_down = false;
        }
        return owner && *owner == id;
    }
    void press() { if (owner) mouse_down = true; }
    bool finish() {
        const bool release = mouse_down;
        mouse_down = false;
        owner.reset();
        return release;
    }
};

enum class Gesture { Tap, Horizontal, Vertical };
struct MenuGesture {
    Gesture kind = Gesture::Tap;
    float start_x = 0, start_y = 0, last_y = 0;
    void begin(float x, float y) { kind = Gesture::Tap; start_x = x; start_y = last_y = y; }
    Gesture move(float x, float y, float threshold) {
        if (kind == Gesture::Tap) {
            const float dx = std::abs(x-start_x), dy = std::abs(y-start_y);
            if (std::max(dx,dy) >= threshold) kind = dy > dx ? Gesture::Vertical : Gesture::Horizontal;
        }
        return kind;
    }
    float scroll(float y, float pixels_per_line) {
        const float delta = (y-last_y)/std::max(1.0f,pixels_per_line);
        last_y = y;
        return delta;
    }
};

// A finger on one of the game's pages. It clicks when it is lifted where it was put down; when it moves, the page is asked
// whether something there can be dragged (its next picture answers), else the list under it goes along.
struct PageFinger {
    enum class Does { Away, Tap, Ask, Drag, Scroll };
    Does does = Does::Away;
    bool along = false;  // up or down rather than sideways
    float start_x = 0, start_y = 0, rest = 0;
    void down(float x, float y) { *this = {Does::Tap, false, x, y, y}; }
    // The lines the list goes by, above 0 towards its top.
    int move(float x, float y, float threshold, float line) {
        if (does == Does::Tap) {
            const float dx = std::abs(x - start_x), dy = std::abs(y - start_y);
            if (std::max(dx, dy) < threshold) return 0;
            does = Does::Ask, along = dy > dx;
        }
        if (does != Does::Scroll) return 0;
        const int lines = int((y - rest) / std::max(1.0f, line));
        rest += float(lines) * line;
        return lines;
    }
    // After a picture of the page. True: nothing is under the finger any more.
    bool drawn(bool dragging) {
        if (does == Does::Ask) does = dragging ? Does::Drag : Does::Scroll;
        return does == Does::Away || does == Does::Scroll;
    }
    void up() { does = Does::Away; }
};

enum class ReplayAction { Slower, Pause, Faster, Camera, Exit };
struct ReplayButton { ReplayAction action; Rect rect; const char *label; };
inline std::vector<ReplayButton> replay_buttons(const PhoneLayout &layout) {
    const auto &a = layout.controls;
    const float u = std::min(a.w / 13.0f, a.h / 8.0f);
    const float y = a.bottom() - 1.4f * u;
    const float x = a.x + a.w / 2;
    std::vector<ReplayButton> out;
    constexpr ReplayAction actions[] = {ReplayAction::Slower, ReplayAction::Pause, ReplayAction::Faster,
                                        ReplayAction::Camera, ReplayAction::Exit};
    constexpr const char* labels[] = {"-", "II", "+", "CAM", "X"};
    for (int i=0; i<5; ++i)
        out.push_back({actions[i], {x + (i-2)*2.4f*u-1.0f*u, y, 2.0f*u, 1.1f*u}, labels[i]});
    return out;
}

// What a finger is doing.
struct Finger {
    int control = -1;  // a Control, or -1 for the stylus
    float x = 0, y = 0;
};

class Pad {
public:
    // Places the controls for this layout; `size` is touch.size / 100 (0.6 to 1.6).
    void place(const PhoneLayout& layout, float w, float h, float size, bool solo_shortcuts = true, bool rewind = true,
               bool left_handed = false) {
        if (left_handed_ != left_handed) {
            clear();  // never reinterpret a held finger when its control moves
            left_handed_ = left_handed;
        }
        foldable_ = layout.foldable;
        buttons_.clear();
        if (w <= 0.0f || h <= 0.0f) {
            unit_ = 1.0f;
            return;
        }
        const Rect& a = layout.controls;
        if (layout.folded) {
            // Always visible in its strip, independent of the requested
            // pad size. The enlarged hit circle also stays off both images.
            unit_ = std::min(a.w / 8.0f, a.h / 3.0f);
            const float cx = left_handed ? a.x + 1.6f * unit_ : a.right() - 1.6f * unit_;
            add(kHide, Shape::Circle, cx, a.y + a.h * .5f, .85f * unit_, .85f * unit_, "");
            return;
        }
        // A 200% preference is a maximum, not permission to overlap controls
        // or put them past a narrow screen. Fit the largest possible pad in
        // its available region, leaving both shoulder rows and the face/D-pad
        // individually reachable at every supported orientation.
        const float wanted = std::round(std::min(w, h) / 10.0f * std::clamp(size, 0.5f, 2.0f));
        float fit = std::min(a.w / 9.45f, a.h / (layout.controls_below ? 6.4f : 8.5f));
        // Left cluster reach is 2.7u + 1.9u*1.2 = 4.98u (D-pad hit
        // circle); analogous right reach is smaller. Leave a margin for
        // rounding, not just for painted buttons.
        if (layout.control_flank > 0) fit = std::min(fit, layout.control_flank / 5.15f);
        const float u = std::max(0.1f, std::min(wanted, fit));
        unit_ = u;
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
            if (solo_shortcuts) {
                add(kFastForward, Shape::Circle, cx + 1.725f * u, top_row, 0.45f * u, 0.45f * u, ">>");
                if (rewind) add(kRewind, Shape::Circle, a.x + .72f * u, side_row, .45f * u, .45f * u, "<<");
                add(kTurbo, Shape::Circle, a.right() - .72f * u, side_row, .45f * u, .45f * u, "A*");
            }
        } else {
            // Over the screens (landscape, or a portrait screen without room): everything in
            // two columns at the sides, the D-pad and the face buttons low, for the thumbs.
            top_row = a.y + 0.75f * u;
            cy_main = a.bottom() - 2.9f * u;
            side_row = top_row + 1.45f * u;
            add(kMenu, Shape::Circle, cxl - 0.75f * u, side_row, 0.45f * u, 0.45f * u, "");
            add(kLayout, Shape::Circle, cxl + 0.75f * u, side_row, 0.45f * u, 0.45f * u, "");
            if (solo_shortcuts) {
                add(kFastForward, Shape::Circle, cxr - 0.75f * u, side_row, 0.45f * u, 0.45f * u, ">>");
                if (rewind) add(kRewind, Shape::Circle, cxl - 2.0f * u, side_row, .45f * u, .45f * u, "<<");
                add(kTurbo, Shape::Circle, cxr + 2.0f * u, side_row, .45f * u, .45f * u, "A*");
            }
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
        if (left_handed) {
            // Reflect the two control regions inside the safe area, not
            // the screen rectangles or the coordinates/directions of a
            // finger. Keep the conventional face diamond and shoulder /
            // Start / Select order: the occupied targets are unchanged.
            for (Button& b : buttons_) b.cx = a.x + a.right() - b.cx;
            exchange_x(kA, kY);
            exchange_x(kL, kR);
            exchange_x(kStart, kSelect);
        }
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
        if (hidden_ == hidden) return;
        hidden_ = hidden;
        if (foldable_) {
            // Both the buttons and the stylus coordinates move. A finger
            // that began in the previous layout must never be reinterpreted.
            clear();
            return;
        }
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
    void clear() { fingers_.clear(); menu_presses_ = layout_presses_ = 0; }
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
    void exchange_x(Control a, Control b) {
        Button *first = nullptr, *second = nullptr;
        for (Button& button : buttons_) {
            if (button.control == a) first = &button;
            if (button.control == b) second = &button;
        }
        if (first && second) std::swap(first->cx, second->cx);
    }
    void add(Control c, Shape s, float cx, float cy, float rx, float ry, const char* label) {
        buttons_.push_back(Button{c, s, cx, cy, rx, ry, label});
    }

    std::vector<Button> buttons_;
    std::map<uint64_t, Finger> fingers_;
    float unit_ = 1;
    int menu_presses_ = 0, layout_presses_ = 0;
    bool hidden_ = false;
    bool foldable_ = false;
    bool left_handed_ = false;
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
