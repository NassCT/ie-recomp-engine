// Photo mode and goal replays: the free camera's math and the picture's filters, without the
// game (tools/tests/cpp/photo_test.cpp tests them alone).
//
// The DS geometry engine sends each vertex to clip space as v * position * projection (row
// vectors, 20.12 fixed point); gpu3d.cpp keeps, for photo mode, each polygon's clip-space
// vertices before clipping and the projection matrix it was made with. From that matrix's
// frustum (photo_frustum), clip space gives eye space (the game's camera at the origin); there the
// free camera moves the scene (orbit around a pivot in front of the camera, pan, dolly, roll),
// then the same frustum, narrowed or widened by the zoom, gives the new clip space.
// photo_clip_matrix makes that whole change as one 4x4 matrix: new clip = old clip * M. Nothing
// of the game changes: only the copy of the last frame's polygons is drawn again.
#pragma once

#include <algorithm>
#include <cmath>
#include <cstdint>

namespace ntr {

// The free camera, relative to the game's own camera (all zero / one: the game's view).
struct PhotoView {
    float yaw = 0, pitch = 0, roll = 0;  // radians: around the pivot (yaw, pitch) and the view axis (roll)
    float pan_x = 0, pan_y = 0;          // sideways and up, in pivot distances
    float dolly = 0;                     // forward, in pivot distances (1 reaches the pivot)
    float zoom = 1;                      // 2 halves the field of view's tangent, 0.5 doubles it
    bool hide_flat = true;               // leave out the polygons with a flat (2D) projection
};

// The picture's filters, applied to the finished photo (ARGB8888).
struct PhotoLook {
    float contrast = 1;    // 0.5..2, around mid grey
    float saturation = 1;  // 0 grey .. 2
    float brightness = 0;  // -0.5..0.5
    float vignette = 0;    // 0..1, darkens the corners
    int tone = 0;          // 0 none, 1 black and white, 2 sepia, 3 warm, 4 cold
};

constexpr double kPhotoPi = 3.14159265358979323846;  // M_PI is not standard C++
constexpr float kPhotoMinZoom = 0.35f, kPhotoMaxZoom = 6.0f;
constexpr float kPhotoMaxPitch = 1.50f;  // just under 90 degrees

// out = a * b (4x4, row-major, row vectors: v' = v * out).
inline void photo_mul(const double* a, const double* b, double* out) {
    double r[16];
    for (int i = 0; i < 4; i++) {
        for (int j = 0; j < 4; j++) {
            double s = 0;
            for (int k = 0; k < 4; k++) s += a[i * 4 + k] * b[k * 4 + j];
            r[i * 4 + j] = s;
        }
    }
    std::copy(r, r + 16, out);
}

inline void photo_identity(double* m) {
    std::fill(m, m + 16, 0.0);
    m[0] = m[5] = m[10] = m[15] = 1;
}

// Inverse of a 4x4 matrix by Gauss-Jordan with partial pivoting; false when it is singular.
inline bool photo_invert(const double* m, double* out) {
    double a[4][8];
    for (int i = 0; i < 4; i++) {
        for (int j = 0; j < 4; j++) {
            a[i][j] = m[i * 4 + j];
            a[i][j + 4] = i == j ? 1 : 0;
        }
    }
    for (int c = 0; c < 4; c++) {
        int p = c;
        for (int r = c + 1; r < 4; r++) {
            if (std::fabs(a[r][c]) > std::fabs(a[p][c])) p = r;
        }
        if (std::fabs(a[p][c]) < 1e-12) return false;
        if (p != c) {
            for (int j = 0; j < 8; j++) std::swap(a[p][j], a[c][j]);
        }
        const double d = a[c][c];
        for (int j = 0; j < 8; j++) a[c][j] /= d;
        for (int r = 0; r < 4; r++) {
            if (r == c) continue;
            const double f = a[r][c];
            if (f == 0) continue;
            for (int j = 0; j < 8; j++) a[r][j] -= f * a[c][j];
        }
    }
    for (int i = 0; i < 4; i++) {
        for (int j = 0; j < 4; j++) out[i * 4 + j] = a[i][j + 4];
    }
    return true;
}

// The games often fold their camera into the projection matrix (projection = camera * frustum),
// so clip space cannot be undone into view space by the frustum alone. Whatever the camera, w
// is minus the depth along the view axis (scaled), x and y are that view's x and y times the
// frustum's focal scales, and z is affine in the depth. PhotoFrustum reads those from the
// matrix: a and b the focal scales, z = c * depth_z + d, and s the camera's scale (1 for a rigid
// one). Eye space is then (x / a, y / b, -w) in the camera's units, the camera looking down -z.
struct PhotoFrustum {
    double a = 1, b = 1, c = 0, d = 0, s = 1;
    bool ok = false;
};

inline PhotoFrustum photo_frustum(const double* p) {
    PhotoFrustum f;
    auto col_len = [p](int c) { return std::sqrt(p[c] * p[c] + p[4 + c] * p[4 + c] + p[8 + c] * p[8 + c]); };
    f.s = col_len(3);
    if (f.s < 1e-9) return f;  // w does not depend on the position: a flat projection
    f.a = col_len(0) / f.s;
    f.b = col_len(1) / f.s;
    const double dot = p[2] * p[3] + p[6] * p[7] + p[10] * p[11];
    f.c = -dot / (f.s * f.s);
    f.d = p[14] + f.c * p[15];
    f.ok = f.a > 1e-9 && f.b > 1e-9 && std::fabs(f.d) > 1e-12;
    return f;
}

// A projection is a perspective one when w depends on the position (column 3).
inline bool photo_is_perspective(const double* proj) { return photo_frustum(proj).s >= 1e-9; }

// The scene's transform in eye space for the free camera, as a row-vector matrix: the camera
// (looking down -z) turns around the pivot, `pivot_dist` in front of it, then moves.
inline void photo_view_transform(const PhotoView& v, double pivot_dist, double* out) {
    const double fz = -pivot_dist;  // the pivot is at (0, 0, fz)
    // Rotating the camera by an angle turns the scene by its opposite around the pivot.
    const double cy = std::cos(-v.yaw), sy = std::sin(-v.yaw);
    const double cp = std::cos(-v.pitch), sp = std::sin(-v.pitch);
    const double cr = std::cos(-v.roll), sr = std::sin(-v.roll);
    // Row-vector rotations: v' = v * R.
    const double ry[16] = {cy, 0, -sy, 0, 0, 1, 0, 0, sy, 0, cy, 0, 0, 0, 0, 1};
    const double rx[16] = {1, 0, 0, 0, 0, cp, sp, 0, 0, -sp, cp, 0, 0, 0, 0, 1};
    const double rz[16] = {cr, sr, 0, 0, -sr, cr, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1};
    double to_pivot[16], back[16], r[16];
    photo_identity(to_pivot);
    to_pivot[14] = -fz;
    photo_identity(back);
    // Moving the camera right, up or forward (-z) moves the scene the other way.
    back[12] = -v.pan_x * pivot_dist;
    back[13] = -v.pan_y * pivot_dist;
    back[14] = fz + v.dolly * pivot_dist;
    photo_mul(ry, rx, r);
    photo_mul(r, rz, r);
    photo_mul(to_pivot, r, out);
    photo_mul(out, back, out);
}

// The change of clip space for the free camera: new clip = clip * out. `pivot_dist` is the
// pivot's w in clip space (its depth). False when the projection is not a usable perspective one
// (out is then the identity).
inline bool photo_clip_matrix(const double* proj, const PhotoView& v, double pivot_dist, double* out) {
    const PhotoFrustum f = photo_frustum(proj);
    if (!f.ok) {
        photo_identity(out);
        return false;
    }
    // Clip -> eye (x / a, y / b, -w, (z + c w) / d), eye -> clip with the zoomed focal scales.
    const double to_eye[16] = {1 / f.a, 0, 0, 0, 0, 1 / f.b, 0, 0, 0, 0, 0, 1 / f.d, 0, 0, -1, f.c / f.d};
    const double z = std::clamp(double(v.zoom), double(kPhotoMinZoom), double(kPhotoMaxZoom));
    const double to_clip[16] = {f.a * z, 0, 0, 0, 0, f.b * z, 0, 0, 0, 0, f.c, -1, 0, 0, f.d, 0};
    double view[16];
    photo_view_transform(v, pivot_dist, view);
    photo_mul(to_eye, view, out);
    photo_mul(out, to_clip, out);
    return true;
}

// v (x, y, z, w) * m.
inline void photo_apply(const double* v, const double* m, double* out) {
    for (int c = 0; c < 4; c++) out[c] = v[0] * m[c] + v[1] * m[4 + c] + v[2] * m[8 + c] + v[3] * m[12 + c];
}

// --- filters ---------------------------------------------------------------------------------

inline uint8_t photo_clamp8(float v) { return uint8_t(std::clamp(v, 0.0f, 255.0f) + 0.5f); }

// True when the look changes nothing.
inline bool photo_look_neutral(const PhotoLook& l) {
    return l.contrast == 1 && l.saturation == 1 && l.brightness == 0 && l.vignette <= 0 && l.tone == 0;
}

// Applies the look to a w x h ARGB8888 picture (alpha kept).
inline void photo_apply_look(uint32_t* px, int w, int h, const PhotoLook& l) {
    if (photo_look_neutral(l) || w <= 0 || h <= 0) return;
    const float cx = (w - 1) * 0.5f, cy = (h - 1) * 0.5f;
    const float inv_r2 = 1.0f / (cx * cx + cy * cy + 1e-6f);
    for (int y = 0; y < h; y++) {
        const float dy2 = (y - cy) * (y - cy);
        for (int x = 0; x < w; x++) {
            uint32_t& p = px[size_t(y) * size_t(w) + size_t(x)];
            float r = float((p >> 16) & 255), g = float((p >> 8) & 255), b = float(p & 255);
            const float lum = 0.299f * r + 0.587f * g + 0.114f * b;
            r = lum + (r - lum) * l.saturation;
            g = lum + (g - lum) * l.saturation;
            b = lum + (b - lum) * l.saturation;
            switch (l.tone) {
                case 1: r = g = b = lum; break;
                case 2:
                    r = lum * 1.07f + 20;
                    g = lum * 0.95f + 8;
                    b = lum * 0.78f;
                    break;
                case 3: r *= 1.08f, b *= 0.90f; break;
                case 4: r *= 0.90f, b *= 1.10f; break;
                default: break;
            }
            r = (r - 128) * l.contrast + 128 + l.brightness * 255;
            g = (g - 128) * l.contrast + 128 + l.brightness * 255;
            b = (b - 128) * l.contrast + 128 + l.brightness * 255;
            if (l.vignette > 0) {
                const float d2 = ((x - cx) * (x - cx) + dy2) * inv_r2;  // 0 centre .. 1 corner
                const float k = 1.0f - l.vignette * d2 * d2 * 0.85f;
                r *= k, g *= k, b *= k;
            }
            p = (p & 0xFF000000u) | uint32_t(photo_clamp8(r)) << 16 | uint32_t(photo_clamp8(g)) << 8 | photo_clamp8(b);
        }
    }
}

}  // namespace ntr
