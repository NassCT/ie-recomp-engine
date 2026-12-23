// The small screen of the widescreen layout keeps out of the player's way ([video] widescreen, host.cpp):
//  - nothing on it (one colour: a film, a prologue, a fade): it fades out, and back in once the game
//    draws there again;
//  - a dialogue or the field's menu under it: it goes up to the top of the window, on its side, and
//    comes back once the scene or the menu is over, not between two lines;
//  - a picture without wide 3D (menus, the name's keyboard, the teams before a match), which leaves a
//    black band on each side: the picture moves over to the other side instead, into its band.
// The place and the size are the player's: the first applies wherever it is, the second only at the
// default place, the third never moves the small screen itself.
// Pure logic, tested alone by tools/tests/cpp/small_screen_test.cpp. What is open comes from the
// game's own memory (runtime/game/state.h), never from the picture.
#pragma once

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>

namespace ntr::small_screen {

struct Rect {
    float x = 0, y = 0, w = 0, h = 0;
};

inline bool overlap(const Rect& a, const Rect& b) {
    return a.x < b.x + b.w && b.x < a.x + a.w && a.y < b.y + b.h && b.y < a.y + a.h;
}

// One colour from edge to edge. Most pictures end the loop within a few pixels.
inline bool one_colour(const uint32_t* pixels, size_t count) {
    for (size_t i = 1; i < count; i++)
        if ((pixels[i] ^ pixels[0]) & 0xFFFFFFu) return false;
    return true;
}

inline float ease(float t) {
    t = std::clamp(t, 0.0f, 1.0f);
    return t * t * (3 - 2 * t);
}

// `home` raised to the top of the window, on the same side; smaller when that would still reach
// `limit` (window y: the top of what must stay readable).
inline Rect raised(const Rect& home, float pad, float limit) {
    const float h = std::min(home.h, std::max(limit - 2 * pad, home.h * 0.35f));
    const float w = home.h > 0 ? home.w * h / home.h : home.w;
    return {std::round(home.x + home.w - w), pad, std::round(w), std::round(h)};
}

inline Rect between(const Rect& a, const Rect& b, float t) {
    if (t <= 0) return a;
    if (t >= 1) return b;
    auto mix = [t](float p, float q) { return std::round(p + (q - p) * t); };
    return {mix(a.x, b.x), mix(a.y, b.y), mix(a.w, b.w), mix(a.h, b.h)};
}

// The large picture, `centered` in the window, moved beside `small` when that uncovers it: as little
// as needed, at most kSmallest of its size. A small screen in the middle leaves it where it is.
constexpr float kSmallest = 0.85f;
inline Rect beside(const Rect& centered, const Rect& small, float window_w, float pad) {
    if (!overlap(centered, small) || centered.h <= 0) return centered;
    const bool right = small.x + small.w / 2 >= window_w / 2;
    const float from = right ? 0 : small.x + small.w + pad;
    const float room = right ? small.x - pad : window_w - from;
    const float k = std::min(1.0f, room / centered.w);
    if (k < kSmallest) return centered;
    const float w = centered.w * k, h = centered.h * k;
    const float x = right ? std::min(centered.x + (centered.w - w) / 2, room - w)
                          : std::max(centered.x + (centered.w - w) / 2, from);
    return {std::round(x), std::round(centered.y + (centered.h - h) / 2), std::round(w), std::round(h)};
}

// What a frame tells: the picture of the small screen has nothing, something the player reads is
// under its place, the scene or the menu that something belongs to still goes on.
struct Seen {
    bool empty = false;
    bool covers = false;
    bool goes_on = false;
    float limit = 0;  // raised()'s, while covers
};

class Motion {
public:
    static constexpr float kFade = 0.25f, kMove = 0.22f;  // seconds, from one end to the other
    static constexpr float kEmptyFor = 0.25f, kBackAfter = 0.05f, kDownAfter = 0.6f;

    // `automatic`: the small screen is at its default place, which the player did not take over.
    void frame(float dt, const Seen& seen, bool automatic) {
        dt = std::clamp(dt, 0.0f, 0.05f);  // a pause or a slow frame is no jump
        if (!seen.goes_on && !seen.covers) kept_ = false;
        since_ = seen.empty == empty_ ? since_ + dt : 0;
        empty_ = seen.empty;
        if (since_ >= (empty_ ? kEmptyFor : kBackAfter)) wanted_ = !empty_;
        if (seen.covers) up_wanted_ = true;
        quiet_ = seen.covers || seen.goes_on ? 0 : quiet_ + dt;
        if (quiet_ >= kDownAfter || !automatic || kept_) up_wanted_ = false;
        if (seen.covers) {
            const float step = std::max(seen.limit, limit_) * dt / kMove;
            limit_ = up_ <= 0 || first_ ? seen.limit : limit_ + std::clamp(seen.limit - limit_, -step, step);
        }
        if (first_) {  // the game starts, or a savestate was loaded: no movement
            first_ = false;
            wanted_ = !empty_;
            shown_ = wanted_ ? 1.0f : 0.0f;
            up_ = up_wanted_ ? 1.0f : 0.0f;
            return;
        }
        if (shown_ <= 0) up_ = up_wanted_ ? 1.0f : 0.0f;  // unseen: at its place at once
        up_ = towards(up_, up_wanted_, dt / kMove);
        shown_ = towards(shown_, wanted_, dt / kFade);
    }

    // The next frame starts at rest, wherever the game is then.
    void restart() { *this = Motion(); }
    // The player took it, or put it back at its default place, while something is under it: it stays
    // there until that is over.
    void keep_here() {
        kept_ = true;
        up_wanted_ = false;
        up_ = 0;
    }
    void let_go() { kept_ = false; }

    float shown() const { return ease(shown_); }  // 0 hidden to 1
    float up() const { return ease(up_); }        // 0 at its place to 1 at the top
    float limit() const { return limit_; }
    bool visible() const { return shown_ >= 0.5f; }  // for the mouse and the names of the others

private:
    static float towards(float v, bool on, float step) {
        return on ? std::min(1.0f, v + step) : std::max(0.0f, v - step);
    }
    float shown_ = 1, up_ = 0, limit_ = 0;
    float since_ = 0, quiet_ = 0;
    bool wanted_ = true, up_wanted_ = false, empty_ = false, kept_ = false, first_ = true;
};

}  // namespace ntr::small_screen
