// A press shorter than a frame still reaches the game. Clicks, taps of a touchpad and keys are read once a
// frame, and the games read their buttons and stylus every second frame in places: a button let go before
// that was never seen (a touchpad's tap goes down and up at once, and any press can fit in one frame when
// the PC is slow). What is let go early stays down until the game had kShortestPress frames of it.
#pragma once
#include <cstdint>

namespace ntr {

constexpr uint64_t kShortestPress = 3;  // frames

// The DS buttons, as the bits of KEYINPUT then X and Y.
class QuickPress {
public:
    // The buttons held changed (or may have): what the game gets now.
    uint16_t held(uint16_t now, uint64_t frame) {
        const uint16_t pressed = now & ~down_, let_go = down_ & ~now;
        for (int b = 0; b < 16; b++) {
            const uint16_t bit = uint16_t(1u << b);
            if (pressed & bit) since_[b] = frame;
            if ((let_go & bit) && frame - since_[b] < kShortestPress) tail_ |= bit;
        }
        tail_ &= uint16_t(~(now | opposite(pressed)));
        down_ = now;
        return down_ | tail_;
    }
    // Once a frame.
    uint16_t tick(uint64_t frame) {
        for (int b = 0; b < 16; b++) {
            if (frame - since_[b] >= kShortestPress) tail_ &= uint16_t(~(1u << b));
        }
        return down_ | tail_;
    }
    // Nothing is held any more, now: a menu or another window took the inputs.
    void clear() { down_ = tail_ = 0; }
    // Cancel only the input origin whose target moved. Other held buttons
    // and their short-press tails must not be discarded.
    void cancel(uint16_t bits) { down_ &= uint16_t(~bits); tail_ &= uint16_t(~bits); }

private:
    // Right, left, up and down are bits 4 to 7: a direction never overlaps the end of its opposite.
    static uint16_t opposite(uint16_t b) { return uint16_t(((b & 0x50) << 1) | ((b & 0xA0) >> 1)); }
    uint64_t since_[16] = {};
    uint16_t down_ = 0, tail_ = 0;
};

// The mouse on the touch screen: whether the stylus goes up with the button, or a little later.
class QuickTouch {
public:
    void press(uint64_t frame) { since_ = frame, letting_go_ = false; }
    // The button was let go: true when the stylus goes up now, otherwise tick() tells when.
    bool release(uint64_t frame) {
        letting_go_ = frame - since_ < kShortestPress;
        return !letting_go_;
    }
    // Once a frame: true when the stylus goes up now.
    bool tick(uint64_t frame) {
        if (!letting_go_ || frame - since_ < kShortestPress) return false;
        letting_go_ = false;
        return true;
    }
    bool letting_go() const { return letting_go_; }
    void clear() { letting_go_ = false; }

private:
    uint64_t since_ = 0;
    bool letting_go_ = false;
};

}  // namespace ntr
