// Edge marking, anti-aliasing and fog over the drawn frame (gpu3d.cpp, post_process_band), then
// the finished 3D picture: colour | alpha << 15 | sprite << 20, one word a pixel. A frame made by
// the processor (a savestate's) is uploaded in that form and skips this pass.
#include "gpu3d.hlsli"

ByteAddressBuffer raster : register(t0, space0);
RWByteAddressBuffer picture : register(u0, space1);

cbuffer Params : register(b0, space2) {
    uint4 size;       // width, height, render scale, DISP3DCNT of the passes to run
    uint4 fog;        // colour, alpha, offset, shift
    uint4 edge[2];    // 8 edge colours
    uint4 table[8];   // 32 fog densities
};

uint3 load(int x, int y) { return raster.Load3((uint(y) * size.x + uint(x)) * kRasterWords * 4); }

bool marks(uint id, uint depth, int x, int y) {
    if (x < 0 || y < 0 || x >= int(size.x) || y >= int(size.y)) return false;
    const uint2 q = raster.Load2((uint(y) * size.x + uint(x)) * kRasterWords * 4);
    return ((q.y >> 16) & kIdMask) != id && depth < (q.x & 0xFFFFFF);
}

bool outside(uint id, uint depth, int x, int y) {
    if (x < 0 || y < 0 || x >= int(size.x) || y >= int(size.y)) return false;
    const uint2 q = raster.Load2((uint(y) * size.x + uint(x)) * kRasterWords * 4);
    const uint f = q.y >> 16;
    return (f & kOpaque) == 0 || ((f & kIdMask) != id && (q.x & 0xFFFFFF) >= depth);
}

uint fog_density(uint depth) {
    const uint d = depth >> 9;
    uint density;
    if (d < fog.z) {
        density = table[0].x & 0x7F;
    } else {
        const uint pos = (d - fog.z) << fog.w;
        const uint slot = pos >> 10, frac = pos & 0x3FF;
        if (slot >= 31) {
            density = table[7].w & 0x7F;
        } else {
            const uint a = table[slot >> 2][slot & 3] & 0x7F, b = table[(slot + 1) >> 2][(slot + 1) & 3] & 0x7F;
            density = (a * (0x400 - frac) + b * frac) >> 10;
        }
    }
    return density == 127 ? 128 : density;
}

[numthreads(8, 8, 1)]
void main(uint3 pixel : SV_DispatchThreadID) {
    if (pixel.x >= size.x || pixel.y >= size.y) return;
    const int x = int(pixel.x), y = int(pixel.y), step = int(size.z);
    const uint disp3d = size.w;
    const uint3 v = load(x, y);
    const uint depth = v.x & 0xFFFFFF, flags = v.y >> 16, id = flags & kIdMask;
    uint alpha = (v.x >> 24) & 31, color = v.y & 0x7FFF;
    const uint under_color = v.z & 0x7FFF;
    uint under_alpha = (v.z >> 15) & 31, amount = (v.z >> 20) & 31;

    if ((disp3d & 0x20) != 0 && (flags & kOpaque) != 0 && (flags & kBorder) != 0 &&
        (marks(id, depth, x + step, y) || marks(id, depth, x - step, y) || marks(id, depth, x, y + step) ||
         marks(id, depth, x, y - step))) {
        const uint mark = edge[id >> 5][(id >> 3) & 3];
        if ((disp3d & 0x10) == 0) {
            color = mark;
        } else {
            color = under_alpha > 0 ? alpha_blend(mark, under_color, 16) : mark;
            alpha = (alpha * 17 + under_alpha * 15) / 32;
            amount = 31;
            under_alpha = 31;
        }
    }
    if ((disp3d & 0x10) != 0 && (flags & kAntialias) != 0 &&
        (outside(id, depth, x + 1, y) || outside(id, depth, x - 1, y) || outside(id, depth, x, y + 1) ||
         outside(id, depth, x, y - 1))) {
        if (under_alpha == 0) alpha = amount;
        else color = alpha_blend(color, under_color, amount);
    }
    if ((disp3d & 0x80) != 0 && (flags & kFog) != 0) {
        const uint density = fog_density(depth), inv = 128 - density;
        if (density != 0) {
            if ((disp3d & 0x40) == 0) {
                const uint r = (red5(fog.x) * density + red5(color) * inv) >> 7;
                const uint g = (green5(fog.x) * density + green5(color) * inv) >> 7;
                const uint b = (blue5(fog.x) * density + blue5(color) * inv) >> 7;
                color = r | g << 5 | b << 10;
            }
            alpha = (fog.y * density + alpha * inv) >> 7;
        }
    }
    picture.Store((pixel.y * size.x + pixel.x) * 4, color | alpha << 15 | ((v.x >> 29) & 1) << 20);
}
