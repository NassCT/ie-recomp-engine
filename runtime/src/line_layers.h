// A line of the 2D put together eight pixels at a time: its layers one over the other, the color special effects,
// then the 32-bit pixels of the picture. To the bit, what gpu2d.cpp's functions for one pixel give (apply_effects,
// mix_weight, expand), which tools/tests/cpp/line_layers_test.cpp compares.
//
// The vectors are those of gcc and clang, that both turn into the processor's own (SSE2, NEON).
#pragma once
#include <cstdint>
#include <cstring>

namespace ntr::line_layers {

typedef uint16_t U16x8 __attribute__((vector_size(16)));
typedef uint8_t U8x8 __attribute__((vector_size(8)));

inline U16x8 all(uint32_t v) { return U16x8{} + uint16_t(v); }
inline U16x8 load(const uint16_t* p) {
    U16x8 v;
    std::memcpy(&v, p, sizeof v);
    return v;
}
inline U16x8 load(const void* bytes) {
    U8x8 v;
    std::memcpy(&v, bytes, sizeof v);
    return __builtin_convertvector(v, U16x8);
}
inline void store(uint16_t* p, U16x8 v) { std::memcpy(p, &v, sizeof v); }
inline void store(void* bytes, U16x8 v) {
    const U8x8 b = __builtin_convertvector(v, U8x8);
    std::memcpy(bytes, &b, sizeof b);
}
// Masks: all the bits of a lane, or none.
inline U16x8 equal(U16x8 a, U16x8 b) { return U16x8(a == b); }
inline U16x8 has(U16x8 a, U16x8 bits) { return U16x8((a & bits) != 0); }
inline U16x8 pick(U16x8 mask, U16x8 a, U16x8 b) { return (a & mask) | (b & ~mask); }
inline bool any(U16x8 mask) {
    uint64_t half[2];
    std::memcpy(half, &mask, sizeof half);
    return (half[0] | half[1]) != 0;
}

// The three channels of a color through the same formula.
template <typename F>
inline U16x8 channels(F f) {
    return f(0) | f(5) << 5 | f(10) << 10;
}

inline U16x8 mix(U16x8 top, U16x8 below, U16x8 wt, U16x8 wb) {  // weights <= 16
    return channels([&](int s) {
        const U16x8 v = ((top >> s & 31) * wt + (below >> s & 31) * wb) >> 4;
        return pick(U16x8(v > 31), all(31), v);
    });
}
inline U16x8 mix_3d(U16x8 top, U16x8 below, U16x8 alpha) {
    return channels([&](int s) { return U16x8(((top >> s & 31) * (alpha + 1) + (below >> s & 31) * (31 - alpha)) >> 5); });
}
inline U16x8 lighten(U16x8 c, U16x8 k) {
    return channels([&](int s) {
        const U16x8 v = c >> s & 31;
        return U16x8(v + ((31 - v) * k >> 4));
    });
}
inline U16x8 dim(U16x8 c, U16x8 k) {
    return channels([&](int s) {
        const U16x8 v = c >> s & 31;
        return U16x8(v - (v * k >> 4));
    });
}

// A layer of the line, or its sprites of one priority.
struct Layer {
    const uint16_t* color;  // bit 15: drawn there
    uint16_t bit;           // 1 << its number
    int8_t prio;            // of the sprites; -1: a background
};
constexpr uint16_t kBg0Bit = 1, kSpritesBit = 1 << 4, kBackdropBit = 1 << 5, kEffectsAllowed = 0x20;

struct Line {
    Layer layer[8];  // the lowest first
    int layers = 0;
    uint16_t backdrop = 0;
    bool bg0_3d = false;
    const uint8_t *obj_prio, *obj_blend, *window, *alpha3d;
    const bool* sprite3d;
    uint32_t mode, targets1, targets2, eva, evb, evy;  // the color special effects
};
struct Made {
    uint16_t *composed, *plain;
    uint8_t* plain_weight;
    bool* top3d;
    bool mixed;   // a pixel at least is mixed with the one below
    bool dimmed;  // every pixel that is not black is one that mode 3 darkens
};

// `width`: a multiple of 8.
inline void put_together(const Line& line, int width, Made& made) {
    const U16x8 targets1 = all(line.mode ? line.targets1 : 0), targets2 = all(line.targets2);
    const U16x8 eva = all(line.eva), evb = all(line.evb), evy = all(line.evy);
    U16x8 mixed_any{}, not_dimmed{};
    for (int x = 0; x < width; x += 8) {
        const U16x8 window = load(line.window + x);
        U16x8 color = all(line.backdrop), below = color, bit = all(kBackdropBit), bit_below = bit;
        for (int i = 0; i < line.layers; i++) {
            const Layer& l = line.layer[i];
            const U16x8 c = load(l.color + x);
            U16x8 there = has(c, all(0x8000)) & has(window, all(l.bit));
            if (l.prio >= 0) there &= equal(load(line.obj_prio + x), all(uint32_t(l.prio)));
            below = pick(there, color, below);
            bit_below = pick(there, bit, bit_below);
            color = pick(there, c & 0x7FFF, color);
            bit = pick(there, all(l.bit), bit);
        }

        U16x8 out = color, plain = color, weight = all(16);
        const U16x8 below_ok = has(bit_below, targets2);
        const U16x8 target = has(window, all(kEffectsAllowed)) & has(bit, targets1);
        const U16x8 on_3d = line.bg0_3d ? equal(bit, all(kBg0Bit)) : U16x8{};
        const U16x8 blend = load(line.obj_blend + x);
        const U16x8 sprite = equal(bit, all(kSpritesBit)) & has(blend, all(0xFF)) & below_ok;
        U16x8 clear_3d{};
        if (line.bg0_3d) {
            const U16x8 alpha = load(line.alpha3d + x);
            clear_3d = on_3d & below_ok & U16x8(alpha < 31);
            if (any(clear_3d)) plain = out = pick(clear_3d, mix_3d(color, below, alpha), out);
        }
        if (any(sprite | target)) {
            const U16x8 free = target & ~(sprite | clear_3d);
            if (line.mode == 2) out = pick(free, lighten(color, evy), out);
            if (line.mode == 3) out = pick(free, dim(color, evy), out);
            plain = out;
            const U16x8 two = sprite | (line.mode == 1 ? target & below_ok : U16x8{});
            if (any(two)) {
                const U16x8 own = sprite & ~equal(blend, all(0xFF));  // a bitmap sprite has its own weight
                const U16x8 wt = pick(own, blend, eva), wb = pick(own, 16 - blend, evb);
                out = pick(two & ~clear_3d, mix(color, below, wt, wb), out);
                const U16x8 mixed = two & U16x8(wt > 0) & U16x8(wt < 16);  // 0: the top layer does not show at all
                plain = pick(mixed, color, out);
                weight = pick(mixed, wt, weight);
                mixed_any |= mixed;
            }
        }
        not_dimmed |= ~(equal(color, U16x8{}) | target);
        store(made.composed + x, out);
        store(made.plain + x, plain);
        store(made.plain_weight + x, weight);
        store(made.top3d + x, on_3d & equal(load(line.sprite3d + x), U16x8{}) & 1);
    }
    made.mixed = any(mixed_any);
    made.dimmed = line.mode == 3 && !any(not_dimmed);
}

// 0xFF in the top byte where `top3d`, then RRGGBB. `mode` 1 makes the colors lighter, 2 darker, by k of 16.
inline void to_screen(const uint16_t* colors, const bool* top3d, int width, uint32_t mode, uint32_t k, uint32_t* dst) {
    for (int x = 0; x < width; x += 8) {
        U16x8 c = load(colors + x) & 0x7FFF;
        if (mode == 1) c = lighten(c, all(k));
        if (mode == 2) c = dim(c, all(k));
        const U16x8 r = c & 31, g = c >> 5 & 31, b = c >> 10;
        const U16x8 high = has(load(top3d + x), all(1)) << 8 | r << 3 | r >> 2;
        const U16x8 low = (g << 3 | g >> 2) << 8 | b << 3 | b >> 2;
        const U16x8 first = __builtin_shufflevector(low, high, 0, 8, 1, 9, 2, 10, 3, 11);
        const U16x8 last = __builtin_shufflevector(low, high, 4, 12, 5, 13, 6, 14, 7, 15);
        std::memcpy(dst + x, &first, sizeof first);
        std::memcpy(dst + x + 4, &last, sizeof last);
    }
}

}  // namespace ntr::line_layers
