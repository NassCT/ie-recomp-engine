// The hour and the weather (sky.h, docs/graphics/SKY.md) on the graphics card: over the finished picture of the scene,
// before what the game draws flat over it. The words here are those of sky.h, which does the same on the processor.
// Not the processor's to the bit: places are floats here, the puddles show squares of one pixel
// of the DS and not of half of one, and where two flakes meet only the brighter one is seen.
//
// Passes, `sizes.z`:
//   0 look     what the middle of the picture looks at, and samples of how high the pitch is
//   1 middle   the median of these
//   2 lamps    what gives light, a cell being a pixel of the DS
//   3 blur     that light spread around, one way at a time
//   4 clear    nothing falls yet
//   5 fall     each flake or drop, on the pixels it covers
//   6 paint    the colors of the raster buffer, from those of the finished picture
//   7 mirrors  before paint: what the wet ground shows, once for a pixel of the DS
#include "gpu3d.hlsli"

ByteAddressBuffer given : register(t0, space0);    // the cloud pattern, the footprints, what falls on the match seen from above
ByteAddressBuffer picture : register(t1, space0);  // color | alpha << 15 | sprite << 20
RWByteAddressBuffer raster : register(u0, space1);
RWByteAddressBuffer work : register(u1, space1);

cbuffer Params : register(b0, space2) {
    uint4 size;       // width, height, clear depth, pixels in the side of a pixel of the DS
    uint4 sizes;      // width, height in cells, the pass, kWDepth...
    uint4 turn_;      // blur: from, to, reach, 1: downwards; fall: flakes, all, the first that lands; look: samples across, down
    uint4 depths;     // the match seen from above: the ground, what stands on it, the panels
    float4 across;    // as in corners.comp.hlsl
    float4 up;
    float4 away;
    float4 base;
    float4 distance_;
    float4 view;
    float4 clip_x, clip_y, clip_z, clip_1;  // a place to clip space
    float4 eye;       // the viewer, zoom
    float4 look;      // night, dusk; what lies on the ground: snow, rain
    float4 now;       // time, the unit; the match seen from above: its corner
    float4 more;      // fog, storm, lightning, sunlight
    float4 mist;      // its color; petals
    float4 ground;    // the tints of the hour: of the ground (and the blizzard),
    float4 folk;      // of the characters (and the leaves),
    float4 on_snow;   // of the snow (and the shadows of the clouds),
    float4 air;       // of what falls (and how much of the dusk is a morning)
    float4 low;       // the mist on the ground (ground_mist.h): its corner, in cells; the ground's height; 1: there is some
    float4 clouds;    // in the puddles
    float4 lamps[10];  // the street lamps (sky_lamps.h): their glass; how much they burn, 0: no more of them
    float4 marks[24];  // what the techniques left on the pitch, three each (ground_marks.h); how many: bits 8 on of sizes.w
};

static const uint kWDepth = 1, kMatch = 2, kField = 4, kGlows = 8;
static const uint kPatternWords = 65536, kTrackWords = 262144, kFieldWords = 8192;
static const uint kHeights = 8, kLamps = 4104;  // in words of `work`; before: the focus and the reach, the pitch's height
static const float kDots = 1.75, kNone = 1e30;
static const uint kDither[16] = {0, 8, 2, 10, 12, 4, 14, 6, 3, 11, 1, 9, 15, 7, 13, 5};

bool is(uint what) { return (sizes.w & what) != 0; }
float step_up(float from, float to, float v) {
    const float t = clamp((v - from) / (to - from), 0.0, 1.0);
    return t * t * (3.0 - 2.0 * t);
}
float luma(float3 c) { return dot(c, float3(0.3, 0.59, 0.11)); }
uint scramble(uint v) {
    v ^= v >> 16; v *= 0x7FEB352Du; v ^= v >> 15; v *= 0x846CA68Bu;
    return v ^ (v >> 16);
}
float chance(uint v) { return float(scramble(v) >> 8) * (1.0 / 16777216.0); }

float cloud_cell(int x, int y) { return asfloat(given.Load(uint((y & 255) * 256 + (x & 255)) * 4)); }
float cloud(float x, float y) {
    const int ix = int(floor(x)), iy = int(floor(y));
    const float tx = x - float(ix), ty = y - float(iy);
    return lerp(lerp(cloud_cell(ix, iy), cloud_cell(ix + 1, iy), tx), lerp(cloud_cell(ix, iy + 1), cloud_cell(ix + 1, iy + 1), tx), ty);
}
float track_cell(int x, int z) {
    const uint at = uint((z & 1023) * 1024 + (x & 1023));
    return float((given.Load((kPatternWords + (at >> 2)) * 4) >> ((at & 3) * 8)) & 255);
}
float trodden(float x, float z) {
    const float fx = x / 0.35, fz = z / 0.35;
    const int ix = int(floor(fx)), iz = int(floor(fz));
    const float tx = fx - float(ix), tz = fz - float(iz);
    return lerp(lerp(track_cell(ix, iz), track_cell(ix + 1, iz), tx), lerp(track_cell(ix, iz + 1), track_cell(ix + 1, iz + 1), tx), tz) / 255.0;
}

uint pixel_at(int x, int y) { return uint(y) * size.x + uint(x); }
bool inside(int x, int y) { return x >= 0 && y >= 0 && x < int(size.x) && y < int(size.y); }
uint drawn_at(int x, int y) { return raster.Load(pixel_at(x, y) * kRasterWords * 4); }  // depth | alpha << 24 | sprite << 29
bool is_sprite(uint drawn) { return ((drawn >> 29) & 1) != 0; }
float3 unpack(uint c) { return float3(float(red5(c)), float(green5(c)), float(blue5(c))) / 31.0; }
float3 color_at(int x, int y) { return unpack(picture.Load(pixel_at(x, y) * 4)); }

// Where a pixel is in the scene; w: its distance to the viewer, 0 when nothing is there.
float4 place_of(int x, int y, uint depth) {
    if (depth == size.z) return 0;
    const float cx = (float(x) + 0.5) * view.y + view.z, cy = 1.0 - (float(y) + 0.5) * 2.0 / float(size.y);
    const float4 ray = across * cx + up * cy;
    float3 at;
    if (is(kWDepth)) {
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
    return float4(at, w > 0 && w < 4000 ? w : 0.0);
}
float4 place(int x, int y) { return place_of(x, y, drawn_at(x, y) & 0xFFFFFF); }

// The place on the screen, in pixels; z: the distance, 0 when it is behind the viewer.
float3 project(float3 p) {
    const float4 c = clip_x * p.x + clip_y * p.y + clip_z * p.z + clip_1;
    if (c.w < 2.0 * now.y) return 0;
    return float3(float(size.x) * 0.5 + c.x / c.w * float(size.y) / 1.5, (1.0 - c.y / c.w) * 0.5 * float(size.y), c.w);
}

// To the neighbor a pixel of the DS away, on the side where the distance changes least; w: 0 when there is none.
float4 neighbor(int x, int y, int dx, int dy, float4 p) {
    float4 way = 0;
    float least = 1e9;
    for (int s = -1; s <= 1; s += 2) {
        const int xx = x + dx * s * int(size.w), yy = y + dy * s * int(size.w);
        if (!inside(xx, yy)) continue;
        const uint drawn = drawn_at(xx, yy);
        if (is_sprite(drawn)) continue;
        const float4 q = place_of(xx, yy, drawn & 0xFFFFFF);
        if (q.w <= 0 || abs(q.w - p.w) >= least) continue;
        least = abs(q.w - p.w);
        way = float4((q.xyz - p.xyz) * float(s), 1);
    }
    return way;
}
// The way the surface faces; w: 0 when it is not known.
float4 facing(int x, int y, float4 p) {
    const float4 right = neighbor(x, y, 1, 0, p), down = neighbor(x, y, 0, 1, p);
    if (right.w == 0 || down.w == 0) return 0;
    const float3 n = cross(down.xyz, right.xyz);
    const float l = length(n);
    return float4(l > 0 ? n / l : 0, 1);
}
bool level(int x, int y, float4 p) {
    const int far = 4 * int(size.w);
    for (int s = -1; s <= 1; s += 2) {
        const int yy = y + s * far;
        if (!inside(x, yy)) return false;
        const uint drawn = drawn_at(x, yy);
        if (is_sprite(drawn)) return false;
        const float4 q = place_of(x, yy, drawn & 0xFFFFFF);
        if (q.w <= 0 || abs(q.y - p.y) > 0.9) return false;
    }
    return true;
}

float how_green(int x, int y) {
    const float3 c = color_at(x, y);
    return c.g / (max(c.r, c.b) + 0.01);
}
bool grass(int x, int y, float least) { return inside(x, y) && how_green(x, y) > least; }
// A line of the pitch has grass on both sides; a flash, a smoke or a flame of a technique has not.
bool thin(int x, int y, float w) {
    const float unit = min(eye.w / w, 1e4), least = max(1.12, how_green(x, y) * 1.12);
    for (float far = 1.2; far < 3.0; far += 1.2) {
        const int dx = max(1, int(far * unit)), dy = max(1, int(far * unit * 0.5));
        if (grass(x - dx, y, least) && grass(x + dx, y, least)) return true;
        if (grass(x, y - dy, least) && grass(x, y + dy, least)) return true;
    }
    return false;
}

// Stronger in some rooms than in others, without an edge between two.
float rooms(float3 p) {
    const int3 at = int3(floor(p));
    float3 t = p - float3(at);
    t = t * t * (3.0 - 2.0 * t);
    float sum = 0;
    for (int k = 0; k < 8; k++) {
        const int3 one = int3(k & 1, (k >> 1) & 1, k >> 2);
        const uint3 room = uint3(at + one) * uint3(73856093u, 19349663u, 83492791u);
        const float3 part = lerp(1.0 - t, t, float3(one));
        sum += chance(room.x ^ room.y ^ room.z) * part.x * part.y * part.z;
    }
    return sum;
}

// The light a window gives of itself, in a town: its panes, blue in both games, on a wall.
float3 shining(float3 c, float3 p, float3 n) {
    const float how = max(look.x, look.y * 0.6), lum = luma(c);
    const float pane = step_up(0.05, 0.16, c.b - c.r) * step_up(0.2, 0.45, lum) * (1.0 - step_up(0.35, 0.7, abs(n.y)));
    if (pane <= 0) return 0;
    const float in_ = step_up(0.25, 0.6, rooms(p / float3(26, 20, 26)));
    return float3(1.0, 0.76 + in_ * 0.06, 0.40 + in_ * 0.06) * (pane * how * (0.35 + 0.65 * in_) * (0.55 + lum * 0.7));
}

uint glow_at(uint which, int x, int y) {
    const uint2 at = uint2(clamp(int2(x, y), 0, int2(sizes.xy) - 1));
    return (kLamps + (which * sizes.y + at.y) * sizes.x * 3 + at.x * 3) * 4;
}
float3 glow(uint which, int x, int y) { return asfloat(work.Load3(glow_at(which, x, y))); }
float3 glow_between(uint which, int x, int y) {
    const float2 f = (float2(x, y) + 0.5) / float(size.w) - 0.5;
    const int2 at = int2(floor(f));
    const float2 t = f - float2(at);
    return lerp(lerp(glow(which, at.x, at.y), glow(which, at.x + 1, at.y), t.x), lerp(glow(which, at.x, at.y + 1), glow(which, at.x + 1, at.y + 1), t.x), t.y);
}
float3 lit(int x, int y) { return is(kGlows) ? glow_between(3, x, y) * 2.6 : 0; }

float3 far_away(float3 c) {
    const float lum = luma(c);
    float3 o = lerp(c, float3(0.72, 0.77, 0.84) * (0.55 + lum * 0.5), max(look.w, max(look.z, on_snow.w) * 0.6) * 0.75);
    o = lerp(o, lerp(float3(1.05, 0.62, 0.42), float3(0.98, 0.74, 0.78), air.w) * (0.35 + lum * 0.7), look.y * 0.75);
    o = lerp(o, float3(0.05, 0.07, 0.2) + float3(0.1, 0.13, 0.26) * lum, look.x * 0.92);
    return lerp(o * (1.0 - more.y * 0.25) + float3(0.45, 0.48, 0.58) * more.z, mist.xyz, more.x * 0.8);
}

// The snow the wind of a blizzard lifts: long veils that go by.
float gust(float3 p) { return cloud(p.x * 0.05 + now.x * 0.045, p.z * 0.14 + p.y * 0.05 + now.x * 0.006); }
float under_clouds(float3 p) {
    if (on_snow.w <= 0) return 1;
    return 1.0 - on_snow.w * 0.38 * step_up(0.46, 0.6, cloud(p.x * 0.2 + now.x * 0.018, p.z * 0.2 + now.x * 0.007));
}
// How much fog is between the viewer and a place: more with the distance, in banks that drift.
// The street lamps, as in sky.h: what they give to a place, and the air that shines around their glass.
float3 lamplight(float3 p, float4 n) {
    float sum = 0;
    for (int k = 0; k < 10 && lamps[k].w > 0; k++) {
        const float3 way = lamps[k].xyz - p;
        const float far = length(way), left = max(0.0, 1.0 - far / 95.0) / (1.0 + far * far / 900.0);
        sum += left * (n.w != 0 ? 0.25 + 0.75 * max(0.0, dot(n.xyz, way) / max(1.0, far)) : 0.8);
    }
    return float3(1.0, 0.80, 0.48) * (1.35 * (1.0 - exp(-2.6 * sum)) * lamps[0].w);
}
float3 halo(int x, int y, float w) {
    float sum = 0;
    for (int k = 0; k < 10 && lamps[k].w > 0; k++) {
        const float3 at = project(lamps[k].xyz);
        const float far = length(float2(x, y) + 0.5 - at.xy) * at.z / eye.w;
        if (at.z <= 0 || far >= 40.0) continue;
        const float before = w <= 0 ? 1.0 : step_up(-14, 4, (w - at.z) / now.y), edge = 1.0 - far / 40.0;
        sum += before * (0.9 * exp(-far * far / 9.0) + edge * edge * (0.10 + 0.22 * max(more.x, look.w * 0.6)));
    }
    return float3(1.0, 0.82, 0.52) * (min(1.0, sum) * lamps[0].w);
}
float mist_cell(int x, int z) { return asfloat(given.Load((kPatternWords + kTrackWords + kFieldWords + uint(z * 128 + x)) * 4)); }
float mist_at(float2 at) {
    const float2 f = clamp(at / 0.5 - low.xy, 0.0, 126.999);
    const int2 i = int2(f);
    const float2 t = f - float2(i);
    return lerp(lerp(mist_cell(i.x, i.y), mist_cell(i.x + 1, i.y), t.x), lerp(mist_cell(i.x, i.y + 1), mist_cell(i.x + 1, i.y + 1), t.x), t.y);
}
float low_thick(float3 p, float w, float middle) {
    const float kToMist = 1.0 / 9.0, kTop = 2.1, kUnder = 0.8;
    const float back = step_up(0.95, 1.7, w / max(1e-3, middle));
    const float3 at = p * kToMist, viewer = eye.xyz * kToMist;
    const float top = low.z + kTop, from = max(at.y, low.z - kUnder);
    float sum = 0;
    if (from < top && viewer.y > top) {
        const float3 way = (viewer - at) / (viewer.y - at.y);
        const float each = (top - from) / 6.0, along = length(way) * each;
        for (int k = 0; k < 6; k++) {
            const float y = from + (float(k) + 0.5) * each;
            sum += mist_at((at + way * (y - at.y)).xz) * (1.0 - step_up(0.0, 1.0, (y - low.z) / kTop)) * along;
        }
    }
    return more.x * (1.0 - (1.0 - back * 0.4) * (0.94 * exp(-sum) + 0.06));
}
float thick(float3 p, float w) {
    const float middle = dot(asfloat(work.Load3(0)), distance_.xyz) + distance_.w;  // the distance of what the picture looks at
    if (low.w > 0) return low_thick(p, w, middle);
    float bank = cloud(p.x * 0.05 + now.x * 0.0025, p.z * 0.05 - p.y * 0.03);
    if (ground.w > 0) bank = lerp(bank, gust(p), ground.w);
    return more.x * clamp(0.40 + 0.45 * step_up(0.95, 1.5, w / max(1e-3, middle)) + (bank - 0.5) * 1.1, 0.0, 0.88);
}
float thick_field(float3 p) {
    if (more.x <= 0) return 0;
    float bank = cloud(p.x * 0.035 + now.x * 0.0025, p.z * 0.035) * 0.75 + cloud(p.x * 0.12 - now.x * 0.004, p.z * 0.12) * 0.25;
    if (ground.w > 0) bank = lerp(bank, gust(p), ground.w);
    return more.x * (0.2 + 0.5 * step_up(0.3, 0.75, bank));
}
// The sun is low on the left, in front of what faces the viewer. The ground keeps its light.
float3 sunlit(float3 n) {
    const float s = dot(n, float3(-0.72, 0.30, 0.62)) - 0.30;
    return s > 0 ? lerp(1.0, float3(1.50, 1.26, 0.92), min(1.0, s * 2.0) * more.w) : lerp(1.0, float3(0.55, 0.62, 0.84), min(1.0, s * -1.3) * more.w);
}
// The colors of the leaves: yellow, orange, red, brown.
float3 leaf_color(float which) {
    return which < 0.3 ? float3(0.93, 0.70, 0.20) : which < 0.62 ? float3(0.88, 0.45, 0.13) : which < 0.85 ? float3(0.72, 0.23, 0.12) : float3(0.50, 0.32, 0.17);
}
// Petals or leaves on the ground, here and there.
float3 strewn(float3 c, float3 p) {
    const float heap = cloud(p.x * 0.09 + 30.0, p.z * 0.09), petals = mist.w * step_up(0.3, 0.8, heap) * 0.4;
    if (petals > 0) {  // one in some squares, askew on the ground or they would show as rows
        const float2 at = float2(p.x * 0.80 + p.z * 0.41, p.z * 0.80 - p.x * 0.41), cell = floor(at);
        const uint one = scramble((uint(int(cell.x)) * 73856093u) ^ (uint(int(cell.y)) * 19349663u));
        if (chance(one) < petals) {
            const float way = chance(one + 1) * 6.2831853;
            const float2 a = float2(cos(way), sin(way)), d = at - cell - 0.35 - float2(chance(one + 2), chance(one + 3)) * 0.3;
            const float long_ = dot(d, a), wide = d.y * a.x - d.x * a.y;
            if (long_ * long_ + wide * wide * 2.0 < 0.14) return lerp(c, float3(1.0, 0.70, 0.80) * (0.5 + 0.6 * luma(c)), 0.85);
        }
    }
    // A leaf in some squares, anywhere in them, turned any way.
    const float2 l = p.xz * 0.45, square = floor(l);
    const uint which = scramble((uint(int(square.x)) * 73856093u) ^ (uint(int(square.y)) * 19349663u));
    if (chance(which) >= folk.w * (0.05 + 0.5 * step_up(0.42, 0.8, heap))) return c;
    const float turn = chance(which + 1) * 6.2831853;
    const float2 u = float2(cos(turn), sin(turn)), o = l - square - 0.36 - float2(chance(which + 2), chance(which + 3)) * 0.28;
    const float along = dot(o, u), across_ = o.y * u.x - o.x * u.y;
    if (along * along + across_ * across_ * 5.0 > 0.12) return c;
    return lerp(c, leaf_color(chance(which + 4)) * (0.45 + 0.6 * luma(c)), 0.9);
}

// A pitch of beaten earth: orange or brown, and not as bright as a flame.
float earth(float3 c) {
    return step_up(0.95, 1.15, c.r / (c.g + 0.01)) * step_up(1.6, 2.2, c.g / (c.b + 0.01)) * (1.0 - step_up(0.84, 0.95, c.r));
}
float3 snowed(float3 c, float3 p, float3 n, bool lined, bool match_, inout float lies) {
    const float drift = cloud(p.x * 0.42, p.z * 0.42), grain = cloud(p.x * 3.1 + 40.0, p.z * 3.1), need = 1.0 - look.z * 0.95;
    float cover = step_up(0.55, 0.82, n.y) * step_up(need - 0.22, need + 0.12, drift * 0.75 + grain * 0.25);
    if (match_) {
        if (!is(kField) && p.y > asfloat(work.Load(16)) + 0.5) return c;
        const float line_ = lined ? step_up(0.34, 0.5, min(c.r, c.b)) : 0.0, green = step_up(1.08, 1.25, c.g / (max(c.r, c.b) + 0.01));
        cover *= max(max(line_, green), earth(c));
        if (line_ > 0 && cover > 0) {
            lies = cover * 0.6;
            return lerp(lerp(c, float3(0.93, 0.95, 1.0), cover * (1.0 - line_)), float3(0.86, 0.24, 0.2), cover * line_ * 0.85);
        }
    }
    if (cover <= 0) return c;
    const float trod = trodden(p.x, p.z), lee = trodden(p.x - 0.5, p.z - 0.5);
    cover *= 1.0 - trod * (match_ ? 0.6 : 0.35);
    const float hills = drift - cloud(p.x * 0.42 - 0.8, p.z * 0.42 - 0.8) + (grain - cloud(p.x * 3.1 + 39.0, p.z * 3.1 - 1.0)) * 0.35;
    const float shade = min(1.0, (match_ ? 0.5 : 0.42) + luma(c) * 1.15) * (0.96 + hills * 0.55) * (1.0 - trod * 0.24) + (trod - lee) * 0.3;
    float3 white = lerp(float3(0.62, 0.75, 1.0), float3(0.98, 0.99, 1.0), clamp((shade - 0.4) * 1.7, 0.0, 1.0)) * clamp(shade, 0.0, 1.05);
    const float spark = chance((uint(int(floor(p.x * 2.6))) * 73856093u) ^ (uint(int(floor(p.z * 2.6))) * 19349663u));
    if (spark > 0.985 && trod < 0.2) white *= 1.0 + 0.5 * max(0.0, sin(now.x * 0.06 + spark * 9000.0));
    lies = cover;
    return lerp(c, white, cover);
}

// The grass or the earth and its lines, in the scene of a technique: not a player, a flame, the stands.
bool on_pitch(float3 c, float3 p, float3 n, bool lined) {
    if (n.y < 0.7 || abs(p.y - asfloat(work.Load(16))) > 0.6) return false;
    return c.g > 1.08 * (max(c.r, c.b) + 0.01) || earth(c) > 0.5 || (lined && min(c.r, c.b) > 0.34);
}
// What the techniques left on the ground at `p`. `own`: the light it gives by itself, whatever the hour.
float3 marked(float3 c, float3 p, inout float3 own, inout float lies) {
    const uint count = min(sizes.w >> 8, 8u);
    for (uint k = 0; k < count; k++) {
        const float4 at = marks[k * 3], shape = marks[k * 3 + 1], age = marks[k * 3 + 2];  // place, way; length, width, kind, seed; strong, left, grown
        const float2 o = p.xz - at.xy;
        const float along = dot(o, at.zw), across_ = o.y * at.z - o.x * at.w;
        const float far = length(float2(along - clamp(along, 0.0, shape.x), across_)) / (shape.y * age.z);
        if (far > 1.7) continue;
        const float rough = cloud(p.x * 0.55 + shape.w, p.z * 0.55), fine = cloud(p.x * 2.3 + shape.w, p.z * 2.3 + 50.0);
        const float edge = far + (rough - 0.5) * 0.9 + (fine - 0.5) * 0.3, cover = (1.0 - step_up(0.6, 1.0, edge)) * age.y;
        const float around_ = (1.0 - step_up(0.8, 1.35, edge)) * age.y, lum = luma(c), strong = age.x;
        if (shape.z == 1.0) {  // burnt grass, embers, then flames that go up
            c = lerp(c, c * float3(1.0, 0.7, 0.36), around_ * 0.75);
            c = lerp(c, float3(0.10, 0.085, 0.07) * (0.5 + fine) + c * 0.2, cover * 0.86);
            lies *= 1.0 - around_;
            if (strong <= 0) continue;
            const float vein = 1.0 - abs(cloud(p.x * 1.1 + shape.w, p.z * 1.1 + now.x * 0.004) * 2.0 - 1.0);
            own += float3(1.0, 0.36, 0.06) * (step_up(0.8, 1.0, vein) * cover * strong * (0.75 + 0.25 * sin(now.x * 0.13 + rough * 20.0)));
            const float tongue = cloud(p.x * 0.8 + shape.w, p.z * 0.42 + now.x * 0.11) * 0.75 + cloud(p.x * 1.9, p.z * 0.9 + now.x * 0.19) * 0.25;
            const float flame = step_up(0.52, 0.74, tongue + (around_ - 1.0) * 0.35) * min(1.0, around_ * 2.0) * strong;
            c *= 1.0 - flame * 0.9;
            own += lerp(float3(0.92, 0.2, 0.02), float3(1.0, 0.82, 0.28), step_up(0.55, 0.95, flame)) * flame;
        } else if (shape.z == 2.0) {  // ice: its cracks, its shine
            const float crack = 1.0 - step_up(0.0, 0.07, abs(cloud(p.x * 0.7 + shape.w + 20.0, p.z * 0.7) - 0.5));
            const float sheen = cloud((p.x + p.z) * 0.35 + shape.w, (p.x - p.z) * 0.12);
            float3 ice = lerp(float3(0.42, 0.70, 0.92), float3(0.86, 0.96, 1.0), clamp(sheen * 1.3 - 0.25 + (lum - 0.45) * 0.8, 0.0, 1.0));
            ice = lerp(ice, float3(0.95, 0.99, 1.0), crack * 0.8);
            c = lerp(c, lerp(c, float3(0.88, 0.95, 1.0), 0.6), (around_ - cover) * 0.8 * step_up(0.45, 0.6, fine));  // frosted blades
            c = lerp(c, ice, cover * 0.88);
            const float spark = chance((uint(int(floor(p.x * 2.2))) * 73856093u) ^ (uint(int(floor(p.z * 2.2))) * 19349663u));
            const float turn = max(0.0, sin(now.x * 0.09 + spark * 9000.0));
            if (spark > 0.93) own += float3(0.8, 0.95, 1.0) * (turn * turn * cover * (0.25 + 0.75 * strong));
            const float mist = cloud(p.x * 0.28 + now.x * 0.012, p.z * 0.28 - now.x * 0.008);
            c = lerp(c, float3(0.9, 0.96, 1.0), around_ * strong * step_up(0.45, 0.8, mist) * 0.6);
        } else {  // torn turf: earth in strips along the shot, dust that spreads
            const float strip = cloud(along * 0.16 + shape.w, across_ * 1.3 + shape.w);
            const float bare = step_up(0.32, 0.6, cover * (0.35 + strip * 0.9)) * age.y;
            c = lerp(c, c * float3(0.78, 0.74, 0.6), around_ * 0.6);
            c = lerp(c, float3(0.46, 0.31, 0.18) * (0.55 + fine * 0.8), bare * 0.85);
            const float puff = step_up(0.4, 0.75, cloud(p.x * 0.5 - now.x * 0.02, p.z * 0.5 + now.x * 0.03) + (around_ - 0.6) * 0.3);
            c = lerp(c, float3(0.80, 0.73, 0.58), puff * min(1.0, around_ * 1.5) * strong * 0.7);
        }
    }
    return c;
}

float3 wet_field(float3 c, float3 p) {
    const float hollow = cloud(p.x * 0.30 + 90.0, p.z * 0.30 + 17.0);
    const float puddle = step_up(0.58, 0.60, hollow), rim = step_up(0.52, 0.58, hollow) * (1.0 - puddle);
    const float ripple = cloud(p.x * 1.4 + now.x * 0.11, p.z * 1.4 - now.x * 0.07) + cloud(p.x * 1.4 - now.x * 0.09, p.z * 1.4 + now.x * 0.1) - 1.0;
    const float3 soaked = lerp(c, c * c * 0.4 + c * 0.5, look.w * 0.8) * (1.0 - look.w * rim * 0.3);
    return lerp(soaked, clouds.rgb * (0.9 + ripple * 0.35), look.w * (0.05 + puddle * 0.42));
}

// What a puddle shows: the picture where the way up from it meets something, else the clouds.
float3 seen_along(float3 from, float3 way, float w) {
    const float unit = now.y;
    const int s = int(size.w);
    float far = 1.0 + w / unit * 0.004;
    for (int k = 0; k < 22; k++, far *= 1.17) {
        const float3 q = project(from + way * far);
        if (q.z <= 0) break;
        int2 at = int2(floor(q.xy));
        if (!inside(at.x, at.y)) break;
        const int2 middle_ = at / s * s + s / 2;
        const float4 there = place(middle_.x, middle_.y);
        if (there.w <= 0 || q.z <= there.w || q.z - there.w >= (2.5 + far * 0.5) * unit || there.y < from.y + 0.6) continue;
        // Between the last point before it and this one.
        float before = far / 1.17, after = far, behind = q.z - there.w;
        for (int turn = 0; turn < 5; turn++) {
            const float middle = (before + after) * 0.5;
            const float3 m = project(from + way * middle);
            const int2 j = clamp(int2(floor(m.xy)), 0, int2(size.xy) - 1);
            const float hw = place(j.x, j.y).w;
            if (hw > 0 && m.z > hw) {
                after = middle;
                at = j;
                behind = m.z - hw;
            } else {
                before = middle;
            }
        }
        if (behind > (0.7 + after * 0.03) * unit) continue;  // it goes by behind it, without meeting it
        if (!is(kMatch) && is_sprite(drawn_at(at.x, at.y))) continue;  // leans back as the view does: stood_over
        return lerp(color_at(at.x, at.y), clouds.rgb, min(0.7, after / 60.0));
    }
    return clouds.rgb;
}
// The character who stands at the edge of this place of the wet ground, upside down: the picture as far above the feet.
float stood_over(int x, int y, float3 p, float ripple, out float3 who) {
    who = 0;
    if (is(kMatch)) return 0;
    const int s = int(size.w), across_ = clamp(x + int(ripple * 0.8 * float(s)), 0, int(size.x) - 1);
    for (int k = 1; k < 25; k++) {
        const int feet = y - k * s, there = y - (2 * k + 1) * s;
        if (there < 0) return 0;
        if (!is_sprite(drawn_at(across_, feet))) continue;
        const float4 q = place(across_, feet);
        if (q.w <= 0 || abs(q.y - p.y) > 5.0 || !is_sprite(drawn_at(across_, there))) return 0;
        who = color_at(across_, there);
        return 1.0 - float(k) / 25.0;
    }
    return 0;
}
float2 waves(float3 p) {
    const float t = now.x;
    return float2(0.6 * sin(p.x * 0.42 + p.z * 0.63 + t * 0.055) + 0.4 * sin(p.z * 0.95 - p.x * 0.31 - t * 0.083),
                  0.6 * sin(p.x * 0.58 - p.z * 0.37 + t * 0.060) + 0.4 * sin(p.x * 0.83 + p.z * 0.51 - t * 0.071));
}
float3 mirrored(float4 p, int x, int y) {
    const float3 sight = normalize(p.xyz - eye.xyz);
    const float2 slope = waves(p.xyz);
    float3 who;
    const float3 beyond = seen_along(p.xyz, float3(sight.x + slope.x * 0.02, -sight.y, sight.z + slope.y * 0.02), p.w);
    const float much = stood_over(x, y, p.xyz, slope.x, who);
    return lerp(beyond, who, max(much, 0.0));
}
// The mirrors' pass: for each pixel of the DS, what its middle shows and how far it is, 0 when that is not the ground. Following
// the way of the light for each pixel of a large picture cost the card more than all the rest of the rain. Squares half that
// size in the puddles, as sky.h's `Mirrors`, were tried: nothing gained at x2, and half the gain lost at x4.
uint mirror_at(int2 at) { return (kLamps + sizes.x * sizes.y * 12 + size.x * size.y + (uint(at.y) * sizes.x + uint(at.x)) * 4) * 4; }
float4 around_up(int x, int y, float4 p) {
    const float4 n = facing(x, y, p);
    return !is(kMatch) && (n.w == 0 || n.y < 0.85) && level(x, y, p) ? float4(0, 1, 0, 1) : n;
}
float3 wet(float3 c, float4 p, float3 n, int x, int y) {
    const float flat = step_up(0.8, 0.96, n.y);
    const float3 soaked = lerp(c, c * c * 0.35 + c * 0.55, look.w * (0.45 + 0.55 * flat));
    if (flat <= 0) return soaked;
    const float grass = step_up(0.03, 0.14, c.g - max(c.r, c.b));  // it drinks the water
    const float puddle = flat * step_up(0.56, 0.68, cloud(p.x * 0.30 + 90.0, p.z * 0.30 + 17.0)) * (is(kMatch) ? 0.6 : 1.0 - grass * 0.55) * step_up(0, 0.8, look.w);
    const float3 sight = normalize(p.xyz - eye.xyz);
    const float mirror = min(0.85, (0.22 * flat * min(1.0, look.w * 2.0) + 0.5 * puddle) * (0.55 + 0.9 * (1.0 - abs(sight.y))));
    const float4 kept = asfloat(work.Load4(mirror_at(min(int2(x, y) / int(size.w), int2(sizes.xy) - 1))));
    float3 seen_ = kept.xyz;
    if (kept.w <= 0 || abs(kept.w - p.w) >= p.w * 0.1) seen_ = mirrored(p, x, y);  // at the edge of something
    return lerp(soaked, seen_, mirror);
}

// --- what falls ---

uint fall_at(int x, int y) { return (kLamps + sizes.x * sizes.y * 12 + pixel_at(x, y)) * 4; }
void put(int x, int y, float3 color, float much) {
    if (!inside(x, y)) return;
    const uint3 c = uint3(clamp(color * 0.5, 0.0, 1.0) * 255.0 + 0.5);
    uint was;
    work.InterlockedMax(fall_at(x, y), uint(clamp(much, 0.0, 1.0) * 255.0 + 0.5) << 24 | c.r << 16 | c.g << 8 | c.b, was);
}
void flake(float2 at, float r, float solid, float3 color) {
    for (int y = int(floor(at.y - r)); y <= int(floor(at.y + r)) + 1; y++) {
        for (int x = int(floor(at.x - r)); x <= int(floor(at.x + r)) + 1; x++) {
            const float in_ = clamp((r + 0.5 - length(float2(x, y) + 0.5 - at)) / max(1.0, r * 0.6), 0.0, 1.0);
            if (in_ > 0) put(x, y, color, in_ * solid);
        }
    }
}
// A leaf, or a flake of a blizzard, as sky.h's `turning` and `blown_by` have them: its way on the screen, how narrow it is seen.
void leaf(float2 at, float r, float solid, float3 color, float turn, float narrow) {
    const float2 u = float2(cos(turn), sin(turn));
    for (int y = int(floor(at.y - r)); y <= int(floor(at.y + r)) + 1; y++) {
        for (int x = int(floor(at.x - r)); x <= int(floor(at.x + r)) + 1; x++) {
            const float2 o = float2(x, y) + 0.5 - at;
            const float in_ = clamp((r + 0.5 - length(float2(dot(o, u), (o.y * u.x - o.x * u.y) * narrow))) / max(1.0, r * 0.6), 0.0, 1.0);
            if (in_ > 0) put(x, y, color, in_ * solid);
        }
    }
}
void drop(float2 at, float2 to, float r, float solid, float3 color) {
    const float long_ = min(max(1.0, abs(to.y - at.y)), 4096.0), way = to.y < at.y ? -1.0 : 1.0;
    for (float t = 0; t <= long_; t += 1.0) {
        const int x = int(floor(at.x + (to.x - at.x) * t / long_)), y = int(floor(at.y + way * t));
        for (int i = 0; i < int(r); i++) put(x + i, y, color, solid * (1.0 - t / long_ * 0.8));
    }
}
void ring(float2 at, float r, float solid) {
    const float dot_ = float(size.w), high = r * 0.6;
    for (int y = int(at.y - high); y <= int(at.y + high) + 1; y++) {
        for (int x = int(at.x - r); x <= int(at.x + r) + 1; x++) {
            if (!inside(x, y) || (drawn_at(x, y) & 0xFFFFFF) < depths.y) continue;
            const float d = length(float2(float(x) + 0.5 - at.x, (float(y) + 0.5 - at.y) / 0.6)) - r + dot_ * 0.5, in_ = 1.0 - abs(d) / (dot_ * 0.5);
            if (in_ > 0) put(x, y, float3(0.86, 0.92, 1.0), in_ * solid);
        }
    }
}
float around(float v, float middle, float box) { return middle + (frac((v - middle) / box) - 0.5) * box; }
float3 falling(uint which, float speed, float sway, float box, float wind) {
    const float phase = chance(which * 5 + 3) * 6.2831853, gust = now.x * 0.017 + phase;
    const float3 at = float3(chance(which * 5) * box + sin(gust) * sway + now.x * wind, chance(which * 5 + 1) * box - now.x * speed,
                             chance(which * 5 + 2) * box + cos(gust * 0.8) * sway);
    const float3 focus = asfloat(work.Load3(0)), middle = focus + (eye.xyz - focus) * 0.42;
    return float3(around(at.x, middle.x, box), around(at.y, middle.y, box), around(at.z, middle.z, box));
}
bool seen(float3 q) {
    if (q.z <= 0 || q.x < 0 || q.y < 0 || q.x >= float(size.x) || q.y >= float(size.y)) return false;
    const float w = place(int(q.x), int(q.y)).w;
    return !(w > 0 && w < q.z);
}
// Where a drop lands in a town, as in sky.h: a ring that opens on a roof or on the ground, and three drops that jump.
int under(inout float3 q, float high, out float3 at) {
    q.y = high;
    at = project(q);
    if (at.z <= 0 || at.x < 0 || at.y < 0 || at.x >= float(size.x) || at.y >= float(size.y)) return -1;
    const float seen_ = place(int(at.x), int(at.y)).w;
    return seen_ > 0 && at.z > seen_ ? 1 : 0;
}
void land(uint k) {
    const float turn = now.x / 16.0 + chance(k * 5 + 61);
    const uint which = (k * 7919u + uint(floor(turn)) * 104729u) & 0xFFFFFFu;
    const float box = asfloat(work.Load(12)) * 1.25;
    const float3 focus = asfloat(work.Load3(0));
    float3 q = float3(around(chance(which) * box, focus.x, box), 0, around(chance(which + 1) * box, focus.z, box)), at;
    float high = focus.y + 50.0;
    int step_ = 0;
    while (step_ < 36 && under(q, high, at) != 1) {
        high -= 5.0;
        step_++;
    }
    if (step_ == 36 || step_ == 0) return;
    float above = high + 5.0, below = high;
    for (int half_ = 0; half_ < 6; half_++) {
        const float middle = (above + below) * 0.5;
        if (under(q, middle, at) == 1) below = middle;
        else above = middle;
    }
    if (under(q, above, at) < 0) return;
    const int px = int(at.x), py = int(at.y);
    const float4 p = place(px, py);
    if (is_sprite(drawn_at(px, py)) || p.w <= 0 || length(p.xyz - q) > 1.5) return;
    const float4 n = facing(px, py, p);
    if (n.w == 0 || n.y < 0.8) return;
    const float age = frac(turn), pool = step_up(0.56, 0.68, cloud(p.x * 0.30 + 90.0, p.z * 0.30 + 17.0));
    const float r = 0.25 + age * (0.6 + 0.8 * pool), wide = max(1.0, float(size.w) * 0.4), solid = (1.0 - age) * (0.2 + 0.3 * pool);
    const float3 a = project(p.xyz + float3(r, 0, 0)), b = project(p.xyz + float3(0, 0, r)), color = air.xyz + lit(px, py) + lamplight(p.xyz, 0);
    if (a.z <= 0 || b.z <= 0) return;
    const float2 half_width = float2(abs(a.x - at.x), max(1.0, abs(b.y - at.y)));
    if (half_width.x < 1.0 || half_width.x >= float(size.x) * 0.05) return;
    for (int y = max(0, int(at.y - half_width.y - 1.0)); y <= int(at.y + half_width.y) + 1; y++) {
        for (int x = max(0, int(at.x - half_width.x - 1.0)); x <= int(at.x + half_width.x) + 1; x++) {
            const float in_ = 1.0 - abs(length((float2(x, y) + 0.5 - at.xy) / half_width) - 1.0) * half_width.x / wide;
            if (in_ <= 0 || !inside(x, y) || is_sprite(drawn_at(x, y))) continue;
            const float4 o = place(x, y);
            if (o.w > 0 && abs(o.y - p.y) <= 1.2) put(x, y, color, in_ * solid);
        }
    }
    if (age > 0.7) return;
    const float t = age / 0.7;
    for (uint one = 0; one < 3; one++) {
        const float way = (chance(which + 11 + one) + float(one)) * 2.0943951, far = t * (0.7 + chance(which + 17 + one) * 0.8);
        const float3 o = project(p.xyz + float3(cos(way) * far, t * (1.0 - t) * (5.0 + 3.0 * chance(which + 23 + one)), sin(way) * far));
        if (o.z <= 0 || !seen(float3(o.xy, o.z - 0.5 * now.y))) continue;
        const int side = clamp(int(0.22 * eye.w / o.z), 1, (int(size.w) + 1) / 2);
        for (int j = 0; j < side; j++)
            for (int i = 0; i < side; i++)
                if (inside(int(o.x) + i, int(o.y) + j)) put(int(o.x) + i, int(o.y) + j, color, 0.75 * (1.0 - t * 0.6));
    }
}
void fall(uint k) {
    if (k >= turn_.y) return;
    const float3 gray = float3(0.84, 0.9, 1.0);
    if (is(kField)) {
        const uint at = (kPatternWords + kTrackWords + k * 8) * 4;
        const float4 a = asfloat(given.Load4(at)), b = asfloat(given.Load4(at + 16));  // x, y, x1, y1; r, solid, kind, a leaf's color
        if (b.w > 0) leaf(a.xy, b.x, b.y, air.xyz * leaf_color(b.w), a.z, a.w);
        else if (b.w < 0) leaf(a.xy, b.x, b.y, air.xyz, a.z, a.w);
        else if (b.z == 0) flake(a.xy, b.x, b.y, air.xyz);
        else if (b.z == 1) drop(a.xy, a.zw, b.x, b.y, air.xyz * gray);
        else ring(a.xy, b.x, b.y);
        return;
    }
    if (k >= turn_.z) {
        land(k - turn_.z);
        return;
    }
    const float reach = asfloat(work.Load(12)), unit = now.y;
    if (k < turn_.x) {
        const float weight = chance(k + 900001u), fluttering = chance(k + 800001u) < mist.w ? 1.0 : 0.0;  // not in between: multiplied by the time
        const float carried = chance(k + 810001u) < ground.w ? 1.0 : 0.0;
        const bool leafy = float(k) < folk.w * 420.0;  // kLeaves
        const float3 q = project(leafy ? falling(k, 0.10 + weight * 0.10, 6, reach * 1.25, -0.22)
                                       : falling(k, (0.16 + weight * 0.14) * (1.0 - fluttering * 0.35) + carried * 0.22, 2.5 + fluttering * 4.0, reach * 1.25, 0.045 - carried * 0.95));
        if (q.z < 6.0 * unit || !seen(q)) return;
        if (leafy) {
            const float large = clamp((0.13 + weight * 0.22) * (1.0 + mist.w) * 2.6 * eye.w / q.z, 0.6, float(size.y) * 0.02);
            const float phase = chance(k + 830001u) * 6.2831853, turn = now.x * (0.03 + chance(k + 840001u) * 0.03) + phase;
            leaf(q.xy, large, 0.95 * step_up(6, 40, q.z / unit), (air.xyz + lit(int(q.x), int(q.y))) * leaf_color(0.01 + chance(k + 850001u)), turn, 1.0 + 2.6 * abs(sin(turn * 1.7 + phase)));
            return;
        }
        const float r = clamp((0.13 + weight * 0.22) * (1.0 + mist.w) * eye.w / q.z, 0.6, float(size.y) * 0.014);
        const float solid = (0.5 + weight * 0.45) * step_up(6, 40, q.z / unit);
        const float3 color = air.xyz + lit(int(q.x), int(q.y));
        if (carried > 0) {
            const float3 next = project(falling(k, 0.38 + weight * 0.14, 2.5, reach * 1.25, -0.905) + float3(-1.8, -0.8 - weight * 0.3, 0));
            if (next.z > 0) {
                leaf(q.xy, r * 2.1, solid, color, atan2(next.y - q.y, next.x - q.x), 2.6);
                return;
            }
        }
        flake(q.xy, r, solid, color);
    } else {
        const float blown = chance(k - turn_.x + 700001u) < more.y ? 1.0 : 0.0;
        const float3 p = falling(k - turn_.x + 50000u, 2.6, 0, reach * 1.25, 0.045 - blown), q = project(p), above = project(p + float3(0.35 + blown * 2.5, 6.5, 0));
        if (q.z < 12.0 * unit || above.z <= 0 || !seen(q)) return;
        drop(q.xy, above.xy, max(1.0, 0.10 * eye.w / q.z), 0.42 * step_up(12, 60, q.z / unit), (air.xyz + lit(int(q.x), int(q.y)) + lamplight(p, 0)) * gray);
    }
}

// --- the picture ---

float3 painted_field(float3 c, int x, int y, uint depth) {
    if (depth <= depths.z || (depth >= depths.y && depth < depths.x)) return c;  // the panels, the orders' arrows
    if (depth == size.z) return c;
    const float to_unit = 1.0 / (kDots * float(size.w));
    const float3 p = float3((float(x) + 0.5 - float(size.x) * 0.5) * to_unit - now.z, 0, (float(y) + 0.5 - float(size.y) * 0.5) * to_unit - now.w);
    if (depth < depths.y) return lerp(c * folk.xyz * under_clouds(p), mist.xyz, thick_field(p) * 0.6);
    float lies = 0;
    if (look.z > 0) c = snowed(c, p, float3(0, 1, 0), true, true, lies);
    if (look.w > 0) c = wet_field(c, p);
    if (mist.w > 0 || folk.w > 0) c = strewn(c, p);
    float3 own = 0;
    if ((sizes.w >> 8) != 0) c = marked(c, p, own, lies);
    const float2 d = (float2(x, y) / float2(size.xy) - 0.5) * 2.0;
    return lerp(c * lerp(ground.xyz, on_snow.xyz, lies) * (1.0 + look.x * (0.34 - 0.42 * dot(d, d))) * under_clouds(p) + own, mist.xyz, thick_field(p));
}
float3 painted(float3 c, int x, int y, uint drawn, bool glowing, bool glass) {
    const float4 p = place_of(x, y, drawn & 0xFFFFFF);
    const float3 light = lit(x, y), c0 = c;
    float3 o;
    if (is_sprite(drawn)) {
        o = c * folk.xyz * (p.w > 0 ? under_clouds(p.xyz) : 1.0) + c * light * 0.9;
        if (p.w > 0) o += c * lamplight(p.xyz, 0);
    } else if (p.w <= 0) {
        o = far_away(c);
    } else {
        const float4 n = around_up(x, y, p);
        const bool bare = n.w == 0 || glowing;  // nothing lies on it
        const float3 own = is(kGlows) && !bare && glass ? shining(c, p.xyz, n.xyz) : 0;
        const float blue = c.b - c.r;
        float lies = 0;
        if (!bare && look.z > 0) c = snowed(c, p.xyz, n.xyz, is(kMatch) && thin(x, y, p.w), is(kMatch), lies);
        if (!bare && look.w > 0) c = wet(c, p, n.xyz, x, y);
        if (!bare && (mist.w > 0 || folk.w > 0) && n.y > 0.8 && (!is(kMatch) || on_pitch(c0, p.xyz, n.xyz, false))) c = strewn(c, p.xyz);
        if (!bare && more.w > 0) c *= sunlit(n.xyz);
        float3 fire = 0;
        if (is(kMatch) && (sizes.w >> 8) != 0 && !bare && on_pitch(c0, p.xyz, n.xyz, thin(x, y, p.w))) c = marked(c, p.xyz, fire, lies);
        o = c * (glowing ? lerp(folk.xyz, 1.0, 0.5) : lerp(ground.xyz, on_snow.xyz, lies) * under_clouds(p.xyz)) + fire;
        if (is(kMatch)) o = lerp(o, far_away(c), max(step_up(300, 700, p.w), step_up(120, 200, p.w) * step_up(0.12, 0.3, blue)));
        o = o * (1.0 - min(1.0, luma(own) * 1.5)) + c * light + own + c * lamplight(p.xyz, n) * (1.0 - 0.6 * lies);
    }
    if (more.x > 0 && p.w > 0) o = lerp(o, mist.xyz + light * 0.6 + lamplight(p.xyz, 0) * 0.45, thick(p.xyz, p.w));
    if (lamps[0].w > 0) o += halo(x, y, p.w);
    return is(kGlows) ? o + glow_between(2, x, y) * 0.28 : o;
}

[numthreads(8, 8, 1)]
void main(uint3 at : SV_DispatchThreadID) {
    const int x = int(at.x), y = int(at.y), s = int(size.w);
    const uint pass_ = sizes.z;
    if (pass_ == 0) {
        if (at.x >= turn_.x || at.y >= turn_.y) return;
        const int2 where_ = int2(at.xy) * 12 * s + s;
        float high = kNone;
        const float3 c = color_at(where_.x, where_.y);
        if (is(kMatch) && (c.g > 1.12 * max(c.r, c.b) || earth(c) > 0.5)) {
            const float4 p = place(where_.x, where_.y);
            if (p.w > 0) high = p.y;
        }
        work.Store((kHeights + at.y * turn_.x + at.x) * 4, asuint(high));
        if (at.x != 0 || at.y != 0) return;
        // What the middle of the picture looks at: the flakes fall around it.
        float3 focus = eye.xyz;
        float far = 0;
        for (int k = 0; k < 9; k++) {
            const float4 p = place(int(size.x) * (2 + k % 3) / 6, int(size.y) * (2 + k / 3) / 6);
            if (p.w > 0 && (far == 0 || p.w < far)) {
                far = p.w;
                focus = p.xyz;
            }
        }
        work.Store4(0, asuint(float4(focus, clamp(far / now.y, 60.0, 320.0))));
        work.Store(16, 0);
    } else if (pass_ == 1) {
        if (at.x >= turn_.x || at.y >= turn_.y) return;
        const float own = asfloat(work.Load((kHeights + at.y * turn_.x + at.x) * 4));
        if (own == kNone) return;
        uint all_ = 0, under = 0, same = 0;
        for (uint k = 0; k < turn_.x * turn_.y; k++) {
            const float v = asfloat(work.Load((kHeights + k) * 4));
            if (v == kNone) continue;
            all_++;
            under += v < own ? 1 : 0;
            same += v == own ? 1 : 0;
        }
        if (all_ > 5 && under <= all_ / 2 && under + same > all_ / 2) work.Store(16, asuint(own));
    } else if (pass_ == 2) {
        if (at.x >= sizes.x || at.y >= sizes.y) return;
        const int px = x * s + s / 2, py = y * s + s / 2;
        const uint drawn = drawn_at(px, py);
        float3 light = 0;
        if (!is_sprite(drawn) && ((drawn >> 24) & 31) != 0 && ((raster.Load(pixel_at(px, py) * kRasterWords * 4 + 4) >> 16) & (kGlow | kWindow)) == kWindow) {
            const float4 p = place_of(px, py, drawn & 0xFFFFFF);
            const float4 n = p.w > 0 ? facing(px, py, p) : 0;
            if (n.w != 0) light = shining(color_at(px, py), p.xyz, n.xyz);
        }
        work.Store3(glow_at(0, x, y), asuint(light));
    } else if (pass_ == 3) {
        if (at.x >= sizes.x || at.y >= sizes.y) return;
        const int reach = int(turn_.z);
        float3 sum = 0;
        for (int k = -reach; k <= reach; k++) sum += turn_.w != 0 ? glow(turn_.x, x, y + k) : glow(turn_.x, x + k, y);
        work.Store3(glow_at(turn_.y, x, y), asuint(sum / float(2 * reach + 1)));
    } else if (pass_ == 4) {
        if (inside(x, y)) work.Store(fall_at(x, y), 0);
    } else if (pass_ == 5) {
        if (at.x < 64) fall(at.y * 64 + at.x);
    } else if (pass_ == 7) {
        if (at.x >= sizes.x || at.y >= sizes.y) return;
        const int px = x * s + s / 2, py = y * s + s / 2;
        const uint drawn = drawn_at(px, py);
        float4 shown = 0;
        if (!is_sprite(drawn) && ((drawn >> 24) & 31) != 0) {
            const float4 p = place_of(px, py, drawn & 0xFFFFFF);
            if (p.w > 0 && around_up(px, py, p).y > 0.8) shown = float4(mirrored(p, px, py), p.w);
        }
        work.Store4(mirror_at(int2(x, y)), asuint(shown));
    } else if (inside(x, y)) {
        const uint pixel = pixel_at(x, y) * kRasterWords * 4;
        const uint2 v = raster.Load2(pixel);
        const uint done = picture.Load(pixel_at(x, y) * 4), alpha = (done >> 15) & 31;
        uint color = done & 0x7FFF;
        if (alpha != 0) {
            const uint over = work.Load(fall_at(x, y));
            float3 c = unpack(color);
            if (is(kField)) c = painted_field(c, x, y, v.x & 0xFFFFFF);
            else c = painted(c, x, y, v.x, ((v.y >> 16) & kGlow) != 0, ((v.y >> 16) & kWindow) != 0);
            if (over != 0) c = lerp(c, float3(float((over >> 16) & 255), float((over >> 8) & 255), float(over & 255)) / 127.5, float(over >> 24) / 255.0);
            const float raise = (float(kDither[(y & 3) * 4 + (x & 3)]) + 0.5) / 16.0;
            const uint3 o = uint3(clamp(int3(c * 31.0 + raise), 0, 31));
            color = o.r | o.g << 5 | o.b << 10;
        }
        // Finished: the passes to come are for what is drawn over it.
        raster.Store2(pixel, uint2((v.x & ~(31u << 24)) | alpha << 24, (v.y & ~(0x7FFFu | (kAntialias | kBorder | kFog) << 16)) | color));
    }
}
