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
    const uint c0 = px.x & 0x7FFF, c1 = (px.x >> 15) & 0x7FFF;
    const uint l0 = px.y & 7, l1 = (px.y >> 3) & 7, obj_blend = (px.y >> 7) & 31;
    const bool allowed = (px.y & 64) != 0, visible = (px.x & (1u << 30)) != 0, bg0_top = (px.x & (1u << 31)) != 0;

    uint letter = 0x8000;
    if ((px.y >> 12) != 0) {
        const uint at = (pixel.y % scale) * scale + pixel.x % scale;
        const uint word = layers.Load(where_.z + (((px.y >> 12) - 1) * where_.w + at / 2) * 4);
        letter = (at & 1) != 0 ? word >> 16 : word & 0xFFFF;
    }

    float3 sum = 0;
    uint on3d = 0, count = 1;
    if (letter < 0x8000 || !visible) {
        uint c = letter;
        if (letter >= 0x8000) c = (line_a.x & 1) != 0 ? apply_effects(fx, c0, c1, l0, l1, allowed, 31, obj_blend) : c0;
        if ((line_a.y >> 8) == 1) c = lighten(c, line_a.y & 31);
        else if ((line_a.y >> 8) == 2) c = dim(c, line_a.y & 31);
        sum = expand(c);
    } else {
        const int width3d = int(size.x * ss), scroll = asint(line_a.z) * int(scale * ss);
        count = ss * ss;
        for (uint i = 0; i < count; i++) {
            const int sx = int(pixel.x * ss + i % ss) + scroll;
            uint a0 = c0, a1 = c1, m0 = l0, m1 = l1, alpha = 31;
            bool sprite = false;
            if (sx >= 0 && sx < width3d) {
                const uint v = picture.Load(((pixel.y * ss + i / ss) * uint(width3d) + uint(sx)) * 4);
                const uint a = (v >> 15) & 31;
                if (a != 0) {
                    alpha = a;
                    sprite = ((v >> 20) & 1) != 0;
                    if (bg0_top) {
                        a1 = a0;
                        m1 = m0;
                        a0 = v & 0x7FFF;
                        m0 = 0;
                    } else {
                        a1 = v & 0x7FFF;
                        m1 = 0;
                    }
                }
            }
            uint c = apply_effects(fx, a0, a1, m0, m1, allowed, alpha, obj_blend);
            if ((line_a.y >> 8) == 1) c = lighten(c, line_a.y & 31);
            else if ((line_a.y >> 8) == 2) c = dim(c, line_a.y & 31);
            sum += expand(c);
            if (m0 == 0 && !sprite) on3d++;
        }
    }
    target[pixel.xy] = float4(sum / float(count * 255), on3d != 0 && on3d * 2 >= count ? 1.0 : 0.0);
}
