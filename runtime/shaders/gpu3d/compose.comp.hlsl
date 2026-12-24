// The enlarged picture of a screen: the 2D layers the processor wrote down for each native pixel
// (gpu2d.cpp, BigLine) with the 3D picture slotted in between, the HD letters, the master
// brightness, and the 3D mask in alpha (gpu2d.cpp, build_big_line). With supersampling, each
// output pixel is the mean of ss x ss composed samples.
#include "gpu3d.hlsli"

ByteAddressBuffer picture : register(t0, space0);  // post.comp.hlsl's output
ByteAddressBuffer layers : register(t1, space0);   // lines, pixels, letters
#ifdef __spirv__
[[vk::image_format("rgba8")]]
#endif
RWTexture2D<unorm float4> target : register(u0, space1);

cbuffer Params : register(b0, space2) {
    uint4 size;    // output width, height, output scale, samples per side (ss)
    uint4 where_;  // widescreen margin (native), byte offset of the pixels, of the letters, words per letter
    uint4 cuts;    // byte offsets of the cut pixels, of the cover tables
};

static const uint kLineBytes = 32, kLinePixels = 258;
static const uint kSprites = 4;

uint mix2(uint top, uint below, uint wt, uint wb) {
    const uint r = min(31, (red5(top) * wt + red5(below) * wb) >> 4);
    const uint g = min(31, (green5(top) * wt + green5(below) * wb) >> 4);
    const uint b = min(31, (blue5(top) * wt + blue5(below) * wb) >> 4);
    return r | g << 5 | b << 10;
}
uint lighten5(uint v, uint k) { return v + (((31 - v) * k) >> 4); }
uint dim5(uint v, uint k) { return v - ((v * k) >> 4); }
uint lighten(uint c, uint k) { return lighten5(red5(c), k) | lighten5(green5(c), k) << 5 | lighten5(blue5(c), k) << 10; }
uint dim(uint c, uint k) { return dim5(red5(c), k) | dim5(green5(c), k) << 5 | dim5(blue5(c), k) << 10; }

uint apply_effects(uint2 fx, uint c0, uint c1, uint l0, uint l1, bool allowed, uint alpha3d, uint obj_blend) {
    const uint mode = fx.x & 3, eva = fx.y & 31, evb = (fx.y >> 8) & 31, evy = (fx.y >> 16) & 31;
    const bool below_ok = (((fx.x >> 16) >> l1) & 1) != 0;
    if (l0 == 0 && alpha3d < 31 && below_ok) return alpha_blend(c0, c1, alpha3d);
    if (l0 == kSprites && obj_blend != 0 && below_ok) {
        if (obj_blend == 31) return mix2(c0, c1, eva, evb);
        return mix2(c0, c1, obj_blend, 16 - obj_blend);
    }
    if (allowed && (((fx.x >> 8) >> l0) & 1) != 0) {
        if (mode == 1 && below_ok) return mix2(c0, c1, eva, evb);
        if (mode == 2) return lighten(c0, evy);
        if (mode == 3) return dim(c0, evy);
    }
    return c0;
}

float3 expand(uint c) {
    const uint3 v = uint3(red5(c), green5(c), blue5(c));
    return float3(v << 3 | v >> 2);
}

// One composed sample: the two layers of `px` with the 3D sample `v` (alpha 0: none) slotted in.
struct Sample {
    uint c;
    bool on3d;
};
Sample compose(uint2 px, uint v, uint kind, uint brightness, uint2 fx) {
    uint a0 = px.x & 0x7FFF, a1 = (px.x >> 15) & 0x7FFF, m0 = px.y & 7, m1 = (px.y >> 3) & 7, alpha = 31;
    bool sprite = false;
    const uint a = (v >> 15) & 31;
    if (a != 0 && (px.x & (1u << 30)) != 0) {
        alpha = a;
        sprite = ((v >> 20) & 1) != 0;
        if ((px.x & (1u << 31)) != 0) {
            a1 = a0;
            m1 = m0;
            a0 = v & 0x7FFF;
            m0 = 0;
        } else {
            a1 = v & 0x7FFF;
            m1 = 0;
        }
    }
    Sample s;
    s.c = (kind & 1) != 0 ? apply_effects(fx, a0, a1, m0, m1, (px.y & 64) != 0, alpha, (px.y >> 7) & 31) : a0;
    if ((brightness >> 8) == 1) s.c = lighten(s.c, brightness & 31);
    else if ((brightness >> 8) == 2) s.c = dim(s.c, brightness & 31);
    s.on3d = (kind & 1) != 0 && (px.x & (1u << 30)) != 0 && m0 == 0 && !sprite;
    return s;
}

// `w` of 256 of b over a, as gpu2d.cpp blends them.
uint3 blend(uint3 a, uint3 b, uint w) { return (a * (256 - w) + b * w + 128) >> 8; }

uint choices(uint corners) {
    uint n = 1;
    for (uint q = 0; q < 4; q++) n += ((corners >> (4 * q)) & 7) != 0 ? 1 : 0;
    return n;
}

// How much of the pixel the cut of choice n of a layer covers, 0 to 256.
uint cover(uint corners, uint n, uint at, uint area) {
    for (uint q = 0; q < 4; q++) {
        const uint cut = (corners >> (4 * q)) & 7;
        if (cut != 0 && --n == 0) return layers.Load(cuts.y + ((cut * 4 + q) * area + at) * 4);
    }
    return 0;
}

// A pixel an outline cuts (gpu2d.cpp, redraw_line): every choice of its layers, by how much of it they cover.
uint3 cut_pixel(uint place, uint at, uint area, uint v, uint kind, uint brightness, uint2 fx, out bool on3d) {
    const uint head = layers.Load(place), first = head & 0xFFFF, second = head >> 16;
    const uint across = choices(first), down = choices(second);
    uint3 sum = 0;
    on3d = false;
    for (uint j = 0; j < down; j++) {
        const uint wj = j != 0 ? cover(second, j, at, area) : 256;
        if (wj == 0) continue;
        uint3 line_c = 0;
        bool line_3d = false;
        for (uint i = 0; i < across; i++) {
            const uint wi = i != 0 ? cover(first, i, at, area) : 256;
            if (wi == 0) continue;
            const Sample s = compose(layers.Load2(place + 4 + (j * across + i) * 8), v, kind, brightness, fx);
            const uint3 c = uint3(red5(s.c), green5(s.c), blue5(s.c));
            line_c = blend(line_c, c << 3 | c >> 2, wi);
            if (wi >= 128) line_3d = s.on3d;
        }
        sum = blend(sum, line_c, wj);
        if (wj >= 128) on3d = line_3d;
    }
    return sum;
}

[numthreads(8, 8, 1)]
void main(uint3 pixel : SV_DispatchThreadID) {
    if (pixel.x >= size.x || pixel.y >= size.y) return;
    const uint scale = size.z, ss = size.w;
    const uint y = pixel.y / scale;
    const int margin = int(where_.x), x = int(pixel.x / scale) - margin;
    const uint column = x < 0 ? 256 : x >= 256 ? 257 : uint(x);  // 256, 257: the side columns
    const uint4 line_a = layers.Load4(y * kLineBytes);           // kind, brightness, BG0HOFS, unused
    const uint2 fx = layers.Load2(y * kLineBytes + 16);
    const uint2 px = layers.Load2(where_.y + (y * kLinePixels + column) * 8);
    const bool cut = (px.y & (1u << 31)) != 0, visible = (px.x & (1u << 30)) != 0;
    const uint at = (pixel.y % scale) * scale + pixel.x % scale;

    uint letter = 0x8000;
    if (!cut && (px.y >> 12) != 0) {
        const uint word = layers.Load(where_.z + (((px.y >> 12) - 1) * where_.w + at / 2) * 4);
        letter = (at & 1) != 0 ? word >> 16 : word & 0xFFFF;
    }

    float3 sum = 0;
    uint on3d = 0, count = 1;
    if (letter < 0x8000) {
        if ((line_a.y >> 8) == 1) letter = lighten(letter, line_a.y & 31);
        else if ((line_a.y >> 8) == 2) letter = dim(letter, line_a.y & 31);
        sum = expand(letter);
    } else {
        const int width3d = int(size.x * ss), scroll = asint(line_a.z) * int(scale * ss);
        const bool with_3d = (line_a.x & 1) != 0 && (cut || visible);
        if (with_3d) count = ss * ss;
        for (uint i = 0; i < count; i++) {
            const int sx = int(pixel.x * ss + i % ss) + scroll;
            uint v = 0;
            if (with_3d && sx >= 0 && sx < width3d) v = picture.Load(((pixel.y * ss + i / ss) * uint(width3d) + uint(sx)) * 4);
            if (cut) {
                bool over = false;
                const uint place = cuts.x + ((px.y >> 12) & 0x7FFFF) * 4;
                sum += float3(cut_pixel(place, at, scale * scale, v, line_a.x, line_a.y, fx, over));
                if (over) on3d++;
            } else {
                const Sample s = compose(px, v, line_a.x, line_a.y, fx);
                sum += expand(s.c);
                if (s.on3d) on3d++;
            }
        }
    }
    target[pixel.xy] = float4(sum / float(count * 255), on3d != 0 && on3d * 2 >= count ? 1.0 : 0.0);
}
