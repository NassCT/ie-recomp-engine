// runtime/src/line_layers.h against the same work written for one pixel, on lines drawn by lot. No game data.
#include <cstdio>
#include <random>

#include "line_layers.h"

namespace {

constexpr int kWidth = 256;
using namespace ntr::line_layers;

template <typename F>
uint16_t each(F f) {
    return uint16_t(f(0) | f(5) << 5 | f(10) << 10);
}
uint32_t of(uint16_t c, int s) { return c >> s & 31; }
uint16_t mix1(uint16_t a, uint16_t b, uint32_t wa, uint32_t wb) {
    return each([&](int s) { const uint32_t v = (of(a, s) * wa + of(b, s) * wb) >> 4; return v < 31 ? v : 31; });
}
uint16_t mix3d1(uint16_t a, uint16_t b, uint32_t alpha) {
    return each([&](int s) { return (of(a, s) * (alpha + 1) + of(b, s) * (31 - alpha)) >> 5; });
}
uint16_t lighten1(uint16_t c, uint32_t k) { return each([&](int s) { return of(c, s) + ((31 - of(c, s)) * k >> 4); }); }
uint16_t dim1(uint16_t c, uint32_t k) { return each([&](int s) { return of(c, s) - (of(c, s) * k >> 4); }); }

struct Pixel {
    uint16_t composed, plain;
    uint8_t weight;
    bool top3d, mixed, not_dimmed;
};

Pixel one(const Line& l, int x) {
    uint16_t color[2] = {l.backdrop, l.backdrop}, bit[2] = {kBackdropBit, kBackdropBit};
    for (int i = 0; i < l.layers; i++) {
        const Layer& layer = l.layer[i];
        if (!(layer.color[x] & 0x8000) || !(l.window[x] & layer.bit) || (layer.prio >= 0 && l.obj_prio[x] != layer.prio)) continue;
        color[1] = color[0], bit[1] = bit[0];
        color[0] = layer.color[x] & 0x7FFF, bit[0] = layer.bit;
    }
    const bool below = l.targets2 & bit[1], sprite = bit[0] == kSpritesBit && l.obj_blend[x];
    const bool target = (l.window[x] & 0x20) && (l.targets1 & bit[0]);
    const uint8_t blend = l.obj_blend[x];
    uint16_t out = color[0];
    if (bit[0] == kBg0Bit && l.bg0_3d && l.alpha3d[x] < 31 && below) out = mix3d1(color[0], color[1], l.alpha3d[x]);
    else if (sprite && below) out = blend == 0xFF ? mix1(color[0], color[1], l.eva, l.evb) : mix1(color[0], color[1], blend, 16 - blend);
    else if (target && l.mode == 1 && below) out = mix1(color[0], color[1], l.eva, l.evb);
    else if (target && l.mode == 2) out = lighten1(color[0], l.evy);
    else if (target && l.mode == 3) out = dim1(color[0], l.evy);
    uint32_t weight = 16;
    if (below && sprite) weight = blend == 0xFF ? l.eva : blend;
    else if (below && target && l.mode == 1) weight = l.eva;
    const bool mixed = weight > 0 && weight < 16;
    return {out, mixed ? color[0] : out, uint8_t(mixed ? weight : 16), l.bg0_3d && bit[0] == kBg0Bit && !l.sprite3d[x], mixed,
            color[0] != 0 && !(l.mode && target)};
}

int g_failed = 0;
void expect(bool ok, const char* what, int round, int x) {
    if (!ok && g_failed++ < 10) std::printf("round %d, pixel %d: %s\n", round, x, what);
}

}  // namespace

int main() {
    std::mt19937 lot(20261231);
    const auto pick_below = [&](uint32_t n) { return uint32_t(lot() % n); };
    static uint16_t layers[5][kWidth];
    static uint8_t prio[kWidth], blend[kWidth], window[kWidth], alpha[kWidth];
    static bool sprite3d[kWidth];
    for (int round = 0; round < 20000; round++) {
        const uint32_t few = pick_below(3), dark = pick_below(3);
        for (auto& layer : layers)
            for (uint16_t& c : layer) c = pick_below(3) >= few ? uint16_t((pick_below(3) >= dark ? lot() : 0) | 0x8000) : uint16_t(0);
        const bool windows = pick_below(2), blends = pick_below(2);
        for (int x = 0; x < kWidth; x++) {
            prio[x] = uint8_t(pick_below(4));
            const uint32_t kind = pick_below(3);
            blend[x] = !blends || kind == 0 ? 0 : kind == 1 ? 0xFF : uint8_t(2 + pick_below(15));
            window[x] = windows ? uint8_t(lot() & 0x3F) : 0x3F;
            alpha[x] = uint8_t(pick_below(2) ? 31 : pick_below(32));
            sprite3d[x] = pick_below(4) == 0;
        }
        Line l;
        for (int p = 3, left = 4; p >= 0; p--) {
            for (int n = p ? int(pick_below(uint32_t(left) + 1)) : left; n > 0; n--, left--)
                if (pick_below(5)) l.layer[l.layers++] = {layers[left - 1], uint16_t(1 << (left - 1)), -1};
            if (pick_below(3)) l.layer[l.layers++] = {layers[4], kSpritesBit, int8_t(p)};
        }
        l.backdrop = uint16_t(pick_below(2) ? lot() & 0x7FFF : 0);
        l.bg0_3d = pick_below(2);
        l.obj_prio = prio, l.obj_blend = blend, l.window = window, l.alpha3d = alpha, l.sprite3d = sprite3d;
        l.mode = pick_below(4), l.targets1 = pick_below(3) ? lot() & 0x3F : 0x3F, l.targets2 = lot() & 0x3F;
        l.eva = pick_below(17), l.evb = pick_below(17), l.evy = pick_below(17);

        uint16_t composed[kWidth], plain[kWidth];
        uint8_t weight[kWidth];
        bool top3d[kWidth];
        Made made{composed, plain, weight, top3d, false, false};
        put_together(l, kWidth, made);
        bool mixed = false, dimmed = l.mode == 3;
        const uint32_t bright = pick_below(4), k = 1 + pick_below(16);
        uint32_t screen[kWidth];
        to_screen(composed, top3d, kWidth, bright, k, screen);
        for (int x = 0; x < kWidth; x++) {
            const Pixel p = one(l, x);
            mixed |= p.mixed, dimmed &= !p.not_dimmed;
            expect(p.composed == composed[x], "color", round, x);
            expect(p.plain == plain[x], "color before the mix", round, x);
            expect(p.weight == weight[x], "weight", round, x);
            expect(p.top3d == top3d[x], "3D on top", round, x);
            const uint16_t c = bright == 1 ? lighten1(p.composed, k) : bright == 2 ? dim1(p.composed, k) : p.composed;
            const auto wide = [&](int s) { return of(c, s) << 3 | of(c, s) >> 2; };
            expect(screen[x] == ((p.top3d ? 0xFF000000u : 0u) | wide(0) << 16 | wide(5) << 8 | wide(10)), "screen", round, x);
        }
        expect(mixed == made.mixed, "a mix in the line", round, -1);
        expect(dimmed == made.dimmed, "a darker line", round, -1);
    }
    std::printf(g_failed ? "%d differences\n" : "ok\n", g_failed);
    return g_failed != 0;
}
