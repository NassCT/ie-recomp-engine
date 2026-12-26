// Soft shadows where surfaces come close to each other (scene_light.h, SceneLight): between the opaque triangles of a
// frame and what is seen through. Four passes, `sizes.w`:
//   0 places  each cell (half a DS pixel) put back in its place in the scene, from its depth
//   1 shade   how much light the surfaces around it leave it
//   2 soften  the mean over 4x4 cells of the same surface
//   3 apply   the colours of the raster buffer darkened, spread from the cells by depth
// Unlike the other shaders, not the processor's to the bit: that one counts with doubles, which Metal has not. Here
// the depth is counted from the far plane, where floats are precise; what is left is a colour step here and there.
#include "gpu3d.hlsli"

RWByteAddressBuffer raster : register(u0, space1);
// Per cell: its place and its distance (0: nothing there); then the light of each; then the light softened.
RWByteAddressBuffer cells : register(u1, space1);

cbuffer Params : register(b0, space2) {
    uint4 size;       // width, height of the picture, clear depth, 1: the depth is the distance
    uint4 sizes;      // width, height in cells, pixels in the side of a cell, the pass
    float4 across;    // clip space to the place, per column: x
    float4 up;        // y
    float4 away;      // z, for a Z-buffer; for a W-buffer the end of the ray of a pixel
    float4 base;      // the rest: at the far plane; or the start of that ray
    float4 distance_; // the distance of a place: xyz1 . this
    float4 view;      // pixels a unit takes at a distance of 1; what turns a column into clip x: factor, first
};

static const float kReach = 3.0;           // scene_light.h has the same
static const float kDark = 1.15;
static const float kNothingBeyond = 260.0;
static const uint kTaps = 14;

// A spiral of 14 points...
static const float2 kSpiral[14] = {
    float2(0.0357142857, 0.0), float2(-0.0790038062, 0.0723739624), float2(0.015611726, -0.177887687),
    float2(0.152109733, 0.198400174), float2(-0.316515056, -0.0559870178), float2(0.331475263, -0.210857499),
    float2(-0.12053049, 0.448367735), float2(-0.246914576, -0.47541875), float2(0.570302265, 0.208273319),
    float2(-0.627234415, 0.258913445), float2(0.317884294, -0.679300799), float2(0.245840574, 0.78377759),
    float2(-0.772510168, -0.447685065), float2(0.941794416, -0.207051242)};
// ... turned by a 16th from one cell to the next: (cos, sin).
static const float2 kTurn[16] = {
    float2(1.0, 0.0), float2(0.923879533, 0.382683432), float2(0.707106781, 0.707106781), float2(0.382683432, 0.923879533),
    float2(0.0, 1.0), float2(-0.382683432, 0.923879533), float2(-0.707106781, 0.707106781), float2(-0.923879533, 0.382683432),
    float2(-1.0, 0.0), float2(-0.923879533, -0.382683432), float2(-0.707106781, -0.707106781), float2(-0.382683432, -0.923879533),
    float2(0.0, -1.0), float2(0.382683432, -0.923879533), float2(0.707106781, -0.707106781), float2(0.923879533, -0.382683432)};
static const uint kPattern[16] = {0, 8, 2, 10, 12, 4, 14, 6, 3, 11, 1, 9, 15, 7, 13, 5};

uint cell(int x, int y) { return uint(y) * sizes.x + uint(x); }
float4 place(uint c) { return asfloat(cells.Load4(c * 16)); }
float distance_of(uint c) { return asfloat(cells.Load(c * 16 + 12)); }
uint shade_at(uint c) { return (sizes.x * sizes.y * 4 + c) * 4; }
uint soft_at(uint c) { return (sizes.x * sizes.y * 5 + c) * 4; }
float near_enough(float d) { return 0.4 + d * 0.02; }
bool inside(int x, int y) { return x >= 0 && y >= 0 && x < int(sizes.x) && y < int(sizes.y); }

// Where a pixel is in the scene; w: its distance to the viewer, 0 when nothing is there.
float4 place_of(uint x, uint y, uint depth) {
    if (depth == size.z) return 0;
    const float cx = (float(x) + 0.5) * view.y + view.z, cy = 1.0 - (float(y) + 0.5) * 2.0 / float(size.y);
    const float4 ray = across * cx + up * cy;
    float3 at;
    if (size.w != 0) {
        const float4 a = ray + base, b = ray + away;
        const float3 from = a.w != 0 ? a.xyz / a.w : 0, to = b.w != 0 ? b.xyz / b.w : 0;
        const float wa = dot(from, distance_.xyz) + distance_.w, wb = dot(to, distance_.xyz) + distance_.w;
        at = from + (to - from) * (wb != wa ? (float(depth) / 4096.0 - wa) / (wb - wa) : 0.0);
    } else {
        // 1 - z, exact.
        const float4 v = ray + base - away * (float(16776704 - int(depth)) / 8388608.0);
        at = v.w != 0 ? v.xyz / v.w : 0;
    }
    const float w = dot(at, distance_.xyz) + distance_.w;
    return float4(at, w > 0 && w < kNothingBeyond * 4.0 ? w : 0.0);
}

// To the neighbour in a direction, on the side where the distance changes least; w: 0 when there is none.
float4 neighbour(int x, int y, int dx, int dy, float4 p) {
    float4 way = 0;
    float least = 1e9;
    [unroll] for (int s = -1; s <= 1; s += 2) {
        if (!inside(x + dx * s, y + dy * s)) continue;
        const float4 q = place(cell(x + dx * s, y + dy * s));
        if (q.w <= 0 || abs(q.w - p.w) > least) continue;
        least = abs(q.w - p.w);
        way = float4((q.xyz - p.xyz) * float(s), 1);
    }
    return way;
}

float light_at(int x, int y) {
    const float4 p = place(cell(x, y));
    if (p.w <= 0 || p.w > kNothingBeyond) return 1;
    const float4 across_ = neighbour(x, y, 1, 0, p), down = neighbour(x, y, 0, 1, p);
    if (across_.w == 0 || down.w == 0) return 1;
    const float3 facing = cross(down.xyz, across_.xyz);
    const float size_ = length(facing);
    const float3 n = size_ > 0 ? facing / size_ : 0;
    const float fade = clamp((kNothingBeyond - p.w) / (kNothingBeyond * 0.3), 0.0, 1.0);
    const float reach = min(kReach * view.x / p.w / float(sizes.z), 48.0);
    if (reach < 1.5) return 1;
    const float2 turn = kTurn[(x & 3) * 4 + (y & 3)];
    const float bias = 0.12 + p.w * 0.0006, reach2 = kReach * kReach;
    float taken = 0;
    for (uint k = 0; k < kTaps; k++) {
        const float2 s = kSpiral[k], at = float2(s.x * turn.x - s.y * turn.y, s.x * turn.y + s.y * turn.x);
        const int xx = x + int(floor(at.x * reach + 0.5)), yy = y + int(floor(at.y * reach + 0.5));
        if (!inside(xx, yy)) continue;
        const float4 q = place(cell(xx, yy));
        if (q.w <= 0) continue;
        const float3 to = q.xyz - p.xyz;
        const float d2 = dot(to, to), above = dot(to, n) - bias;
        if (above <= 0 || d2 >= reach2) continue;
        taken += above / sqrt(d2 + 0.01) * (1.0 - d2 / reach2);
    }
    return 1.0 - fade * min(0.75, taken / float(kTaps) * 2.0 * kDark);
}

float softened(int x, int y) {
    const float here = distance_of(cell(x, y)), own = asfloat(cells.Load(shade_at(cell(x, y))));
    if (here <= 0) return own;
    float sum = 0, n = 0;
    for (int j = -2; j < 2; j++) {
        for (int i = -2; i < 2; i++) {
            const uint o = cell(clamp(x + i, 0, int(sizes.x) - 1), clamp(y + j, 0, int(sizes.y) - 1));
            if (abs(distance_of(o) - here) > near_enough(here)) continue;
            sum += asfloat(cells.Load(shade_at(o)));
            n += 1.0;
        }
    }
    return n > 0 ? sum / n : own;
}

uint darkened(uint color, uint depth, uint2 pixel) {
    if (depth == size.z) return color;
    const float2 f = (float2(pixel) + 0.5) / float(sizes.z) - 0.5;
    const int2 first = int2(floor(f));
    const float2 t = f - float2(first);
    uint o[4];
    float soft[4], most = 0, least = 1;
    uint k;
    for (k = 0; k < 4; k++) {
        o[k] = cell(clamp(first.x + int(k & 1), 0, int(sizes.x) - 1), clamp(first.y + int(k >> 1), 0, int(sizes.y) - 1));
        soft[k] = asfloat(cells.Load(soft_at(o[k])));
        most = max(most, soft[k]);
        least = min(least, soft[k]);
    }
    if (least >= 0.995) return color;
    const float here = most - least > 0.01 ? place_of(pixel.x, pixel.y, depth).w : 0.0;
    float sum = 0, total = 0;
    for (k = 0; k < 4; k++) {
        float weight = ((k & 1) != 0 ? t.x : 1.0 - t.x) * ((k >> 1) != 0 ? t.y : 1.0 - t.y) + 1e-4;
        if (here > 0 && abs(distance_of(o[k]) - here) > near_enough(here)) weight *= 0.001;
        sum += weight * soft[k];
        total += weight;
    }
    const float light = sum / total;
    if (light >= 0.995) return color;
    const float raise = (float(kPattern[(pixel.y & 3) * 4 + (pixel.x & 3)]) + 0.5) / 16.0;
    const uint3 c = min(uint3(float3(float(red5(color)), float(green5(color)), float(blue5(color))) * light + raise), 31);
    return c.r | c.g << 5 | c.b << 10;
}

[numthreads(8, 8, 1)]
void main(uint3 at : SV_DispatchThreadID) {
    const int x = int(at.x), y = int(at.y);
    if (sizes.w == 3) {
        if (at.x >= size.x || at.y >= size.y) return;
        const uint pixel = at.y * size.x + at.x;
        uint3 v = raster.Load3(pixel * kRasterWords * 4);
        const uint3 was = v;
        // Where a polygon covers a part of the pixel (anti-aliasing), what it was drawn over shows through later.
        if (((v.y >> 16) & kAntialias) != 0 && ((v.z >> 15) & 31) != 0) {
            const uint under_depth = raster.Load((size.x * size.y * kRasterWords + pixel) * 4) & 0xFFFFFF;
            v.z = (v.z & ~0x7FFFu) | darkened(v.z & 0x7FFF, under_depth, at.xy);
        }
        if (((v.x >> 29) & 1) == 0) v.y = (v.y & ~0x7FFFu) | darkened(v.y & 0x7FFF, v.x & 0xFFFFFF, at.xy);
        if (v.y != was.y || v.z != was.z) raster.Store2(pixel * kRasterWords * 4 + 4, v.yz);
        return;
    }
    if (at.x >= sizes.x || at.y >= sizes.y) return;
    const uint c = cell(x, y);
    if (sizes.w == 0) {
        const uint2 pixel = at.xy * sizes.z + sizes.z / 2;
        const uint v = raster.Load((pixel.y * size.x + pixel.x) * kRasterWords * 4);
        cells.Store4(c * 16, asuint(((v >> 29) & 1) != 0 ? float4(0, 0, 0, 0) : place_of(pixel.x, pixel.y, v & 0xFFFFFF)));
    } else if (sizes.w == 1) {
        cells.Store(shade_at(c), asuint(light_at(x, y)));
    } else {
        cells.Store(soft_at(c), asuint(softened(x, y)));
    }
}
