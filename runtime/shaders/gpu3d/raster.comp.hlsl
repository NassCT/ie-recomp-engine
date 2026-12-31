// Draws the triangles of one 3D frame: every pixel of an 8x8 group goes through the triangles
// of its 8x8 native-pixel tile in submission order (gpu3d.cpp, rasterize_triangle_band).
#include "gpu3d.hlsli"

ByteAddressBuffer scene : register(t0, space0);   // tile heads, tile lists, triangles
ByteAddressBuffer texels : register(t1, space0);  // r | g << 5 | b << 10 | a << 15, one word each; letter blocks
RWByteAddressBuffer raster : register(u0, space1);

cbuffer Params : register(b0, space2) {
    uint4 size;      // width, height, render scale, tiles per row
    uint4 where_;    // tile lists and triangles (byte offsets in `scene`), DISP3DCNT, alpha reference
    uint4 clear_;    // depth, flags, colour, alpha
    uint4 options;   // bilinear textures, first triangle to draw, one past the last, 1: the second time (soft shadows)
    uint4 toon[8];   // 32 colours
};

static const uint kTriBytes = 192;
static const uint kSharedEdgeDepth = 0x200;
static const uint kLetters = 7;  // as a texture's zoom: it has letter blocks (gpu3d.cpp, bake_letters)
static const uint kMaskWords = 128;  // triangles of a tile sorted out per group; the rest are all tried

groupshared uint near_mask[kMaskWords];

// a / b rounded as the processor does. Graphics cards may be off by a few units in the last
// place, and a vertex colour of exactly 31 or a texel edge on a pixel centre then falls on the
// wrong side, over whole surfaces. Sums and products are exact enough everywhere, so the
// quotient's error is worked out with them (Dekker's exact product) and taken off.
float divide(float a, float b) {
    precise float inv = 1.0 / b;
    precise float q = a * inv;
    precise float p = q * b;
    precise float cq = q * 4097.0, cb = b * 4097.0;
    precise float q_hi = cq - (cq - q), b_hi = cb - (cb - b);
    precise float q_lo = q - q_hi, b_lo = b - b_hi;
    precise float e = ((q_hi * b_hi - p) + q_hi * b_lo + q_lo * b_hi) + q_lo * b_lo;
    precise float rest = (a - p) - e;
    // A shade less than the correction (1 - 2^-22): a quotient that is already the nearest, but almost
    // halfway to the next, must stay. Checked for 1 / b over every b.
    precise float right = q + rest * inv * 0.99999976158;
    return right;
}

uint widen6(uint c) { return c != 0 ? c * 2 + 1 : 0; }
uint modulate6(uint a, uint b) { return ((widen6(a) + 1) * (widen6(b) + 1) - 1) / 64; }
uint modulate5(uint a, uint b) { return modulate6(a, b) >> 1; }

uint toon_color(uint i) { return toon[i >> 2][i & 3]; }

int wrap_coord(int v, int extent, bool repeat, bool flip) {
    if (!repeat) return clamp(v, 0, extent - 1);
    if (flip) {
        const int phase = v & (extent * 2 - 1);
        return phase >= extent ? extent * 2 - 1 - phase : phase;
    }
    return v & (extent - 1);
}

struct Texture {
    uint base;  // first texel
    int w, h;   // of the picture sampled (the HD one's)
    bool repeat_s, repeat_t, flip_s, flip_t;
    float zoom;
    bool letters;
};

uint4 texel_of(uint v) { return uint4(v & 31, (v >> 5) & 31, (v >> 10) & 31, (v >> 15) & 31); }

uint4 fetch(Texture tx, int s, int t) {
    uint v = texels.Load((tx.base + uint(t) * uint(tx.w) + uint(s)) * 4);
    // At its middle, for the smoothing between texels.
    if (tx.letters && (v >> 31) != 0) v = texels.Load((tx.base + (v & 0x7FFFFFFF) + 1 + 4 * 8 + 4) * 4);
    return texel_of(v);
}

bool mirrored(int v, int extent, bool repeat, bool flip) { return repeat && flip && (v & extent) != 0; }

// gpu3d.cpp, sample(), with HD letters: which of the 8x8 parts of the texel, worked out with the
// place in the letter as text_hd_value does. (The place counts: pixel centres often fall right
// between two parts, and the sum rounds.)
uint4 sample_letters(Texture tx, float s, float t) {
    const int s0 = int(floor(s)), t0 = int(floor(t));
    const uint v = texels.Load((tx.base + uint(wrap_coord(t0, tx.h, tx.repeat_t, tx.flip_t)) * uint(tx.w) +
                                uint(wrap_coord(s0, tx.w, tx.repeat_s, tx.flip_s))) * 4);
    if ((v >> 31) == 0) return texel_of(v);
    const uint block = tx.base + (v & 0x7FFFFFFF);
    const uint place = texels.Load(block * 4), col = place & 0xFF, row = place >> 8;
    precise float fx = s - float(s0), fy = t - float(t0);
    if (mirrored(s0, tx.w, tx.repeat_s, tx.flip_s)) fx = 1.0 - fx;
    if (mirrored(t0, tx.h, tx.repeat_t, tx.flip_t)) fy = 1.0 - fy;
    precise float x = (float(col) + fx) * 8.0, y = (float(row) + fy) * 8.0;
    const uint i = min(uint(x) - col * 8, 7), j = min(uint(y) - row * 8, 7);
    return texel_of(texels.Load((block + 1 + j * 8 + i) * 4));
}

uint4 sample_nearest(Texture tx, float s, float t) {
    if (tx.letters) return sample_letters(tx, s, t);
    precise float us = s * tx.zoom, ut = t * tx.zoom;
    return fetch(tx, wrap_coord(int(floor(us)), tx.w, tx.repeat_s, tx.flip_s),
                 wrap_coord(int(floor(ut)), tx.h, tx.repeat_t, tx.flip_t));
}

// The four closest texels weighted by distance, leaving out the transparent ones; the alpha is
// the nearest texel's (gpu3d.cpp, sample_bilinear).
uint4 sample_smooth(Texture tx, float s, float t) {
    const uint4 nearest = sample_nearest(tx, s, t);
    if (nearest.a == 0) return nearest;
    precise float u = s * tx.zoom - 0.5, v = t * tx.zoom - 0.5;
    const int u0 = int(floor(u)), v0 = int(floor(v));
    precise float fx = u - float(u0), fy = v - float(v0);
    precise float3 sum = 0;
    precise float total = 0;
    [unroll] for (int k = 0; k < 4; k++) {
        const int i = k & 1, j = k >> 1;
        const uint4 q = fetch(tx, wrap_coord(u0 + i, tx.w, tx.repeat_s, tx.flip_s),
                              wrap_coord(v0 + j, tx.h, tx.repeat_t, tx.flip_t));
        if (q.a == 0) continue;
        precise float weight = (i != 0 ? fx : 1.0 - fx) * (j != 0 ? fy : 1.0 - fy);
        sum += float3(q.rgb) * weight;
        total += weight;
    }
    if (total <= 0) return nearest;
    precise float inv = divide(1.0, total);
    return uint4(uint3(sum * inv + 0.5), nearest.a);
}

// gpu3d.cpp, shade_texel.
uint4 shade(uint mode, bool textured, uint3 v, uint4 tx, uint poly_alpha, uint disp3d) {
    if (mode == 2) {
        const uint c = toon_color(min(v.r, 31));
        const uint3 tc = uint3(red5(c), green5(c), blue5(c));
        if ((disp3d & 2) != 0) {
            const uint s = v.r & 255;
            return uint4(min(31, (modulate6(tx.r, s) + widen6(tc.r)) >> 1), min(31, (modulate6(tx.g, s) + widen6(tc.g)) >> 1),
                         min(31, (modulate6(tx.b, s) + widen6(tc.b)) >> 1), modulate6(tx.a, poly_alpha) >> 1);
        }
        if (!textured) return uint4(tc, poly_alpha);
        return uint4(modulate5(tx.r, tc.r), modulate5(tx.g, tc.g), modulate5(tx.b, tc.b), modulate5(tx.a, poly_alpha));
    }
    if (!textured) return uint4(v, poly_alpha);
    if (mode == 1) {
        if (tx.a == 0) return uint4(v, poly_alpha);
        if (tx.a == 31) return uint4(tx.rgb, poly_alpha);
        return uint4(((widen6(tx.r) * tx.a + widen6(v.r) * (31 - tx.a)) / 31) >> 1,
                     ((widen6(tx.g) * tx.a + widen6(v.g) * (31 - tx.a)) / 31) >> 1,
                     ((widen6(tx.b) * tx.a + widen6(v.b) * (31 - tx.a)) / 31) >> 1, poly_alpha);
    }
    return uint4(modulate5(tx.r, v.r), modulate5(tx.g, v.g), modulate5(tx.b, v.b), modulate5(tx.a, poly_alpha));
}

struct Pixel {
    uint depth, color, alpha, flags, sprite, translucent_id;
    uint under_color, under_alpha, under_depth, under_id, amount;
};

// A pixel on the layer underneath (gpu3d.cpp, draw_beneath).
void draw_beneath(uint color, uint alpha, uint id, uint depth, bool blending, bool update_depth, inout Pixel p) {
    if (alpha == 31) {
        p.under_color = color, p.under_alpha = 31, p.under_depth = depth, p.under_id = 0;
        return;
    }
    if (p.under_id == id + 1) return;
    if (blending && p.under_alpha > 0) {
        color = alpha_blend(color, p.under_color, alpha);
        alpha = max(alpha, p.under_alpha);
    }
    p.under_color = color, p.under_alpha = alpha, p.under_id = id + 1;
    if (update_depth) p.under_depth = depth;
}

// Whether the triangle can touch a pixel centre of the group whose first pixel is `corner`.
bool touches(uint tri, uint2 corner) {
    const uint4 tail = scene.Load4(tri + 44 * 4);
    if (corner.x > (tail.y >> 16) || corner.x + 7 < (tail.y & 0xFFFF)) return false;
    if (corner.y > (tail.z >> 16) || corner.y + 7 < (tail.z & 0xFFFF)) return false;
    const float3 ex = asfloat(scene.Load3(tri)), ey = asfloat(scene.Load3(tri + 12));
    const float3 ox = asfloat(scene.Load3(tri + 24)), oy = asfloat(scene.Load3(tri + 36));
    const float4 lim = asfloat(scene.Load4(tri + 60));  // limit[3], inv_area
    const float2 mid = float2(corner) + 4.0;
    const float3 a = ex * (mid.y - oy), b = ey * (mid.x - ox);
    // The largest value of each edge function over the group, and room for rounding.
    const float3 reach = (abs(ex) + abs(ey)) * 3.6 + (abs(a) + abs(b)) * 1e-5;
    return all((a - b) * lim.w + reach * abs(lim.w) >= lim.xyz);
}

void draw(uint tri, float2 centre, inout Pixel p) {
    const uint3 bbox = scene.Load3(tri + 44 * 4);
    const uint2 at = uint2(centre);
    if (at.x < (bbox.y & 0xFFFF) || at.x > (bbox.y >> 16) || at.y < (bbox.z & 0xFFFF) || at.y > (bbox.z >> 16)) return;
    const float3 ex = asfloat(scene.Load3(tri)), ey = asfloat(scene.Load3(tri + 12));
    const float3 ox = asfloat(scene.Load3(tri + 24)), oy = asfloat(scene.Load3(tri + 36));
    const float4 lim = asfloat(scene.Load4(tri + 60));
    precise float3 b = (ex * (centre.y - oy) - ey * (centre.x - ox)) * lim.w;
    if (b.x < lim.x || b.y < lim.y || b.z < lim.z) return;

    const uint info = scene.Load(tri + 42 * 4);
    const bool shared_edge = (info & (1u << 11)) != 0 && (b.x < 0 || b.y < 0 || b.z < 0);
    const float render_scale = float(size.z);
    precise float3 ed = b * asfloat(scene.Load3(tri + 48));
    float edge_dist = (info & 1) != 0 ? ed.x : 1e9;
    if ((info & 2) != 0) edge_dist = min(edge_dist, ed.y);
    if ((info & 4) != 0) edge_dist = min(edge_dist, ed.z);
    if ((info & (1u << 6)) != 0 && edge_dist >= render_scale) return;  // wireframe

    const float3 zs = asfloat(scene.Load3(tri + 76));
    const float3 inv_w = asfloat(scene.Load3(tri + 88));
    const float2 diw = asfloat(scene.Load2(tri + 100));
    precise float iw = inv_w.x + b.y * diw.x + b.z * diw.y;
    precise float w = 0;
    uint depth;
    const bool w_depth = (info & (1u << 4)) != 0;
    if (w_depth) {
        w = divide(1.0, iw);
        depth = uint(clamp(w, 0.0, 16777215.0));
    } else {
        precise float z = zs.x + b.y * zs.y + b.z * zs.z;
        precise float d = (z * 16384.0 + 16383.0) * 512.0;
        depth = uint(clamp(d, 0.0, 16777215.0));
    }
    const uint gap = depth >= p.depth ? depth - p.depth : p.depth - depth;
    if (shared_edge && ((p.flags & kOpaque) == 0 || (p.flags & kTranslucent) != 0 || (p.flags & kIdMask) == ((info >> 19) & 63) || gap > kSharedEdgeDepth)) return;
    const uint equal_tol = scene.Load(tri + 47 * 4);
    const bool passes = shared_edge || ((info & (1u << 7)) != 0 ? gap <= equal_tol : depth < p.depth);
    if ((info & (1u << 9)) != 0) {  // shadow volume
        if (!passes) p.flags |= kShadowMask;
        return;
    }
    const uint mode = (info >> 12) & 3, poly_alpha = (info >> 14) & 31, id = (info >> 19) & 63;
    // Along the sides of a polygon the hardware keeps the opaque pixel underneath too (gpu3d.cpp).
    const uint under_gap = depth >= p.under_depth ? depth - p.under_depth : p.under_depth - depth;
    const bool fits_beneath = (info & (1u << 7)) != 0 ? under_gap <= equal_tol : depth < p.under_depth;
    const bool two_layers = (where_.z & 0x10) != 0 && (p.flags & kBorder) != 0 && mode != 3;
    const bool beneath = !passes && two_layers && fits_beneath;
    if (!passes && !beneath) return;
    if (mode == 3) {
        if ((p.flags & kShadowMask) == 0 || (p.flags & kIdMask) == id) return;
        p.flags &= ~kShadowMask;
    }
    if (poly_alpha < 31 && !beneath && (p.flags & kTranslucent) != 0 && p.translucent_id == id) return;

    precise float3 sb = b;
    if (!w_depth) w = divide(1.0, iw);
    if (shared_edge) {
        sb = max(sb, 0.0);
        precise float sum = sb.x + sb.y + sb.z;
        if (sum > 0) {
            precise float inv_sum = divide(1.0, sum);
            sb *= inv_sum;
            precise float siw = sb.x * inv_w.x + sb.y * inv_w.y + sb.z * inv_w.z;
            w = divide(1.0, siw);
        }
    }
    const uint disp3d = where_.z;
    uint4 tx = 31;
    const bool textured = (info & 8) != 0;
    if (textured) {
        const float3 uw = asfloat(scene.Load3(tri + 144)), vw = asfloat(scene.Load3(tri + 156));
        precise float s = (sb.x * uw.x + sb.y * uw.y + sb.z * uw.z) * w;
        precise float t = (sb.x * vw.x + sb.y * vw.y + sb.z * vw.z) * w;
        Texture tex;
        tex.base = scene.Load(tri + 43 * 4);
        const uint shape = bbox.x;
        tex.letters = ((shape >> 12) & 7) == kLetters;
        const uint zoom = tex.letters ? 0 : (shape >> 12) & 7;
        tex.w = int(1u << ((shape & 15) + zoom));
        tex.h = int(1u << (((shape >> 4) & 15) + zoom));
        tex.repeat_s = (shape & 0x100) != 0;
        tex.repeat_t = (shape & 0x200) != 0;
        tex.flip_s = (shape & 0x400) != 0;
        tex.flip_t = (shape & 0x800) != 0;
        tex.zoom = float(1u << zoom);
        if (options.x != 0 && (info & (1u << 5)) == 0) tx = sample_smooth(tex, s, t);
        else tx = sample_nearest(tex, s, t);
    }
    const float3 c0 = asfloat(scene.Load3(tri + 108)), c1 = asfloat(scene.Load3(tri + 120)),
                 c2 = asfloat(scene.Load3(tri + 132));
    precise float3 vc = (sb.x * c0 + sb.y * c1 + sb.z * c2) * w;
    const uint4 px = shade(mode, textured, uint3(max(vc, 0.0)), tx, poly_alpha, disp3d);
    uint alpha = px.a;
    if (alpha == 0 || (shared_edge && alpha < 31)) return;
    if ((disp3d & 4) != 0 && alpha <= where_.w) return;
    uint color = px.r | px.g << 5 | px.b << 10;
    const bool opaque = alpha == 31;
    if (beneath) {
        draw_beneath(color, alpha, id, depth, (disp3d & 8) != 0, (info & (1u << 8)) != 0, p);
        return;
    }
    if (alpha < 31) {
        if ((p.flags & kTranslucent) != 0 && p.translucent_id == id) return;
        if (two_layers) draw_beneath(color, alpha, id, depth, (disp3d & 8) != 0, (info & (1u << 8)) != 0, p);
        if ((disp3d & 8) != 0 && p.alpha > 0) {
            color = alpha_blend(color, p.color, alpha);
            alpha = max(alpha, p.alpha);
        }
        p.flags |= kTranslucent;
        if ((info & (1u << 26)) != 0) p.flags |= kGlow;
        if (!two_layers) p.flags &= ~kAntialias;
        p.translucent_id = id;
    } else {
        uint amount = 31;
        bool border = false;
        border = (disp3d & 0x30) != 0 && edge_dist < render_scale;  // anti-aliasing or edge marking
        if ((disp3d & 0x10) != 0) {
            if ((info & (1u << 10)) == 0 && edge_dist < 0.5 * render_scale) {
                precise float cover = clamp(0.5 + divide(edge_dist, render_scale), 0.0, 1.0);
                amount = uint(cover * 31.0 + 0.5);
            }
            p.under_color = p.color;
            p.under_alpha = p.alpha;
            p.under_depth = p.depth;
            p.under_id = (p.flags & kTranslucent) != 0 ? p.translucent_id + 1 : 0;
            p.amount = amount;
        }
        p.flags = (p.flags & ~(kTranslucent | kAntialias | kBorder | kGlow | kWindow | kIdMask)) | kOpaque | id;
        if ((info & (1u << 27)) != 0) p.flags |= kWindow;
        if (amount < 31) p.flags |= kAntialias;
        if (border) p.flags |= kBorder;
    }
    p.color = color;
    p.alpha = alpha;
    p.sprite = (info >> 5) & 1;
    if (((info & (1u << 8)) != 0 || opaque) && !shared_edge) p.depth = depth;
    p.flags = (p.flags & ~kFog) | ((info & (1u << 25)) != 0 ? kFog : 0);
}

[numthreads(8, 8, 1)]
void main(uint3 group : SV_GroupID, uint3 pixel : SV_DispatchThreadID, uint lane : SV_GroupIndex) {
    const uint2 tile = group.xy / size.z;
    const uint2 head = scene.Load2((tile.y * size.w + tile.x) * 8);
    const uint list = where_.x + head.x * 4, count = head.y;
    const uint sorted = min(count, kMaskWords * 32);
    uint i;
    for (i = lane; i < (sorted + 31) / 32; i += 64) near_mask[i] = 0;
    GroupMemoryBarrierWithGroupSync();
    for (i = lane; i < sorted; i += 64) {
        const uint number = scene.Load(list + i * 4);
        if (number < options.y || number >= options.z) continue;
        const uint tri = where_.y + number * kTriBytes;
        if (touches(tri, group.xy * 8)) InterlockedOr(near_mask[i >> 5], 1u << (i & 31));
    }
    GroupMemoryBarrierWithGroupSync();
    if (pixel.x >= size.x || pixel.y >= size.y) return;

    Pixel p;
    p.depth = clear_.x;
    p.flags = clear_.y;
    p.color = clear_.z;
    p.alpha = clear_.w;
    p.sprite = 0;
    p.translucent_id = 0;
    p.under_color = p.under_alpha = p.under_depth = p.under_id = p.amount = 0;
    const uint at = (pixel.y * size.x + pixel.x) * kRasterWords * 4;
    const uint more = (size.x * size.y * kRasterWords + pixel.y * size.x + pixel.x) * 4;
    if (options.w != 0) {  // goes on from what the first time left
        const uint3 v = raster.Load3(at);
        const uint u = raster.Load(more);
        p.depth = v.x & 0xFFFFFF, p.alpha = (v.x >> 24) & 31, p.sprite = (v.x >> 29) & 1;
        p.color = v.y & 0x7FFF, p.flags = v.y >> 16;
        p.under_color = v.z & 0x7FFF, p.under_alpha = (v.z >> 15) & 31, p.amount = (v.z >> 20) & 31, p.translucent_id = (v.z >> 25) & 63;
        p.under_depth = u & 0xFFFFFF, p.under_id = u >> 24;
    }
    bool drawn = false;
    const float2 centre = float2(pixel.xy) + 0.5;
    // Past the mask, every triangle of the list is tried.
    for (uint word = 0; word < (count + 31) / 32; word++) {
        uint bits = 0xFFFFFFFF;
        if (word < kMaskWords) bits = near_mask[word];
        else if (count - word * 32 < 32) bits = (1u << (count - word * 32)) - 1;
        while (bits != 0) {
            const uint bit = firstbitlow(bits);
            bits &= bits - 1;
            const uint number = scene.Load(list + (word * 32 + bit) * 4);
            if (number < options.y || number >= options.z) continue;
            draw(where_.y + number * kTriBytes, centre, p);
            drawn = true;
        }
    }

    if (options.w != 0 && !drawn) return;
    raster.Store3(at, uint3(p.depth | p.alpha << 24 | p.sprite << 29, p.color | p.flags << 16,
                            p.under_color | p.under_alpha << 15 | p.amount << 20 | p.translucent_id << 25));
    if (options.z != 0xFFFFFFFF) raster.Store(more, p.under_depth | p.under_id << 24);
}
