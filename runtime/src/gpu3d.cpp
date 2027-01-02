// The DS 3D engine: the geometry engine behind the GX FIFO and the command ports
// (0x04000400-0x040005FF), and a software renderer whose picture becomes engine A's BG0 when
// it is in 3D mode.
//
// Geometry: the four matrix stacks, vertex, normal, texture coordinate and color input, the
// lighting unit, texture coordinate generation, primitive assembly (separate and strip
// triangles and quads), face culling, clipping to the view volume, the box/position/vector
// tests and their result registers. A command takes effect as soon as it is written, so the
// FIFO always reads as empty and the engine as idle.
//
// Rendering: SWAP_BUFFERS freezes the polygon list. It is drawn into the back buffer when the
// next frame begins and shown from that frame on. The hardware does the same: it renders
// during the following frame, so it samples texture VRAM as the game leaves it after its
// VBlank uploads. Implemented: Z and W depth buffers, the seven texture formats, modulate /
// decal / toon / highlight / shadow polygons, translucency, alpha test, polygon IDs, edge
// marking, fog, anti-aliasing, wireframe (alpha 0) polygons and the clear color and depth.
// Missing: 1-dot polygon culling and the rear-plane bitmap.
//
// Resolution: the renderer can work at an integer multiple of 256x192 (gpu3d_set_scale). The
// 2D engine and display capture always read a 256x192 copy sampled at the centre of each
// native pixel, so the game sees the same 3D output at every scale; only the host's enlarged
// picture of engine A reads the large frame (gpu3d_hi_row_*).
//
// Widescreen (gpu3d_set_widescreen, video.widescreen): the frame gets more native columns on
// each side (308x192 for 16:10, 340x192 for 16:9, 448x192 for 21:9). On a full-width viewport
// (0..255), both polygon clipping and GX BOX_TEST (0x70) widen their left and right clip planes
// by the same factor ((256 + 2 * margin) / 256), so objects culled via BOX_TEST and polygons
// sent beyond the 4:3 edges show in those columns; the 4:3 picture itself does not move or
// change. POS_TEST, CLIPMTX_RESULT, the game's matrices and the 256x192 native copy stay 4:3
// so 2D markers, billboards and touch picking stay aligned (CPU-side culling performed directly
// in game ARM code outside BOX_TEST still requires per-game analysis).
#include <algorithm>
#include <array>
#include <bit>
#include <atomic>
#include <cmath>
#include <condition_variable>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <deque>
#include <filesystem>
#include <functional>
#include <limits>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

#include <SDL3/SDL.h>

#include <ntr/control_words.h>
#if defined(__SSE2__)
#include <emmintrin.h>
#elif defined(__aarch64__) && defined(__ARM_NEON) && __BYTE_ORDER__ == __ORDER_LITTLE_ENDIAN__
#include <arm_neon.h>
#define GPU3D_NEON 1
#endif

#ifdef __clang__
// The same picture on every processor we build for: on arm64 (Macs, Android), clang would otherwise join a multiplication and
// an addition into one operation that rounds once, and the edges of a few pixels move. (gcc: -ffp-contract=off, the build's.)
#pragma STDC FP_CONTRACT OFF
#endif

#include "art2d.h"
#include "frame_dump.h"
#include "frame_pacer.h"
#include "gpu3d_backend.h"
#include "photo_camera.h"
#include "clean_texture.h"
#include "scene_light.h"
#include "sky_look.h"
#include "sky_windows.h"
#include "smooth_models.h"
#include "frame_between.h"
#include "pool.h"
#include "runtime.h"
#include "word_picture.h"
#include "widescreen.h"
#include "wide_backdrop.h"

#if defined(__GNUC__)
#define GPU3D_INLINE [[gnu::always_inline]] inline
#else
#define GPU3D_INLINE inline
#endif

namespace ntr {

Gpu3dCompare g_gpu3d_compare = nullptr;
int g_gpu3d_compare_every = 1;

namespace {

// ============================================================================================
// Fixed-point arithmetic
// ============================================================================================

// 4x4 matrix in 20.12 fixed point, stored row by row. Vectors are rows: v' = v * M.
using Mat4 = int32_t[16];

void mat4_identity(int32_t* m) {
    std::memset(m, 0, sizeof(Mat4));
    m[0] = m[5] = m[10] = m[15] = 0x1000;
}

// m = lhs * m
void mat4_premultiply(int32_t* m, const int32_t* lhs) {
    int32_t product[16];
    for (int row = 0; row < 4; row++) {
        for (int col = 0; col < 4; col++) {
            int64_t acc = 0;
            for (int k = 0; k < 4; k++) acc += int64_t(lhs[row * 4 + k]) * m[k * 4 + col];
            product[row * 4 + col] = int32_t(acc >> 12);
        }
    }
    std::memcpy(m, product, sizeof product);
}

// out = v * m, for a 4-component row vector.
void mat4_apply(const int32_t* v, const int32_t* m, int32_t* out) {
    for (int col = 0; col < 4; col++) {
        int64_t acc = 0;
        for (int row = 0; row < 4; row++) acc += int64_t(v[row]) * m[row * 4 + col];
        out[col] = int32_t(acc >> 12);
    }
}

int32_t sign_extend(uint32_t value, int bits) { return int32_t(value << (32 - bits)) >> (32 - bits); }

// Field i of a word holding three signed 10-bit values (normals, light vectors, VTX_10...).
int32_t field10(uint32_t word, int i) { return sign_extend(word >> (10 * i), 10); }
// Field i of a word holding two signed 16-bit values.
int32_t field16(uint32_t word, int i) { return sign_extend(word >> (16 * i), 16); }

// ============================================================================================
// Shared types (Vertex, Polygon and Light are stored byte for byte in savestates: keep their
// layout)
// ============================================================================================

struct Texel {
    uint8_t r, g, b, a;  // 5 bits each
};

struct TextureLetters;

struct Vertex {
    int32_t clip[4];  // x, y, z, w in clip space, 20.12
    float rgb[3];     // 0..31
    float u, v;       // texture coordinates in texels (the 12.4 value / 16)
    // Filled in once the polygon is clipped and projected:
    float x, y;  // screen position in native pixels, y going down
    float z;     // depth, -1..1
    float w;     // clip w (1 when not positive)
};

struct Polygon {
    Vertex vert[10];
    int count = 0;
    uint32_t attr = 0;      // POLYGON_ATTR as of BEGIN_VTXS
    uint32_t teximage = 0;  // TEXIMAGE_PARAM
    uint32_t palette = 0;   // PLTT_BASE
    bool translucent = false;
    bool w_depth = false;          // W buffering (SWAP_BUFFERS bit 1)
    uint16_t host_tex = 0;         // a host texture (gpu3d_host_texture_capture) instead of VRAM, 0: none
    float y_top = 0, y_bottom = 0;  // screen extent
    // Only valid while the list renders:
    const Texel* decoded = nullptr;          // the texture, decoded (texture cache)
    const TextureLetters* letters = nullptr;  // its HD letters (text_hd.cpp), if any
    const Texel* hd_texels = nullptr;         // a mod's replacement picture, 2^hd_shift times larger
    int hd_shift = 0;
    bool glow : 1 = false;    // a light of the game, seen through (glows)
    bool window : 1 = false;  // glass, that lights up at night (window)
    bool sprite = false;  // drawn like a 2D sprite (looks_like_sprite), in the padding of the layout
    bool lifted = false;  // left out of the picture: the host draws it over the window (gpu3d_set_lift)
    uint8_t piece = 0;    // of the interface we draw ourselves, said by the game's own drawing (gpu3d_set_pieces); 0: none
};

struct Light {
    float dir[3];  // already rotated by the directional matrix
    float rgb[3];
};

static_assert(std::is_trivially_copyable_v<Vertex> && std::is_trivially_copyable_v<Polygon> &&
              std::is_trivially_copyable_v<Light>);
static_assert(sizeof(Vertex) == 52 && sizeof(Light) == 24);
static_assert(sizeof(void*) != 8 || sizeof(Polygon) == 584);

// ============================================================================================
// Geometry engine state
// ============================================================================================

struct GxState {
    // Matrices. "model" is the position matrix, "dir" the directional (vector) matrix.
    uint32_t matrix_mode = 0;
    Mat4 proj, model, dir, texm;
    Mat4 proj_slot[1], model_stack[32], dir_stack[32], tex_slot[1];
    uint32_t proj_sp = 0, model_sp = 0, tex_sp = 0;
    bool stack_error = false;
    Mat4 clip;  // model * proj, recomputed on demand
    bool clip_stale = true;

    // Current vertex attributes.
    int32_t position[3] = {};
    float rgb[3] = {31, 31, 31};
    int32_t raw_u = 0, raw_v = 0;  // TEXCOORD as written, 12.4
    float u = 0, v = 0;            // after texture coordinate generation, in texels
    int32_t normal[3] = {};
    uint32_t attr_written = 0;  // POLYGON_ATTR as last written
    uint32_t attr = 0;          // the value latched by BEGIN_VTXS
    uint32_t teximage = 0, palette = 0;
    float diffuse[3] = {}, ambient[3] = {}, specular[3] = {}, emission[3] = {};
    bool use_shine_table = false;
    uint8_t shine_table[128] = {};
    Light lights[4] = {};

    // Primitive assembly.
    bool in_list = false;  // between BEGIN_VTXS and END_VTXS
    uint32_t prim_type = 0;
    std::vector<Vertex> pending;  // vertices of the primitive under construction
    uint32_t strip_emitted = 0;   // polygons emitted from the current strip

    // Viewport, in screen coordinates with y counted from the bottom.
    int vp_x1 = 0, vp_y1 = 0, vp_x2 = 255, vp_y2 = 191;

    // Polygon lists.
    std::vector<Polygon> building;  // since the last SWAP_BUFFERS
    uint32_t vertex_total = 0;
    // The list frozen by the last SWAP_BUFFERS. It is drawn when the next frame begins
    // (gpu3d_frame_start), with the textures as the game left them after VBlank.
    std::vector<Polygon> frozen;
    bool render_due = false;

    // GXFIFO unpacking and the command ports.
    uint32_t fifo_ids = 0;  // up to four command ids still to run, lowest byte first
    int fifo_ids_left = 0;
    std::vector<uint32_t> fifo_args;  // parameters gathered for the front packed command
    std::vector<uint32_t> port_args;  // parameters gathered through the ports
    uint32_t port_id = 0;             // the command the ports are gathering for

    // NTR_LOG_3D counters.
    uint32_t n_vertices = 0, n_culled = 0, n_clipped = 0, n_swaps = 0;
    uint32_t n_box_tests = 0, n_box_wide_kept = 0;
    uint32_t n_sprite_culls = 0, n_sprite_wide_kept = 0;
    uint32_t n_by_command[256] = {};

    // Test results.
    bool box_visible = false;
    int32_t pos_out[4] = {};
    int16_t vec_out[3] = {};
};
GxState gx;

// Number of parameter words of each command id (0 for parameterless ones and unused ids).
constexpr std::array<uint8_t, 256> kArgCounts = [] {
    std::array<uint8_t, 256> n{};
    for (int id : {0x10, 0x12, 0x13, 0x14, 0x20, 0x21, 0x22, 0x24, 0x25, 0x26, 0x27, 0x28, 0x29, 0x2A, 0x2B, 0x30,
                   0x31, 0x32, 0x33, 0x40, 0x50, 0x60, 0x72})
        n[id] = 1;
    n[0x16] = n[0x18] = 16;  // MTX_LOAD_4x4, MTX_MULT_4x4
    n[0x17] = n[0x19] = 12;  // MTX_LOAD_4x3, MTX_MULT_4x3
    n[0x1A] = 9;             // MTX_MULT_3x3
    n[0x1B] = n[0x1C] = n[0x70] = 3;
    n[0x23] = n[0x71] = 2;
    n[0x34] = 32;  // SHININESS
    return n;
}();

int arg_count(uint32_t id) { return id < kArgCounts.size() ? kArgCounts[id] : 0; }

uint16_t reg16(uint32_t off) { return memory().io[off] | memory().io[off + 1] << 8; }
uint32_t reg32(uint32_t off) { return load32(memory().io.data() + off); }

void unpack_rgb555(uint32_t c, float* out) {
    for (int i = 0; i < 3; i++) out[i] = float((c >> (5 * i)) & 31);
}

const int32_t* clip_matrix() {
    if (gx.clip_stale) {
        std::memcpy(gx.clip, gx.proj, sizeof gx.clip);
        mat4_premultiply(gx.clip, gx.model);
        gx.clip_stale = false;
    }
    return gx.clip;
}

// ============================================================================================
// Matrix commands
// ============================================================================================

// Runs fn on the matrices MTX_MODE selects. Mode 2 reaches the directional matrix as well,
// unless with_dir is false (MTX_SCALE).
template <typename Fn>
void for_selected(Fn fn, bool with_dir = true) {
    switch (gx.matrix_mode) {
        case 0:
            fn(gx.proj);
            break;
        case 1:
            fn(gx.model);
            break;
        case 2:
            fn(gx.model);
            if (with_dir) fn(gx.dir);
            break;
        default:
            fn(gx.texm);
            break;
    }
    if (gx.matrix_mode != 3) gx.clip_stale = true;
}

// A rows x cols matrix from the parameters, completed with the identity.
void matrix_from_args(const uint32_t* args, int rows, int cols, int32_t* out) {
    mat4_identity(out);
    for (int r = 0; r < rows; r++) {
        for (int c = 0; c < cols; c++) out[r * 4 + c] = int32_t(args[r * cols + c]);
    }
}

void cmd_load(const uint32_t* args, int rows, int cols) {
    Mat4 m;
    matrix_from_args(args, rows, cols, m);
    for_selected([&](int32_t* target) { std::memcpy(target, m, sizeof m); });
}

void cmd_mult(const uint32_t* args, int rows, int cols) {
    Mat4 m;
    matrix_from_args(args, rows, cols, m);
    for_selected([&](int32_t* target) { mat4_premultiply(target, m); });
}

void copy_mat(int32_t* dst, const int32_t* src) { std::memcpy(dst, src, sizeof(Mat4)); }

void cmd_push() {
    switch (gx.matrix_mode) {
        case 0:
            if (gx.proj_sp > 0) gx.stack_error = true;
            copy_mat(gx.proj_slot[0], gx.proj);
            gx.proj_sp = 1;
            break;
        case 3:
            copy_mat(gx.tex_slot[0], gx.texm);
            gx.tex_sp = 1;
            break;
        default: {
            if (gx.model_sp >= 31) gx.stack_error = true;
            const uint32_t slot = gx.model_sp & 31;
            copy_mat(gx.model_stack[slot], gx.model);
            copy_mat(gx.dir_stack[slot], gx.dir);
            gx.model_sp = (gx.model_sp + 1) & 63;
            break;
        }
    }
}

void cmd_pop(uint32_t arg) {
    switch (gx.matrix_mode) {
        case 0:
            if (gx.proj_sp == 0) gx.stack_error = true;
            gx.proj_sp = 0;
            copy_mat(gx.proj, gx.proj_slot[0]);
            gx.clip_stale = true;
            break;
        case 3:
            gx.tex_sp = 0;
            copy_mat(gx.texm, gx.tex_slot[0]);
            break;
        default: {
            const int32_t sp = int32_t(gx.model_sp) - sign_extend(arg, 6);
            if (sp < 0 || sp > 30) gx.stack_error = true;
            gx.model_sp = uint32_t(sp) & 63;
            copy_mat(gx.model, gx.model_stack[gx.model_sp & 31]);
            copy_mat(gx.dir, gx.dir_stack[gx.model_sp & 31]);
            gx.clip_stale = true;
            break;
        }
    }
}

void cmd_store(uint32_t arg) {
    switch (gx.matrix_mode) {
        case 0: copy_mat(gx.proj_slot[0], gx.proj); break;
        case 3: copy_mat(gx.tex_slot[0], gx.texm); break;
        default: {
            const uint32_t slot = arg & 31;
            if (slot == 31) gx.stack_error = true;
            copy_mat(gx.model_stack[slot], gx.model);
            copy_mat(gx.dir_stack[slot], gx.dir);
            break;
        }
    }
}

void cmd_restore(uint32_t arg) {
    switch (gx.matrix_mode) {
        case 0: copy_mat(gx.proj, gx.proj_slot[0]); break;
        case 3: copy_mat(gx.texm, gx.tex_slot[0]); break;
        default: {
            const uint32_t slot = arg & 31;
            if (slot == 31) gx.stack_error = true;
            copy_mat(gx.model, gx.model_stack[slot]);
            copy_mat(gx.dir, gx.dir_stack[slot]);
            break;
        }
    }
    gx.clip_stale = true;
}

void cmd_scale(const uint32_t* args) {  // the directional matrix is left alone
    const int32_t f[3] = {int32_t(args[0]), int32_t(args[1]), int32_t(args[2])};
    for_selected(
        [&](int32_t* m) {
            for (int r = 0; r < 3; r++) {
                for (int c = 0; c < 4; c++) m[r * 4 + c] = int32_t((int64_t(m[r * 4 + c]) * f[r]) >> 12);
            }
        },
        false);
}

void cmd_translate(const uint32_t* args) {
    const int32_t d[3] = {int32_t(args[0]), int32_t(args[1]), int32_t(args[2])};
    for_selected([&](int32_t* m) {
        for (int c = 0; c < 4; c++) {
            const int64_t acc = int64_t(d[0]) * m[c] + int64_t(d[1]) * m[4 + c] + int64_t(d[2]) * m[8 + c];
            m[12 + c] += int32_t(acc >> 12);
        }
    });
}

// ============================================================================================
// Lighting
// ============================================================================================

// A 1.9 vector rotated by the directional matrix, as floats.
void rotate_by_dir(float* out, const int32_t* vec) {
    for (int c = 0; c < 3; c++) {
        float sum = 0;
        for (int r = 0; r < 3; r++) sum += float(vec[r]) / 512.0f * float(gx.dir[r * 4 + c]) / 4096.0f;
        out[c] = sum;
    }
}

// The vertex color from the current normal, the material and the enabled lights.
void light_vertex() {
    float n[3];
    rotate_by_dir(n, gx.normal);
    int acc[3] = {int(gx.emission[0]), int(gx.emission[1]), int(gx.emission[2])};
    for (int i = 0; i < 4; i++) {
        if (!(gx.attr & (1u << i))) continue;
        const Light& light = gx.lights[i];
        float dot = light.dir[0] * n[0] + light.dir[1] * n[1] + light.dir[2] * n[2];
        const int diffuse = std::clamp(int(-dot * 256.0f), 0, 255);
        // Half vector between the light and the line of sight (0, 0, -1).
        float half[3] = {light.dir[0] / 2, light.dir[1] / 2, (light.dir[2] - 1.0f) / 2};
        float shine = std::max(0.0f, -(half[0] * n[0] + half[1] * n[1] + half[2] * n[2]));
        shine = std::min(1.0f, shine * shine);
        int specular = std::min(255, int(shine * 256.0f));
        if (gx.use_shine_table) specular = gx.shine_table[specular >> 1];
        // Whole numbers, each part rounded down, as in the hardware: a vertex color has 5 bits.
        for (int c = 0; c < 3; c++) {
            const int lc = int(light.rgb[c]);
            acc[c] += (int(gx.specular[c]) * lc * specular >> 13) + (int(gx.diffuse[c]) * lc * diffuse >> 13) +
                      (int(gx.ambient[c]) * lc >> 5);
        }
    }
    for (int c = 0; c < 3; c++) gx.rgb[c] = float(std::min(31, acc[c]));
}

// ============================================================================================
// Polygons: culling, clipping, projection, assembly
// ============================================================================================

constexpr size_t kMaxPolygons = 2048;
constexpr uint32_t kMaxVertices = 6144;
// Widescreen (up to 448/256 = 1.75x width) can keep extra objects in the side margins. Give
// the internal list 2x headroom while widescreen is active; RAM_COUNT readback stays clamped
// to DS hardware limits so guest code checking list sizes never overflows its bitfields.
constexpr size_t kMaxPolygonsWide = kMaxPolygons * 2;
constexpr uint32_t kMaxVerticesWide = kMaxVertices * 2;
// Triangles the host adds of its own (gpu3d_add_host_triangle) come on top of the game's.
constexpr size_t kMostPolygons = kMaxPolygonsWide + 24576;

bool is_translucent(uint32_t attr, uint32_t teximage) {
    const uint32_t alpha = (attr >> 16) & 31;
    if (alpha > 0 && alpha < 31) return true;
    const uint32_t format = (teximage >> 26) & 7;
    const bool alpha_texture = format == 1 || format == 6;  // A3I5, A5I3
    return alpha_texture && ((attr >> 4) & 3) != 1;          // not in decal mode
}

// One clipping step: keeps the part of the polygon where side * clip[axis] <= reach * w.
int clip_to_plane(const Vertex* in, int n, Vertex* out, int axis, int side, double reach) {
    int kept = 0;
    const int64_t s = side;
    constexpr int64_t kClipMin = std::numeric_limits<int32_t>::min();
    constexpr int64_t kClipMax = std::numeric_limits<int32_t>::max();
    for (int i = 0; i < n && kept < 10; i++) {
        const Vertex& cur = in[i];
        const Vertex& next = in[(i + 1) % n];
        // Widen clip coordinates to int64_t so -side * INT32_MIN and (c1 - c0) never overflow signed int32_t.
        const int64_t cur_w = cur.clip[3], cur_a = cur.clip[axis];
        const int64_t next_w = next.clip[3], next_a = next.clip[axis];
        const double d_cur =
            reach == 1.0 ? double(cur_w - s * cur_a) : reach * double(cur_w) - double(s * cur_a);
        const double d_next =
            reach == 1.0 ? double(next_w - s * next_a) : reach * double(next_w) - double(s * next_a);
        if (d_cur >= 0) out[kept++] = cur;
        if ((d_cur >= 0) != (d_next >= 0) && kept < 10) {
            const double denom = d_cur - d_next;
            const double t = denom != 0.0 ? std::clamp(d_cur / denom, 0.0, 1.0) : 0.0;
            const float tf = float(t);
            Vertex& v = out[kept++];
            for (int k = 0; k < 4; k++) {
                const int64_t c0 = cur.clip[k];
                const int64_t c1 = next.clip[k];
                const double interp = double(c0) + double(c1 - c0) * t;
                const double clamped = std::clamp(interp, double(kClipMin), double(kClipMax));
                v.clip[k] = int32_t(std::clamp<int64_t>(int64_t(clamped), kClipMin, kClipMax));
            }
            if (reach != 1.0 && side > 0) v.clip[axis] = int32_t(std::clamp(widescreen_right_cut(reach, v.clip[3]), kClipMin, kClipMax));
            for (int k = 0; k < 3; k++) v.rgb[k] = cur.rgb[k] + (next.rgb[k] - cur.rgb[k]) * tf;
            v.u = cur.u + (next.u - cur.u) * tf;
            v.v = cur.v + (next.v - cur.v) * tf;
        }
    }
    return kept;
}

// True when the polygon faces the viewer, from the clip-space x, y, w of its first three
// vertices.
bool faces_front(const Vertex* v) {
    const Vertex &v0 = v[0], &v1 = v[1], &v2 = v[2];
    double ax = double(v0.clip[0]) - v1.clip[0], ay = double(v0.clip[1]) - v1.clip[1], aw = double(v0.clip[3]) - v1.clip[3];
    double bx = double(v2.clip[0]) - v1.clip[0], by = double(v2.clip[1]) - v1.clip[1], bw = double(v2.clip[3]) - v1.clip[3];
    double nx = ay * bw - aw * by, ny = aw * bx - ax * bw, nw = ax * by - ay * bx;
    double dot = v1.clip[0] * nx + v1.clip[1] * ny + v1.clip[3] * nw;
    return dot <= 0;
}

int g_margin_wanted = 0;    // gpu3d_set_widescreen
int g_building_margin = 0;  // margin baked into the polygons currently in gx.building
int g_frozen_margin = 0;    // margin baked into gx.frozen
int g_light_margin = 0;     // margin baked into g_light_list

// The viewport a polygon is projected with (gx.vp_*), y counted from the bottom.
struct Viewport {
    int x1, y1, x2, y2;
};

// Why clip_and_project left a polygon out.
enum class Dropped { Culled, PastFar, Clipped };

// Culls, clips and projects one polygon into `list`, as the hardware does: false when it is left
// out (`why` then tells why).
bool clip_and_project(std::vector<Polygon>& list, const Vertex* verts, int n, uint32_t attr, uint32_t teximage,
                      uint32_t palette, const Viewport& vp, int margin, Dropped& why) {
    why = Dropped::Culled;
    const bool front = faces_front(verts);
    if (!(attr & (front ? 0x80u : 0x40u))) return false;  // bit 7: draw front faces, bit 6: back faces
    // A polygon reaching past the far plane is dropped unless bit 12 lets it be clipped.
    if (!(attr & 0x1000)) {
        for (int i = 0; i < n; i++) {
            if (verts[i].clip[2] > verts[i].clip[3]) {
                why = Dropped::PastFar;
                return false;
            }
        }
    }

    // Near, far, left, right, bottom, top.
    static constexpr int kPlanes[6][2] = {{2, -1}, {2, 1}, {0, -1}, {0, 1}, {1, -1}, {1, 1}};
    Vertex buf[2][10];
    int count = std::min(n, 10);
    std::copy(verts, verts + count, buf[0]);
    // Widescreen: a viewport as wide as the screen reaches into the extra columns too.
    const double x_reach = widescreen_x_reach(margin, vp.x1, vp.x2);
    int cur = 0;
    const auto inside = [&](const Vertex& v) {  // of all six: nothing to cut, as most often
        const int64_t w = v.clip[3];
        return v.clip[2] <= w && -int64_t(v.clip[2]) <= w && std::abs(int64_t(v.clip[1])) <= w &&
               double(std::abs(int64_t(v.clip[0]))) <= x_reach * double(w);
    };
    const bool whole = std::all_of(verts, verts + count, inside);
    for (const auto& plane : kPlanes) {
        if (whole) break;
        count = clip_to_plane(buf[cur], count, buf[cur ^ 1], plane[0], plane[1], plane[0] == 0 ? x_reach : 1.0);
        cur ^= 1;
        if (count < 3) {
            why = Dropped::Clipped;
            return false;
        }
    }

    Polygon& poly = list.emplace_back();
    poly.count = count;
    poly.attr = attr;
    poly.teximage = teximage;
    poly.palette = palette;
    poly.translucent = is_translucent(attr, teximage);
    const float vw = float(vp.x2 - vp.x1 + 1), vh = float(vp.y2 - vp.y1 + 1);
    poly.y_top = 1e9f;
    poly.y_bottom = -1e9f;
    for (int i = 0; i < count; i++) {
        Vertex& v = buf[cur][i];
        float w = v.clip[3] > 0 ? float(v.clip[3]) : 1.0f;
        v.x = (float(v.clip[0]) + w) * vw / (2 * w) + float(vp.x1 + margin);
        v.y = 192.0f - ((float(v.clip[1]) + w) * vh / (2 * w) + float(vp.y1));
        v.z = float(v.clip[2]) / w;
        v.w = w;
        poly.vert[i] = v;
        poly.y_top = std::min(poly.y_top, v.y);
        poly.y_bottom = std::max(poly.y_bottom, v.y);
    }
    return true;
}

// Photo mode (photo_camera.h): while armed, each polygon is also kept as it came, before
// culling and clipping, with the projection it was made with, so that the last frame can be drawn
// again from another point of view. Off (and free) the rest of the time.
struct PhotoPoly {
    Vertex vert[4];
    uint8_t count = 0;
    uint8_t piece = 0;
    uint16_t proj = 0;  // index in the frame's projections
    uint16_t host_tex = 0;
    uint32_t attr = 0, teximage = 0, palette = 0;
    Viewport vp{};
};
struct PhotoFrame {
    std::vector<PhotoPoly> polys;
    std::vector<std::array<int32_t, 16>> projs;
    int margin = 0;
    bool w_depth = false, manual = false;
};
bool g_photo_armed = false;
PhotoFrame g_photo_building, g_photo_frozen;
uint64_t g_photo_generation = 0;  // frames frozen since the start
std::vector<uint32_t> g_photo_of;  // its polygon each one of gx.building came from, one past it; 0: not kept

void photo_record(const Vertex* verts, int n, uint32_t attr, uint32_t teximage, uint32_t palette, uint8_t piece) {
    if (!g_photo_armed || n > 4) return;
    PhotoFrame& f = g_photo_building;
    if (f.projs.empty() || std::memcmp(f.projs.back().data(), gx.proj, sizeof(Mat4)) != 0) {
        size_t found = f.projs.size();
        for (size_t i = 0; i < f.projs.size(); i++) {
            if (std::memcmp(f.projs[i].data(), gx.proj, sizeof(Mat4)) == 0) found = i;
        }
        if (found == f.projs.size()) {
            if (f.projs.size() >= 0xFFFF) return;
            std::array<int32_t, 16> m;
            std::memcpy(m.data(), gx.proj, sizeof(Mat4));
            f.projs.push_back(m);
        } else {
            std::swap(f.projs[found], f.projs.back());  // the one in use comes last (a cheap lookup)
            for (PhotoPoly& p : f.polys) {
                if (p.proj == found) p.proj = uint16_t(f.projs.size() - 1);
                else if (p.proj == f.projs.size() - 1) p.proj = uint16_t(found);
            }
        }
    }
    PhotoPoly& p = f.polys.emplace_back();
    std::copy(verts, verts + n, p.vert);
    p.count = uint8_t(n);
    p.piece = piece;
    p.proj = uint16_t(f.projs.size() - 1);
    p.attr = attr;
    p.teximage = teximage;
    p.palette = palette;
    p.vp = {gx.vp_x1, gx.vp_y1, gx.vp_x2, gx.vp_y2};
}

bool tween_enabled();
between::Frame g_between_new;             // the 3D frame the game is sending (frame_between.h)
std::vector<uint32_t> g_between_of;       // its polygon each one of gx.building came from

void between_record(const Vertex* verts, int n, uint32_t attr, uint32_t teximage, uint32_t palette, uint8_t piece) {
    if (!tween_enabled()) return;
    between::Frame& f = g_between_new;
    if (!f.open) f.begin(gx.proj);
    f.open = true;
    f.objects.back().count++;
    between::Poly& p = f.polys.emplace_back();
    p.first = uint32_t(f.verts.size());
    p.count = uint8_t(n);
    p.attr = attr;
    p.teximage = teximage;
    p.palette = palette;
    p.piece = piece;
    p.vp[0] = gx.vp_x1, p.vp[1] = gx.vp_y1, p.vp[2] = gx.vp_x2, p.vp[3] = gx.vp_y2;
    for (int i = 0; i < n; i++) {
        between::Vertex& v = f.verts.emplace_back();
        std::copy(verts[i].clip, verts[i].clip + 4, v.clip);
        std::copy(verts[i].rgb, verts[i].rgb + 3, v.rgb);
        v.u = verts[i].u;
        v.v = verts[i].v;
    }
}

bool asked_for(const char* name) {
    const char* value = std::getenv(name);
    return value && *value == '1';
}

// Rounder models (smooth_models.h): the polygons as they came, kept beside the list the game can read back.
bool g_smooth_models = asked_for("NTR_SMOOTH_MODELS");
bool g_soft_corners = asked_for("NTR_SOFT_CORNERS");  // scene_light.h
bool g_corners_economy = [] {
    if (const char *v = std::getenv("NTR_SOFT_CORNERS_PROFILE")) {
        if (std::strcmp(v, "performance") == 0) return true;
        if (std::strcmp(v, "quality") == 0) return false;
    }
#ifdef __ANDROID__
    return true;
#else
    return false;
#endif
}();

sky::Look g_sky_look;       // sky.h; nothing: off
bool g_sky_match = false;
bool g_sky_ready = false;   // something of it may come at any moment
bool sky_on() { return g_sky_look.any(); }
bool keeps_corners() { return g_smooth_models || g_soft_corners || sky_on() || g_sky_ready; }
struct Rounding {
    smooth::Frame frame;
    std::vector<uint32_t> of;  // for each polygon of the list, one past the one of `frame` it came from; 0: not kept
    void clear() { frame.clear(), of.clear(); }
    bool sound() const {  // what a savestate brought back
        return std::all_of(frame.polys.begin(), frame.polys.end(), [&](const smooth::Poly& p) {
                   return p.count <= 4 && p.first <= frame.corners.size() && p.count <= frame.corners.size() - p.first && p.proj < frame.projs.size();
               }) && std::all_of(of.begin(), of.end(), [&](uint32_t at) { return at <= frame.polys.size(); });
    }
    void add(const Vertex* verts, int n, uint32_t attr, uint32_t teximage, uint32_t palette, const int32_t* vp, const int32_t* proj);
};
Rounding g_round_building, g_round_frozen, g_round_front;  // of gx.building, of gx.frozen, of g_front_list (and g_light_list)

void Rounding::add(const Vertex* verts, int n, uint32_t attr, uint32_t teximage, uint32_t palette, const int32_t* vp, const int32_t* proj) {
    size_t at = frame.projs.size();  // very few of them, the last one most often
    while (at && !std::equal(proj, proj + 16, frame.projs[at - 1].begin())) at--;
    if (!at) std::copy(proj, proj + 16, frame.projs.emplace_back().begin()), at = frame.projs.size();
    smooth::Poly& p = frame.polys.emplace_back();
    p.first = uint32_t(frame.corners.size());
    p.count = uint8_t(n);
    p.proj = uint32_t(at - 1);
    p.attr = attr, p.teximage = teximage, p.palette = palette;
    std::copy(vp, vp + 4, p.vp);
    for (int i = 0; i < n; i++) {
        smooth::Corner& c = frame.corners.emplace_back();
        std::copy(verts[i].clip, verts[i].clip + 4, c.clip);
        std::copy(verts[i].rgb, verts[i].rgb + 3, c.rgb);
        c.u = verts[i].u, c.v = verts[i].v;
    }
}

Gpu3dPieces g_pieces = nullptr;  // gpu3d_set_pieces
Gpu3dSwapHook g_swap_hook = nullptr;  // gpu3d_set_swap_hook
Mat4 g_scene_proj{};  // the last perspective the game drew through, for what the hook adds to its place

void emit_polygon_as(const Vertex* verts, int n, uint32_t attr, uint32_t teximage, uint32_t palette, bool of_host = false) {
    if (gx.building.empty()) g_building_margin = g_margin_wanted;
    const int margin = g_building_margin;
    const size_t max_polys = of_host ? kMostPolygons : margin > 0 ? kMaxPolygonsWide : kMaxPolygons;
    if (gx.building.size() >= max_polys) return;
    const uint8_t piece = g_pieces ? g_pieces(teximage) : uint8_t(0);
    if (g_swap_hook && !of_host && (gx.proj[3] || gx.proj[7] || gx.proj[11])) std::memcpy(g_scene_proj, gx.proj, sizeof(Mat4));
    photo_record(verts, n, attr, teximage, palette, piece);
    between_record(verts, n, attr, teximage, palette, piece);
    if (keeps_corners()) {
        const int32_t vp[4] = {gx.vp_x1, gx.vp_y1, gx.vp_x2, gx.vp_y2};
        g_round_building.add(verts, n, attr, teximage, palette, vp, gx.proj);
    }
    Dropped why = Dropped::Culled;
    if (!clip_and_project(gx.building, verts, n, attr, teximage, palette, {gx.vp_x1, gx.vp_y1, gx.vp_x2, gx.vp_y2}, margin,
                          why)) {
        if (why == Dropped::Culled) gx.n_culled++;
        if (why == Dropped::Clipped) gx.n_clipped++;
        return;
    }
    gx.building.back().piece = piece;
    g_between_of.resize(gx.building.size());
    g_between_of.back() = uint32_t(g_between_new.polys.size());  // one past it; 0: not kept
    if (g_photo_armed) g_photo_of.resize(gx.building.size()), g_photo_of.back() = uint32_t(g_photo_building.polys.size());
    if (keeps_corners()) {
        g_round_building.of.resize(gx.building.size());  // the same way
        g_round_building.of.back() = uint32_t(g_round_building.frame.polys.size());
    }
    gx.vertex_total += gx.building.back().count;
}

void emit_polygon(const Vertex* verts, int n) { emit_polygon_as(verts, n, gx.attr, gx.teximage, gx.palette); }

// Texture coordinate generation mode 3: from the vertex position.
void texcoord_from_position(const int32_t* p) {
    if ((gx.teximage >> 30) != 3) return;
    const int32_t* m = gx.texm;
    int64_t s = int64_t(p[0]) * m[0] + int64_t(p[1]) * m[4] + int64_t(p[2]) * m[8];
    int64_t t = int64_t(p[0]) * m[1] + int64_t(p[1]) * m[5] + int64_t(p[2]) * m[9];
    gx.u = float((s >> 24) + gx.raw_u) / 16.0f;
    gx.v = float((t >> 24) + gx.raw_v) / 16.0f;
}

void push_vertex() {
    const int active_margin = gx.building.empty() ? g_margin_wanted : g_building_margin;
    const uint32_t max_verts = active_margin > 0 ? kMaxVerticesWide : kMaxVertices;
    if (!gx.in_list || gx.vertex_total >= max_verts) return;
    gx.n_vertices++;
    texcoord_from_position(gx.position);
    const int32_t in[4] = {gx.position[0], gx.position[1], gx.position[2], 0x1000};
    Vertex& v = gx.pending.emplace_back();
    mat4_apply(in, clip_matrix(), v.clip);
    std::copy(gx.rgb, gx.rgb + 3, v.rgb);
    v.u = gx.u;
    v.v = gx.v;

    std::vector<Vertex>& q = gx.pending;
    switch (gx.prim_type) {
        case 0:  // separate triangles
        case 1:  // separate quads
            if (q.size() == (gx.prim_type == 0 ? 3u : 4u)) {
                emit_polygon(q.data(), int(q.size()));
                q.clear();
            }
            break;
        case 2:  // triangle strip: every other triangle is wound the other way
            if (q.size() == 3) {
                if (gx.strip_emitted & 1) {
                    const Vertex flipped[3] = {q[1], q[0], q[2]};
                    emit_polygon(flipped, 3);
                } else {
                    emit_polygon(q.data(), 3);
                }
                gx.strip_emitted++;
                q.erase(q.begin());
            }
            break;
        default:  // quad strip: vertices 0 1 3 2 make the quad
            if (q.size() == 4) {
                const Vertex quad[4] = {q[0], q[1], q[3], q[2]};
                emit_polygon(quad, 4);
                q.erase(q.begin(), q.begin() + 2);
            }
            break;
    }
}

// BOX_TEST: the box is visible unless all eight corners are beyond the same plane.
// In widescreen on a full-width viewport, the left and right X planes widen by the same ratio
// as polygon clipping ((256 + 2 * margin) / 256) so GX BOX_TEST-based culling keeps objects in
// the widened side margins; Y, Z, 4:3 mode and sub-viewports keep exact DS planes.
void cmd_box_test(const uint32_t* args) {
    const int32_t origin[3] = {field16(args[0], 0), field16(args[0], 1), field16(args[1], 0)};
    const int32_t size[3] = {field16(args[1], 1), field16(args[2], 0), field16(args[2], 1)};
    const int32_t* m = clip_matrix();
    int32_t corner[8][4];
    for (int i = 0; i < 8; i++) {
        int32_t p[4];
        for (int a = 0; a < 3; a++) p[a] = origin[a] + ((i >> a) & 1 ? size[a] : 0);
        p[3] = 0x1000;
        mat4_apply(p, m, corner[i]);
    }
    const int margin = gx.building.empty() ? g_margin_wanted : g_building_margin;
    const bool visible = widescreen_box_in_frustum(corner, margin, gx.vp_x1, gx.vp_x2);
    gx.n_box_tests++;
    if (visible && widescreen_viewport(margin, gx.vp_x1, gx.vp_x2) &&
        !widescreen_box_in_frustum(corner, 0, gx.vp_x1, gx.vp_x2)) {
        gx.n_box_wide_kept++;
    }
    gx.box_visible = visible;
}

// ============================================================================================
// Command execution
// ============================================================================================

void execute(uint32_t id, const uint32_t* args);
void tween_swap(bool manual, bool w_depth);

// The order the hardware draws in: opaque polygons first, then translucent ones, each group by
// bottom screen line and then top line, ties in submission order; translucent polygons keep
// their submission order when the game asks for manual sorting. The order matters for the
// 2D-style menus drawn in 3D: digits drawn on a panel at the same depth only show because they
// end higher on screen and so come first.
void sort_into(std::vector<Polygon>& from, bool manual, std::vector<Polygon>& to, std::vector<uint32_t>* of = nullptr) {
    std::vector<std::pair<uint32_t, uint32_t>> order(from.size());  // sort key, index
    for (size_t i = 0; i < from.size(); i++) {
        const Polygon& p = from[i];
        uint32_t key = p.translucent ? 1u << 16 : 0;
        if (!(p.translucent && manual)) {
            const int bottom = std::clamp(int(std::floor(p.y_bottom)), 0, 191);
            const int top = std::clamp(int(std::floor(p.y_top)), 0, 191);
            key |= uint32_t(bottom << 8 | top);
        }
        order[i] = {key, uint32_t(i)};
    }
    std::sort(order.begin(), order.end());  // the index breaks ties: a stable order
    to.clear();
    to.reserve(from.size());
    for (const auto& entry : order) to.push_back(from[entry.second]);
    if (of) {
        of->resize(from.size());
        std::vector<uint32_t> sorted;
        sorted.reserve(from.size());
        for (const auto& entry : order) sorted.push_back((*of)[entry.second]);
        of->swap(sorted);
    }
    from.clear();
}

void cmd_swap_buffers(uint32_t arg) {
    // Extra polygons of the host (online remote players) join the list before it is frozen.
    if (g_swap_hook && !gx.building.empty()) g_swap_hook();
    gx.render_due = true;
    if (gx.building.empty()) g_building_margin = g_margin_wanted;
    g_frozen_margin = g_building_margin;
    for (Polygon& p : gx.building) p.w_depth = arg & 2;
    static const bool log = std::getenv("NTR_LOG_3D");
    if (log && gx.n_swaps++ % 60 == 0) {
        NTR_LOG("[3d] swap: %zu polygons drawn, %u vertices, %u culled, %u clipped away; DISP3DCNT %04X\n",
                gx.building.size(), gx.n_vertices, gx.n_culled, gx.n_clipped, reg16(0x60));
        if (gx.n_box_tests) {
            NTR_LOG("[3d] box tests: %u (%u kept by widescreen)\n", gx.n_box_tests, gx.n_box_wide_kept);
        }
        if (gx.n_sprite_culls) {
            NTR_LOG("[3d] sprite culls: %u (%u kept by widescreen)\n", gx.n_sprite_culls, gx.n_sprite_wide_kept);
        }
        NTR_LOG("[3d] commands:");
        for (uint32_t id = 0; id < 256; id++) {
            if (gx.n_by_command[id]) NTR_LOG(" %02X:%u", id, gx.n_by_command[id]);
        }
        NTR_LOG("\n");
    }
    gx.n_vertices = gx.n_culled = gx.n_clipped = 0;
    gx.n_box_tests = gx.n_box_wide_kept = 0;
    gx.n_sprite_culls = gx.n_sprite_wide_kept = 0;
    std::fill(std::begin(gx.n_by_command), std::end(gx.n_by_command), 0u);
    if (g_photo_armed) {
        if (!g_photo_building.polys.empty()) {
            g_photo_building.margin = g_frozen_margin;
            g_photo_building.w_depth = arg & 2;
            g_photo_building.manual = arg & 1;
            std::swap(g_photo_frozen, g_photo_building);
            g_photo_generation++;
        }
        g_photo_building.polys.clear();
        g_photo_building.projs.clear();
    }
    if (keeps_corners()) {
        sort_into(gx.building, arg & 1, gx.frozen, &g_round_building.of);
        std::swap(g_round_frozen, g_round_building);
        g_round_building.clear();
    } else {
        sort_into(gx.building, arg & 1, gx.frozen);
    }
    g_building_margin = g_margin_wanted;
    gx.vertex_total = 0;
    if (tween_enabled()) tween_swap(arg & 1, arg & 2);
}

void set_position(int32_t x, int32_t y, int32_t z) {
    gx.position[0] = x;
    gx.position[1] = y;
    gx.position[2] = z;
}

void execute(uint32_t id, const uint32_t* args) {
    const uint32_t a = args[0];
    switch (id) {
        // Matrices.
        case 0x10: gx.matrix_mode = a & 3; break;
        case 0x11: cmd_push(); break;
        case 0x12: cmd_pop(a); break;
        case 0x13: cmd_store(a); break;
        case 0x14: cmd_restore(a); break;
        case 0x15: for_selected([](int32_t* m) { mat4_identity(m); }); break;
        case 0x16: cmd_load(args, 4, 4); break;
        case 0x17: cmd_load(args, 4, 3); break;
        case 0x18: cmd_mult(args, 4, 4); break;
        case 0x19: cmd_mult(args, 4, 3); break;
        case 0x1A: cmd_mult(args, 3, 3); break;
        case 0x1B: cmd_scale(args); break;
        case 0x1C: cmd_translate(args); break;

        // Vertex attributes.
        case 0x20: unpack_rgb555(a, gx.rgb); break;
        case 0x21: {  // NORMAL
            for (int i = 0; i < 3; i++) gx.normal[i] = field10(a, i);
            if ((gx.teximage >> 30) == 2) {  // texture coordinates from the normal
                const int32_t* m = gx.texm;
                const int32_t n[3] = {gx.normal[0] << 3, gx.normal[1] << 3, gx.normal[2] << 3};  // 1.12
                int64_t s = int64_t(n[0]) * m[0] + int64_t(n[1]) * m[4] + int64_t(n[2]) * m[8];
                int64_t t = int64_t(n[0]) * m[1] + int64_t(n[1]) * m[5] + int64_t(n[2]) * m[9];
                gx.u = float((s >> 21) + gx.raw_u) / 16.0f;
                gx.v = float((t >> 21) + gx.raw_v) / 16.0f;
            }
            light_vertex();
            break;
        }
        case 0x22: {  // TEXCOORD
            gx.raw_u = field16(a, 0);
            gx.raw_v = field16(a, 1);
            if ((gx.teximage >> 30) == 1) {  // through the texture matrix
                const int32_t* m = gx.texm;
                int64_t s = int64_t(gx.raw_u) * m[0] + int64_t(gx.raw_v) * m[4] + m[8] + m[12];
                int64_t t = int64_t(gx.raw_u) * m[1] + int64_t(gx.raw_v) * m[5] + m[9] + m[13];
                gx.u = float(s >> 12) / 16.0f;
                gx.v = float(t >> 12) / 16.0f;
            } else {
                gx.u = float(gx.raw_u) / 16.0f;
                gx.v = float(gx.raw_v) / 16.0f;
            }
            break;
        }

        // Vertices.
        case 0x23: set_position(field16(a, 0), field16(a, 1), field16(args[1], 0)); push_vertex(); break;
        case 0x24: set_position(field10(a, 0) << 6, field10(a, 1) << 6, field10(a, 2) << 6); push_vertex(); break;
        case 0x25: set_position(field16(a, 0), field16(a, 1), gx.position[2]); push_vertex(); break;
        case 0x26: set_position(field16(a, 0), gx.position[1], field16(a, 1)); push_vertex(); break;
        case 0x27: set_position(gx.position[0], field16(a, 0), field16(a, 1)); push_vertex(); break;
        case 0x28:  // VTX_DIFF
            for (int i = 0; i < 3; i++) gx.position[i] = int16_t(gx.position[i] + field10(a, i));
            push_vertex();
            break;

        // Polygon and material state.
        case 0x29: gx.attr_written = a; break;
        case 0x2A: gx.teximage = a; break;
        case 0x2B: gx.palette = a & 0x1FFF; break;
        case 0x30:  // DIF_AMB
            unpack_rgb555(a, gx.diffuse);
            unpack_rgb555(a >> 16, gx.ambient);
            if (a & 0x8000) std::copy(gx.diffuse, gx.diffuse + 3, gx.rgb);
            break;
        case 0x31:  // SPE_EMI
            unpack_rgb555(a, gx.specular);
            unpack_rgb555(a >> 16, gx.emission);
            gx.use_shine_table = a & 0x8000;
            break;
        case 0x32: {  // LIGHT_VECTOR, rotated by the directional matrix at once
            const int32_t d[3] = {field10(a, 0), field10(a, 1), field10(a, 2)};
            rotate_by_dir(gx.lights[a >> 30].dir, d);
            break;
        }
        case 0x33: unpack_rgb555(a, gx.lights[a >> 30].rgb); break;
        case 0x34:
            for (int i = 0; i < 128; i++) gx.shine_table[i] = uint8_t(args[i / 4] >> (8 * (i % 4)));
            break;

        // Lists.
        case 0x40:  // BEGIN_VTXS
            gx.in_list = true;
            gx.prim_type = a & 3;
            gx.pending.clear();
            gx.strip_emitted = 0;
            gx.attr = gx.attr_written;
            g_between_new.open = false;
            break;
        case 0x41:  // END_VTXS
            gx.in_list = false;
            gx.pending.clear();
            break;
        case 0x50: cmd_swap_buffers(a); break;
        case 0x60:  // VIEWPORT
            gx.vp_x1 = a & 0xFF;
            gx.vp_y1 = (a >> 8) & 0xFF;
            gx.vp_x2 = (a >> 16) & 0xFF;
            gx.vp_y2 = (a >> 24) & 0xFF;
            break;

        // Tests.
        case 0x70: cmd_box_test(args); break;
        case 0x71: {  // POS_TEST (also sets the current position)
            set_position(field16(a, 0), field16(a, 1), field16(args[1], 0));
            const int32_t v[4] = {gx.position[0], gx.position[1], gx.position[2], 0x1000};
            mat4_apply(v, clip_matrix(), gx.pos_out);
            break;
        }
        case 0x72: {  // VEC_TEST
            const int32_t n[3] = {field10(a, 0), field10(a, 1), field10(a, 2)};
            for (int c = 0; c < 3; c++) {
                int64_t acc = 0;
                for (int r = 0; r < 3; r++) acc += int64_t(n[r] << 3) * gx.dir[r * 4 + c];
                gx.vec_out[c] = int16_t(sign_extend(uint32_t(acc >> 12), 16));
            }
            break;
        }
        default:
            break;
    }
}

// ============================================================================================
// In-between frames (NTR_INTERPOLATE, video.interpolate_3d)
// ============================================================================================
// The games send a 3D frame every other DS frame, 30 a second. The polygons of the last ones are
// kept as they came (frame_between.h says how the objects of two frames are recognized), and
// the pictures shown until the next 3D frame are drawn between the previous one and the last:
//   - on a 60 Hz display, one picture halfway, then the last frame itself. The halfway one is drawn
//     at SWAP_BUFFERS: the DS frame the swap falls in draws no other 3D;
//   - on a faster display, one per refresh (host.cpp, SmoothClock: gpu3d_set_between_step and
//     gpu3d_show_between).
// Only the host's large picture (scale > 1) shows them: the native copy read by the 2D engine and
// display capture is always the game's own frame, at once.
struct Tween {
    between::Frame frames[3];  // the pair being shown, and the next one between its swap and its first line
    between::Plan plan, next_plan;
    between::Planner planner;
    int from = 0, to = 1, next = 2;
    bool has_to = false;     // frames[to] is on screen
    bool pending = false;    // frames[next] is frozen, for the next frame start
    uint64_t clock = 0;      // DS frames started
    uint64_t since = 0;      // the one frames[to] is first shown at
    int span = 0;            // DS frames the pair takes: as long as frames[from] was shown; 0: nothing in between
    double step = 1;         // one display refresh, in DS frames
    double offset = 0, next_offset = 0;  // when the first picture of this DS frame, and of the next, is shown
    bool compared = false;   // g_tween_frame holds it too, not only the backend (NTR_GPU_COMPARE)
    double drawn_at = -1;    // how far on the way the picture in g_tween_frame is (-1: none of this pair)
    uint64_t drawn_textures = 0, drawn_palettes = 0;  // the VRAM it was drawn with
    std::vector<Polygon> list, sorted;
    Rounding rounding;  // of `list`, then of `sorted`
    uint64_t made = 0, rendered = 0, skipped = 0, partial = 0;  // partial: made with objects that came or went
    uint64_t paused = 0;     // not made: the machine is too slow for them (tween_paused)
    ExtraFramesGuard guard;  // tween_paused: pauses with backoff until the shown frames are cheap again
    unsigned slow_logs = 0;
};
Tween g_tween;

int g_scale_wanted = 1;        // gpu3d_set_scale
bool g_tween_setting = false;  // video.interpolate_3d

bool tween_enabled() {
    if (g_scale_wanted <= 1) return false;  // in-between frames are only shown above native scale
    static const char* forced = std::getenv("NTR_INTERPOLATE");
    if (forced && forced[0]) return forced[0] == '1';
    return g_tween_setting;
}

void tween_restart() {
    Tween& tw = g_tween;
    tw.has_to = tw.pending = false;
    tw.span = 0;
    tw.drawn_at = -1;
    tw.plan.usable = tw.next_plan.usable = false;
    tw.planner.restart();
    g_between_new.clear();
}

// Overloaded, the in-between frames go first. They draw a second full-size 3D frame every
// two frames (interpolate_3d doubles the 3D work at 3D x4), and when the shown frames take most
// of a frame's time the pacer keeps the game at speed by skipping pictures (light frames,
// frame_pacer.h): an in-between frame then costs as much as a real one, is often never shown
// (the next frame is light, at native size), and leaves fewer real pictures. Paused above 90 %
// of a frame, as the pacer's overload, with exponential backoff (10 s up to 300 s) until the
// shown frames are under 60 % (no back and forth); also on a light frame or in fast forward,
// whose 3D is native and shows no in-between frame.
bool tween_paused() {
    Tween& tw = g_tween;
    const double load = host_frame_load();
    const bool was = tw.guard.paused();
    const bool slow = tw.guard.update(SDL_GetTicksNS(), load);
    if (slow != was && tw.slow_logs < 10) {
        tw.slow_logs++;
        if (slow)
            NTR_LOG("[3d] frames in between paused for %llu s: the shown frames take %.0f %% of a frame\n",
                    (unsigned long long)(tw.guard.rest_ns() / 1000000000ull), load * 100);
        else
            NTR_LOG("[3d] frames in between resumed: the shown frames take %.0f %% of a frame\n", load * 100);
    }
    return slow || host_light_frame() || host_fast_forward();
}

// A 3D frame shown longer than this was a still picture: the next one is not on its way from it.
constexpr int kLongestSpan = 4;

// How far on the way the picture shown `offset` into the DS frame is.
double tween_progress(uint64_t since, uint64_t clock, double offset, int span) {
    return between::progress(double(clock) - double(since) + offset, g_tween.step, span);
}

bool render_tween(const between::Frame& from, const between::Frame& to, const between::Plan& plan, double at);
bool tween_shown();

// Called at SWAP_BUFFERS (after the real list is frozen).
void tween_swap(bool manual, bool w_depth) {
    Tween& tw = g_tween;
    between::Frame& f = tw.frames[tw.next];
    std::swap(f, g_between_new);
    g_between_new.clear();
    f.margin = g_frozen_margin;
    f.manual = manual;
    f.w_depth = w_depth;
    tw.pending = true;
    tw.next_plan.usable = false;
    const int span = int(std::min<uint64_t>(tw.clock + 1 - tw.since, 1000));
    if (tween_paused()) {
        tw.paused++;
        tw.planner.forget();
    } else if (f.objects.empty() && tw.frames[tw.to].objects.empty()) {  // no 3D at all
        tw.planner.forget();
    } else if (tw.has_to && span >= 1 && span <= kLongestSpan) {
        tw.planner.plan(tw.frames[tw.to], f, tw.next_plan);
        if (!tw.next_plan.usable) {
            tw.skipped++;
        } else {
            tw.made++;
            tw.partial += tw.next_plan.stayed || tw.next_plan.scenery || tw.next_plan.shifted;
            const double at = tween_progress(tw.clock + 1, tw.clock + 1, tw.next_offset, span);
            // Not while the picture of the pair on screen is still to be shown (this DS frame's come at its end).
            if (at < 1 && tw.step == 1 && !tween_shown()) {
                const uint64_t start = SDL_GetTicksNS();
                render_tween(tw.frames[tw.to], f, tw.next_plan, at);
                gpu_add_scaled_work(SDL_GetTicksNS() - start, false);
            }
        }
    } else {
        tw.skipped++;
        tw.planner.forget();
    }
    if ((tw.made + tw.skipped + tw.paused) % 600 == 1) {
        NTR_LOG("[3d] frames in between: %llu made (%llu with objects that came or went), %llu skipped (another scene, a camera cut), "
                "%llu paused (too slow)\n",
                (unsigned long long)tw.made, (unsigned long long)tw.partial, (unsigned long long)tw.skipped,
                (unsigned long long)tw.paused);
    }
}

// ============================================================================================
// FIFO and command ports
// ============================================================================================

void run_command(uint32_t id, std::vector<uint32_t>& args) {
    gx.n_by_command[id & 255]++;
    args.resize(std::max<size_t>(args.size(), 32));  // a command may read up to 32 words
    execute(id, args.data());
    args.clear();
}

// Runs the front packed commands while their parameters are all there.
void fifo_drain() {
    for (; gx.fifo_ids_left > 0; gx.fifo_ids_left--, gx.fifo_ids >>= 8) {
        const uint32_t id = gx.fifo_ids & 0xFF;
        if (arg_count(id) > int(gx.fifo_args.size())) return;
        run_command(id, gx.fifo_args);
    }
}

void fifo_push(uint32_t word) {
    if (gx.fifo_ids_left > 0) {  // a parameter
        gx.fifo_args.push_back(word);
        fifo_drain();
        return;
    }
    if (word == 0) return;  // a packed word of NOPs
    gx.fifo_ids = word;
    gx.fifo_ids_left = 4;
    while (gx.fifo_ids_left > 0 && (word >> (8 * (gx.fifo_ids_left - 1)) & 0xFF) == 0) gx.fifo_ids_left--;
    fifo_drain();
}

void port_push(uint32_t id, uint32_t word) {
    const int n = arg_count(id);
    if (n == 0) {
        std::vector<uint32_t> none;
        run_command(id, none);
        return;
    }
    if (gx.port_id != id) {
        gx.port_id = id;
        gx.port_args.clear();
    }
    gx.port_args.push_back(word);
    if (int(gx.port_args.size()) >= n) {
        run_command(id, gx.port_args);
        gx.port_id = 0;
    }
}

// ============================================================================================
// Render targets
// ============================================================================================

int g_scale = 1;         // of the frame being rendered (native while fast-forwarding)
int g_scale_shown = 1;   // of the frame on screen
int g_width = kScreenWidth, g_height = kScreenHeight;  // render size: native size times g_scale
int g_margin = 0;        // widescreen columns on each side of the frame being rendered (native)
int g_margin_shown = 0;  // of the frame on screen

template <class T>
void assign_fit(std::vector<T>& v, size_t n, const T& val, bool allow_shrink) {
    if (allow_shrink && v.capacity() > n) {
        std::vector<T>(n, val).swap(v);
    } else {
        v.assign(n, val);
    }
}

struct Frame {
    std::vector<uint16_t> color;  // BGR555
    std::vector<uint8_t> alpha;   // 0-31
    std::vector<uint8_t> sprite;  // 1 where the top polygon is drawn like a 2D sprite (not in savestates)
    void reset(size_t n, bool allow_shrink = false) {
        assign_fit(color, n, uint16_t(0), allow_shrink);
        assign_fit(alpha, n, uint8_t(0), allow_shrink);
        assign_fit(sprite, n, uint8_t(0), allow_shrink);
    }
    size_t capacity_bytes() const {
        return color.capacity() * sizeof(uint16_t) + alpha.capacity() + sprite.capacity();
    }
};
Frame g_back, g_front;    // render size
Frame g_tween_frame;      // the in-between frame, render size
bool g_tween_shown = false;
int g_tween_scale = 0;    // of g_tween_frame
bool g_front_compared = false;  // with a backend: the processor drew the frame on screen too (NTR_GPU_COMPARE)
int g_tween_margin = 0;
Frame g_native;           // g_front sampled at 256x192, for the 2D engine and display capture
Frame g_spare;            // the other size, while light frames alternate with enlarged ones
// A light frame drew the 3D at native size (render_frame): its list is kept, so that the next
// frame, if shown without a new 3D frame (the game draws its 3D at 30 frames/s), draws it again
// enlarged (redraw_light_front) instead of showing the native picture, which made the 3D blink
// between sharp and coarse (the picture "trembled") whenever the pacer skipped pictures.
std::vector<Polygon> g_light_list;
bool g_light_front = false;
// The list g_front was drawn from, and its margin. Rewind states keep it instead of the enlarged
// picture, and draw it again when loaded (gpu3d_state). Not valid before the first render and
// after a savestate file is loaded (those frames come whole).
std::vector<Polygon> g_front_list;
int g_front_list_margin = 0;
bool g_page_shown = false;  // a page of 2D hides the whole 4:3 part of it (page_over_scene)
bool g_menu_only = false;       // that 2D is there, and reaches neither side
bool g_nothing_beside = false;  // it has 2D only (nothing_beside)
bool g_front_list_valid = false;

// Per-pixel attributes, kept in separate planes: above native size the buffers exceed the
// caches and the clear and post-processing passes are memory-bound. Those passes only scan the
// flags; the coverage plane is only read where kAntialias is set, so it never needs clearing.
enum : uint16_t {
    kIdMask = 63,         // ID of the topmost opaque polygon (translucent ones leave it)
    kOpaque = 1 << 6,     // drawn by an opaque polygon (source of edge marking)
    kAntialias = 1 << 7,  // opaque pixel only partly covered by its polygon
    kFog = 1 << 8,
    kTranslucent = 1 << 9,
    kBorder = 1 << 11,    // opaque pixel within one DS pixel of a side of its polygon
    kShadowMask = 1 << 10,
    kGlow = 1 << 12,      // the light of a glow is over the opaque pixel (only with the sky)
    kWindow = 1 << 13,    // the opaque pixel is of a window (only with the sky)
};
struct Coverage {
    uint16_t under_color;  // what the top opaque pixel was drawn over
    uint8_t under_alpha;
    uint8_t amount;  // 0-31 share of the pixel the polygon covers
    uint32_t under_depth : 24;
    uint32_t under_id : 8;  // of the translucent polygon drawn last on it, plus one; 0: none
};
std::vector<uint32_t> g_depth;
std::vector<uint16_t> g_flags;
std::vector<Coverage> g_coverage;
std::vector<uint32_t> g_tween_depth;     // of the pictures in between, so that g_depth stays the game's frame's
std::vector<uint8_t> g_translucent_id;  // only read where kTranslucent is set
// The planes of the other size (fit_buffers).
std::vector<uint32_t> g_spare_depth;
std::vector<uint16_t> g_spare_flags;
std::vector<Coverage> g_spare_coverage;
std::vector<uint8_t> g_spare_translucent_id;

bool frame_has_size(const Frame& f, size_t n) { return f.color.size() == n && f.alpha.size() == n && f.sprite.size() == n; }

// The front frame keeps its size until the next swap, so a scale change never blanks it. After
// a swap the back frame may have another size (the two trade places).
// Light frames (host_light_frame) and fast forward render at native size between enlarged
// frames: the buffers of the other size are kept aside and swapped back in, instead of being
// allocated and cleared again (at 3D resolution 10, about 100 MB each time). When rendering at
// the requested resolution/margin, excess capacity from a previously higher setting is released.
void fit_buffers() {
    g_width = (kScreenWidth + 2 * g_margin) * g_scale;
    g_height = kScreenHeight * g_scale;
    const size_t n = size_t(g_width) * g_height;
    const bool allow_shrink = (g_scale == g_scale_wanted && g_margin == g_margin_wanted);
    // All three: a frame loaded from a savestate has no sprite flags (a 3D frame saved at the same
    // size would otherwise keep the native-size flags of a fresh start, and drawing overran them).
    if (!frame_has_size(g_back, n)) {
        if (!allow_shrink || frame_has_size(g_spare, n)) std::swap(g_back, g_spare);
        if (!frame_has_size(g_back, n)) g_back.reset(n, allow_shrink);
    } else if (allow_shrink && (g_back.color.capacity() > n || g_back.alpha.capacity() > n || g_back.sprite.capacity() > n)) {
        g_back.reset(n, true);
    }
    if (g_depth.size() != n) {
        if (!allow_shrink || g_spare_depth.size() == n) {
            std::swap(g_depth, g_spare_depth);
            std::swap(g_flags, g_spare_flags);
            std::swap(g_coverage, g_spare_coverage);
            std::swap(g_translucent_id, g_spare_translucent_id);
        }
    }
    const bool depth_mismatch = g_depth.size() != n || g_flags.size() != n || g_coverage.size() != n ||
                                g_translucent_id.size() != n;
    const bool depth_oversized =
        allow_shrink && (g_depth.capacity() > n || g_flags.capacity() > n || g_coverage.capacity() > n ||
                         g_translucent_id.capacity() > n);
    if (depth_mismatch || depth_oversized) {
        assign_fit(g_depth, n, uint32_t(0), allow_shrink);
        assign_fit(g_flags, n, uint16_t(0), allow_shrink);
        assign_fit(g_coverage, n, Coverage{}, allow_shrink);
        assign_fit(g_translucent_id, n, uint8_t(0), allow_shrink);
    }
    if (g_native.color.empty()) g_native.reset(size_t(kScreenWidth) * kScreenHeight);
}

// ============================================================================================
// Textures
// ============================================================================================

// Looked up once per render: the views cannot change while a frame is drawn.
const VramView* g_texture_vram = nullptr;
const VramView* g_palette_vram = nullptr;
uint16_t g_toon_table[32];

// What a frame is drawn with beside its polygons: the textures, and the registers of the 3D engine. The
// pictures in between are drawn while the game already prepares the next frame, so they
// are drawn with what was there when the game's own frame was (hold_inputs).
struct HeldInputs {
    std::vector<uint8_t> storage[2];
    VramView view[2];
    uint8_t io[0x400] = {};
    bool valid = false;
};
HeldInputs g_held;
bool g_use_held = false;

uint32_t draw_reg16(uint32_t off) {
    if (!g_use_held) return reg16(off);
    return uint32_t(g_held.io[off] | g_held.io[off + 1] << 8);
}
uint32_t draw_reg32(uint32_t off) { return g_use_held ? draw_reg16(off) | draw_reg16(off + 2) << 16 : reg32(off); }
const uint8_t* draw_io(uint32_t off) { return (g_use_held ? g_held.io : memory().io.data()) + off; }

const VramView& draw_vram(VramArea area) {
    if (g_use_held) return g_held.view[area == VramArea::TexPalette];
    return vram_view(area);
}

void hold_inputs() {
    for (int i = 0; i < 2; i++) {
        const VramView& live = vram_view(i ? VramArea::TexPalette : VramArea::Texture);
        VramView& held = g_held.view[i];
        const bool fresh = !g_held.valid || held.size != live.size || !live.generation;
        if (!fresh && held.generation == live.generation) continue;
        const VramView was = held;
        held = live;
        g_held.storage[i].resize(32 * 0x4000);
        for (int k = 0; k < 32; k++) {
            if (!live.granule[k]) continue;
            held.granule[k] = g_held.storage[i].data() + k * 0x4000;
            if (!fresh && was.granule[k] && live.granule_gen[k] && was.granule_gen[k] == live.granule_gen[k]) continue;
            std::memcpy(held.granule[k], live.granule[k], 0x4000);
        }
    }
    for (uint32_t off = 0; off < 0x400; off += 2) {
        if (off != 0x60 && (off < 0x330 || off >= 0x3C0)) continue;
        const uint32_t v = reg16(off);
        g_held.io[off] = uint8_t(v);
        g_held.io[off + 1] = uint8_t(v >> 8);
    }
    g_held.valid = true;
}

uint8_t vram_tex8(uint32_t off) { return g_texture_vram->read8(off); }
uint16_t vram_tex16(uint32_t off) { return g_texture_vram->read16(off); }
uint16_t vram_pal16(uint32_t off) { return g_palette_vram->read16(off); }

Texel texel_from(uint16_t bgr, uint8_t alpha) {
    return {uint8_t(bgr & 31), uint8_t((bgr >> 5) & 31), uint8_t((bgr >> 10) & 31), alpha};
}

constexpr Texel kClearTexel{0, 0, 0, 0};

int32_t tex_width(uint32_t teximage) { return 8 << ((teximage >> 20) & 7); }
int32_t tex_height(uint32_t teximage) { return 8 << ((teximage >> 23) & 7); }
uint32_t tex_format(uint32_t teximage) { return (teximage >> 26) & 7; }

// Blend of two BGR555 colors, wa:wb out of div, channel by channel (4x4 compressed textures).
uint16_t weigh_colors(uint16_t a, uint16_t b, uint32_t wa, uint32_t wb, uint32_t div) {
    uint16_t out = 0;
    for (int shift = 0; shift < 15; shift += 5) {
        out |= uint16_t(((((a >> shift) & 31) * wa + ((b >> shift) & 31) * wb) / div) << shift);
    }
    return out;
}

// A block of 4x4 texels of a compressed texture: where its codes are, and what says how it takes its colors.
struct CompressedBlock {
    uint32_t word, pal_at, kind;

    CompressedBlock(uint32_t base, uint32_t palette, uint32_t block) : word(base + block * 4) {
        // The block's palette word sits in slot 1: the first half for slot 0, the second for slot 2.
        const uint16_t info = vram_tex16(0x20000 + ((word & 0x1FFFF) >> 1) + ((word >> 17) == 2 ? 0x10000 : 0));
        pal_at = (palette << 4) + (info & 0x3FFF) * 4;
        kind = info >> 14;
    }
    Texel texel(uint32_t code) const {
        auto color = [&](uint32_t k) { return vram_pal16(pal_at + k * 2); };
        switch (kind) {
            case 0:  // three colors, code 3 transparent
                return code == 3 ? kClearTexel : texel_from(color(code), 31);
            case 1:  // two colors and their average, code 3 transparent
                if (code == 3) return kClearTexel;
                return texel_from(code == 2 ? weigh_colors(color(0), color(1), 1, 1, 2) : color(code), 31);
            case 2:  // four colors
                return texel_from(color(code), 31);
            default:  // two colors and two blends of them
                if (code == 2) return texel_from(weigh_colors(color(0), color(1), 5, 3, 8), 31);
                if (code == 3) return texel_from(weigh_colors(color(0), color(1), 3, 5, 8), 31);
                return texel_from(color(code), 31);
        }
    }
};

// The 4x4-compressed texel at (s, t).
Texel compressed_texel(uint32_t base, uint32_t palette, int32_t w, int32_t s, int32_t t) {
    const CompressedBlock block(base, palette, uint32_t((t / 4) * (w / 4) + s / 4));
    return block.texel((vram_tex8(block.word + (t & 3)) >> ((s & 3) * 2)) & 3);
}

// The texel at (s, t), inside the texture, read from VRAM.
Texel read_texel(uint32_t teximage, uint32_t palette, int32_t s, int32_t t) {
    const int32_t w = tex_width(teximage);
    const uint32_t base = (teximage & 0xFFFF) << 3;
    const uint32_t index = uint32_t(t * w + s);
    const bool color0_clear = teximage & (1u << 29);
    // Palette entry k of the paletted formats (4-color palettes are addressed in 8-byte units).
    auto paletted = [&](uint32_t k, uint32_t unit_shift) -> Texel {
        if (k == 0 && color0_clear) return kClearTexel;
        return texel_from(vram_pal16((palette << unit_shift) + k * 2), 31);
    };
    switch (tex_format(teximage)) {
        case 1: {  // A3I5
            const uint8_t b = vram_tex8(base + index);
            const uint8_t a3 = b >> 5;
            return texel_from(vram_pal16((palette << 4) + (b & 31) * 2), uint8_t(a3 * 4 + a3 / 2));
        }
        case 2: return paletted((vram_tex8(base + index / 4) >> ((index & 3) * 2)) & 3, 3);
        case 3: return paletted((vram_tex8(base + index / 2) >> ((index & 1) * 4)) & 15, 4);
        case 4: return paletted(vram_tex8(base + index), 4);
        case 5: return compressed_texel(base, palette, w, s, t);
        case 6: {  // A5I3
            const uint8_t b = vram_tex8(base + index);
            return texel_from(vram_pal16((palette << 4) + (b & 7) * 2), b >> 3);
        }
        case 7: {  // direct color
            const uint16_t c = vram_tex16(base + index * 2);
            return texel_from(c, (c & 0x8000) ? 31 : 0);
        }
        default: return {31, 31, 31, 31};
    }
}

// All of its texels, row after row; the colors of the paletted formats are read once.
void read_texels(uint32_t teximage, uint32_t palette, Texel* out) {
    const uint32_t base = (teximage & 0xFFFF) << 3;
    const uint32_t count = uint32_t(tex_width(teximage) * tex_height(teximage));
    const uint32_t format = tex_format(teximage);
    const int32_t w = tex_width(teximage), h = tex_height(teximage);
    if (format == 5) {
        for (int32_t t = 0; t < h; t += 4) {
            for (int32_t s = 0; s < w; s += 4) {
                const CompressedBlock block(base, palette, uint32_t((t / 4) * (w / 4) + s / 4));
                const Texel table[4] = {block.texel(0), block.texel(1), block.texel(2), block.texel(3)};
                for (int32_t row = 0; row < 4; row++) {
                    const uint32_t codes = vram_tex8(block.word + row);
                    for (int32_t n = 0; n < 4; n++) out[(t + row) * w + s + n] = table[codes >> (n * 2) & 3];
                }
            }
        }
        return;
    }
    if (format < 1 || format > 6) {
        for (int32_t t = 0; t < h; t++) {
            for (int32_t s = 0; s < w; s++) *out++ = read_texel(teximage, palette, s, t);
        }
        return;
    }
    Texel table[256];
    if (format == 1 || format == 6) {  // a byte: the color and its opacity (read_texel)
        const uint32_t color_bits = format == 1 ? 5 : 3;
        for (uint32_t b = 0; b < 256; b++) {
            const uint32_t a = b >> color_bits;
            table[b] = texel_from(vram_pal16((palette << 4) + (b & ((1u << color_bits) - 1)) * 2), uint8_t(format == 1 ? a * 4 + a / 2 : a));
        }
        for (uint32_t i = 0; i < count; i++) out[i] = table[vram_tex8(base + i)];
        return;
    }
    const uint32_t bits = 1u << (format - 1), colors = 1u << bits, each = 8 / bits;  // 2, 4 or 8 bits a texel
    for (uint32_t k = 0; k < colors; k++) table[k] = texel_from(vram_pal16((palette << (format == 2 ? 3 : 4)) + k * 2), 31);
    if (teximage & (1u << 29)) table[0] = kClearTexel;
    for (uint32_t i = 0; i < count; i += each) {
        uint32_t byte = vram_tex8(base + i / each);
        for (uint32_t n = 0; n < each; n++, byte >>= bits) *out++ = table[byte & (colors - 1)];
    }
}

// HD letters in a texture (16- and 256-color formats). For each texel the game drew part of a
// letter into, `tags` holds the letter's tag with its bitmap value there (as in gpu2d.cpp), and
// `subst` the texel each value of the HD letter turns into at that spot (0: what lies under the
// letter, 1: fill, 2/3: outline): the closest texel of the same letter that has that value, or
// kKeepGameTexel (draw the game's texel) when there is none close by.
constexpr uint32_t kTagValueMask = 0xC0, kTagValueShift = 6;
constexpr uint8_t kKeepGameTexel = 0xFF;  // in Texel::a
struct TextureLetters {
    std::vector<uint32_t> tags;
    std::vector<Texel> subst;  // 4 per texel
    // With the letters over the window (text_hd_window): those of the texture, x and y its texel, and the texture without them.
    struct Placed {
        WindowGlyph glyph;
        Texel fill, edge;
    };
    std::vector<Placed> placed;
    std::vector<Texel> bare;
    int bare_shift = 0;  // drawn again larger, as the sprites are (redraw_texture)
    uint64_t bare_serial = 0;
    bool bare_checked = false;
};

// Wraps a texel coordinate: clamped, repeated, or repeated with every other copy mirrored.
GPU3D_INLINE int32_t wrap_coord(int32_t v, int32_t size, bool repeat, bool flip, bool& mirrored) {
    if (!repeat) return std::clamp(v, 0, size - 1);
    if (flip) {
        const int32_t phase = v & (size * 2 - 1);
        mirrored = phase >= size;
        return mirrored ? size * 2 - 1 - phase : phase;
    }
    return v & (size - 1);
}

// Floor of a float that fits an int32_t (std::floor is a library call without SSE4.1).
GPU3D_INLINE int32_t floor_to_int(float f) {
    const int32_t i = int32_t(f);
    return i - (f < float(i));
}

// The texel the polygon shows at texture coordinates (fs, ft), nearest-neighbor.
GPU3D_INLINE Texel sample(const Polygon& p, float fs, float ft) {
    const uint32_t tex = p.teximage;
    const int32_t w = tex_width(tex), h = tex_height(tex);
    const bool repeat_s = tex & (1u << 16), repeat_t = tex & (1u << 17);
    const bool flip_s = tex & (1u << 18), flip_t = tex & (1u << 19);
    bool mirrored_s = false, mirrored_t = false;
    if (p.hd_texels) {  // same wrapping, on the larger picture
        const int k = p.hd_shift;
        const int32_t hw = w << k, hh = h << k;
        const float zoom = float(1 << k);
        const int32_t hs = wrap_coord(floor_to_int(fs * zoom), hw, repeat_s, flip_s, mirrored_s);
        const int32_t ht = wrap_coord(floor_to_int(ft * zoom), hh, repeat_t, flip_t, mirrored_t);
        return p.hd_texels[size_t(ht) * hw + hs];
    }
    const int32_t s0 = floor_to_int(fs), t0 = floor_to_int(ft);
    const int32_t s = wrap_coord(s0, w, repeat_s, flip_s, mirrored_s);
    const int32_t t = wrap_coord(t0, h, repeat_t, flip_t, mirrored_t);
    if (p.letters) {
        const size_t at = size_t(t) * w + s;
        if (const uint32_t tag = p.letters->tags[at]) {
            const float fx = fs - float(s0), fy = ft - float(t0);  // position inside the texel
            const int value = text_hd_value(tag, mirrored_s ? 1.0f - fx : fx, mirrored_t ? 1.0f - fy : fy);
            if (value >= 0 && p.letters->subst[at * 4 + value].a != kKeepGameTexel) return p.letters->subst[at * 4 + value];
        }
    }
    if (p.decoded) return p.decoded[t * w + s];
    return read_texel(tex, p.palette, s, t);
}

// Finds the HD letters of a decoded texture; false when it has none.
bool find_letters(uint32_t teximage, const Texel* texels, TextureLetters& out) {
    const uint32_t format = tex_format(teximage);
    if ((format != 3 && format != 4) || !text_hd_drawing()) return false;  // no HD letter without an HD font
    const bool nibbles = format == 3;
    const int32_t w = tex_width(teximage), h = tex_height(teximage);
    const uint32_t base = (teximage & 0xFFFF) << 3;
    const size_t count = size_t(w) * h;
    out.tags.assign(count, 0);
    bool found = false;
    std::unordered_set<uint32_t> drawn_over;
    for (size_t i = 0; i < count; i++) {
        const uint8_t* byte = g_texture_vram->ptr(base + uint32_t(nibbles ? i / 2 : i));
        const int nibble = nibbles ? int(i & 1) : 0;
        const uint32_t tag = text_tag(byte, nibble);
        if (!tag) continue;
        const uint32_t index = byte ? (nibbles ? (*byte >> (nibble * 4)) & 15 : *byte) : 0;
        const TextGlyph* glyph = text_glyph(tag);
        const int value = text_glyph_value(*glyph, tag);
        // The game drew over the letter since: its color is not the letter's any more, and what is left is not one.
        if (value ? index != glyph->colors[value] : index == glyph->colors[1]) {
            drawn_over.insert(tag >> 16);
            continue;
        }
        if (!text_hd_followed(tag)) continue;  // no HD letter for it
        out.tags[i] = tag | uint32_t(value) << kTagValueShift;
        found = true;
    }
    if (found && !drawn_over.empty() && text_hd_window()) {
        found = false;
        for (uint32_t& tag : out.tags) {
            if (tag && drawn_over.count(tag >> 16)) tag = 0;
            found |= tag != 0;
        }
    }
    if (!found) return false;
    out.subst.assign(count * 4, kClearTexel);
    auto value_of = [](uint32_t tag) { return (tag & kTagValueMask) >> kTagValueShift; };
    // The picture of a name (two glyphs side by side) has one color for each value: any dot that has it will do.
    std::unordered_map<uint32_t, Texel> of_picture;
    auto picture_value = [](uint32_t tag, uint32_t value) { return (tag >> 17) * 4 + value; };
    for (size_t i = 0; i < count; i++) {
        const uint32_t tag = out.tags[i];
        if (tag && text_glyph(tag)->font == TextFont::Picture) of_picture.try_emplace(picture_value(tag, value_of(tag)), texels[i]);
    }
    for (size_t i = 0; i < count; i++) {
        const uint32_t tag = out.tags[i];
        if (!tag) continue;
        const int32_t s = int32_t(i % w), t = int32_t(i / w);
        for (uint32_t value = 0; value < 4; value++) {
            Texel& dst = out.subst[i * 4 + value];
            if (value == value_of(tag)) {
                dst = texels[i];
                continue;
            }
            // Search rings of growing radius, row by row, for the same letter with that value.
            bool hit = false;
            for (int r = 1; r <= 3 && !hit; r++) {
                for (int dy = -r; dy <= r && !hit; dy++) {
                    for (int dx = -r; dx <= r && !hit; dx++) {
                        const int32_t ns = s + dx, nt = t + dy;
                        if (ns < 0 || nt < 0 || ns >= w || nt >= h) continue;
                        const size_t at = size_t(nt) * w + ns;
                        const uint32_t other = out.tags[at];
                        if (other && (other >> 16) == (tag >> 16) && value_of(other) == value) {
                            dst = texels[at];
                            hit = true;
                        }
                    }
                }
            }
            if (!hit && !of_picture.empty()) {
                if (const auto any = of_picture.find(picture_value(tag, value)); any != of_picture.end()) dst = any->second, hit = true;
            }
            if (!hit) dst.a = kKeepGameTexel;
        }
    }
    return true;
}

// Texture cache (R-31, R-32): every texel is sampled many times (at the DS's resolution, over the frames), so
// each texture is decoded once, in parallel, and cached across frames keyed by
// (tex_param, pal_base) plus the monotonic VRAM granule generations of its texel and palette
// ranges. Unchanged VRAM/palette granules skip re-decoding and re-hashing completely; bounded
// by a memory and entry cap with stale-generation purge followed by LRU eviction.
constexpr int kTextureCacheScale = 2;
constexpr size_t kDefaultTexCacheMaxBytes = 16u << 20;  // 16 MiB
constexpr size_t kDefaultTexCacheMaxEntries = 1024;
constexpr size_t kHdPictureMaxBytes = 128u << 20;       // 128 MiB
constexpr size_t kHdPictureMaxEntries = 1024;
constexpr size_t kNamePictureMaxBytes = 32u << 20;      // 32 MiB
constexpr size_t kNamePictureMaxEntries = 64;

// Names a decoded picture for the native renderer, which uploads each one once.
uint64_t next_texture_serial() {
    static std::atomic<uint64_t> last{0};  // redraw_texture asks from several threads
    return ++last;
}

struct DecodedTexEntry {
    uint64_t serial = 0;  // of the texels as decoded last
    uint32_t teximage = 0;
    uint32_t palette = 0;
    uint64_t tex_gen = 0;
    uint64_t pal_gen = 0;
    uint64_t hash = 0;
    bool has_hash = false;
    bool has_letters = false;
    bool name_checked = false;
    uint64_t name_key = 0;
    uint64_t last_used = 0;
    size_t bytes = 0;
    std::vector<Texel> texels;
    uint64_t mean_of = 0;  // the serial `mean` is of
    float mean[3] = {};    // its colors, by how solid they are
    uint64_t window_of = 0;  // the serial `window` is of
    bool window = false;     // sky::window_picture
    TextureLetters letters;
    std::vector<uint32_t> baked;  // with HD letters, for the native renderer (bake_letters)
    uint64_t baked_serial = 0;
    std::vector<Texel> redrawn;  // kRedrawShift times larger, its outlines drawn again (redraw_texture); empty: as it is
    uint64_t redrawn_serial = 0;
    bool redraw_checked = false;
    std::shared_ptr<struct CleanPicture> clean;  // clean_picture; null: none
    bool clean_checked = false;
    uint64_t clean_since = 0;  // the frame these texels were first seen in
    uint64_t clean_asked = 0;  // the last frame that looked for it: once for all its polygons
    std::vector<Texel> words;  // words_shift times larger, the words in it drawn as lines (draw_words); empty: none
    uint64_t words_serial = 0;
    int words_shift = 0;
    bool words_checked = false;
    uint64_t words_of = 0, words_seen = 0;  // the hash of the texels they were drawn from, and of the last ones looked at
    int words_changes = 0;                  // looked at and different, in a row
};

constexpr uint64_t kFnvBasis = 0xCBF29CE484222325ull, kFnvPrime = 0x100000001B3ull;

std::unordered_map<uint64_t, DecodedTexEntry> g_tex_cache;
uint64_t g_tex_cache_frame = 0;
size_t g_tex_cache_bytes = 0;
size_t g_tex_cache_max_bytes = kDefaultTexCacheMaxBytes;
size_t g_tex_cache_max_entries = kDefaultTexCacheMaxEntries;
uint64_t g_tex_cache_hits = 0;
uint64_t g_tex_cache_misses = 0;
uint64_t g_tex_cache_evictions = 0;
bool g_tex_cache_hd_drawing = false;
bool g_tex_cache_plain = false;  // its entries are only the texels (prepare_textures at the DS's resolution)
bool g_textures_changed = false;  // the last list of polygons had a texture with other texels than in the list before

uint64_t texture_key(const Polygon& p) {
    return uint64_t(p.teximage & 0x3FF0FFFF) << 32 | (tex_format(p.teximage) == 7 ? 0 : p.palette);
}

// Maximum monotonic generation across all 16 KiB granules of `view` touched by [offset, offset + bytes).
// Because every VRAM remap touching a granule assigns a strictly larger counter, max() never
// collides and is guaranteed to increase whenever any byte in the range may have changed.
// Returns 0 when `view` does not track generations (standalone test stub without vram.cpp).
uint64_t range_max_generation(const VramView& view, uint32_t offset, uint32_t bytes) {
    if (view.generation == 0 || view.size == 0 || bytes == 0) return 0;
    if (bytes >= view.size) return view.generation;
    const uint32_t num_granules = std::min<uint32_t>(32u, (view.size + 0x3FFFu) >> 14);
    uint32_t pos = offset % view.size;
    uint32_t remaining = bytes;
    uint64_t max_gen = 0;
    while (remaining > 0) {
        const uint32_t slot = pos >> 14;
        const uint64_t g = (slot < num_granules && view.granule_gen[slot]) ? view.granule_gen[slot] : view.generation;
        if (g > max_gen) max_gen = g;
        const uint32_t to_slot_end = 0x4000u - (pos & 0x3FFFu);
        const uint32_t step = std::min(remaining, std::min(to_slot_end, view.size - pos));
        pos += step;
        if (pos >= view.size) pos = 0;
        remaining -= step;
    }
    return max_gen;
}

bool texture_generations(uint32_t teximage, uint32_t palette, uint64_t& tex_gen, uint64_t& pal_gen) {
    const uint32_t fmt = tex_format(teximage);
    const uint32_t pixels = uint32_t(tex_width(teximage)) * uint32_t(tex_height(teximage));
    const uint32_t base = (teximage & 0xFFFFu) << 3;
    uint32_t tex_bytes = 0;
    uint32_t pal_off = 0, pal_bytes = 0;
    switch (fmt) {
        case 1: tex_bytes = pixels; pal_off = palette << 4; pal_bytes = 64; break;          // A3I5
        case 2: tex_bytes = pixels / 4; pal_off = palette << 3; pal_bytes = 8; break;       // 4-color
        case 3: tex_bytes = pixels / 2; pal_off = palette << 4; pal_bytes = 32; break;      // 16-color
        case 4: tex_bytes = pixels; pal_off = palette << 4; pal_bytes = 512; break;         // 256-color
        case 5: tex_bytes = pixels / 4; break;                                              // 4x4 compressed
        case 6: tex_bytes = pixels; pal_off = palette << 4; pal_bytes = 16; break;          // A5I3
        case 7: tex_bytes = pixels * 2; break;                                              // direct color
        default: tex_gen = pal_gen = 0; return false;
    }
    tex_gen = range_max_generation(*g_texture_vram, base, tex_bytes);
    if (tex_gen == 0) {
        pal_gen = 0;
        return false;
    }
    if (fmt == 5) {
        // 4x4 compressed textures also read palette-index words from Texture slot 1 (0x20000..0x3FFFF)
        // and index anywhere in TexPalette via (info & 0x3FFF) * 4.
        const uint64_t slot1_gen = range_max_generation(*g_texture_vram, 0x20000u, 0x20000u);
        if (slot1_gen == 0 || g_palette_vram->generation == 0) {
            tex_gen = pal_gen = 0;
            return false;
        }
        if (slot1_gen > tex_gen) tex_gen = slot1_gen;
        pal_gen = g_palette_vram->generation;
        return true;
    }
    if (fmt == 7) {
        pal_gen = 0;  // direct color does not read TexPalette
        return true;
    }
    pal_gen = range_max_generation(*g_palette_vram, pal_off, pal_bytes);
    if (pal_gen == 0) {
        tex_gen = 0;
        return false;
    }
    return true;
}

size_t entry_bytes(const DecodedTexEntry& e) {
    return e.texels.capacity() * sizeof(Texel) + e.letters.tags.capacity() * sizeof(uint32_t) +
           (e.letters.subst.capacity() + e.letters.bare.capacity()) * sizeof(Texel) + e.baked.capacity() * sizeof(uint32_t) +
           e.redrawn.capacity() * sizeof(Texel);  // the words have their own limit (draw_words)
}

void clear_tex_cache() {
    g_tex_cache.clear();
    g_tex_cache_bytes = 0;
}

// HD texture packs. A texture is named after its size and a hash of its decoded texels, so the
// same picture keeps its name wherever the game puts it in VRAM and whatever palette slot it
// uses: "<w>x<h>_<16 hex digits>". NTR_TEXTURE_DUMP=<folder> saves every texture the game draws
// there once, as <name>.png; a mod provides hd/textures/<name>.png, the same picture 1, 2, 4, 8
// or 16 times larger, drawn instead. Only with the texture cache (3D resolution 2 and up). The
// PNGs load on a thread of their own so a scene with many of them does not stall the game: the
// game's texture is drawn until its picture is ready (NTR_HD_TEXTURES_SYNC=1: loaded at once,
// for tests).
struct HdPicture {
    std::atomic<bool> ready{false};  // set by the loader once shift and texels are final
    int shift = -1;                  // -1: no picture (none, or rejected)
    const uint64_t serial = next_texture_serial();
    uint64_t last_used = 0;          // frame stamp for LRU eviction
    std::vector<Texel> texels;
    size_t bytes() const { return texels.capacity() * sizeof(Texel); }
};
// Never destroyed: the loader thread may still be working when the program exits.
// Entries use shared_ptr so LRU eviction never invalidates an in-flight loader job.
auto& g_hd_pictures = *new std::unordered_map<uint64_t, std::shared_ptr<HdPicture>>;  // by hash
std::unordered_set<uint64_t> g_dumped;

void evict_hd_map(std::unordered_map<uint64_t, std::shared_ptr<HdPicture>>& cache, size_t max_bytes,
                  size_t max_entries, uint64_t current_frame) {
    size_t total_bytes = 0;
    for (const auto& [k, pic] : cache) {
        if (pic->ready.load(std::memory_order_acquire)) total_bytes += pic->bytes();
    }
    if (total_bytes <= max_bytes && cache.size() <= max_entries) return;
    std::vector<std::pair<uint64_t, uint64_t>> victims;  // (last_used, key)
    victims.reserve(cache.size());
    for (const auto& [k, pic] : cache) {
        if (pic->last_used < current_frame && pic->ready.load(std::memory_order_acquire)) {
            victims.push_back({pic->last_used, k});
        }
    }
    std::sort(victims.begin(), victims.end());
    for (const auto& [stamp, k] : victims) {
        if (total_bytes <= max_bytes && cache.size() <= max_entries) break;
        auto it = cache.find(k);
        if (it == cache.end()) continue;
        total_bytes -= std::min(total_bytes, it->second->bytes());
        cache.erase(it);
    }
}

uint64_t texture_hash(const Texel* texels, int32_t w, int32_t h) {
    uint64_t hash = kFnvBasis;
    auto feed = [&](uint32_t word) {
        for (int i = 0; i < 4; i++) hash = (hash ^ ((word >> (i * 8)) & 0xFF)) * kFnvPrime;
    };
    feed(uint32_t(w));
    feed(uint32_t(h));
    for (int32_t i = 0; i < w * h; i++) {
        const Texel& t = texels[i];
        feed(uint32_t(t.r) | uint32_t(t.g) << 8 | uint32_t(t.b) << 16 | uint32_t(t.a) << 24);
    }
    return hash;
}

std::string texture_name(uint64_t hash, int32_t w, int32_t h) {
    char name[48];
    std::snprintf(name, sizeof name, "%dx%d_%016llx", int(w), int(h), static_cast<unsigned long long>(hash));
    return name;
}

const char* dump_folder() {
    static const char* folder = [] {
        const char* e = std::getenv("NTR_TEXTURE_DUMP");
        if (!e || !*e) return static_cast<const char*>(nullptr);
        std::error_code ec;
        std::filesystem::create_directories(fs_path(e), ec);
        return e;
    }();
    return folder;
}

uint8_t expand5(uint8_t v) { return uint8_t(v << 3 | v >> 2); }

bool hd_verbose_logs() {
    static const bool enabled = [] {
        auto is_on = [](const char* name) {
            const char* v = std::getenv(name);
            return v && *v && std::strcmp(v, "0") != 0;
        };
        return is_on("NTR_LOG_DETAIL") || is_on("NTR_DIAGNOSTIC") || is_on("NTR_PACING_LOG");
    }();
    return enabled;
}

void dump_texture(const Texel* texels, int32_t w, int32_t h, const std::string& name) {
    SDL_Surface* surface = SDL_CreateSurface(w, h, SDL_PIXELFORMAT_RGBA32);
    if (!surface) return;
    for (int32_t y = 0; y < h; y++) {
        uint8_t* px = static_cast<uint8_t*>(surface->pixels) + size_t(y) * surface->pitch;
        for (int32_t x = 0; x < w; x++, px += 4) {
            const Texel& t = texels[size_t(y) * w + x];
            px[0] = expand5(t.r);
            px[1] = expand5(t.g);
            px[2] = expand5(t.b);
            px[3] = expand5(t.a);
        }
    }
    const std::string path = std::string(dump_folder()) + "/" + name + ".png";  // UTF-8 for SDL
    if (!SDL_SavePNG(surface, path.c_str())) {
        if (hd_verbose_logs()) {
            const char* detail = SDL_GetError();
            NTR_LOG("[hd] %s: could not write PNG (%s)\n", path.c_str(),
                    (detail && *detail) ? detail : "unwritable");
        } else {
            NTR_LOG("[hd] %s: could not write PNG\n", path.c_str());
        }
    }
    SDL_DestroySurface(surface);
}

// Loads a mod's picture for a w x h texture into `out`.
void load_hd_picture(HdPicture& out, int32_t w, int32_t h, const std::string& name) {
    std::vector<uint8_t> png;
    if (!mods_hd_texture(name, png)) return;
    // At most 16 times the texture (below): a picture that says more would only fill the memory.
    const auto side = [&](size_t at) { return uint32_t(png[at]) << 24 | png[at + 1] << 16 | png[at + 2] << 8 | png[at + 3]; };
    if (png.size() >= 24 && (side(16) > uint32_t(w) * 16 || side(20) > uint32_t(h) * 16)) {
        NTR_LOG("[hd] hd/textures/%s.png: too large, left out\n", name.c_str());
        return;
    }
    SDL_Surface* decoded = SDL_LoadPNG_IO(SDL_IOFromConstMem(png.data(), png.size()), true);
    SDL_Surface* rgba = decoded ? SDL_ConvertSurface(decoded, SDL_PIXELFORMAT_RGBA32) : nullptr;
    if (decoded) SDL_DestroySurface(decoded);
    if (!rgba) {
        if (hd_verbose_logs()) {
            const char* detail = SDL_GetError();
            NTR_LOG("[hd] hd/textures/%s.png: unreadable PNG (%s)\n", name.c_str(),
                    (detail && *detail) ? detail : "unreadable");
        } else {
            NTR_LOG("[hd] hd/textures/%s.png: unreadable PNG\n", name.c_str());
        }
        return;
    }
    int shift = -1;
    for (int k = 0; k <= 4; k++) {
        if (rgba->w == (w << k) && rgba->h == (h << k)) shift = k;
    }
    if (shift < 0) {
        NTR_LOG("[hd] hd/textures/%s.png: %dx%d, not the texture's size times 1, 2, 4, 8 or 16 (%dx%d)\n", name.c_str(),
                rgba->w, rgba->h, int(w), int(h));
        SDL_DestroySurface(rgba);
        return;
    }
    out.texels.resize(size_t(rgba->w) * rgba->h);
    Texel* dst = out.texels.data();
    for (int y = 0; y < rgba->h; y++) {
        const uint8_t* px = static_cast<const uint8_t*>(rgba->pixels) + size_t(y) * rgba->pitch;
        for (int x = 0; x < rgba->w; x++, px += 4) {
            *dst++ = {uint8_t(px[0] >> 3), uint8_t(px[1] >> 3), uint8_t(px[2] >> 3), uint8_t(px[3] >> 3)};
        }
    }
    out.shift = shift;
    NTR_LOG("[hd] texture %s: %dx%d\n", name.c_str(), rgba->w, rgba->h);
    SDL_DestroySurface(rgba);
}

// A single background thread that runs queued jobs in order, started with the first one.
class JobThread {
public:
    JobThread() {
        std::thread([this] { work(); }).detach();
    }
    void post(std::function<void()> job) {
        {
            std::lock_guard<std::mutex> lock(mutex_);
            queue_.push_back(std::move(job));
        }
        wake_.notify_one();
    }

private:
    void work() {
        for (;;) {
            std::function<void()> job;
            {
                std::unique_lock<std::mutex> lock(mutex_);
                wake_.wait(lock, [this] { return !queue_.empty(); });
                job = std::move(queue_.front());
                queue_.pop_front();
            }
            job();
        }
    }
    std::mutex mutex_;
    std::condition_variable wake_;
    std::deque<std::function<void()>> queue_;
};

// The thread that loads the mods' pictures and draws the technique names again.
JobThread& picture_loader() {
    static JobThread& loader = *new JobThread;
    return loader;
}

// The mod's picture for a texture, once loaded; nullptr until then and when there is none.
const HdPicture* hd_picture(uint64_t hash, int32_t w, int32_t h, const std::string& name) {
    auto [it, inserted] = g_hd_pictures.try_emplace(hash);
    if (inserted) {
        it->second = std::make_shared<HdPicture>();
        std::shared_ptr<HdPicture> pic = it->second;
        static const bool sync = [] {
            const char* e = std::getenv("NTR_HD_TEXTURES_SYNC");
            return e && e[0] == '1';
        }();
        if (!mods_hd_texture_exists(name)) {
            pic->ready.store(true, std::memory_order_release);
        } else if (sync) {
            load_hd_picture(*pic, w, h, name);
            pic->ready.store(true, std::memory_order_release);
        } else {
            picture_loader().post([pic, w, h, name] {
                load_hd_picture(*pic, w, h, name);
                pic->ready.store(true, std::memory_order_release);
            });
        }
    }
    HdPicture* pic = it->second.get();
    pic->last_used = g_tex_cache_frame;
    return pic->ready.load(std::memory_order_acquire) && pic->shift >= 0 ? pic : nullptr;
}

// Technique names (text_hd.cpp, roadmap 1.7.c-22): a 4 bpp texture whose bytes are one of the
// game's name pictures is drawn again with the HD font, 2^shift times larger (the first power of
// two that reaches the 3D resolution, at most 8), on the loader thread; the game's picture is
// shown until then. By name, HD font and size.
auto& g_name_pictures = *new std::unordered_map<uint64_t, std::shared_ptr<HdPicture>>;

void clear_ready_name_pictures() {
    for (auto it = g_name_pictures.begin(); it != g_name_pictures.end();) {
        if (it->second->ready.load(std::memory_order_acquire)) it = g_name_pictures.erase(it);
        else ++it;
    }
}

const HdPicture* name_picture(DecodedTexEntry& entry, uint32_t font) {
    const int32_t w = tex_width(entry.teximage), h = tex_height(entry.teximage);
    if (!entry.name_checked) {
        entry.name_checked = true;
        entry.name_key = 0;
        const size_t size = size_t(w) * h / 2;
        if (text_hd_name_size(size)) {
            std::vector<uint8_t> bytes(size);
            const uint32_t base = (entry.teximage & 0xFFFF) << 3;
            for (size_t i = 0; i < size; i++) {
                const uint8_t* byte = g_texture_vram->ptr(base + uint32_t(i));
                bytes[i] = byte ? *byte : 0;
            }
            entry.name_key = text_hd_name_key(bytes.data(), size);
        }
    }
    const uint64_t name = entry.name_key;
    if (!name) return nullptr;
    int shift = 0;
    while ((1 << shift) < g_scale && shift < 3) shift++;
    const uint64_t key = name ^ uint64_t(font) << 40 ^ uint64_t(shift) << 60;
    auto [it, inserted] = g_name_pictures.try_emplace(key);
    if (inserted) {
        it->second = std::make_shared<HdPicture>();
        std::shared_ptr<HdPicture> pic = it->second;
        const Texel* texels = entry.texels.data();
        std::vector<uint8_t> game(size_t(w) * h * 4);
        for (size_t i = 0; i < size_t(w) * h; i++) {
            game[i * 4] = texels[i].r, game[i * 4 + 1] = texels[i].g, game[i * 4 + 2] = texels[i].b;
            game[i * 4 + 3] = texels[i].a;
        }
        picture_loader().post([pic, name, font, game = std::move(game), w, h, shift] {
            std::vector<uint8_t> drawn;
            if (text_hd_name_picture(name, font, game.data(), w, h, shift, drawn)) {
                pic->texels.resize(drawn.size() / 4);
                for (size_t i = 0; i < pic->texels.size(); i++) {
                    pic->texels[i] = {drawn[i * 4], drawn[i * 4 + 1], drawn[i * 4 + 2], drawn[i * 4 + 3]};
                }
                pic->shift = shift;
            }
            pic->ready.store(true, std::memory_order_release);
        });
    }
    HdPicture* pic = it->second.get();
    pic->last_used = g_tex_cache_frame;
    return pic->ready.load(std::memory_order_acquire) && pic->shift >= 0 ? pic : nullptr;
}

void evict_tex_cache() {
    if (g_tex_cache_bytes <= g_tex_cache_max_bytes && g_tex_cache.size() <= g_tex_cache_max_entries) return;
    // Pass 1: purge entries not used this frame whose VRAM/palette generations have gone stale.
    for (auto it = g_tex_cache.begin(); it != g_tex_cache.end();) {
        const DecodedTexEntry& e = it->second;
        if (e.last_used < g_tex_cache_frame) {
            uint64_t cur_tex_gen = 0, cur_pal_gen = 0;
            const bool tracked = texture_generations(e.teximage, e.palette, cur_tex_gen, cur_pal_gen);
            if (!tracked || e.tex_gen != cur_tex_gen || e.pal_gen != cur_pal_gen) {
                g_tex_cache_bytes -= std::min(g_tex_cache_bytes, e.bytes);
                g_tex_cache_evictions++;
                it = g_tex_cache.erase(it);
                continue;
            }
        }
        ++it;
    }
    if (g_tex_cache_bytes <= g_tex_cache_max_bytes && g_tex_cache.size() <= g_tex_cache_max_entries) return;
    // Pass 2: LRU eviction among entries not pinned by the current frame.
    std::vector<std::pair<uint64_t, uint64_t>> victims;  // (last_used, key)
    victims.reserve(g_tex_cache.size());
    for (const auto& [key, e] : g_tex_cache) {
        if (e.last_used < g_tex_cache_frame) victims.push_back({e.last_used, key});
    }
    std::sort(victims.begin(), victims.end());
    for (const auto& [stamp, key] : victims) {
        if (g_tex_cache_bytes <= g_tex_cache_max_bytes && g_tex_cache.size() <= g_tex_cache_max_entries) break;
        auto it = g_tex_cache.find(key);
        if (it == g_tex_cache.end()) continue;
        g_tex_cache_bytes -= std::min(g_tex_cache_bytes, it->second.bytes);
        g_tex_cache_evictions++;
        g_tex_cache.erase(it);
    }
}

// The pictures (HD packs, technique names) the list prepared last draws, by their texels: their
// serial and size.
std::unordered_map<const Texel*, std::pair<uint64_t, size_t>> g_scene_pictures;

// Host textures: copies of VRAM textures kept by the host (IE1 online: the leader's sprite
// frames, drawn again for the remote players), by content hash.
struct HostTexture {
    uint64_t hash = 0;
    uint32_t teximage = 0;
    std::vector<Texel> texels;
    uint64_t serial = next_texture_serial();
};
std::vector<HostTexture> g_host_textures;  // slot k + 1
std::unordered_map<uint64_t, uint16_t> g_host_texture_slots;
constexpr size_t kMaxHostTextures = 4096;

// The polygon's host texture, when its slot still holds a picture of that size.
const HostTexture* host_texture(const Polygon& p) {
    if (!p.host_tex || p.host_tex > g_host_textures.size()) return nullptr;
    const HostTexture& t = g_host_textures[p.host_tex - 1];
    return t.texels.size() == size_t(tex_width(p.teximage)) * tex_height(p.teximage) ? &t : nullptr;
}

// [video] hd_textures (art2d.h): the pictures the 3D engine draws like 2D sprites (dialogue boxes, portraits,
// the characters of the field maps) are drawn again four times larger, as the 2D engines' are. A pixel is drawn or
// not, as in the game: an outline against nothing is only moved, never made translucent.
constexpr int kRedrawShift = 2;
bool g_redraw_sprites = false;
bool g_redraw_scenery = false;  // the textures of the scenery and the models too

bool g_clean_textures = asked_for("NTR_CLEAN_TEXTURES");  // clean_texture.h: only of what is not drawn like a 2D sprite

bool g_clean_wait = false;      // the frame waits for them (tools)

// A texture drawn again by clean_texture.h, on a thread of its own: until it is ready, the game's is shown. Kept by what
// is in it, so that an animation that goes round, or a scene seen again, finds its pictures.
struct CleanPicture {
    std::vector<Texel> texels;  // set when ready
    uint64_t serial = 0;  // given once ready
    uint64_t last_used = 0;
    size_t size = 0;  // of its texels
    std::atomic<bool> ready{false};
};
std::unordered_map<uint64_t, std::shared_ptr<CleanPicture>> g_clean_pictures;
size_t g_clean_texels = 0;                         // of all of them
constexpr size_t kMaxCleanTexels = 24 << 20;       // 96 MB
constexpr size_t kLargestCleaned = 256 * 256;      // of the game's pixels
constexpr int kCleanThreads = 2;
constexpr int kMostWaiting = 96;                   // pictures asked for and not ready: no more are asked for meanwhile
constexpr int kStillFor = 4;                       // frames a texture has to stay the same: one that fades waits for its end
std::atomic<int> g_clean_waiting{0};

void clean_texture(const std::vector<Texel>& texels, uint32_t tex, CleanPicture& to) {
    clean::Picture in(tex_width(tex), tex_height(tex));
    for (size_t i = 0; i < in.px.size(); i++) {
        const Texel& t = texels[i];
        in.px[i] = {float(t.r), float(t.g), float(t.b), float(t.a)};
    }
    const clean::Picture out = clean::clean(in, {(tex & 1u << 16) != 0, (tex & 1u << 17) != 0, (tex & 1u << 18) != 0, (tex & 1u << 19) != 0});
    // A texture that only has drawn and empty pixels keeps it so: its outline is moved, never made translucent.
    const bool cut_out = std::all_of(texels.begin(), texels.end(), [](const Texel& t) { return t.a == 0 || t.a == 31; });
    const auto level = [](float v) { return uint8_t(std::clamp(v + 0.5f, 0.0f, 31.0f)); };
    to.texels.resize(out.px.size());
    for (size_t i = 0; i < out.px.size(); i++) {
        const clean::Pixel& p = out.px[i];
        to.texels[i] = {level(p.r), level(p.g), level(p.b), cut_out ? uint8_t(p.a >= 15.5f ? 31 : 0) : level(p.a)};
    }
    to.ready.store(true, std::memory_order_release);
}

// The clean picture of the texels of `entry`, asked for if it is new; null: none, `later`: to be asked again.
std::shared_ptr<CleanPicture> clean_picture(const DecodedTexEntry& entry, bool may_ask, bool& later) {
    static_assert(clean::kZoomShift == kRedrawShift);
    const uint32_t tex = entry.teximage;
    if (entry.texels.size() > kLargestCleaned || entry.texels.size() != size_t(tex_width(tex)) * size_t(tex_height(tex))) return nullptr;
    uint64_t key = kFnvBasis ^ (tex & 0x0FFF0000u);  // its size, and how it repeats
    for (const Texel& t : entry.texels) key = (key ^ (uint32_t(t.r) | uint32_t(t.g) << 8 | uint32_t(t.b) << 16 | uint32_t(t.a) << 24)) * kFnvPrime;
    if (const auto it = g_clean_pictures.find(key); it != g_clean_pictures.end()) return it->second;
    if (!g_clean_wait && (!may_ask || g_clean_waiting.load(std::memory_order_relaxed) >= kMostWaiting)) {
        later = true;
        return nullptr;
    }
    const auto kept = std::make_shared<CleanPicture>();
    kept->size = entry.texels.size() << (2 * kRedrawShift);
    kept->last_used = g_tex_cache_frame;
    g_clean_pictures.emplace(key, kept);
    g_clean_texels += kept->size;
    if (g_clean_wait) {
        clean_texture(entry.texels, tex, *kept);
        return kept;
    }
    static JobThread* const threads = new JobThread[kCleanThreads];
    static int next = 0;
    next = (next + 1) % kCleanThreads;
    g_clean_waiting++;
    threads[next].post([to = kept, texels = entry.texels, tex] {
        clean_texture(texels, tex, *to);
        g_clean_waiting--;
    });
    return kept;
}

void clean_textures(std::vector<Polygon>& list) {
    for (Polygon& p : list) {
        if (p.sprite || !p.decoded || p.host_tex || p.hd_texels || p.letters) continue;
        const auto it = g_tex_cache.find(texture_key(p));
        if (it == g_tex_cache.end()) continue;
        DecodedTexEntry& entry = it->second;
        if (!entry.clean_checked && std::exchange(entry.clean_asked, g_tex_cache_frame) != g_tex_cache_frame) {
            if (!entry.clean_since) entry.clean_since = g_tex_cache_frame;
            bool later = false;
            entry.clean = clean_picture(entry, g_tex_cache_frame - entry.clean_since >= kStillFor, later);
            entry.clean_checked = !later;
        }
        CleanPicture* const clean = entry.clean.get();
        if (!clean || !clean->ready.load(std::memory_order_acquire)) continue;
        if (!clean->serial) clean->serial = next_texture_serial();
        clean->last_used = g_tex_cache_frame;
        p.hd_texels = clean->texels.data();
        p.hd_shift = kRedrawShift;
        g_scene_pictures[p.hd_texels] = {clean->serial, clean->texels.size()};
    }
    if (g_clean_texels <= kMaxCleanTexels) return;
    // Too many: those no frame has used for a while go (an entry of the cache may still hold one).
    for (auto it = g_clean_pictures.begin(); it != g_clean_pictures.end();) {
        if (it->second->last_used + 120 < g_tex_cache_frame && it->second->ready) {
            g_clean_texels -= it->second->size;
            it = g_clean_pictures.erase(it);
        } else {
            ++it;
        }
    }
}

void redraw_texture(DecodedTexEntry& entry) {
    entry.redraw_checked = true;
    const int32_t w = tex_width(entry.teximage), h = tex_height(entry.teximage);
    const Texel* texels = entry.texels.data();
    std::vector<uint16_t> pixels(size_t(w) * h);
    for (size_t i = 0; i < pixels.size(); i++)
        pixels[i] = texels[i].a ? uint16_t(art2d::kDrawn | texels[i].r | texels[i].g << 5 | texels[i].b << 10) : uint16_t(0);
    constexpr int kZoom = 1 << kRedrawShift;
    for (int32_t y = 0; y < h; y++) {
        for (int32_t x = 0; x < w; x++) {
            const size_t at = size_t(y) * w + x;
            const art2d::Corners cuts = art2d::find_corners(&pixels[at], x, y, w, h);
            if (!cuts) continue;
            if (entry.redrawn.empty()) {  // the first one: the picture enlarged
                entry.redrawn.resize(pixels.size() << (2 * kRedrawShift));
                Texel* out = entry.redrawn.data();
                for (int32_t v = 0; v < h * kZoom; v++)
                    for (int32_t u = 0; u < w * kZoom; u++) *out++ = texels[size_t(v / kZoom) * w + u / kZoom];
            }
            for (int q = 0; q < 4; q++) {
                const uint32_t cut = art2d::cut_of(cuts, q);
                if (!cut) continue;
                const uint16_t* cover = art2d::cover(kZoom, cut, q);
                const Texel& in = texels[art2d::from_row(cuts, q) ? at + size_t(ptrdiff_t(art2d::side_y(q)) * w)
                                                                 : at + size_t(ptrdiff_t(art2d::side_x(q)))];
                for (int k = 0; k < kZoom * kZoom; k++) {
                    const uint32_t part = cover[k];
                    Texel& t = entry.redrawn[(size_t(y) * kZoom + k / kZoom) * w * kZoom + x * kZoom + k % kZoom];
                    if (!t.a || !in.a) {
                        if (part >= 128) t = in;
                        continue;
                    }
                    const auto mix = [part](uint32_t a, uint32_t b) { return uint8_t((a * (256 - part) + b * part + 128) >> 8); };
                    t = {mix(t.r, in.r), mix(t.g, in.g), mix(t.b, in.b), mix(t.a, in.a)};
                }
            }
        }
    }
    if (!entry.redrawn.empty()) entry.redrawn_serial = next_texture_serial();
}

// The redrawn pictures of the list's sprites (of all of it with g_redraw_scenery) that have neither a mod's picture nor HD letters.
void redraw_sprites(std::vector<Polygon>& list, BandPool& pool, int max_bands) {
    std::vector<DecodedTexEntry*> jobs;
    const auto entry_of = [](const Polygon& p) -> DecodedTexEntry* {
        if (!(p.sprite || g_redraw_scenery) || !p.decoded || p.host_tex || p.hd_texels || p.letters) return nullptr;
        const auto it = g_tex_cache.find(texture_key(p));
        return it != g_tex_cache.end() ? &it->second : nullptr;
    };
    for (const Polygon& p : list) {
        DecodedTexEntry* entry = entry_of(p);
        if (!entry || entry->redraw_checked) continue;
        entry->redraw_checked = true;
        jobs.push_back(entry);
    }
    if (!jobs.empty()) {
        const int bands = std::min<int>(max_bands, int(jobs.size()));
        pool.run(bands, [&](int band) {
            for (size_t i = size_t(band); i < jobs.size(); i += size_t(bands)) redraw_texture(*jobs[i]);
        });
        for (DecodedTexEntry* entry : jobs) {
            g_tex_cache_bytes -= std::min(g_tex_cache_bytes, entry->bytes);
            entry->bytes = entry_bytes(*entry);
            g_tex_cache_bytes += entry->bytes;
        }
    }
    for (Polygon& p : list) {
        const DecodedTexEntry* entry = entry_of(p);
        if (!entry || entry->redrawn.empty()) continue;
        p.hd_texels = entry->redrawn.data();
        p.hd_shift = kRedrawShift;
        g_scene_pictures[p.hd_texels] = {entry->redrawn_serial, entry->redrawn.size()};
    }
}

// Of the texels as decoded, for draw_words: some are decoded again at every frame. Four lanes, which the processor runs at once.
uint64_t quick_hash(const std::vector<Texel>& texels) {
    static_assert(sizeof(Texel) == 4);
    uint64_t lanes[4] = {kFnvBasis, kFnvBasis + 1, kFnvBasis + 2, kFnvBasis + 3};
    for (size_t k = 0; k + 8 <= texels.size(); k += 8) {  // the smallest texture has 64
        uint64_t part[4];
        std::memcpy(part, &texels[k], sizeof part);
        for (int i = 0; i < 4; i++) lanes[i] = (lanes[i] ^ part[i]) * kFnvPrime, lanes[i] ^= lanes[i] >> 32;
    }
    uint64_t hash = kFnvBasis;
    for (const uint64_t lane : lanes) hash = (hash ^ lane) * kFnvPrime, hash ^= hash >> 32;
    return hash;
}

constexpr size_t kMaxWordsBytes = 96u << 20;  // of enlarged pictures

// The words written in the game's pictures (« Retour » on a button), traced as the text over the window is.
void draw_words(std::vector<Polygon>& list, BandPool& pool, int max_bands) {
    if (!text_hd_traces() || g_scale < kTextureCacheScale) return;
    int shift = 0;
    while ((1 << shift) < g_scale && shift < 3) shift++;
    const auto entry_of = [](const Polygon& p) -> DecodedTexEntry* {
        if (!p.decoded || p.host_tex || p.hd_texels || p.letters) return nullptr;
        const auto it = g_tex_cache.find(texture_key(p));
        return it != g_tex_cache.end() ? &it->second : nullptr;
    };
    std::vector<DecodedTexEntry*> jobs;
    for (const Polygon& p : list) {
        DecodedTexEntry* entry = entry_of(p);
        if (!entry || (entry->words_checked && (entry->words.empty() || entry->words_shift == shift))) continue;
        jobs.push_back(entry);
    }
    if (!jobs.empty()) {
        const int bands = std::min<int>(max_bands, int(jobs.size()));
        pool.run(bands, [&](int band) {
            for (size_t i = size_t(band); i < jobs.size(); i += size_t(bands)) {
                DecodedTexEntry& entry = *jobs[i];
                const int w = tex_width(entry.teximage), h = tex_height(entry.teximage);
                uint64_t hash = quick_hash(entry.texels);
                hash |= 1;
                entry.words_changes = hash == entry.words_seen ? 0 : entry.words_changes + 1;
                entry.words_seen = hash;
                entry.words_checked = entry.words_changes < 4;  // one that changes every frame waits until it stops
                if (entry.words_checked && hash == entry.words_of && shift == entry.words_shift) continue;
                entry.words_of = entry.words_checked ? hash : 0, entry.words_shift = shift, entry.words_serial = 0;
                if (!entry.words_checked) {
                    entry.words.clear();
                    continue;
                }
                std::vector<uint32_t> pixels(entry.texels.size());
                std::vector<uint8_t> alpha(pixels.size());
                for (size_t k = 0; k < pixels.size(); k++) {
                    const Texel& t = entry.texels[k];
                    alpha[k] = t.a;
                    pixels[k] = t.a ? uint32_t(t.r | t.g << 5 | t.b << 10) : word_picture::kClear;
                }
                const std::vector<word_picture::Word> words = word_picture::find_known(pixels.data(), w, h);
                entry.words.clear();
                if (words.empty() || control_picture_in(pixels.data(), w, h)) continue;
                const std::vector<uint8_t> drawn = word_picture::draw(pixels.data(), alpha.data(), w, h, shift, words);
                entry.words.resize(drawn.size() / 4);
                for (size_t k = 0; k < entry.words.size(); k++)
                    entry.words[k] = {drawn[k * 4], drawn[k * 4 + 1], drawn[k * 4 + 2], drawn[k * 4 + 3]};
            }
        });
        for (DecodedTexEntry* entry : jobs)
            if (!entry->words.empty() && !entry->words_serial) entry->words_serial = next_texture_serial();
        size_t kept = 0;
        for (const auto& [key, entry] : g_tex_cache) kept += entry.words.size() * sizeof(Texel);
        if (kept > kMaxWordsBytes) {
            for (auto& [key, entry] : g_tex_cache) {
                if (entry.last_used == g_tex_cache_frame || entry.words.empty()) continue;
                std::vector<Texel>{}.swap(entry.words);
                entry.words_checked = false, entry.words_of = 0;
            }
        }
    }
    for (Polygon& p : list) {
        const DecodedTexEntry* entry = entry_of(p);
        if (!entry || entry->words.empty()) continue;
        p.hd_texels = entry->words.data();
        p.hd_shift = entry->words_shift;
        g_scene_pictures[p.hd_texels] = {entry->words_serial, entry->words.size()};
    }
}

// Decodes every uncached or dirty texture of the list into the cache and attaches the decoded
// texels, the HD letters and the mods' pictures to the polygons. `plain`: the texels alone, for a
// picture at the DS's resolution, which has nothing else.
void prepare_textures(std::vector<Polygon>& list, BandPool& pool, int max_bands, bool plain = false) {
    ++g_tex_cache_frame;
    const bool hd_drawing = !plain && text_hd_drawing();
    if (hd_drawing != g_tex_cache_hd_drawing || plain != g_tex_cache_plain) {
        g_tex_cache_hd_drawing = hd_drawing;
        g_tex_cache_plain = plain;
        clear_tex_cache();
    }
    const bool dump = !plain && dump_folder() != nullptr, packs = !plain && mods_have_hd_textures();

    struct Job {
        DecodedTexEntry* entry;
        bool hash_only;
        bool first = false;  // nothing to compare its texels with
    };
    std::vector<Job> jobs;
    std::vector<std::pair<uint64_t, DecodedTexEntry*>> frame_entries;
    for (Polygon& p : list) {
        p.decoded = nullptr;
        p.letters = nullptr;
        p.hd_texels = nullptr;
        if (tex_format(p.teximage) == 0 || host_texture(p)) continue;
        const uint64_t key = texture_key(p);
        auto it = g_tex_cache.find(key);
        if (it != g_tex_cache.end() && it->second.last_used == g_tex_cache_frame) {
            p.decoded = it->second.texels.data();
            continue;
        }
        uint64_t cur_tex_gen = 0, cur_pal_gen = 0;
        const bool tracked = texture_generations(p.teximage, p.palette, cur_tex_gen, cur_pal_gen);
        if (it != g_tex_cache.end() && tracked && it->second.tex_gen == cur_tex_gen && it->second.pal_gen == cur_pal_gen) {
            DecodedTexEntry& entry = it->second;
            entry.last_used = g_tex_cache_frame;
            g_tex_cache_hits++;
            if ((dump || packs) && !entry.has_hash) jobs.push_back({&entry, true});
            frame_entries.push_back({key, &entry});
            p.decoded = entry.texels.data();
            continue;
        }
        if (plain && !tracked) continue;  // it would be decoded at every frame
        g_tex_cache_misses++;
        DecodedTexEntry& entry =
            (it != g_tex_cache.end()) ? it->second : g_tex_cache.emplace(key, DecodedTexEntry{}).first->second;
        g_tex_cache_bytes -= std::min(g_tex_cache_bytes, entry.bytes);
        entry.bytes = 0;
        entry.teximage = p.teximage;
        entry.palette = p.palette;
        entry.tex_gen = tracked ? cur_tex_gen : 0;
        entry.pal_gen = tracked ? cur_pal_gen : 0;
        entry.has_hash = false;
        entry.has_letters = false;
        entry.name_checked = false;
        entry.name_key = 0;
        entry.last_used = g_tex_cache_frame;
        entry.serial = next_texture_serial();
        std::vector<uint32_t>{}.swap(entry.baked);
        std::vector<Texel>{}.swap(entry.redrawn);
        entry.redraw_checked = false;
        entry.clean.reset(), entry.clean_checked = false, entry.clean_since = 0;
        entry.words_checked = false;  // often the same texels again: the game wrote elsewhere in that memory
        const bool first = entry.texels.empty();
        entry.texels.resize(size_t(tex_width(p.teximage)) * tex_height(p.teximage));
        entry.letters = TextureLetters{};
        jobs.push_back({&entry, false, first});
        frame_entries.push_back({key, &entry});
        p.decoded = entry.texels.data();
    }

    if (!jobs.empty()) {
        const int tex_bands = std::min<int>(max_bands, int(jobs.size()));
        std::atomic<bool> changed{!plain};
        pool.run(tex_bands, [&](int band) {
            for (size_t i = size_t(band); i < jobs.size(); i += size_t(tex_bands)) {
                DecodedTexEntry& entry = *jobs[i].entry;
                const int32_t w = tex_width(entry.teximage), h = tex_height(entry.teximage);
                if (!jobs[i].hash_only) {
                    if (plain) {  // often the same again: the game wrote elsewhere in that memory
                        static thread_local std::vector<Texel> before;
                        before.assign(entry.texels.begin(), entry.texels.end());
                        read_texels(entry.teximage, entry.palette, entry.texels.data());
                        if (jobs[i].first || std::memcmp(before.data(), entry.texels.data(), before.size() * sizeof(Texel)) != 0)
                            changed.store(true, std::memory_order_relaxed);
                        continue;
                    }
                    read_texels(entry.teximage, entry.palette, entry.texels.data());
                    entry.has_letters = !plain && find_letters(entry.teximage, entry.texels.data(), entry.letters);
                    if (!entry.has_letters) entry.letters = TextureLetters{};
                }
                if (dump || packs) {
                    entry.hash = texture_hash(entry.texels.data(), w, h);
                    entry.has_hash = true;
                }
            }
        });
        for (const Job& job : jobs) {
            if (job.hash_only) continue;
            job.entry->bytes = entry_bytes(*job.entry);
            g_tex_cache_bytes += job.entry->bytes;
        }
        if (changed) g_textures_changed = true;
    }

    std::unordered_map<uint64_t, const HdPicture*> pictures;  // by key
    g_scene_pictures.clear();
    if (dump || packs) {
        for (const auto& [key, entry] : frame_entries) {
            const int32_t w = tex_width(entry->teximage), h = tex_height(entry->teximage);
            const std::string name = texture_name(entry->hash, w, h);
            if (dump && g_dumped.insert(entry->hash).second) dump_texture(entry->texels.data(), w, h, name);
            if (!packs) continue;
            if (const HdPicture* pic = hd_picture(entry->hash, w, h, name)) pictures[key] = pic;
        }
    }
    if (const uint32_t font = plain ? 0 : text_hd_names_font(g_scale)) {
        for (const auto& [key, entry] : frame_entries) {
            if (tex_format(entry->teximage) != 3 || pictures.count(key)) continue;
            if (const HdPicture* pic = name_picture(*entry, font)) pictures[key] = pic;
        }
    }
    if (!pictures.empty() || hd_drawing) {
        for (Polygon& p : list) {
            if (tex_format(p.teximage) == 0) continue;
            const uint64_t key = texture_key(p);
            if (auto pic = pictures.find(key); pic != pictures.end()) {
                p.hd_texels = pic->second->texels.data();
                p.hd_shift = pic->second->shift;
                g_scene_pictures[p.hd_texels] = {pic->second->serial, pic->second->texels.size()};
                continue;  // a mod's picture brings its own letters
            }
            if (hd_drawing) {
                if (auto it = g_tex_cache.find(key); it != g_tex_cache.end() && it->second.has_letters) {
                    p.letters = &it->second.letters;
                }
            }
        }
    }
    evict_tex_cache();
    if (packs) evict_hd_map(g_hd_pictures, kHdPictureMaxBytes, kHdPictureMaxEntries, g_tex_cache_frame);
    if (!g_name_pictures.empty()) {
        evict_hd_map(g_name_pictures, kNamePictureMaxBytes, kNamePictureMaxEntries, g_tex_cache_frame);
    }
}

// video.smooth_textures: bilinear texture filtering (the DS has none), only with the texture
// cache (3D resolution 2 and up). The four closest texels are weighted by distance, leaving out
// the transparent ones so no dark fringe appears; the alpha stays the nearest texel's, so cut-out
// shapes (leaves, fences) keep a crisp edge. On a mod's picture, at its own resolution.
bool g_smooth_textures = false;

Texel sample_bilinear(const Polygon& p, float fs, float ft) {
    if (p.letters) {
        const Texel nearest = sample(p, fs, ft);
        if (nearest.a == 0) return nearest;
        const float zoom = p.hd_texels ? float(1 << p.hd_shift) : 1.0f;
        const float u = fs * zoom - 0.5f, v = ft * zoom - 0.5f;
        const float u0 = std::floor(u), v0 = std::floor(v), fx = u - u0, fy = v - v0;
        float sum_r = 0, sum_g = 0, sum_b = 0, total = 0;
        for (int j = 0; j < 2; j++) {
            for (int i = 0; i < 2; i++) {
                const Texel t = sample(p, (u0 + i + 0.5f) / zoom, (v0 + j + 0.5f) / zoom);
                if (t.a == 0) continue;
                const float weight = (i ? fx : 1 - fx) * (j ? fy : 1 - fy);
                sum_r += t.r * weight, sum_g += t.g * weight, sum_b += t.b * weight, total += weight;
            }
        }
        if (total <= 0) return nearest;
        const float inv = 1.0f / total;
        return {uint8_t(sum_r * inv + 0.5f), uint8_t(sum_g * inv + 0.5f), uint8_t(sum_b * inv + 0.5f), nearest.a};
    }
    const uint32_t tex = p.teximage;
    const int shift = p.hd_texels ? p.hd_shift : 0;
    const int32_t w = tex_width(tex) << shift, h = tex_height(tex) << shift;
    const Texel* texels = p.hd_texels ? p.hd_texels : p.decoded;
    const bool repeat_s = tex & (1u << 16), repeat_t = tex & (1u << 17);
    const bool flip_s = tex & (1u << 18), flip_t = tex & (1u << 19);
    const float zoom = float(1 << shift);
    const float uz = fs * zoom, vz = ft * zoom;
    bool dummy = false;
    const int32_t ns = wrap_coord(floor_to_int(uz), w, repeat_s, flip_s, dummy);
    const int32_t nt = wrap_coord(floor_to_int(vz), h, repeat_t, flip_t, dummy);
    const Texel nearest = texels[size_t(nt) * w + ns];
    if (nearest.a == 0) return nearest;
    const float u = uz - 0.5f, v = vz - 0.5f;
    const int32_t iu0 = floor_to_int(u), iv0 = floor_to_int(v);
    const float fx = u - float(iu0), fy = v - float(iv0);
    const int32_t s0 = wrap_coord(iu0, w, repeat_s, flip_s, dummy);
    const int32_t s1 = wrap_coord(iu0 + 1, w, repeat_s, flip_s, dummy);
    const int32_t t0 = wrap_coord(iv0, h, repeat_t, flip_t, dummy);
    const int32_t t1 = wrap_coord(iv0 + 1, h, repeat_t, flip_t, dummy);
    const Texel* row0 = texels + size_t(t0) * w;
    const Texel* row1 = texels + size_t(t1) * w;
    const Texel q[4] = {row0[s0], row0[s1], row1[s0], row1[s1]};
    const float weights[4] = {(1.0f - fx) * (1.0f - fy), fx * (1.0f - fy), (1.0f - fx) * fy, fx * fy};
    float sum_r = 0, sum_g = 0, sum_b = 0, total = 0;
    for (int k = 0; k < 4; k++) {
        if (q[k].a == 0) continue;
        sum_r += q[k].r * weights[k];
        sum_g += q[k].g * weights[k];
        sum_b += q[k].b * weights[k];
        total += weights[k];
    }
    if (total <= 0) return nearest;
    const float inv = 1.0f / total;
    return {uint8_t(sum_r * inv + 0.5f), uint8_t(sum_g * inv + 0.5f), uint8_t(sum_b * inv + 0.5f), nearest.a};
}

// At the DS's resolution, only of a host's texture.
inline bool smoothed(const Polygon& p) { return g_smooth_textures && !p.sprite && (g_scale >= kTextureCacheScale || p.host_tex); }

inline Texel texture_at(const Polygon& p, float fs, float ft) {
    // A polygon drawn like a 2D sprite shows whole texels on whole native pixels: smoothing them
    // would only blur its pixel art (the characters on the field maps, the menus drawn in 3D).
    if (smoothed(p) && p.decoded) return sample_bilinear(p, fs, ft);
    return sample(p, fs, ft);
}

// ============================================================================================
// Shading and blending
// ============================================================================================

// 5-bit to the 6-bit form the hardware computes in.
inline uint32_t widen6(uint32_t c) { return c ? c * 2 + 1 : 0; }

inline uint32_t modulate6(uint32_t a, uint32_t b) { return ((widen6(a) + 1) * (widen6(b) + 1) - 1) / 64; }

// Product of two 5-bit components the hardware way, tabulated: it runs for every channel of
// every textured pixel.
const auto g_modulate = [] {
    std::array<std::array<uint8_t, 32>, 32> table{};
    for (uint32_t a = 0; a < 32; a++) {
        for (uint32_t b = 0; b < 32; b++) table[a][b] = uint8_t(modulate6(a, b) >> 1);
    }
    return table;
}();

inline uint8_t modulate5(uint32_t a, uint32_t b) {
    if ((a | b) < 32) return g_modulate[a][b];
    return uint8_t(modulate6(a, b) >> 1);  // a vertex color above 31
}

// The pixel color and alpha (5 bits each) from the vertex color and the texture.
GPU3D_INLINE Texel shade_texel(uint32_t mode, bool textured, uint32_t vr, uint32_t vg, uint32_t vb, const Texel& tx,
                               uint32_t poly_alpha, uint32_t disp3d) {
    if (mode == 2) {  // toon or highlight: the red component indexes the toon table
        const uint16_t toon = g_toon_table[std::min(vr, 31u)];
        const uint32_t tc0 = toon & 31u, tc1 = (toon >> 5) & 31u, tc2 = (toon >> 10) & 31u;
        if (disp3d & 2) {  // highlight: gray shade modulated, then the table color added
            const uint8_t shade5 = uint8_t(vr);
            const uint8_t r = uint8_t(std::min(31u, (modulate6(tx.r, shade5) + widen6(tc0)) >> 1));
            const uint8_t g = uint8_t(std::min(31u, (modulate6(tx.g, shade5) + widen6(tc1)) >> 1));
            const uint8_t b = uint8_t(std::min(31u, (modulate6(tx.b, shade5) + widen6(tc2)) >> 1));
            return {r, g, b, uint8_t(modulate6(tx.a, poly_alpha) >> 1)};
        }
        if (!textured) return {uint8_t(tc0), uint8_t(tc1), uint8_t(tc2), uint8_t(poly_alpha)};
        return {modulate5(tx.r, tc0), modulate5(tx.g, tc1), modulate5(tx.b, tc2), modulate5(tx.a, poly_alpha)};
    }
    if (!textured) return {uint8_t(vr), uint8_t(vg), uint8_t(vb), uint8_t(poly_alpha)};
    if (mode == 1) {  // decal
        if (tx.a == 0) return {uint8_t(vr), uint8_t(vg), uint8_t(vb), uint8_t(poly_alpha)};
        if (tx.a == 31) return {tx.r, tx.g, tx.b, uint8_t(poly_alpha)};
        auto decal = [&](uint32_t tc5, uint32_t vc5) {
            return uint8_t(((widen6(tc5) * tx.a + widen6(vc5) * (31 - tx.a)) / 31) >> 1);
        };
        return {decal(tx.r, vr), decal(tx.g, vg), decal(tx.b, vb), uint8_t(poly_alpha)};
    }
    return {modulate5(tx.r, vr), modulate5(tx.g, vg), modulate5(tx.b, vb), modulate5(tx.a, poly_alpha)};
}

uint16_t pack555(const Texel& t) { return uint16_t(t.r | t.g << 5 | t.b << 10); }

// Alpha blend of two BGR555 colors, `a` (0-31) being the weight of src.
uint16_t alpha_blend(uint16_t src, uint16_t dst, uint32_t a) {
    uint16_t out = 0;
    for (int shift = 0; shift < 15; shift += 5) {
        const uint32_t s = (src >> shift) & 31, d = (dst >> shift) & 31;
        out |= uint16_t(((s * (a + 1) + d * (31 - a)) / 32) << shift);
    }
    return out;
}

// 24-bit depth buffer value (W-buffer or Z-buffer).
GPU3D_INLINE uint32_t depth_of_w(float w) { return uint32_t(std::clamp(w, 0.0f, float(0xFFFFFF))); }
GPU3D_INLINE uint32_t depth_of_z(float z) {
    const float d = (z * 0x4000 + 0x3FFF) * 0x200;
    return uint32_t(std::clamp(d, 0.0f, float(0xFFFFFF)));
}

// ============================================================================================
// Rasterizer
// ============================================================================================

// True when all vertices share the same clip w (screen-parallel 2D-in-3D quad) and every
// outline edge is strictly horizontal or vertical in screen space. On DS hardware, horizontal
// and vertical edges have full coverage (no anti-aliasing slope); skipping edge-AA dimming and
// shared_edges avoids half-pixel fringes on UI / veil borders and avoids cross-quadrant bleed
// across internal dialogue box seams.
bool is_axis_aligned_screen_poly(const Polygon& p) {
    if (p.count < 3) return false;
    const float w0 = p.vert[0].w;
    for (int i = 1; i < p.count; i++) {
        if (std::fabs(p.vert[i].w - w0) > w0 * 1e-3f) return false;
    }
    for (int i = 0; i < p.count; i++) {
        const Vertex& a = p.vert[i];
        const Vertex& b = p.vert[(i + 1) % p.count];
        if (std::fabs(b.x - a.x) > 1e-3f && std::fabs(b.y - a.y) > 1e-3f) return false;
    }
    return true;
}

bool drawn_straight(const Polygon& p);

// Reverses the DS hardware integer-origin flip bias on a mirrored 2D-in-3D sprite polygon.
// Real DS hardware interpolates texture coordinates at integer pixel origins (x, y) rather
// than pixel centers (x + 0.5, y + 0.5). When a game flips a sprite axis (du/dx < 0 or
// dv/dy < 0), it subtracts a uniform fractional offset delta in (0, 1) from every vertex on
// that axis (e.g. -0.5 for IE1/IE2 dialogue boxes: u in [127.5, -0.5], v in [39.5, 6.5];
// -1/16 for flipped field characters: u in [31.9375, -0.0625]) so floor(u) at integer x0
// selects texel u_max - 1 instead of u_max. Under continuous pixel-center rasterization
// (x + 0.5)/scale, that -delta offset shifts the flipped axis by delta native pixels and
// pushes the final delta*scale columns/rows below 0, wrapping repeating textures onto the
// opposite edge (producing a vertical line beside dialogue boxes in widescreen).
// Adding +delta back maps every subpixel of native pixel i identically to DS floor(u(x0 + i))
// at every 3D resolution (1x..8x). A larger picture (a mod's, a technique's name; never a
// sprite, looks_like_sprite) stands for the same texture and needs it too.
void sprite_flip_uv_bias(const Polygon& p, float& u_bias, float& v_bias) {
    u_bias = 0.0f;
    v_bias = 0.0f;
    if (p.count < 3 || !(p.sprite || (p.hd_texels && drawn_straight(p)))) return;
    const Vertex& a = p.vert[0];
    int best = 1;
    float best_area = 0.0f;
    for (int k = 1; k + 1 < p.count; k++) {
        const Vertex &b = p.vert[k], &c = p.vert[k + 1];
        const float area = std::fabs((b.x - a.x) * (c.y - a.y) - (c.x - a.x) * (b.y - a.y));
        if (area > best_area) best_area = area, best = k;
    }
    if (best_area < 1e-4f) return;
    const Vertex &b = p.vert[best], &c = p.vert[best + 1];
    const float x1 = b.x - a.x, y1 = b.y - a.y, x2 = c.x - a.x, y2 = c.y - a.y;
    const float det = x1 * y2 - x2 * y1;
    if (std::fabs(det) < 1e-4f) return;
    const float du_dx = ((b.u - a.u) * y2 - (c.u - a.u) * y1) / det;
    const float du_dy = ((c.u - a.u) * x1 - (b.u - a.u) * x2) / det;
    const float dv_dx = ((b.v - a.v) * y2 - (c.v - a.v) * y1) / det;
    const float dv_dy = ((c.v - a.v) * x1 - (b.v - a.v) * x2) / det;
    const bool quarter_turn = std::fabs(du_dx) < std::fabs(du_dy);
    const float u_slope = quarter_turn ? du_dy : du_dx;
    const float v_slope = quarter_turn ? dv_dx : dv_dy;

    auto axis_bias = [&](float slope, float Vertex::*coord) -> float {
        if (slope >= 0.0f) return 0.0f;
        float common = -1.0f;
        for (int i = 0; i < p.count; i++) {
            const float val = p.vert[i].*coord;
            if (std::fabs(val - std::round(val)) < 1e-3f) return 0.0f;
            const float d = std::ceil(val) - val;
            if (d <= 1e-3f || d >= 1.0f - 1e-3f) return 0.0f;
            if (common < 0.0f) common = d;
            else if (std::fabs(d - common) > 1e-3f) return 0.0f;
        }
        return common > 0.0f ? common : 0.0f;
    };
    u_bias = axis_bias(u_slope, &Vertex::u);
    v_bias = axis_bias(v_slope, &Vertex::v);
}

// What a polygon needs per pixel, worked out once.
struct PolySetup {
    uint32_t attr, alpha, mode, id, disp3d, alpha_ref;
    bool wireframe, alpha_test, blending, antialias, depth_equal, update_depth, shadow_mask;
    bool axis_aligned;  // screen-parallel rectangle: horizontal/vertical edges never get AA slope dimming
    bool shared_edges;  // anti-aliased opaque polygon: also draws over the far half of its edge pixels
    float scale;
};

PolySetup setup_polygon(const Polygon& p, uint32_t disp3d, uint32_t alpha_ref) {
    PolySetup s;
    s.attr = p.attr;
    s.alpha = (p.attr >> 16) & 31;
    s.wireframe = s.alpha == 0;  // only the outline is drawn, opaque
    if (s.wireframe) s.alpha = 31;
    s.mode = (p.attr >> 4) & 3;
    s.id = (p.attr >> 24) & 63;
    s.disp3d = disp3d;
    s.alpha_test = s.disp3d & 4;
    s.alpha_ref = alpha_ref;
    s.blending = s.disp3d & 8;
    s.antialias = s.disp3d & 0x10;
    s.depth_equal = p.attr & (1u << 14);
    s.update_depth = !p.translucent || (p.attr & (1u << 11));
    s.shadow_mask = s.mode == 3 && s.id == 0;
    s.axis_aligned = is_axis_aligned_screen_poly(p);
    s.shared_edges = s.antialias && !s.axis_aligned && !p.translucent && !s.wireframe && s.mode != 3;
    s.scale = float(g_scale);
    return s;
}

// How far apart two polygons' depths may be for them to share an edge (as for DEPTH_TEST_EQUAL).
constexpr uint32_t kSharedEdgeDepth = 0x200;

// Precomputed fan-triangle setup, built once per frame before horizontal scanline bands run in
// parallel: avoids duplicating setup across bands, culls empty triangles up front, and replaces
// per-pixel area divisions with inv_area multiplies while keeping identical results at any thread count.
// The DS interpolates colors with four more bits, all set at the vertices: rounded down at a pixel, a color that does not
// change over the polygon stays what it is.
constexpr float kColorFraction = 15 / 16.0f;

struct TriSetup {
    const Polygon* poly;
    PolySetup ps;
    float ex[3], ey[3], ox[3], oy[3];
    float to_pixels[3];
    float limit[3];
    float inv_area, abs_area;
    int x0, x1, y0, y1;
    int orient;
    uint32_t fog_flag;
    uint32_t equal_tol;
    float z0, dz1, dz2;
    float inv_w[3], diw1, diw2;
    float rgb_w[3][3];
    float u_w[3], v_w[3];
    bool outline[3];
    bool textured;
};

std::vector<TriSetup> g_tris;
std::vector<uint32_t> g_strip_counts;
std::vector<uint32_t> g_strip_offsets;
std::vector<uint32_t> g_strip_tris;
int g_threads_override = 0;  // gpu3d_set_threads: 0 = auto / NTR_3D_THREADS, >= 1 = explicit count
int g_last_active_bands = 1;

// Where a corner goes at the DS's own size. The hardware cuts a corner's place down to a whole
// pixel and reads the polygon at each pixel's top left; here pixels are read at their centre, so
// the whole place moves by half a pixel, a hair less so that the last row and column stay out as on
// the DS. Enlarged pictures keep the exact place.
float ds_corner(float at) { return std::floor(at + 1.0f / 4096) + 0.5f - 1.0f / 256; }

// A corner of a triangle to draw: its place in the picture's pixels, and what it carries.
struct Corner {
    float x, y, z, inv_w;
    float rgb_w[3], u_w, v_w;  // divided by w
};

// What the triangles of one polygon share.
struct PolyShared {
    const Polygon* poly;
    PolySetup ps;
    float reach;
    bool textured;
};

// `outline`: bit i for the side opposite corner i, when it is one of the polygon's own sides.
void add_triangle(const PolyShared& s, const Corner& a, const Corner& b, const Corner& c, uint32_t outline) {
    const Corner* v[3] = {&a, &b, &c};
    const float area = (b.x - a.x) * (c.y - a.y) - (c.x - a.x) * (b.y - a.y);
    const float abs_area = std::fabs(area);
    if (abs_area < 1e-6f) return;
    const int x0 = std::max(0, int(std::floor(std::min({a.x, b.x, c.x}) - s.reach)));
    const int x1 = std::min(g_width - 1, int(std::ceil(std::max({a.x, b.x, c.x}) + s.reach)));
    const int y0 = std::max(0, int(std::floor(std::min({a.y, b.y, c.y}) - s.reach)));
    const int y1 = std::min(g_height - 1, int(std::ceil(std::max({a.y, b.y, c.y}) + s.reach)));
    if (x0 > x1 || y0 > y1) return;

    TriSetup& tri = g_tris.emplace_back();
    tri.poly = s.poly;
    tri.ps = s.ps;
    tri.textured = s.textured;
    tri.inv_area = 1.0f / area;
    tri.abs_area = abs_area;
    tri.x0 = x0;
    tri.x1 = x1;
    tri.y0 = y0;
    tri.y1 = y1;
    tri.orient = area > 0 ? 1 : -1;
    tri.fog_flag = (s.ps.attr >> 15) & 1 ? kFog : 0;
    tri.equal_tol = s.poly->w_depth ? 0xFFu : 0x200u;
    for (int i = 0; i < 3; i++) {  // edge i lies opposite corner i
        const Corner &from = *v[(i + 1) % 3], &to = *v[(i + 2) % 3];
        tri.outline[i] = (outline >> i) & 1;
        tri.ex[i] = to.x - from.x;
        tri.ey[i] = to.y - from.y;
        // Measured from the same end by the triangles on both sides: no pixel on it is left out by both.
        const Corner& end = from.y < to.y || (from.y == to.y && from.x < to.x) ? from : to;
        tri.ox[i] = end.x;
        tri.oy[i] = end.y;
        const float len = std::hypot(tri.ex[i], tri.ey[i]);
        tri.to_pixels[i] = len > 0 ? abs_area / len : 0;
        tri.limit[i] = tri.outline[i] && tri.to_pixels[i] > 0 ? -s.reach / tri.to_pixels[i] : 0.0f;
        tri.inv_w[i] = v[i]->inv_w;
        for (int k = 0; k < 3; k++) tri.rgb_w[i][k] = v[i]->rgb_w[k];
        tri.u_w[i] = v[i]->u_w;
        tri.v_w[i] = v[i]->v_w;
    }
    tri.z0 = a.z;
    tri.dz1 = b.z - a.z;
    tri.dz2 = c.z - a.z;
    tri.diw1 = b.inv_w - a.inv_w;
    tri.diw2 = c.inv_w - a.inv_w;
}

// `t` of the way from a to b on the screen. What a corner carries divided by w is linear there.
Corner corner_between(const Corner& a, const Corner& b, float t) {
    if (t <= 0.0f) return a;
    if (t >= 1.0f) return b;
    auto mix = [t](float from, float to) { return from + (to - from) * t; };
    Corner c;
    c.x = mix(a.x, b.x), c.y = mix(a.y, b.y), c.z = mix(a.z, b.z), c.inv_w = mix(a.inv_w, b.inv_w);
    for (int k = 0; k < 3; k++) c.rgb_w[k] = mix(a.rgb_w[k], b.rgb_w[k]);
    c.u_w = mix(a.u_w, b.u_w), c.v_w = mix(a.v_w, b.v_w);
    return c;
}

// How many pieces a side the polygon needs to look as on the DS, 1 for the plain fan of triangles.
// The DS fills each row from the polygon's left side to its right side. That is the same picture as
// a fan when the colors and texture coordinates go straight across the polygon. When they do not
// (a floor whose corners are lit differently), a fan shows a crease along its diagonal.
// Judged from the exact places, in the DS's pixels: whole ones would bend what is straight.
int row_fill_pieces(const PolyShared& s, const Corner* carried) {
    const int n = s.poly->count;
    if (n < 4 || s.ps.wireframe) return 1;  // a wireframe shows its sides alone
    Corner at[10];
    for (int i = 0; i < n; i++) at[i] = carried[i], at[i].x = s.poly->vert[i].x, at[i].y = s.poly->vert[i].y;
    float x0 = at[0].x, x1 = x0, y0 = at[0].y, y1 = y0;
    int turns = 0;
    for (int i = 0; i < n; i++) {
        const Corner &a = at[i], &b = at[(i + 1) % n], &c = at[(i + 2) % n];
        const float turn = (b.x - a.x) * (c.y - b.y) - (c.x - b.x) * (b.y - a.y);
        turns |= turn > 0.05f ? 1 : turn < -0.05f ? 2 : 0;
        x0 = std::min(x0, a.x), x1 = std::max(x1, a.x);
        y0 = std::min(y0, a.y), y1 = std::max(y1, a.y);
    }
    constexpr float kPiece = 4.0f;  // none smaller than this
    const float size = std::min(x1 - x0, y1 - y0);
    if (size < kPiece) return 1;
    const int least = turns == 3 ? 2 : 1;  // a fan covers more than a folded polygon (the end of a ribbon)
    // The widest triangle of the fan says what the other corners would carry, were it all straight.
    int best = 1;
    float best_area = 0.0f;
    for (int k = 1; k + 1 < n; k++) {
        const float area = std::fabs((at[k].x - at[0].x) * (at[k + 1].y - at[0].y) -
                                     (at[k + 1].x - at[0].x) * (at[k].y - at[0].y));
        if (area > best_area) best_area = area, best = k;
    }
    if (best_area < 1.0f) return least;
    const Corner &a = at[0], &b = at[best], &c = at[best + 1];
    const float inv = 1.0f / ((b.x - a.x) * (c.y - a.y) - (c.x - a.x) * (b.y - a.y));
    float bend = 0.0f;  // in color steps
    for (int i = 1; i < n; i++) {
        if (i == best || i == best + 1) continue;
        const Corner& d = at[i];
        const float kb = ((d.x - a.x) * (c.y - a.y) - (c.x - a.x) * (d.y - a.y)) * inv;
        const float kc = ((b.x - a.x) * (d.y - a.y) - (d.x - a.x) * (b.y - a.y)) * inv;
        const float w = 1.0f / d.inv_w;
        auto off = [&](float va, float vb, float vc, float vd) {
            return std::fabs(va + (vb - va) * kb + (vc - va) * kc - vd) * w;
        };
        for (int k = 0; k < 3; k++) bend = std::max(bend, off(a.rgb_w[k], b.rgb_w[k], c.rgb_w[k], d.rgb_w[k]));
        if (s.textured) {
            bend = std::max({bend, off(a.u_w, b.u_w, c.u_w, d.u_w), off(a.v_w, b.v_w, c.v_w, d.v_w)});
        }
    }
    if (bend < 1.5f) return least;
    // A piece's own fan is off by a quarter of its share of the bend at most.
    return std::clamp(int(std::ceil(std::sqrt(std::min(bend, 64.0f)))), 2, std::clamp(int(std::ceil(size / kPiece)), 2, 8));
}

// The polygon filled as the DS does: cut into bands at the height of each corner, so that a band has
// one side on the left and one on the right, then into small pieces that follow its rows. False, and
// nothing drawn, when a band has more sides (whole pixels can fold a thin corner).
bool add_row_filled(const PolyShared& s, const Corner* at, int n, int pieces) {
    float heights[10];
    for (int i = 0; i < n; i++) heights[i] = at[i].y;
    std::sort(heights, heights + n);
    const float top = heights[0], bottom = heights[n - 1];
    // The points of the outline at height y, inside the band from y0 to y1.
    auto sides = [&](float y0, float y1, float y, Corner& left, Corner& right) {
        int found = 0;
        for (int i = 0; i < n; i++) {
            const Corner *a = &at[i], *b = &at[(i + 1) % n];
            if (a->y > b->y) std::swap(a, b);
            if (a->y > y0 || b->y < y1) continue;
            Corner c = corner_between(*a, *b, (y - a->y) / (b->y - a->y));
            c.y = y;
            (found++ == 0 ? left : right) = c;
        }
        return found == 2;
    };
    // Whether a level side of the outline passes at (x, y): a polygon folded inwards has some between its ends.
    auto level_side = [&](float x, float y) {
        for (int i = 0; i < n; i++) {
            const Corner &a = at[i], &b = at[(i + 1) % n];
            if (std::fabs(a.y - y) < 1e-2f && std::fabs(b.y - y) < 1e-2f && (a.x <= x) != (b.x <= x)) return true;
        }
        return false;
    };
    bool swapped[9] = {};  // which side comes first shows in the middle of a band: both may meet at its ends
    for (int band = 0; band + 1 < n; band++) {
        const float y0 = heights[band], y1 = heights[band + 1];
        if (y1 - y0 < 1e-3f) continue;
        Corner left{}, right{};
        if (!sides(y0, y1, (y0 + y1) * 0.5f, left, right)) return false;
        swapped[band] = left.x > right.x;
    }
    for (int band = 0; band + 1 < n; band++) {
        const float y0 = heights[band], y1 = heights[band + 1];
        if (y1 - y0 < 1e-3f) continue;
        const int rows = std::max(1, int(std::ceil(float(pieces) * (y1 - y0) / (bottom - top))));
        Corner line[2][9];
        for (int row = 0; row <= rows; row++) {
            Corner left{}, right{};
            const float y = row == rows ? y1 : y0 + (y1 - y0) * float(row) / float(rows);
            sides(y0, y1, y, left, right);
            if (swapped[band]) std::swap(left, right);
            // A cut side is no longer quite the straight one of the polygon next to it: no gap between them.
            left.x -= 1.0f / 1024, right.x += 1.0f / 1024;
            Corner* const now = line[row & 1];
            const Corner* const before = line[~row & 1];
            for (int i = 0; i <= pieces; i++) now[i] = corner_between(left, right, float(i) / float(pieces));
            if (row == 0) continue;
            for (int i = 0; i < pieces; i++) {
                const uint32_t first = i == 0, last = i == pieces - 1;
                const uint32_t above =
                    row == 1 && (y0 - top < 1e-2f || level_side((before[i].x + before[i + 1].x) * 0.5f, y0));
                const uint32_t below =
                    row == rows && (bottom - y1 < 1e-2f || level_side((now[i].x + now[i + 1].x) * 0.5f, y1));
                add_triangle(s, before[i], before[i + 1], now[i + 1], above << 2 | last);
                add_triangle(s, before[i], now[i + 1], now[i], below | first << 1);
            }
        }
    }
    return true;
}

void build_triangles(const std::vector<Polygon>& list, uint32_t disp3d, uint32_t alpha_ref) {
    g_tris.clear();
    if (list.empty()) return;
    g_tris.reserve(list.size() * 2);
    // Not for a native picture between enlarged ones (fast forward, light frames): it would jump.
    const bool ds_size = g_scale == 1 && g_scale_wanted == 1;
    for (const Polygon& p : list) {
        if (p.count < 3 || p.lifted) continue;
        PolyShared s;
        s.poly = &p;
        s.ps = setup_polygon(p, disp3d, alpha_ref);
        s.reach = s.ps.shared_edges ? 0.5f * s.ps.scale : 0.0f;
        // Filter polygons completely outside [0, g_height - 1] before per-triangle setup.
        const int poly_y0 = int(std::floor(p.y_top * s.ps.scale - s.reach));
        const int poly_y1 = int(std::ceil(p.y_bottom * s.ps.scale + s.reach));
        if (poly_y1 < 0 || poly_y0 >= g_height) continue;
        s.textured = tex_format(p.teximage) != 0 && (disp3d & 1u) != 0;
        float u_bias = 0.0f, v_bias = 0.0f;
        if (s.textured && !ds_size) sprite_flip_uv_bias(p, u_bias, v_bias);
        Corner at[10];
        for (int i = 0; i < p.count; i++) {
            const Vertex& v = p.vert[i];
            Corner& c = at[i];
            c.x = ds_size ? ds_corner(v.x) : v.x * s.ps.scale;
            c.y = ds_size ? ds_corner(v.y) : v.y * s.ps.scale;
            // The DS keeps 15 bits of a corner's depth: of two characters at nearly the same one, the first drawn wins.
            c.z = p.w_depth ? v.z : std::trunc(v.z * 0x4000) / 0x4000;
            c.inv_w = 1.0f / v.w;
            for (int k = 0; k < 3; k++) c.rgb_w[k] = (v.rgb[k] + kColorFraction) * c.inv_w;
            c.u_w = (v.u + u_bias) * c.inv_w;
            c.v_w = (v.v + v_bias) * c.inv_w;
        }
        const int pieces = row_fill_pieces(s, at);
        if (pieces > 1 && add_row_filled(s, at, p.count, pieces)) continue;
        // Only the polygon's own sides count as its outline, not the diagonals between fan triangles.
        for (int k = 1; k + 1 < p.count; k++) {
            add_triangle(s, at[0], at[k], at[k + 1], 1u | uint32_t(k + 2 == p.count) << 1 | uint32_t(k == 1) << 2);
        }
    }
}

// Bins triangle indices into disjoint horizontal strips in exact submission order so each strip
// only visits triangles overlapping [y_start, y_end) without scanning the entire triangle list.
void bin_triangles_to_strips(int strip_rows, int num_strips) {
    g_strip_counts.assign(size_t(num_strips), 0u);
    for (const TriSetup& tri : g_tris) {
        const int s0 = tri.y0 / strip_rows;
        const int s1 = tri.y1 / strip_rows;
        for (int s = s0; s <= s1; s++) g_strip_counts[size_t(s)]++;
    }
    g_strip_offsets.resize(size_t(num_strips) + 1);
    uint32_t total = 0;
    for (int s = 0; s < num_strips; s++) {
        g_strip_offsets[size_t(s)] = total;
        total += g_strip_counts[size_t(s)];
    }
    g_strip_offsets[size_t(num_strips)] = total;
    g_strip_tris.resize(total);
    for (int s = 0; s < num_strips; s++) g_strip_counts[size_t(s)] = g_strip_offsets[size_t(s)];
    for (uint32_t i = 0; i < uint32_t(g_tris.size()); i++) {
        const int s0 = g_tris[i].y0 / strip_rows;
        const int s1 = g_tris[i].y1 / strip_rows;
        for (int s = s0; s <= s1; s++) g_strip_tris[g_strip_counts[size_t(s)]++] = i;
    }
}

// Four neighbouring pixels of a row of a triangle, in the same operations as one at a time and in the same order: to the
// bit, what they would each get.
struct Four {
    alignas(16) float b0[4], b1[4], b2[4];  // the weights of the corners
    alignas(16) float w[4], s[4], t[4];
    alignas(16) uint32_t depth[4];
    alignas(16) int32_t si[4], ti[4];  // s and t rounded down

#if defined(__SSE2__) && !defined(NTR_PLAIN_FOUR)  // the test draws with both
    static inline __m128 sum(__m128 a, __m128 b, __m128 c) { return _mm_add_ps(_mm_add_ps(a, b), c); }
    static inline __m128i floor4(__m128 f) {
        const __m128i i = _mm_cvttps_epi32(f);
        return _mm_add_epi32(i, _mm_castps_si128(_mm_cmplt_ps(f, _mm_cvtepi32_ps(i))));
    }
    static inline __m128i depth_from(__m128 d) {
        return _mm_cvttps_epi32(_mm_min_ps(_mm_max_ps(d, _mm_setzero_ps()), _mm_set1_ps(float(0xFFFFFF))));
    }
    inline __m128 inv_w(const TriSetup& tri) const {
        return sum(_mm_set1_ps(tri.inv_w[0]), _mm_mul_ps(_mm_load_ps(b1), _mm_set1_ps(tri.diw1)),
                   _mm_mul_ps(_mm_load_ps(b2), _mm_set1_ps(tri.diw2)));
    }
    // A bit for each of the pixels from x on inside the three edges.
    GPU3D_INLINE int edges(const TriSetup& tri, int x, float row0, float row1, float row2) {
        const __m128 px = _mm_add_ps(_mm_cvtepi32_ps(_mm_setr_epi32(x, x + 1, x + 2, x + 3)), _mm_set1_ps(0.5f));
        const auto edge = [&](int i, float row, float* to) {
            const __m128 b = _mm_mul_ps(_mm_sub_ps(_mm_set1_ps(row), _mm_mul_ps(_mm_set1_ps(tri.ey[i]), _mm_sub_ps(px, _mm_set1_ps(tri.ox[i])))),
                                        _mm_set1_ps(tri.inv_area));
            _mm_store_ps(to, b);
            return _mm_cmpnlt_ps(b, _mm_set1_ps(tri.limit[i]));
        };
        return _mm_movemask_ps(_mm_and_ps(_mm_and_ps(edge(0, row0, b0), edge(1, row1, b1)), edge(2, row2, b2)));
    }
    GPU3D_INLINE void depths(const TriSetup& tri, bool w_depth) {
        if (w_depth) {
            const __m128 far = _mm_div_ps(_mm_set1_ps(1.0f), inv_w(tri));
            _mm_store_ps(w, far);
            _mm_store_si128(reinterpret_cast<__m128i*>(depth), depth_from(far));
            return;
        }
        const __m128 z = sum(_mm_set1_ps(tri.z0), _mm_mul_ps(_mm_load_ps(b1), _mm_set1_ps(tri.dz1)),
                             _mm_mul_ps(_mm_load_ps(b2), _mm_set1_ps(tri.dz2)));
        const __m128 d = _mm_mul_ps(_mm_add_ps(_mm_mul_ps(z, _mm_set1_ps(0x4000)), _mm_set1_ps(0x3FFF)), _mm_set1_ps(0x200));
        _mm_store_si128(reinterpret_cast<__m128i*>(depth), depth_from(d));
    }
    // A bit for each of them closer than what the picture has (both under 2^31).
    GPU3D_INLINE int in_front(const uint32_t* there) const {
        const __m128i now = _mm_loadu_si128(reinterpret_cast<const __m128i*>(there));
        return _mm_movemask_ps(_mm_castsi128_ps(_mm_cmplt_epi32(_mm_load_si128(reinterpret_cast<const __m128i*>(depth)), now)));
    }
    GPU3D_INLINE void places(const TriSetup& tri, bool w_depth, bool textured) {
        __m128 far;
        if (w_depth) far = _mm_load_ps(w);
        else _mm_store_ps(w, far = _mm_div_ps(_mm_set1_ps(1.0f), inv_w(tri)));
        if (!textured) return;
        const auto along = [&](const float (&of)[3], float* to, int32_t* down) {
            const __m128 v = _mm_mul_ps(sum(_mm_mul_ps(_mm_load_ps(b0), _mm_set1_ps(of[0])), _mm_mul_ps(_mm_load_ps(b1), _mm_set1_ps(of[1])),
                                            _mm_mul_ps(_mm_load_ps(b2), _mm_set1_ps(of[2]))), far);
            _mm_store_ps(to, v);
            _mm_store_si128(reinterpret_cast<__m128i*>(down), floor4(v));
        };
        along(tri.u_w, s, si), along(tri.v_w, t, ti);
    }
#elif defined(GPU3D_NEON) && !defined(NTR_PLAIN_FOUR)  // phones, Macs: never a fused operation, which would round otherwise
    static inline float32x4_t sum(float32x4_t a, float32x4_t b, float32x4_t c) { return vaddq_f32(vaddq_f32(a, b), c); }
    // What does not fit is INT32_MIN before the rounding, as on a PC.
    static inline int32x4_t floor4(float32x4_t f) {
        const uint32x4_t fits = vandq_u32(vcgeq_f32(f, vdupq_n_f32(-0x1p31f)), vcltq_f32(f, vdupq_n_f32(0x1p31f)));
        const int32x4_t i = vbslq_s32(fits, vcvtq_s32_f32(f), vdupq_n_s32(INT32_MIN));
        return vaddq_s32(i, vreinterpretq_s32_u32(vcltq_f32(f, vcvtq_f32_s32(i))));
    }
    static inline int bits(uint32x4_t lanes) {
        alignas(16) static constexpr uint32_t kBit[4] = {1, 2, 4, 8};
        return int(vaddvq_u32(vandq_u32(lanes, vld1q_u32(kBit))));
    }
    static inline uint32x4_t depth_from(float32x4_t d) {
        return vcvtq_u32_f32(vminq_f32(vmaxq_f32(d, vdupq_n_f32(0)), vdupq_n_f32(float(0xFFFFFF))));
    }
    inline float32x4_t inv_w(const TriSetup& tri) const {
        return sum(vdupq_n_f32(tri.inv_w[0]), vmulq_n_f32(vld1q_f32(b1), tri.diw1), vmulq_n_f32(vld1q_f32(b2), tri.diw2));
    }
    // A bit for each of the pixels from x on inside the three edges.
    GPU3D_INLINE int edges(const TriSetup& tri, int x, float row0, float row1, float row2) {
        alignas(16) static constexpr int32_t kNext[4] = {0, 1, 2, 3};
        const float32x4_t px = vaddq_f32(vcvtq_f32_s32(vaddq_s32(vdupq_n_s32(x), vld1q_s32(kNext))), vdupq_n_f32(0.5f));
        const auto outside = [&](int i, float row, float* to) {
            const float32x4_t b = vmulq_n_f32(vsubq_f32(vdupq_n_f32(row), vmulq_n_f32(vsubq_f32(px, vdupq_n_f32(tri.ox[i])), tri.ey[i])),
                                              tri.inv_area);
            vst1q_f32(to, b);
            return vcltq_f32(b, vdupq_n_f32(tri.limit[i]));
        };
        return bits(vmvnq_u32(vorrq_u32(vorrq_u32(outside(0, row0, b0), outside(1, row1, b1)), outside(2, row2, b2))));
    }
    GPU3D_INLINE void depths(const TriSetup& tri, bool w_depth) {
        if (w_depth) {
            const float32x4_t far = vdivq_f32(vdupq_n_f32(1.0f), inv_w(tri));
            vst1q_f32(w, far);
            vst1q_u32(depth, depth_from(far));
            return;
        }
        const float32x4_t z = sum(vdupq_n_f32(tri.z0), vmulq_n_f32(vld1q_f32(b1), tri.dz1), vmulq_n_f32(vld1q_f32(b2), tri.dz2));
        vst1q_u32(depth, depth_from(vmulq_n_f32(vaddq_f32(vmulq_n_f32(z, 0x4000), vdupq_n_f32(0x3FFF)), 0x200)));
    }
    // A bit for each of them closer than what the picture has.
    GPU3D_INLINE int in_front(const uint32_t* there) const { return bits(vcltq_u32(vld1q_u32(depth), vld1q_u32(there))); }
    GPU3D_INLINE void places(const TriSetup& tri, bool w_depth, bool textured) {
        float32x4_t far;
        if (w_depth) far = vld1q_f32(w);
        else vst1q_f32(w, far = vdivq_f32(vdupq_n_f32(1.0f), inv_w(tri)));
        if (!textured) return;
        const auto along = [&](const float (&of)[3], float* to, int32_t* down) {
            const float32x4_t v = vmulq_f32(sum(vmulq_n_f32(vld1q_f32(b0), of[0]), vmulq_n_f32(vld1q_f32(b1), of[1]),
                                                vmulq_n_f32(vld1q_f32(b2), of[2])), far);
            vst1q_f32(to, v);
            vst1q_s32(down, floor4(v));
        };
        along(tri.u_w, s, si), along(tri.v_w, t, ti);
    }
#else
    GPU3D_INLINE int edges(const TriSetup& tri, int x, float row0, float row1, float row2) {
        int inside = 0;
        for (int k = 0; k < 4; k++) {
            const float px = float(x + k) + 0.5f;
            b0[k] = (row0 - tri.ey[0] * (px - tri.ox[0])) * tri.inv_area;
            b1[k] = (row1 - tri.ey[1] * (px - tri.ox[1])) * tri.inv_area;
            b2[k] = (row2 - tri.ey[2] * (px - tri.ox[2])) * tri.inv_area;
            inside |= int(!(b0[k] < tri.limit[0]) && !(b1[k] < tri.limit[1]) && !(b2[k] < tri.limit[2])) << k;
        }
        return inside;
    }
    GPU3D_INLINE void depths(const TriSetup& tri, bool w_depth) {
        for (int k = 0; k < 4; k++) {
            if (w_depth) w[k] = 1.0f / (tri.inv_w[0] + b1[k] * tri.diw1 + b2[k] * tri.diw2);
            depth[k] = w_depth ? depth_of_w(w[k]) : depth_of_z(tri.z0 + b1[k] * tri.dz1 + b2[k] * tri.dz2);
        }
    }
    GPU3D_INLINE int in_front(const uint32_t* there) const {
        int front = 0;
        for (int k = 0; k < 4; k++) front |= int(depth[k] < there[k]) << k;
        return front;
    }
    GPU3D_INLINE void places(const TriSetup& tri, bool w_depth, bool textured) {
        for (int k = 0; k < 4; k++) {
            if (!w_depth) w[k] = 1.0f / (tri.inv_w[0] + b1[k] * tri.diw1 + b2[k] * tri.diw2);
            if (!textured) continue;
            s[k] = (b0[k] * tri.u_w[0] + b1[k] * tri.u_w[1] + b2[k] * tri.u_w[2]) * w[k];
            t[k] = (b0[k] * tri.v_w[0] + b1[k] * tri.v_w[1] + b2[k] * tri.v_w[2]) * w[k];
            si[k] = floor_to_int(s[k]), ti[k] = floor_to_int(t[k]);
        }
    }
#endif
};

#if defined(__GNUC__) && __BYTE_ORDER__ == __ORDER_LITTLE_ENDIAN__ && !defined(NTR_PLAIN_FOUR)
#define GPU3D_FOUR_DRAWN 1
// Most of a picture is made of two kinds of pixels of a textured polygon, lit, inside its sides and in front of what is
// there: where the texture hides all, and where something shows through. Four of those at once, with the vectors of gcc
// and clang: the operations of the general case below, in the same order. What is not surely one is left to it.
struct FourDrawn {
    typedef float F4 __attribute__((vector_size(16)));
    typedef int32_t I4 __attribute__((vector_size(16)));
    typedef uint16_t H4 __attribute__((vector_size(8)));
    typedef uint8_t B4 __attribute__((vector_size(4)));
    template <class V>
    GPU3D_INLINE static V load(const void* from) {
        V v;
        std::memcpy(&v, from, sizeof v);
        return v;
    }
    template <class V>
    GPU3D_INLINE static void store(void* to, const V& v) { std::memcpy(to, &v, sizeof v); }
    GPU3D_INLINE static I4 wide(H4 v) { return __builtin_convertvector(v, I4); }
    GPU3D_INLINE static I4 wide(B4 v) { return __builtin_convertvector(v, I4); }
    GPU3D_INLINE static I4 pick(I4 mask, I4 yes, I4 no) { return (mask & yes) | (~mask & no); }
    GPU3D_INLINE static F4 pick(I4 mask, F4 yes, F4 no) { return F4(pick(mask, I4(yes), I4(no))); }
    GPU3D_INLINE static F4 least(F4 a, F4 b) { return pick(b < a, b, a); }  // std::min
    GPU3D_INLINE static int bits(I4 lanes) {
#if defined(__SSE2__)
        return _mm_movemask_ps(_mm_castsi128_ps(__m128i(lanes)));
#elif defined(GPU3D_NEON)
        alignas(16) static constexpr uint32_t kBit[4] = {1, 2, 4, 8};
        return int(vaddvq_u32(vandq_u32(vreinterpretq_u32_s32(int32x4_t(lanes)), vld1q_u32(kBit))));
#else
        return (lanes[0] & 1) | (lanes[1] & 2) | (lanes[2] & 4) | (lanes[3] & 8);
#endif
    }
    GPU3D_INLINE static I4 lanes_of(int bits) {
        alignas(16) static constexpr int32_t kLanes[16][4] = {
            {0, 0, 0, 0},  {-1, 0, 0, 0},  {0, -1, 0, 0},  {-1, -1, 0, 0},  {0, 0, -1, 0},  {-1, 0, -1, 0},  {0, -1, -1, 0},  {-1, -1, -1, 0},
            {0, 0, 0, -1}, {-1, 0, 0, -1}, {0, -1, 0, -1}, {-1, -1, 0, -1}, {0, 0, -1, -1}, {-1, 0, -1, -1}, {0, -1, -1, -1}, {-1, -1, -1, -1}};
        return load<I4>(kLanes[bits]);
    }
    GPU3D_INLINE static I4 past_a_side(const Four& four) {
        return (load<F4>(four.b0) < 0.0f) | (load<F4>(four.b1) < 0.0f) | (load<F4>(four.b2) < 0.0f);
    }
    GPU3D_INLINE static I4 widen(I4 c) { return c + c - (c != 0); }  // widen6
    GPU3D_INLINE static I4 modulate(I4 a, I4 b) {                    // modulate5 of two values under 32
        const H4 x = __builtin_convertvector(widen(a) + 1, H4), y = __builtin_convertvector(widen(b) + 1, H4);
        return __builtin_convertvector(H4(x * y - 1), I4) >> 7;
    }

    const TriSetup& tri;
    const PolySetup& ps;
    const bool two_layers, dims;
    const int32_t solid_flags, veil_flags;
    const uint8_t sprite;

    FourDrawn(const TriSetup& t, const PolySetup& p, uint16_t window_flag, uint16_t glow_flag)
        : tri(t), ps(p), two_layers(p.antialias && p.mode != 3), dims(p.antialias && !p.axis_aligned),
          solid_flags(int32_t(kOpaque | window_flag | p.id | t.fog_flag)), veil_flags(int32_t(kTranslucent | glow_flag | t.fog_flag)),
          sprite(t.poly->sprite ? 1 : 0) {}

    // Whether what is behind draws nothing, but on a neighbour's edge or through an outline.
    static bool culls(const PolySetup& p) { return !p.shadow_mask && !p.depth_equal; }
    // Whether draw() knows such a polygon.
    static bool takes(const PolySetup& p, bool fast_nearest) { return fast_nearest && p.mode == 0 && !p.wireframe && !p.depth_equal; }

    // A bit for each pixel that may draw something: in front, or behind on an outline, or past a side of this polygon and on
    // the edge of a neighbour (the same tests as below).
    GPU3D_INLINE int may_draw(const Four& four, const uint32_t* depth_at, const uint16_t* flags_at) const {
        const I4 depth = load<I4>(four.depth), there = load<I4>(depth_at), flags = wide(load<H4>(flags_at));  // depths are under 2^24
        I4 may = depth < there;
        if (two_layers) may |= (flags & int32_t(kBorder)) != 0;
        if (ps.shared_edges) {
            const I4 gap = depth - there, far = (gap > int32_t(kSharedEdgeDepth)) | (gap < -int32_t(kSharedEdgeDepth));
            const I4 edge = ((flags & int32_t(kOpaque | kTranslucent)) == int32_t(kOpaque)) & ((flags & int32_t(kIdMask)) != int32_t(ps.id)) & ~far;
            may = pick(past_a_side(four), edge, may);
        }
        return bits(may);
    }

    // Draws those of `inside` that are of the two kinds, with their texels; the bits of the others.
    GPU3D_INLINE int draw(const Four& four, int inside, I4 tx, uint32_t* depth_at, uint16_t* flags_at, uint16_t* color_at,
                          uint8_t* alpha_at, uint8_t* sprite_at, Coverage* cov_at, uint8_t* tid_at) const {
        const F4 b0 = load<F4>(four.b0), b1 = load<F4>(four.b1), b2 = load<F4>(four.b2), w = load<F4>(four.w);
        const I4 depth = load<I4>(four.depth), there = load<I4>(depth_at);
        const auto lit = [&](int c) {
            return __builtin_convertvector((b0 * tri.rgb_w[0][c] + b1 * tri.rgb_w[1][c] + b2 * tri.rgb_w[2][c]) * w, I4);
        };
        const I4 vr = lit(0), vg = lit(1), vb = lit(2);
        const I4 known = ~past_a_side(four) & (depth < there) & (((vr | vg | vb) & ~31) == 0) & lanes_of(inside);
        const I4 alpha = modulate((tx >> 24) & 31, I4{} + int32_t(ps.alpha));
        I4 nothing = alpha == 0;
        if (ps.alpha_test) nothing |= alpha <= int32_t(ps.alpha_ref);
        const I4 flags = wide(load<H4>(flags_at)), under = wide(load<H4>(color_at)), under_alpha = wide(load<B4>(alpha_at));
        I4 color = modulate(tx & 31, vr) | modulate((tx >> 8) & 31, vg) << 5 | modulate((tx >> 16) & 31, vb) << 10;
        const I4 drawn = known & ~nothing, solid = drawn & (alpha == 31);
        I4 done = known & nothing, put = solid, now_alpha = alpha, now_flags{}, now_depth = depth;
        if (bits(solid)) {
            now_flags = (flags & ~int32_t(kTranslucent | kAntialias | kBorder | kGlow | kWindow | kIdMask | kFog)) | solid_flags;
            if (ps.disp3d & 0x30) now_flags |= edges(b0, b1, b2, solid, flags, under, under_alpha, there, cov_at, tid_at);
        }
        if (const I4 veil = drawn & ~solid; bits(veil)) {
            const I4 tid = wide(load<B4>(tid_at));
            const I4 again = ((flags & int32_t(kTranslucent)) != 0) & (tid == int32_t(ps.id));  // never twice over its own ID
            const I4 outline = two_layers ? (flags & int32_t(kBorder)) != 0 : I4{};             // one pixel at a time
            const I4 over = veil & ~outline & ~again;
            done |= veil & (again & ~outline);
            if (bits(over)) {
                put |= over;
                if (ps.blending) {
                    const I4 mixed = over & (under_alpha > 0);
                    const auto blend = [&](int shift) {
                        return ((((color >> shift) & 31) * (alpha + 1) + ((under >> shift) & 31) * (31 - alpha)) >> 5) << shift;
                    };
                    color = pick(mixed, blend(0) | blend(5) | blend(10), color);
                    now_alpha = pick(mixed & (under_alpha > alpha), under_alpha, now_alpha);
                }
                now_flags = pick(over, (flags & ~int32_t(kAntialias | kFog)) | veil_flags, now_flags);
                if (!ps.update_depth) now_depth = pick(over, there, now_depth);
                store(tid_at, __builtin_convertvector(pick(over, I4{} + int32_t(ps.id), tid), B4));
            }
        }
        store(flags_at, __builtin_convertvector(pick(put, now_flags, flags), H4));
        store(color_at, __builtin_convertvector(pick(put, color, under), H4));
        store(alpha_at, __builtin_convertvector(pick(put, now_alpha, under_alpha), B4));
        store(sprite_at, __builtin_convertvector(pick(put, I4{} + sprite, wide(load<B4>(sprite_at))), B4));
        store(depth_at, pick(put, now_depth, there));
        return inside & ~bits(done | put);
    }

    // The outline of a solid polygon: kBorder, kAntialias where it is partly covered, and what was under those pixels.
    GPU3D_INLINE I4 edges(F4 b0, F4 b1, F4 b2, I4 solid, I4 flags, I4 under, I4 under_alpha, I4 there, Coverage* cov_at,
                          const uint8_t* tid_at) const {
        F4 ed = F4{} + 1e9f;
        if (tri.outline[0]) ed = b0 * tri.to_pixels[0];
        if (tri.outline[1]) ed = least(ed, b1 * tri.to_pixels[1]);
        if (tri.outline[2]) ed = least(ed, b2 * tri.to_pixels[2]);
        const float scale = ps.scale;
        const I4 border = (ed < scale) & solid;
        const int on_border = bits(border);
        if (!on_border) return I4{};  // what the others cover is never read: only where kBorder or kAntialias is set
        I4 edge = border & int32_t(kBorder), amount = I4{} + 31;
        if (dims) {
            F4 cover = 0.5f + ed / scale;
            cover = pick(cover < 0.0f, F4{}, cover);
            cover = pick(1.0f < cover, F4{} + 1.0f, cover);
            amount = pick(ed < 0.5f * scale, __builtin_convertvector(cover * 31.0f + 0.5f, I4), amount);
            edge |= (amount < 31) & int32_t(kAntialias);
        }
        if (ps.antialias) {
            static_assert(sizeof(Coverage) == 8);
            const I4 low = under | under_alpha << 16 | amount << 24;
            const I4 id = ((flags & int32_t(kTranslucent)) != 0) & (wide(load<B4>(tid_at)) + 1);
            const I4 high = (there & 0xFFFFFF) | id << 24;
            for (int left = on_border; left; left &= left - 1) {
                const int k = std::countr_zero(uint32_t(left));
                const uint64_t both = uint32_t(low[k]) | uint64_t(uint32_t(high[k])) << 32;
                std::memcpy(cov_at + k, &both, sizeof both);
            }
        }
        return edge;
    }
};
#endif

// Rasterizes one precomputed fan triangle exclusively within the horizontal band [y_start, y_end).
// Every pixel write targets rows in [y_start, y_end), so bands never share rows or need atomics.
void rasterize_triangle_band(const TriSetup& tri, int y_start, int y_end) {
    const Polygon& p = *tri.poly;
    const PolySetup ps = tri.ps;
    const int ya = std::max(tri.y0, y_start);
    const int yb = std::min(tri.y1, y_end - 1);
    const int width = g_width;

    // Local copies keep hot geometry/texture fields in registers across uint8_t framebuffer stores.
    const float ex0 = tri.ex[0], ex1 = tri.ex[1], ex2 = tri.ex[2];
    const float oy0 = tri.oy[0], oy1 = tri.oy[1], oy2 = tri.oy[2];
    const float tp0 = tri.to_pixels[0], tp1 = tri.to_pixels[1], tp2 = tri.to_pixels[2];
    const bool ol0 = tri.outline[0], ol1 = tri.outline[1], ol2 = tri.outline[2];
    const double abs_area = double(tri.abs_area);
    const int orient = tri.orient;
    const int tri_x0 = tri.x0, tri_x1 = tri.x1;
    const uint32_t fog_flag = tri.fog_flag;
    const uint32_t equal_tol = tri.equal_tol;
    const float inv_w0 = tri.inv_w[0], inv_w1 = tri.inv_w[1], inv_w2 = tri.inv_w[2];
    const float rw00 = tri.rgb_w[0][0], rw10 = tri.rgb_w[1][0], rw20 = tri.rgb_w[2][0];
    const float rw01 = tri.rgb_w[0][1], rw11 = tri.rgb_w[1][1], rw21 = tri.rgb_w[2][1];
    const float rw02 = tri.rgb_w[0][2], rw12 = tri.rgb_w[1][2], rw22 = tri.rgb_w[2][2];
    const float uw0 = tri.u_w[0], uw1 = tri.u_w[1], uw2 = tri.u_w[2];
    const float vw0 = tri.v_w[0], vw1 = tri.v_w[1], vw2 = tri.v_w[2];
    const bool w_depth = p.w_depth;
    const bool textured = tri.textured;
    const uint8_t poly_sprite = p.sprite ? 1 : 0;
    const uint16_t glow_flag = p.glow ? kGlow : 0, window_flag = p.window ? kWindow : 0;
    const float half_scale = 0.5f * ps.scale;

    const uint32_t tex = p.teximage;
    const uint32_t tex_w_shift = ((tex >> 20) & 7u) + 3u;
    const int32_t tex_w = 1 << tex_w_shift, tex_h = tex_height(tex);
    const int32_t tex_w_mask = tex_w - 1, tex_h_mask = tex_h - 1;
    const bool repeat_s = (tex & (1u << 16)) != 0, repeat_t = (tex & (1u << 17)) != 0;
    const bool flip_s = (tex & (1u << 18)) != 0, flip_t = (tex & (1u << 19)) != 0;
    const Texel* const decoded = p.decoded;
    const bool fast_nearest = textured && decoded && !p.hd_texels && !p.letters && !smoothed(p);
    const bool fast_repeat = fast_nearest && repeat_s && repeat_t && !flip_s && !flip_t;

    // What is behind draws nothing, unless it marks a volume, goes on a neighbour's edge or shows through an outline.
    [[maybe_unused]] const bool hides = !ps.shadow_mask && !ps.shared_edges && !ps.depth_equal;
    [[maybe_unused]] const bool outlines = ps.antialias && ps.mode != 3;
#ifdef GPU3D_FOUR_DRAWN
    const FourDrawn together(tri, ps, window_flag, glow_flag);
    const bool culled = FourDrawn::culls(ps), drawn_together = FourDrawn::takes(ps, fast_nearest);
#endif

    uint32_t* const depth_base = g_depth.data();
    uint16_t* const flags_base = g_flags.data();
    uint16_t* const color_base = g_back.color.data();
    uint8_t* const alpha_base = g_back.alpha.data();
    uint8_t* const sprite_base = g_back.sprite.data();
    Coverage* const cov_base = g_coverage.data();
    uint8_t* const tid_base = g_translucent_id.data();

    for (int y = ya; y <= yb; y++) {
        const float py = y + 0.5f;
        // The span of pixel centres inside all three edges, one pixel wider on each side; the
        // exact test below still decides each pixel.
        double lo = tri_x0, hi = tri_x1 + 1;
        for (int i = 0; i < 3; i++) {
            // The edge function, k - d * px, must have the sign of the area.
            const double d = double(tri.ey[i]) * orient;
            const double kk = (double(tri.ex[i]) * (py - tri.oy[i]) + double(tri.ey[i]) * tri.ox[i]) * orient -
                              double(tri.limit[i]) * abs_area;
            if (d > 0) hi = std::min(hi, kk / d);
            else if (d < 0) lo = std::max(lo, kk / d);
            else if (kk < 0) lo = hi + 2;  // beyond a level edge: no pixel of the row
        }
        if (lo > hi + 1) continue;
        const int xa = std::max(tri_x0, int(std::floor(lo - 0.5)) - 1);
        const int xb = std::min(tri_x1, int(std::ceil(hi - 0.5)) + 1);
        // Edge function e_i(px) = ex_i * (py - oy_i) - ey_i * (px - ox_i); its row part:
        const float row_part0 = ex0 * (py - oy0);
        const float row_part1 = ex1 * (py - oy1);
        const float row_part2 = ex2 * (py - oy2);
        const size_t row_at = size_t(y) * size_t(width);
        uint32_t* const depth_row = depth_base + row_at;
        uint16_t* const flags_row = flags_base + row_at;
        uint16_t* const color_row = color_base + row_at;
        uint8_t* const alpha_row = alpha_base + row_at;
        uint8_t* const sprite_row = sprite_base + row_at;
        Coverage* const cov_row = cov_base + row_at;
        uint8_t* const tid_row = tid_base + row_at;

        Four four;
        for (int at = xa; at <= xb; at += 4) {
            int inside = four.edges(tri, at, row_part0, row_part1, row_part2) & ((1 << std::min(xb - at + 1, 4)) - 1);
            if (!inside) continue;
            four.depths(tri, w_depth);
#ifdef GPU3D_FOUR_DRAWN
            if (culled && at + 3 < width) inside &= together.may_draw(four, depth_row + at, flags_row + at);
#else
            if (hides && at + 3 < width && !(outlines && ((flags_row[at] | flags_row[at + 1] | flags_row[at + 2] | flags_row[at + 3]) & kBorder)))
                inside &= four.in_front(depth_row + at);
#endif
            if (!inside) continue;
            four.places(tri, w_depth, textured);
#ifdef GPU3D_FOUR_DRAWN
            if (drawn_together && at + 3 < width) {
                const auto texel = [&](int k) {
                    bool dummy = false;
                    const size_t texel_at = fast_repeat ? (size_t(four.ti[k] & tex_h_mask) << tex_w_shift) | size_t(four.si[k] & tex_w_mask)
                                                        : (size_t(wrap_coord(four.ti[k], tex_h, repeat_t, flip_t, dummy)) << tex_w_shift) |
                                                              size_t(wrap_coord(four.si[k], tex_w, repeat_s, flip_s, dummy));
                    return FourDrawn::load<int32_t>(decoded + texel_at);
                };
                const FourDrawn::I4 texels = {texel(0), texel(1), texel(2), texel(3)};
                inside = together.draw(four, inside, texels, depth_row + at, flags_row + at, color_row + at, alpha_row + at, sprite_row + at,
                                    cov_row + at, tid_row + at);
            }
#endif
            for (; inside; inside &= inside - 1) {
                const int k = std::countr_zero(uint32_t(inside)), x = at + k;
                const float b0 = four.b0[k], b1 = four.b1[k], b2 = four.b2[k];
                const bool shared_edge = ps.shared_edges && (b0 < 0 || b1 < 0 || b2 < 0);  // centre outside the outline

                auto calc_edge_dist = [&] {
                    float d = ol0 ? b0 * tp0 : 1e9f;
                    if (ol1) d = std::min(d, b1 * tp1);
                    if (ol2) d = std::min(d, b2 * tp2);
                    return d;
                };
                if (ps.wireframe && calc_edge_dist() >= ps.scale) continue;

                uint32_t& depth_px = depth_row[x];
                uint16_t& flags = flags_row[x];
                const uint32_t depth = four.depth[k];
                float w = four.w[k];
                const uint32_t depth_gap = depth >= depth_px ? depth - depth_px : depth_px - depth;
                // Inside a model (one ID) nothing shows through a side (antialias_row): drawn there, the end of a narrow
                // triangle would be a spike of its last texels over the next one.
                if (shared_edge && (!(flags & kOpaque) || (flags & kTranslucent) || (flags & kIdMask) == ps.id || depth_gap > kSharedEdgeDepth)) continue;
                const bool passes = shared_edge || (ps.depth_equal ? depth_gap <= equal_tol : depth < depth_px);
                if (ps.shadow_mask) {  // shadow volume: marks where it fails the depth test
                    if (!passes) flags |= kShadowMask;
                    continue;
                }
                // With anti-aliasing the hardware keeps two opaque pixels along the sides of a polygon: what fails the depth
                // test there is tried again on the one underneath, which shows through the outline.
                const auto fits_beneath = [&](uint32_t under) {
                    return ps.depth_equal ? (depth >= under ? depth - under : under - depth) <= equal_tol : depth < under;
                };
                const bool two_layers = ps.antialias && (flags & kBorder) && ps.mode != 3;
                const bool beneath = !passes && two_layers && fits_beneath(cov_row[x].under_depth);
                if (!passes && !beneath) continue;
                if (ps.mode == 3) {  // shadow: only inside the mask, not over its own ID
                    if (!(flags & kShadowMask) || (flags & kIdMask) == ps.id) continue;
                    flags &= ~kShadowMask;
                }
                // A translucent polygon (alpha < 31 always yields out.a < 31) never draws twice over its own ID.
                if (ps.alpha < 31 && !beneath && (flags & kTranslucent) && tid_row[x] == ps.id) continue;

                float sb0 = b0, sb1 = b1, sb2 = b2;
                if (shared_edge) {
                    // Colors and texels from the closest point of the outline: past it, the texture
                    // coordinates leave the polygon's part of the texture.
                    sb0 = std::max(sb0, 0.0f);
                    sb1 = std::max(sb1, 0.0f);
                    sb2 = std::max(sb2, 0.0f);
                    const float sum = sb0 + sb1 + sb2;
                    if (sum > 0.0f) {
                        const float inv_sum = 1.0f / sum;
                        sb0 *= inv_sum;
                        sb1 *= inv_sum;
                        sb2 *= inv_sum;
                        w = 1.0f / (sb0 * inv_w0 + sb1 * inv_w1 + sb2 * inv_w2);
                    }
                }
                Texel tx{31, 31, 31, 31};
                if (textured) {
                    float s = four.s[k], t = four.t[k];
                    int32_t si = four.si[k], ti = four.ti[k];
                    if (shared_edge) {
                        s = (sb0 * uw0 + sb1 * uw1 + sb2 * uw2) * w;
                        t = (sb0 * vw0 + sb1 * vw1 + sb2 * vw2) * w;
                        si = floor_to_int(s), ti = floor_to_int(t);
                    }
                    if (fast_repeat) {
                        tx = decoded[(size_t(ti & tex_h_mask) << tex_w_shift) | size_t(si & tex_w_mask)];
                    } else if (fast_nearest) {
                        bool dummy_s = false, dummy_t = false;
                        const int32_t ts = wrap_coord(si, tex_w, repeat_s, flip_s, dummy_s);
                        const int32_t tt = wrap_coord(ti, tex_h, repeat_t, flip_t, dummy_t);
                        tx = decoded[(size_t(tt) << tex_w_shift) | size_t(ts)];
                    } else {
                        tx = texture_at(p, s, t);
                    }
                }
                Texel out;
                if (textured && ps.mode == 1 && tx.a == 31) {
                    out = {tx.r, tx.g, tx.b, uint8_t(ps.alpha)};
                } else {
                    const uint32_t vr = uint32_t((sb0 * rw00 + sb1 * rw10 + sb2 * rw20) * w);
                    uint32_t vg = 0, vb = 0;
                    if (ps.mode != 2) {
                        vg = uint32_t((sb0 * rw01 + sb1 * rw11 + sb2 * rw21) * w);
                        vb = uint32_t((sb0 * rw02 + sb1 * rw12 + sb2 * rw22) * w);
                    }
                    out = shade_texel(ps.mode, textured, vr, vg, vb, tx, ps.alpha, ps.disp3d);
                }
                if (out.a == 0 || (shared_edge && out.a < 31)) continue;
                if (ps.alpha_test && out.a <= ps.alpha_ref) continue;
                uint16_t color = pack555(out);
                const bool opaque = out.a == 31;
                // The same pixel on the layer underneath: a shadow darkens the ground that shows through an outline too.
                const auto draw_beneath = [&] {
                    Coverage& c = cov_row[x];
                    if (out.a == 31) {
                        c = {color, 31, c.amount, depth, 0};
                        return;
                    }
                    if (c.under_id == ps.id + 1u) return;
                    const bool mixed = ps.blending && c.under_alpha > 0;
                    c = {mixed ? alpha_blend(color, c.under_color, out.a) : color,
                         mixed ? std::max(out.a, c.under_alpha) : out.a, c.amount, ps.update_depth ? depth : c.under_depth,
                         ps.id + 1u};
                };
                if (beneath) {
                    draw_beneath();
                    continue;
                }
                if (out.a < 31) {
                    // A translucent polygon never draws twice over its own ID.
                    if ((flags & kTranslucent) && tid_row[x] == ps.id) continue;
                    if (two_layers) draw_beneath();
                    const uint8_t under_a = alpha_row[x];
                    if (ps.blending && under_a > 0) {
                        color = alpha_blend(color, color_row[x], out.a);
                        out.a = uint8_t(std::max<uint32_t>(out.a, under_a));
                    }
                    flags = uint16_t(((flags | kTranslucent) & (two_layers ? 0xFFFF : ~kAntialias)) | glow_flag);
                    tid_row[x] = uint8_t(ps.id);
                } else {
                    // Pixel centres within half a pixel of an outline edge are partly covered: 0.5
                    // on the edge, 1 half a pixel inside, 0 half a pixel outside (shared edges).
                    uint8_t amount = 31;
                    bool border = false;
                    if (ps.disp3d & 0x30) {  // anti-aliasing or edge marking
                        const float ed = calc_edge_dist();
                        border = ed < ps.scale;
                        if (ps.antialias && !ps.axis_aligned && ed < half_scale) {
                            const float cover = std::clamp(0.5f + ed / ps.scale, 0.0f, 1.0f);
                            amount = uint8_t(cover * 31 + 0.5f);
                        }
                        if (ps.antialias)
                            cov_row[x] = {color_row[x], alpha_row[x], amount, depth_px, flags & kTranslucent ? tid_row[x] + 1u : 0u};
                    }
                    // Edge marking and shadows compare opaque IDs only: a translucent polygon
                    // leaves the one underneath in place.
                    flags = uint16_t(((flags & ~(kTranslucent | kAntialias | kBorder | kGlow | kWindow | kIdMask)) | kOpaque | window_flag | ps.id) |
                                     (amount < 31 ? kAntialias : 0) | (border ? kBorder : 0));
                }
                color_row[x] = color;
                alpha_row[x] = out.a;
                sprite_row[x] = poly_sprite;
                // Texels that let nothing through hide what is behind them, whatever the polygon asks for its other ones.
                if ((ps.update_depth || opaque) && !shared_edge) depth_px = depth;
                flags = uint16_t((flags & ~kFog) | fog_flag);
            }
        }
    }
}

// ============================================================================================
// Post-processing: edge marking, anti-aliasing, fog
// ============================================================================================
// Each pass changes only the pixel it looks at, reading the attribute planes, so rows are
// independent once every polygon is drawn.

constexpr uint32_t kEdgeCoverage = 16;  // edge pixels with anti-aliasing: 17/32 edge color

// Opaque pixels along the sides of their polygon, next to a different ID that lies farther away,
// take the ID's edge color (the outline of a picture inside its polygon has none). The
// pass runs once every polygon is drawn, so the color replaces a translucent one drawn over the
// edge (GBATEK: "the edge-color is probably drawn as is"). With anti-aliasing on, the hardware
// also gives edge pixels a coverage of about half (GBATEK: "making the edges of Edge-Marked
// polygons translucent (with alpha=16 or so?)"): the edge is mixed 17/32 with what lies under
// the opaque pixel, and the anti-aliasing pass then leaves the pixel alone.
void edge_mark_row(int y, bool antialias, const uint16_t edge_colors[8]) {
    const int width = g_width, height = g_height, scale = g_scale;
    const uint16_t* const flags_base = g_flags.data();
    const uint32_t* const depth_base = g_depth.data();
    const size_t row = size_t(y) * size_t(width);
    const uint16_t* const flags_row = flags_base + row;
    const uint32_t* const depth_row = depth_base + row;
    const uint16_t* const flags_dn = (y + scale < height) ? flags_base + size_t(y + scale) * size_t(width) : nullptr;
    const uint32_t* const depth_dn = flags_dn ? depth_base + size_t(y + scale) * size_t(width) : nullptr;
    const uint16_t* const flags_up = (y - scale >= 0) ? flags_base + size_t(y - scale) * size_t(width) : nullptr;
    const uint32_t* const depth_up = flags_up ? depth_base + size_t(y - scale) * size_t(width) : nullptr;
    uint16_t* const color_row = g_back.color.data() + row;
    uint8_t* const alpha_row = g_back.alpha.data() + row;
    Coverage* const cov_row = g_coverage.data() + row;

    for (int x = 0; x < width; x++) {
        const uint16_t f = flags_row[x];
        if (!(f & kOpaque) || !(f & kBorder)) continue;
        const uint16_t id = f & kIdMask;
        // Neighbors one native pixel away: check ID mismatch first so interior pixels skip depth loads.
        bool mark = false;
        if (x + scale < width && (flags_row[x + scale] & kIdMask) != id && depth_row[x] < depth_row[x + scale]) {
            mark = true;
        } else if (x >= scale && (flags_row[x - scale] & kIdMask) != id && depth_row[x] < depth_row[x - scale]) {
            mark = true;
        } else if (flags_dn && (flags_dn[x] & kIdMask) != id && depth_row[x] < depth_dn[x]) {
            mark = true;
        } else if (flags_up && (flags_up[x] & kIdMask) != id && depth_row[x] < depth_up[x]) {
            mark = true;
        }
        if (!mark) continue;
        const uint16_t edge = edge_colors[id >> 3];
        if (!antialias) {
            color_row[x] = edge;
            continue;
        }
        Coverage& c = cov_row[x];
        if (c.under_alpha > 0) color_row[x] = alpha_blend(edge, c.under_color, kEdgeCoverage);
        else color_row[x] = edge;
        alpha_row[x] = uint8_t((alpha_row[x] * (kEdgeCoverage + 1) + c.under_alpha * (31 - kEdgeCoverage)) / 32);
        c.amount = 31;  // the anti-aliasing pass keeps this pixel as it is
        c.under_alpha = 31;
    }
}

// Partly covered pixels are blended with what lies under them, on silhouettes only (where the
// polygon meets something other than its own model, not in front of it), so shared sides inside a
// model stay solid, also where a nearer thing hides a part of them.
void antialias_row(int y) {
    const int width = g_width, height = g_height;
    const uint16_t* const flags_base = g_flags.data();
    const size_t row = size_t(y) * size_t(width);
    const uint16_t* const flags_row = flags_base + row;
    const uint16_t* const flags_dn = (y + 1 < height) ? flags_row + size_t(width) : nullptr;
    const uint16_t* const flags_up = (y > 0) ? flags_row - size_t(width) : nullptr;
    const uint32_t* const depth_row = g_depth.data() + row;
    uint16_t* const color_row = g_back.color.data() + row;
    uint8_t* const alpha_row = g_back.alpha.data() + row;
    const Coverage* const cov_row = g_coverage.data() + row;

    for (int x = 0; x < width; x++) {
        const uint16_t f = flags_row[x];
        if (!(f & kAntialias)) continue;
        const uint16_t id = f & kIdMask;
        const uint32_t* const own = depth_row + x;
        auto beyond = [&](const uint16_t* q, ptrdiff_t at) {
            return !(q[x] & kOpaque) || ((q[x] & kIdMask) != id && own[at] >= *own);
        };
        const bool silhouette = (x + 1 < width && beyond(flags_row + 1, 1)) || (x > 0 && beyond(flags_row - 1, -1)) ||
                                (flags_dn && beyond(flags_dn, width)) || (flags_up && beyond(flags_up, -ptrdiff_t(width)));
        if (!silhouette) continue;
        const Coverage& c = cov_row[x];
        if (c.under_alpha == 0) {
            alpha_row[x] = c.amount;  // the 2D layers below show through
        } else {
            color_row[x] = alpha_blend(color_row[x], c.under_color, c.amount);
        }
    }
}

struct FogParams {
    uint32_t color, alpha, offset, shift;
    bool alpha_only;
    const uint8_t* table;
};

// Fog density (0-128) at a 24-bit depth.
GPU3D_INLINE uint32_t fog_density(const FogParams& fp, uint32_t depth) {
    const uint32_t d = depth >> 9;
    uint32_t density;
    if (d < fp.offset) {
        density = fp.table[0] & 0x7F;
    } else {
        const uint32_t pos = (d - fp.offset) << fp.shift;
        const uint32_t slot = pos >> 10, frac = pos & 0x3FF;
        if (slot >= 31) {
            density = fp.table[31] & 0x7F;
        } else {
            const uint32_t a = fp.table[slot] & 0x7F, b = fp.table[slot + 1] & 0x7F;
            density = (a * (0x400 - frac) + b * frac) >> 10;
        }
    }
    return density == 127 ? 128 : density;
}

void fog_row(int y, const FogParams& fp) {
    const int width = g_width;
    const size_t row = size_t(y) * size_t(width);
    const uint16_t* const flags_row = g_flags.data() + row;
    const uint32_t* const depth_row = g_depth.data() + row;
    uint16_t* const color_row = g_back.color.data() + row;
    uint8_t* const alpha_row = g_back.alpha.data() + row;
    const uint32_t fr = fp.color & 31u, fg = (fp.color >> 5) & 31u, fb = (fp.color >> 10) & 31u;
    const uint16_t full_fog = uint16_t(fp.color & 0x7FFFu);
    for (int x = 0; x < width; x++) {
        if (!(flags_row[x] & kFog)) continue;
        const uint32_t density = fog_density(fp, depth_row[x]);
        if (density == 0) continue;
        if (density == 128) {
            if (!fp.alpha_only) color_row[x] = full_fog;
            alpha_row[x] = uint8_t(fp.alpha);
            continue;
        }
        const uint32_t inv = 128u - density;
        if (!fp.alpha_only) {
            const uint16_t c = color_row[x];
            const uint32_t r = (fr * density + (c & 31u) * inv) >> 7;
            const uint32_t g = (fg * density + ((c >> 5) & 31u) * inv) >> 7;
            const uint32_t b = (fb * density + ((c >> 10) & 31u) * inv) >> 7;
            color_row[x] = uint16_t(r | (g << 5) | (b << 10));
        }
        alpha_row[x] = uint8_t((fp.alpha * density + alpha_row[x] * inv) >> 7);
    }
}

void post_process_band(int y_start, int y_end, uint32_t disp3d) {
    uint16_t edge_colors[8];
    if (disp3d & 0x20u) {
        for (int i = 0; i < 8; i++) edge_colors[i] = draw_reg16(0x330u + uint32_t(i) * 2u) & 0x7FFFu;
    }
    const uint32_t fog_reg = draw_reg32(0x358);
    const FogParams fog{fog_reg, (fog_reg >> 16) & 31, draw_reg16(0x35C) & 0x7FFFu, (disp3d >> 8) & 15, (disp3d & 0x40) != 0,
                        draw_io(0x360)};
    for (int y = y_start; y < y_end; y++) {
        if (disp3d & 0x20u) edge_mark_row(y, (disp3d & 0x10u) != 0, edge_colors);
        if (disp3d & 0x10u) antialias_row(y);
        if (disp3d & 0x80u) fog_row(y, fog);
    }
}

// ============================================================================================
// Frame rendering
// ============================================================================================

// Large buffers are cleared with non-temporal stores: an ordinary store first reads the cache
// line it writes, which would bring these lines in from memory only to overwrite them.
[[maybe_unused]] constexpr int kStreamingClearScale = 4;

// Clears `count` contiguous elements with SSE2 non-temporal stores at high scales, handling
// unaligned head and tail elements so 16:10 (308) and 16:9 (340) rows at every scale >= 4
// (including odd scales and 8-bit planes such as g_back.sprite) use streaming stores.
template <class T>
void fill_span_streaming(T* dst, size_t count, T value) {
    static_assert(sizeof(T) == 1 || sizeof(T) == 2 || sizeof(T) == 4);
#if defined(__SSE2__)
    const size_t total_bytes = count * sizeof(T);
    if (g_scale >= kStreamingClearScale && total_bytes >= 32) {
        const size_t misalign = size_t(uintptr_t(dst) & 15u);
        const size_t head_bytes = misalign ? (16u - misalign) : 0u;
        if ((head_bytes % sizeof(T)) == 0) {
            const size_t head = head_bytes / sizeof(T);
            for (size_t i = 0; i < head; i++) dst[i] = value;
            constexpr size_t kElemsPerVec = 16u / sizeof(T);
            const size_t rem = count - head;
            const size_t chunks = rem / kElemsPerVec;
            alignas(16) T pattern[kElemsPerVec];
            for (size_t i = 0; i < kElemsPerVec; i++) pattern[i] = value;
            const __m128i v = _mm_load_si128(reinterpret_cast<const __m128i*>(pattern));
            auto* out = reinterpret_cast<__m128i*>(dst + head);
            for (size_t i = 0; i < chunks; i++) _mm_stream_si128(out + i, v);
            const size_t done = head + chunks * kElemsPerVec;
            for (size_t i = done; i < count; i++) dst[i] = value;
            return;
        }
    }
#endif
    std::fill_n(dst, count, value);
}

// Non-temporal stores are weakly ordered: fence them before other threads read the rows.
void fence_streaming_stores() {
#if defined(__SSE2__)
    _mm_sfence();
#endif
}

// A textured polygon drawn like a 2D sprite: parallel to the screen (the same w at every
// vertex) and showing its texture straight, each texel on a whole number of native pixels (1 to
// 4, mirrored or turned by a quarter turn). The game draws its characters on the field maps, its
// menus and its text boxes that way.
bool drawn_straight(const Polygon& p) {
    if (tex_format(p.teximage) == 0 || p.count < 3) return false;
    const Vertex& a = p.vert[0];
    for (int i = 1; i < p.count; i++) {
        if (std::fabs(p.vert[i].w - a.w) > a.w * 1e-3f) return false;
    }
    // The fan triangle with the largest area gives the texture's slopes most precisely.
    int best = 1;
    float best_area = 0;
    for (int k = 1; k + 1 < p.count; k++) {
        const Vertex &b = p.vert[k], &c = p.vert[k + 1];
        const float area = std::fabs((b.x - a.x) * (c.y - a.y) - (c.x - a.x) * (b.y - a.y));
        if (area > best_area) best_area = area, best = k;
    }
    if (best_area < 4) return false;  // too small to tell
    const Vertex &b = p.vert[best], &c = p.vert[best + 1];
    const float x1 = b.x - a.x, y1 = b.y - a.y, x2 = c.x - a.x, y2 = c.y - a.y;
    const float det = x1 * y2 - x2 * y1;
    // Texels per native pixel along x and y.
    const float du_dx = ((b.u - a.u) * y2 - (c.u - a.u) * y1) / det, du_dy = ((c.u - a.u) * x1 - (b.u - a.u) * x2) / det;
    const float dv_dx = ((b.v - a.v) * y2 - (c.v - a.v) * y1) / det, dv_dy = ((c.v - a.v) * x1 - (b.v - a.v) * x2) / det;
    float along = std::fabs(du_dx), across = std::fabs(dv_dy), cross = std::max(std::fabs(du_dy), std::fabs(dv_dx));
    if (std::fabs(du_dx) < std::fabs(du_dy)) {  // a quarter turn: u follows y, v follows x
        along = std::fabs(du_dy), across = std::fabs(dv_dx), cross = std::max(std::fabs(du_dx), std::fabs(dv_dy));
    }
    if (along < 0.2f || cross > along * 0.02f || std::fabs(along - across) > along * 0.02f) return false;
    const auto whole = [](float pixels) {  // native pixels per texel
        const float n = std::round(pixels);
        return n >= 1 && n <= 4 && std::fabs(pixels - n) < 0.02f * pixels;
    };
    // The characters of a town at another camera zoom (video.camera_zoom): whole before it.
    return whole(1 / along) || whole(1 / along / float(field_zoom_shown()));
}

// Such a polygon stays pixel art above native resolution: no texture smoothing, and the host's
// anti-aliasing and FSR 1 leave it alone (gpu3d_hi_row_sprite). Not with a larger picture (a
// mod's, a technique's name), which is no pixel art any more.
// A light the game lays over the scene (the blue ball that marks a spot, its beam): seen through, bright and blue. No snow
// lies on it. Shadows are dark, dust and blades of grass are not blue.
bool glows(const Polygon& p) {
    // Not in a match: the halo of a technique is now and then that blue, and the day showed through it for a picture.
    if (!g_sky_look.any() || g_sky_match || !p.translucent || p.count < 3) return false;
    float c[3] = {};
    for (int v = 0; v < p.count; v++)
        for (int k = 0; k < 3; k++) c[k] += p.vert[v].rgb[k] / 31.0f / float(p.count);
    if (p.decoded && !p.host_tex) {
        // The sea is blue too, but darker, and its texture goes on over many tiles.
        const float wide = float(8 << (p.teximage >> 20 & 7)), high = float(8 << (p.teximage >> 23 & 7));
        for (int v = 0; v < p.count; v++)
            if (p.vert[v].u < -1 || p.vert[v].v < -1 || p.vert[v].u > wide + 1 || p.vert[v].v > high + 1) return false;
        const auto it = g_tex_cache.find(texture_key(p));
        if (it == g_tex_cache.end()) return false;
        DecodedTexEntry& t = it->second;
        if (t.mean_of != t.serial) {
            float sum[3] = {}, all = 0, seen = 0;
            for (const Texel& x : t.texels) all += x.a, seen += x.a > 0, sum[0] += float(x.r * x.a), sum[1] += float(x.g * x.a), sum[2] += float(x.b * x.a);
            for (int k = 0; k < 3; k++) t.mean[k] = all > seen * 31 * 0.25f ? sum[k] / all / 31 : 0;  // fainter: the foam of a lake
            t.mean_of = t.serial;
        }
        for (int k = 0; k < 3; k++) c[k] *= t.mean[k];
    }
    return c[2] > 0.85f && c[2] > c[0] + 0.2f && c[2] > c[1] - 0.1f;
}

// Drawn with one of the games' pictures of glass.
bool window(const Polygon& p) {
    if ((g_sky_look.night <= 0 && g_sky_look.dusk <= 0) || g_sky_match || p.translucent || !p.decoded || p.host_tex) return false;
    const auto it = g_tex_cache.find(texture_key(p));
    if (it == g_tex_cache.end()) return false;
    DecodedTexEntry& t = it->second;
    if (t.window_of != t.serial) {
        t.window = sky::window_picture(t.has_hash ? t.hash : texture_hash(t.texels.data(), tex_width(p.teximage), tex_height(p.teximage)));
        t.window_of = t.serial;
    }
    return t.window;
}

bool looks_like_sprite(const Polygon& p) { return !p.hd_texels && drawn_straight(p); }

// Renders gx.frozen into g_back using the widescreen margin baked into its polygons.
// High-resolution scenes (scale >= 2 with >= 16 polygons) split the framebuffer into disjoint
// contiguous horizontal scanline bands [y_start, y_end) executed in parallel by BandPool.
bool g_last_w_depth = false;  // of the frame last rendered
bool g_photo_drawing = false;  // photo mode: its render has the letters in it
int g_scale_forced = 0;       // photo mode: the scale of its render, 0 otherwise
constexpr int kMaxPhotoScale = 16;

void attach_host_textures(std::vector<Polygon>& list) {
    if (!list.empty()) g_last_w_depth = list.front().w_depth;
    for (Polygon& p : list) {
        if (!p.host_tex) continue;
        const HostTexture* t = host_texture(p);
        if (!t) {
            p.host_tex = 0;  // a stale slot: VRAM as the game left it
            continue;
        }
        p.decoded = t->texels.data();
        p.letters = nullptr;
        p.hd_texels = nullptr;
    }
}

// The pieces left out of the picture, for the host to draw them itself: which ones, and those of the 3D frame drawn last.
Gpu3dLift g_lift = nullptr;
std::vector<Gpu3dLifted> g_lifted, g_tween_lifted;  // of the game's own frame, of the picture in between
std::vector<std::shared_ptr<const Gpu3dPicture>> g_lift_replaced;  // the mods' pictures copied last: a face stays for a while

uint8_t wide5(uint8_t v) { return uint8_t(v << 3 | v >> 2); }

std::shared_ptr<const Gpu3dPicture> lift_replaced(const Polygon& p) {
    const auto known = g_scene_pictures.find(p.hd_texels);
    if (!p.hd_texels || known == g_scene_pictures.end()) return nullptr;
    const uint64_t serial = known->second.first;
    for (const auto& kept : g_lift_replaced)
        if (kept->serial == serial) return kept;
    auto out = std::make_shared<Gpu3dPicture>();
    out->serial = serial, out->w = tex_width(p.teximage) << p.hd_shift, out->h = tex_height(p.teximage) << p.hd_shift;
    const size_t size = size_t(out->w) * size_t(out->h);
    if (size > known->second.second) return nullptr;
    out->rgba.reserve(size * 4);
    for (size_t i = 0; i < size; i++) {
        const Texel& x = p.hd_texels[i];
        out->rgba.insert(out->rgba.end(), {wide5(x.r), wide5(x.g), wide5(x.b), wide5(x.a)});
    }
    if (g_lift_replaced.size() >= 16) g_lift_replaced.erase(g_lift_replaced.begin());
    return g_lift_replaced.emplace_back(std::move(out));
}

// What a piece shows, as the video memory has it while its picture is drawn: the game may load another one before it is shown.
std::shared_ptr<const Gpu3dPicture> lift_texels(const Polygon& p) {
    static std::vector<std::pair<std::pair<uint32_t, uint32_t>, std::shared_ptr<const Gpu3dPicture>>> kept;  // the last ones, by place
    auto now = std::make_shared<Gpu3dPicture>();
    gpu3d_read_texture(p.teximage, p.palette, now->rgba, now->w, now->h);
    const std::pair<uint32_t, uint32_t> key{p.teximage, p.palette};
    for (auto& [at, picture] : kept) {
        if (at != key) continue;
        if (picture->rgba != now->rgba) picture = std::move(now);
        return picture;
    }
    if (kept.size() >= 32) kept.erase(kept.begin());
    return kept.emplace_back(key, std::move(now)).second;
}

void lift_polygons(std::vector<Polygon>& list, int margin) {
    g_lifted.clear();
    for (Polygon& p : list) {
        p.lifted = g_lift && p.piece && p.count >= 3 && g_lift(p.piece);
        if (!p.lifted) continue;
        Gpu3dLifted& out = g_lifted.emplace_back();
        out.piece = p.piece;
        out.texels = lift_texels(p);
        out.alpha = uint8_t((p.attr >> 16) & 31);
        out.depth = p.vert[0].z;
        for (int k = 0; k < 3; k++) out.rgb[k] = uint8_t(std::clamp(p.vert[0].rgb[k], 0.0f, 31.0f));
        // Each texture coordinate goes with the side its corner is on: a mirrored picture has u0 > u1.
        const Vertex *left = &p.vert[0], *right = left, *top = left, *bottom = left;
        for (int i = 1; i < p.count; i++) {
            const Vertex& v = p.vert[i];
            if (v.x < left->x) left = &v;
            if (v.x > right->x) right = &v;
            if (v.y < top->y) top = &v;
            if (v.y > bottom->y) bottom = &v;
        }
        out.x0 = left->x - float(margin), out.x1 = right->x - float(margin), out.y0 = top->y, out.y1 = bottom->y;
        out.u0 = left->u, out.u1 = right->u, out.v0 = top->v, out.v1 = bottom->v;
        out.replaced = lift_replaced(p);
    }
}

// --- the letters over the window (text_hd_window) ---

std::vector<WindowGlyph> g_window_letters;

// The letters of a texture and the texture without them: under a letter is the colour found beside it.
void bare_texture(DecodedTexEntry& entry) {
    TextureLetters& l = entry.letters;
    l.bare_checked = true;
    const int32_t w = tex_width(entry.teximage), h = tex_height(entry.teximage);
    std::unordered_map<uint64_t, size_t> known;
    for (int32_t t = 0; t < h; t++) {
        for (int32_t s = 0; s < w; s++) {
            const size_t at = size_t(t) * w + s;
            const uint32_t tag = l.tags[at];
            if (!tag) continue;
            const int column = int(tag & 0x3F), row = int(tag >> 8 & 0xFF);
            WindowGlyph g;
            if (column >= WindowGlyph::kCell || row >= WindowGlyph::kCell || !text_window_glyph(*text_glyph(tag), g)) continue;
            const uint64_t key = uint64_t(tag >> 16) << 32 | uint32_t(s - column + 256) << 16 | uint32_t(t - row + 256);
            const auto [it, added] = known.try_emplace(key, l.placed.size());
            if (added) {
                g.x = float(s - column), g.y = float(t - row), g.edged = false;
                std::fill(std::begin(g.hidden), std::end(g.hidden), uint16_t(0xFFFF));
                l.placed.push_back({g, kClearTexel, kClearTexel});
            }
            TextureLetters::Placed& to = l.placed[it->second];
            to.glyph.hidden[row] &= uint16_t(~(1u << column));
            const uint32_t value = (tag & kTagValueMask) >> kTagValueShift;
            if (value == 1) to.fill = entry.texels[at];
            if (value >= 2) to.edge = entry.texels[at], to.glyph.edged = true;
            if (value == 0) continue;
            if (l.bare.empty()) l.bare = entry.texels;
            Texel under = l.subst[at * 4];
            if (under.a == kKeepGameTexel) under = kClearTexel;
            // The row's own colour first, when it is the same on both sides: a letter as narrow as an l fills its rows,
            // and the row below may be the edge of the plate it is on.
            const auto beside = [&](int32_t step) -> const Texel* {
                for (int32_t ns = s + step; ns >= 0 && ns < w && std::abs(ns - s) <= 3; ns += step) {
                    const size_t there = size_t(t) * w + ns;
                    if (!(l.tags[there] & kTagValueMask)) return &entry.texels[there];
                }
                return nullptr;
            };
            const Texel *before = beside(-1), *after = beside(1);
            if (before && after && std::memcmp(before, after, sizeof(Texel)) == 0) under = *before;
            l.bare[at] = under;
        }
    }
    if (l.bare.empty()) return;
    l.bare_serial = next_texture_serial();
    if (g_redraw_sprites) {
        DecodedTexEntry again;
        again.teximage = entry.teximage;
        again.texels = l.bare;
        redraw_texture(again);
        if (!again.redrawn.empty()) l.bare = std::move(again.redrawn), l.bare_shift = kRedrawShift;
    }
    g_tex_cache_bytes -= std::min(g_tex_cache_bytes, entry.bytes);
    entry.bytes = entry_bytes(entry);
    g_tex_cache_bytes += entry.bytes;
}

// How the texture of a polygon goes over the screen, as if it were flat: u = u0 + ux * x + uy * y, the same for v.
struct Slopes {
    float u0, ux, uy, v0, vx, vy;
};

bool slopes_of(const Polygon& p, Slopes& out) {
    const Vertex& a = p.vert[0];
    int best = 0;
    float best_area = 0;
    for (int k = 1; k + 1 < p.count; k++) {
        const Vertex &b = p.vert[k], &c = p.vert[k + 1];
        const float area = std::fabs((b.x - a.x) * (c.y - a.y) - (c.x - a.x) * (b.y - a.y));
        if (area > best_area) best_area = area, best = k;
    }
    if (best_area < 0.01f) return false;
    const Vertex &b = p.vert[best], &c = p.vert[best + 1];
    const float x1 = b.x - a.x, y1 = b.y - a.y, x2 = c.x - a.x, y2 = c.y - a.y, det = x1 * y2 - x2 * y1;
    out.ux = ((b.u - a.u) * y2 - (c.u - a.u) * y1) / det, out.uy = ((c.u - a.u) * x1 - (b.u - a.u) * x2) / det;
    out.vx = ((b.v - a.v) * y2 - (c.v - a.v) * y1) / det, out.vy = ((c.v - a.v) * x1 - (b.v - a.v) * x2) / det;
    out.u0 = a.u - out.ux * a.x - out.uy * a.y, out.v0 = a.v - out.vx * a.x - out.vy * a.y;
    return true;
}

bool inside_polygon(const Polygon& p, float x, float y) {
    bool left = false, right = false;
    for (int i = 0; i < p.count; i++) {
        const Vertex &a = p.vert[i], &b = p.vert[(i + 1) % p.count];
        const float side = (b.x - a.x) * (y - a.y) - (b.y - a.y) * (x - a.x);
        left |= side > 0, right |= side < 0;
    }
    return !(left && right);
}

// The games darken the scene behind a menu with one plain polygon over the DS's screen: in widescreen it goes over the
// sides too. An opaque one only when black, as at the end of a fade: another colour is the bottom of a page.
void widen_veils(std::vector<Polygon>& list, int margin) {
    if (margin <= 0 || g_page_shown || g_nothing_beside) return;
    const float left = float(margin), right = float(margin + kScreenWidth), whole = float(kScreenWidth + 2 * margin);
    for (Polygon& p : list) {
        const uint32_t alpha = p.attr >> 16 & 31;
        if (p.count != 4 || tex_format(p.teximage) != 0 || !alpha || (p.attr >> 4 & 3) == 3) continue;
        if (p.y_top > 0.5f || p.y_bottom < float(kScreenHeight) - 0.5f) continue;
        bool veil = true;
        int beside[2] = {};
        for (int k = 0; k < 4 && veil; k++) {
            const Vertex& v = p.vert[k];
            const bool on_left = std::fabs(v.x - left) < 0.5f, on_right = std::fabs(v.x - right) < 0.5f;
            const bool on_edge = v.y < 0.5f || v.y > float(kScreenHeight) - 0.5f;
            beside[on_right]++;
            veil = (on_left || on_right) && on_edge;
            for (int c = 0; c < 3; c++) veil = veil && v.rgb[c] == p.vert[0].rgb[c] && (alpha < 31 || v.rgb[c] < 0.5f);
        }
        if (!veil || beside[0] != 2 || beside[1] != 2) continue;
        for (int k = 0; k < 4; k++) p.vert[k].x = p.vert[k].x > whole / 2 ? whole : 0;
    }
}

// Takes the letters of the flat polygons out of the picture, each with the pixels that a nearer polygon covers.
void lift_letters(std::vector<Polygon>& list, int margin) {
    g_window_letters.clear();
    // A picture the game keeps, or the player's photo, has the letters in it.
    if (!text_hd_window() || g_scale < kTextureCacheScale || g_photo_drawing || gpu2d_captures()) return;
    for (size_t i = 0; i < list.size(); i++) {
        Polygon& p = list[i];
        Slopes to;
        if (!p.letters || p.lifted || p.count < 3 || (p.attr >> 4 & 3) != 0 || !drawn_straight(p) || !slopes_of(p, to)) continue;
        if (to.ux <= 0 || to.vy <= 0 || std::fabs(to.uy) > to.ux * 0.02f) continue;  // turned over or a quarter round
        const auto cached = g_tex_cache.find(texture_key(p));
        if (cached == g_tex_cache.end()) continue;
        DecodedTexEntry& entry = cached->second;
        if (!entry.letters.bare_checked) bare_texture(entry);
        const TextureLetters& l = entry.letters;
        if (l.bare.empty()) continue;
        p.letters = nullptr;
        p.hd_texels = l.bare.data();
        p.hd_shift = l.bare_shift;
        g_scene_pictures[p.hd_texels] = {l.bare_serial, l.bare.size()};

        // What may be in front of it.
        struct Front {
            const Polygon* p;
            Slopes to;
            float x0, x1;
            bool flat;
        };
        std::vector<Front> fronts;
        float x0 = 1e9f, x1 = -1e9f;
        for (int k = 0; k < p.count; k++) x0 = std::min(x0, p.vert[k].x), x1 = std::max(x1, p.vert[k].x);
        const float depth = p.vert[0].z;
        for (const Polygon& q : list) {
            if (&q == &p || q.count < 3 || !(q.attr >> 16 & 31) || q.vert[0].z >= depth - 1e-7f || (q.attr >> 4 & 3) == 3) continue;
            Front f{&q, {}, 1e9f, -1e9f, false};
            for (int k = 0; k < q.count; k++) f.x0 = std::min(f.x0, q.vert[k].x), f.x1 = std::max(f.x1, q.vert[k].x);
            if (f.x1 <= x0 || f.x0 >= x1 || q.y_bottom <= p.y_top || q.y_top >= p.y_bottom) continue;
            f.flat = tex_format(q.teximage) != 0 && slopes_of(q, f.to);
            fronts.push_back(f);
        }
        const float zoom = 1 / to.ux;
        std::vector<Front> near;
        const auto tint = [](Texel c, const Polygon& p) {
            const auto part = [&](uint8_t v, float by) { return uint32_t(std::clamp(float(v) * by / 31, 0.0f, 31.0f) * 255 / 31 + 0.5f); };
            return part(c.r, p.vert[0].rgb[0]) << 16 | part(c.g, p.vert[0].rgb[1]) << 8 | part(c.b, p.vert[0].rgb[2]);
        };
        const uint32_t alpha = (p.attr >> 16) & 31;
        for (const TextureLetters::Placed& from : l.placed) {
            WindowGlyph g = from.glyph;
            if (g.right < g.left || !from.fill.a) continue;
            const float tx = g.x, ty = g.y;
            g.x = (tx - to.u0) * zoom, g.y = (ty - to.v0) * zoom, g.zoom = zoom;  // straight: the other slopes are nothing
            if (g.y + float(g.bottom + 1) * zoom <= p.y_top || g.y >= p.y_bottom || g.x + float(g.right + 1) * zoom <= x0 || g.x >= x1) continue;
            g.rgb = tint(from.fill, p), g.edge = tint(from.edge, p);
            g.alpha = alpha ? float(alpha) / 31 * float(from.fill.a) / 31 : 1;
            const float left = g.x + float(g.left) * zoom, right = g.x + float(g.right + 1) * zoom;
            const float top = g.y + float(g.top) * zoom, bottom = g.y + float(g.bottom + 1) * zoom;
            near.clear();
            for (const Front& f : fronts) {
                if (f.x1 <= left || f.x0 >= right || f.p->y_bottom <= top || f.p->y_top >= bottom) continue;
                const uint32_t see = f.p->attr >> 16 & 31;
                if (see == 31) {
                    near.push_back(f);
                    continue;
                }
                // One that lets it be seen: its colour in the middle of the letter goes over the whole letter.
                const float x = (left + right) / 2, y = (top + bottom) / 2;
                if (x < f.x0 || x >= f.x1 || y < f.p->y_top || y >= f.p->y_bottom || !inside_polygon(*f.p, x, y)) continue;
                Texel c = {31, 31, 31, 31};
                if (f.flat) c = sample(*f.p, f.to.u0 + f.to.ux * x + f.to.uy * y, f.to.v0 + f.to.vx * x + f.to.vy * y);
                const float part = float(see) / 31 * float(c.a) / 31;
                const uint32_t over = tint(c, *f.p);
                const auto blend = [&](uint32_t under) {
                    uint32_t out = 0;
                    for (int s = 0; s <= 16; s += 8) out |= uint32_t(float(under >> s & 255) * (1 - part) + float(over >> s & 255) * part + 0.5f) << s;
                    return out;
                };
                g.rgb = blend(g.rgb), g.edge = blend(g.edge);
            }
            for (int row = 0; row < WindowGlyph::kCell; row++) {
                for (int column = 0; column < WindowGlyph::kCell; column++) {
                    const float x = g.x + (float(column) + 0.5f) * zoom, y = g.y + (float(row) + 0.5f) * zoom;
                    bool covered = x < x0 || x >= x1 || y < p.y_top || y >= p.y_bottom;
                    for (size_t k = 0; k < near.size() && !covered; k++) {
                        const Front& f = near[k];
                        if (x < f.x0 || x >= f.x1 || y < f.p->y_top || y >= f.p->y_bottom || !inside_polygon(*f.p, x, y)) continue;
                        covered = !f.flat || sample(*f.p, f.to.u0 + f.to.ux * x + f.to.uy * y, f.to.v0 + f.to.vx * x + f.to.vy * y).a > 15;
                    }
                    if (covered) g.hidden[row] |= uint16_t(1u << column);
                }
            }
            g.x -= float(margin);
            g_window_letters.push_back(g);
        }
    }
}

// Fast forward shows few frames, and a light frame none: drawing them at native size keeps
// the game at its speed (the game reads the same native picture at any size).
int scale_to_draw() {
    if (g_scale_forced > 0) return g_scale_forced;
    if (host_light_frame()) return 1;
    // In fast forward the sky stays, on the pictures that are shown: the night would turn into the day.
    if (host_fast_forward()) return sky_on() && host_fast_forward_shows() ? std::min(g_scale_wanted, 2) : 1;
    return g_scale_wanted;
}

// The triangles of the first `scene` that nothing is seen through: they come first.
uint32_t count_opaque(uint32_t scene) {
    return uint32_t(std::partition_point(g_tris.begin(), g_tris.begin() + std::ptrdiff_t(scene), [](const TriSetup& t) { return !t.poly->translucent; }) - g_tris.begin());
}

// The soft shadows of scene_light.h, on the opaque pixels drawn so far.
const smooth::Frame* g_lit_from = nullptr;  // the polygons of the frame being drawn; null: no shadows
void light_scene(BandPool& pool, int bands, uint32_t clear_depth) {
    static light::SceneLight scene;
    const light::Picture picture = {g_depth.data(), g_back.sprite.data(), g_width, g_height, g_scale, !gx.frozen.empty() && gx.frozen.front().w_depth, clear_depth};
    if (!scene.begin(*g_lit_from, picture, g_corners_economy)) return;
    const auto rows = [&](int count, auto&& pass) {
        std::atomic<int> next{0};
        pool.run(bands, [&](int) {
            for (int y; (y = next.fetch_add(16, std::memory_order_relaxed)) < count;) pass(y, std::min(y + 16, count));
        });
    };
    rows(scene.rows(), [&](int from, int to) { scene.places(from, to); });
    rows(scene.rows(), [&](int from, int to) { scene.shade(from, to); });
    rows(scene.rows(), [&](int from, int to) { scene.soften(from, to); });
    rows(scene.height(), [&](int from, int to) {
        for (int y = from; y < to; y++) {
            const size_t row = size_t(y) * size_t(g_width);
            // Where a polygon covers a part of the pixel (anti-aliasing), what it was drawn over shows through later.
            const auto under = [&](int x) { return g_flags[row + x] & kAntialias && g_coverage[row + x].under_alpha ? uint32_t(g_coverage[row + x].under_depth) : ~0u; };
            scene.apply(y, under, [&](int x) -> uint16_t& { return g_coverage[row + x].under_color; });
            scene.apply(y, [&](int x) { return g_back.sprite[row + x] ? ~0u : g_depth[row + x]; }, [&](int x) -> uint16_t& { return g_back.color[row + x]; });
        }
    });
}

// The hour and the weather of sky.h, once the scene is drawn: over what the camera sees, under what the game draws flat over it.
const smooth::Frame* g_sky_from = nullptr;  // the polygons of the frame being drawn; null: none
sky::Sky g_sky;
double g_sky_time = 0;  // in the DS's frames, of the picture being drawn

// Drawn flat over the scene with the 3D engine: through a projection without a viewer, all corners at the one distance it gives.
bool over_scene(const Polygon& p) {
    if (g_sky.field()) return std::all_of(p.vert, p.vert + p.count, [](const Vertex& v) { return v.z <= 0; });  // seen from above, the panels are in front
    const auto at = [&](float w) { return std::all_of(p.vert, p.vert + p.count, [&](const Vertex& v) { return std::fabs(v.w - w) < 2; }); };
    return std::any_of(g_sky_from->projs.begin(), g_sky_from->projs.end(), [&](const auto& m) { return !m[3] && !m[7] && !m[11] && at(float(m[15])); });
}

// The halo of a technique, seen through and facing the camera, is no sprite: now and then it happens to be drawn straight
// (drawn_straight), and for a picture it kept the day, the night being light on the characters. So for all that is seen
// through in the scene of a match, whose players are models. Before anything is rasterized.
void halos_are_no_sprites() {
    for (const TriSetup& t : g_tris)
        if (t.poly->sprite && t.poly->translucent && !over_scene(*t.poly)) const_cast<Polygon*>(t.poly)->sprite = false;
}

// What is drawn flat over the scene comes last, once the scene is finished. Returns how many triangles the scene has.
uint32_t part_scene() {
    if (!(g_sky_match && g_sky.field_of(*g_sky_from))) g_sky.no_field();
    if (g_sky_match && !g_sky.field()) halos_are_no_sprites();
    return uint32_t(std::stable_partition(g_tris.begin(), g_tris.end(), [](const TriSetup& t) { return !over_scene(*t.poly); }) - g_tris.begin());
}

void draw_sky(BandPool& pool, int bands, uint32_t clear_depth) {
    const sky::Picture picture = {g_back.color.data(), g_back.alpha.data(), g_back.sprite.data(), g_depth.data(), g_width, g_height, g_scale,
                                  !gx.frozen.empty() && gx.frozen.front().w_depth, clear_depth, g_flags.data(), kGlow, kWindow};
    if (g_sky.field()) g_sky.begin_field(picture, g_sky_look, g_sky_time);
    else if (!g_sky.begin(*g_sky_from, picture, g_sky_look, g_sky_time, g_sky_match)) return;
    const auto rows = [&](int count, auto&& pass) {
        std::atomic<int> next{0};
        pool.run(bands, [&](int) {
            for (int y; (y = next.fetch_add(16, std::memory_order_relaxed)) < count;) pass(y, std::min(y + 16, count));
        });
    };
    if (g_sky.field()) {
        rows(g_sky.height(), [&](int from, int to) { g_sky.paint_field(from, to); });
        g_sky.scatter_field();
        return rows(g_sky.height(), [&](int from, int to) { g_sky.fall_field(from, to); });
    }
    rows(g_sky.height(), [&](int from, int to) { g_sky.places(from, to); });
    g_sky.look_around();
    rows(g_sky.cells(), [&](int from, int to) { g_sky.lamps(from, to); });
    pool.run(std::min(bands, 2), [&](int band) { bands > 1 ? g_sky.spread(band) : g_sky.spread(); });
    rows(g_sky.height(), [&](int from, int to) { g_sky.paint(from, to); });
    rows(g_sky.height(), [&](int from, int to) { g_sky.fall(from, to); });
}

// Whether a picture of the DS's size too is shared between the processor's cores (three at most). On a phone it is a good
// part of the frame, from a few polygons on. A PC draws most of them in less time than it takes to wake the cores, but not
// those where large things stand in front of each other (the top of IE1's tower at dusk), which a slow PC feels: those only.
// NTR_3D_SHARE_SMALL=0: never; 1: always, as on a phone.
enum class ShareSmall { Never, Large, Always };
const ShareSmall g_share_small = [] {
    const char* asked = std::getenv("NTR_3D_SHARE_SMALL");
    if (asked && asked[0]) return asked[0] == '1' ? ShareSmall::Always : ShareSmall::Never;
#ifdef __ANDROID__
    return ShareSmall::Always;
#else
    return ShareSmall::Large;
#endif
}();
constexpr size_t kMinSharedSmall = 64;  // polygons
constexpr float kLargeSmall = 2.5f;     // the triangles' area, in pictures

// Whether the triangles to draw cover the picture `times` times, those behind others included.
bool triangles_cover(float times) {
    float left = times * float(g_width) * float(g_height);
    for (const TriSetup& t : g_tris) {
        left -= std::min(t.abs_area * 0.5f, float(t.x1 - t.x0 + 1) * float(t.y1 - t.y0 + 1));
        if (left <= 0) return true;
    }
    return false;
}

// The 3D that did not change. The games send their 3D again at every frame, and most of the time it is the same one:
// someone who stands still, a match that waits for an order, the second of the two frames a picture lasts. At the DS's
// size, when all that makes a picture is what made the one on screen, that one stays (docs/graphics/PERFORMANCE.md).
// NTR_KEEP_3D=0: always drawn; 2, for tests: drawn all the same, and compared.
const int g_keep_asked = [] {
    const char* asked = std::getenv("NTR_KEEP_3D");
    return asked && asked[0] ? std::atoi(asked) : 1;
}();
bool g_front_keepable = false;  // g_front and g_depth are of g_front_list, drawn with g_front_registers
bool g_kept_checked = false;  // with 2: the picture being drawn should be the one on screen
uint64_t g_kept_right = 0, g_kept_wrong = 0;  // right: kept, or with 2 found right

// What render_frame and the passes after it read besides the polygons: DISP3DCNT, then the edge colors, the clear
// values, the fog and the toon table.
struct DrawRegisters {
    uint32_t disp3d = 0;
    uint8_t rest[0x3C0 - 0x330] = {};
    static DrawRegisters now() {
        DrawRegisters r;
        r.disp3d = draw_reg16(0x60);
        std::memcpy(r.rest, draw_io(0x330), sizeof r.rest);
        return r;
    }
    bool operator==(const DrawRegisters&) const = default;
};
DrawRegisters g_front_registers;

bool same_polygon(const Polygon& a, const Polygon& b) {
    return a.count == b.count && a.attr == b.attr && a.teximage == b.teximage && a.palette == b.palette &&
           a.translucent == b.translucent && a.w_depth == b.w_depth && !a.host_tex && !b.host_tex && a.decoded == b.decoded &&
           (a.decoded || !tex_format(a.teximage)) && !a.letters && !b.letters && !a.hd_texels && !b.hd_texels &&
           a.glow == b.glow && a.window == b.window && a.sprite == b.sprite && a.lifted == b.lifted && a.piece == b.piece &&
           a.y_top == b.y_top && a.y_bottom == b.y_bottom && std::memcmp(a.vert, b.vert, size_t(a.count) * sizeof(Vertex)) == 0;
}

// Whether gx.frozen, ready to be drawn, would give the picture on screen again.
bool same_as_front(const DrawRegisters& registers) {
    return g_front_keepable && g_scale == 1 && g_scale_wanted == 1 && g_scale_shown == 1 && g_margin == g_margin_shown &&
           g_margin == g_front_list_margin && !g_textures_changed && registers == g_front_registers &&
           std::equal(gx.frozen.begin(), gx.frozen.end(), g_front_list.begin(), g_front_list.end(), same_polygon);
}

// Draws gx.frozen into g_back. With `may_keep`, false when the picture on screen is already that one: nothing is drawn.
bool render_frame(int margin, bool may_keep = false) {
    const bool keepable = std::exchange(g_front_keepable, false);
    g_textures_changed = false;
    g_scale = scale_to_draw();
    g_margin = margin;
    fit_buffers();
    const uint32_t clear = draw_reg32(0x350);
    const uint32_t clear_depth15 = draw_reg16(0x354) & 0x7FFF;
    const uint32_t clear_depth = clear_depth15 * 0x200 + ((clear_depth15 + 1) / 0x8000) * 0x1FF;
    const uint16_t clear_flags = uint16_t((clear >> 24) & 63) | (clear & 0x8000 ? kFog : 0);
    const uint16_t clear_color = uint16_t(clear & 0x7FFF);
    const uint8_t clear_alpha = uint8_t((clear >> 16) & 31);
    const uint32_t disp3d = draw_reg16(0x60);
    const uint32_t alpha_ref = draw_reg16(0x340) & 31;
    g_texture_vram = &draw_vram(VramArea::Texture);
    g_palette_vram = &draw_vram(VramArea::TexPalette);
    for (int i = 0; i < 32; i++) g_toon_table[i] = draw_reg16(0x380 + i * 2);

    constexpr size_t kMinMtPolygons = 16;
    constexpr int kStripRows = 16;
    BandPool& pool = band_pool();
    if (g_threads_override > pool.bands()) pool.ensure_bands(g_threads_override);
    const int max_bands = g_threads_override > 0 ? std::min(g_threads_override, pool.bands()) : pool.bands();

    if (gx.frozen.empty()) {
        g_tris.clear();
        g_lifted.clear();
        g_window_letters.clear();
    } else {
        if (g_scale >= kTextureCacheScale) {
            prepare_textures(gx.frozen, pool, max_bands);
        } else if (g_scale_wanted == 1 && !gpu3d_backend()) {
            prepare_textures(gx.frozen, pool, max_bands, true);
        } else {
            for (Polygon& p : gx.frozen) p.decoded = nullptr, p.letters = nullptr, p.hd_texels = nullptr;
        }
        attach_host_textures(gx.frozen);
        widen_veils(gx.frozen, margin);
        if (!g_page_shown && !g_nothing_beside) widen_backdrop(gx.frozen, margin, kScreenWidth, kScreenHeight);
        for (Polygon& p : gx.frozen) p.sprite = looks_like_sprite(p), p.glow = glows(p), p.window = window(p);
        lift_polygons(gx.frozen, margin);  // before the sprites are redrawn: only a mod's picture is not the game's
        lift_letters(gx.frozen, margin);
        draw_words(gx.frozen, pool, max_bands);
        if (g_redraw_sprites && g_scale >= kTextureCacheScale) redraw_sprites(gx.frozen, pool, max_bands);
        if (g_clean_textures && g_scale >= kTextureCacheScale) clean_textures(gx.frozen);
    }
    if (may_keep && g_keep_asked) {
        const DrawRegisters registers = DrawRegisters::now();
        g_front_keepable = keepable;
        const bool same = same_as_front(registers);
        g_front_keepable = true;
        g_front_registers = registers;
        if (same && g_keep_asked != 2) {
            g_kept_right++;
            return false;
        }
        g_kept_checked = same;
    }
    if (!gx.frozen.empty()) build_triangles(gx.frozen, disp3d, alpha_ref);

    const bool share_small = g_scale == 1 && max_bands > 1 && gx.frozen.size() >= kMinSharedSmall && g_share_small != ShareSmall::Never &&
                             (g_share_small == ShareSmall::Always || triangles_cover(kLargeSmall));
    const bool shared = g_scale >= 2 || share_small;
    const int shared_bands = !shared ? 1 : share_small ? std::min(max_bands, 3) : max_bands;
    const int active_bands = (gx.frozen.size() >= kMinMtPolygons && !g_tris.empty()) ? shared_bands : 1;
    g_last_active_bands = active_bands;

    // Partition [0, g_height) into disjoint contiguous horizontal strips [y_start, y_end).
    // Each strip fits in L2 cache and is claimed atomically by one thread, balancing uneven
    // screen density (e.g. light sky vs heavy center action) with zero shared rows.
    const int strip_rows = shared ? kStripRows : g_height;
    const int num_strips = (g_height + strip_rows - 1) / strip_rows;
    // Barrier complete: edge marking and anti-aliasing read immutable neighbor rows while writing
    // exclusively within their own scanline strip [y_start, y_end). Skip passes with no work.
    const auto finish = [&](uint32_t post_disp3d) {
        if (!(post_disp3d & 0xB0u)) return;
        const int post_bands = shared_bands;
        if (post_bands == 1) {
            post_process_band(0, g_height, post_disp3d);
        } else {
            std::atomic<int> next_post{0};
            pool.run(post_bands, [&](int) {
                for (;;) {
                    const int strip = next_post.fetch_add(1, std::memory_order_relaxed);
                    if (strip >= num_strips) break;
                    const int y_start = strip * strip_rows;
                    const int y_end = std::min(y_start + strip_rows, g_height);
                    post_process_band(y_start, y_end, post_disp3d);
                }
            });
        }
    };
    if (g_tris.empty()) {
        const size_t total = size_t(g_width) * size_t(g_height);
        fill_span_streaming(g_depth.data(), total, clear_depth);
        fill_span_streaming(g_flags.data(), total, clear_flags);
        fill_span_streaming(g_back.color.data(), total, clear_color);
        fill_span_streaming(g_back.alpha.data(), total, clear_alpha);
        fill_span_streaming(g_back.sprite.data(), total, uint8_t(0));
        fence_streaming_stores();
    } else {
        const bool use_bins = num_strips > 1;
        // With soft shadows, in two times: they go between what is opaque and what is seen through.
        const bool lit = g_lit_from && g_scale > 1;
        const bool skies = g_sky_from && g_scale > 1;
        const uint32_t scene = skies ? part_scene() : uint32_t(g_tris.size()), opaque = count_opaque(scene);
        uint32_t part_from = 0, part_to = lit ? opaque : scene;
        if (use_bins) bin_triangles_to_strips(strip_rows, num_strips);
        bool drawn_before = false;
        auto run_strip = [&](int strip) {
            const int y_start = strip * strip_rows;
            const int y_end = std::min(y_start + strip_rows, g_height);
            const size_t first = size_t(y_start) * size_t(g_width);
            const size_t count = size_t(y_end - y_start) * size_t(g_width);
            if (!drawn_before) {
                // Keep the L2-resident strip cached so immediate triangle rasterization hits L1/L2.
                std::fill_n(g_depth.data() + first, count, clear_depth);
                std::fill_n(g_flags.data() + first, count, clear_flags);
                std::fill_n(g_back.color.data() + first, count, clear_color);
                std::memset(g_back.alpha.data() + first, clear_alpha, count);
                std::memset(g_back.sprite.data() + first, 0, count);
            }
            if (use_bins) {
                const uint32_t begin = g_strip_offsets[size_t(strip)];
                const uint32_t end = g_strip_offsets[size_t(strip) + 1];
                for (uint32_t idx = begin; idx < end; idx++) {
                    const uint32_t tri = g_strip_tris[idx];
                    if (tri >= part_from && tri < part_to) rasterize_triangle_band(g_tris[tri], y_start, y_end);
                }
            } else {
                for (uint32_t tri = part_from; tri < part_to; tri++) rasterize_triangle_band(g_tris[tri], y_start, y_end);
            }
        };
        const auto run_part = [&](bool again = false) {
            drawn_before = again;
            if (active_bands == 1) {
                for (int strip = 0; strip < num_strips; strip++) run_strip(strip);
            } else {
                std::atomic<int> next_strip{0};
                pool.run(active_bands, [&](int) {
                    for (;;) {
                        const int strip = next_strip.fetch_add(1, std::memory_order_relaxed);
                        if (strip >= num_strips) break;
                        run_strip(strip);
                    }
                });
            }
        };
        run_part();
        if (lit && opaque) light_scene(pool, active_bands, clear_depth);
        if (lit && opaque < scene) {
            part_from = opaque, part_to = scene;
            run_part(true);
        }
        if (skies && scene) {
            finish(disp3d);
            draw_sky(pool, active_bands, clear_depth);
            // Finished: the passes to come are for what is drawn over it.
            for (uint16_t& f : g_flags) f &= uint16_t(~(kAntialias | kBorder | kFog));
        }
        if (scene < g_tris.size()) {
            part_from = scene, part_to = uint32_t(g_tris.size());
            run_part(true);
        }
    }
    uint32_t post_disp3d = disp3d;
    if (g_tris.empty()) {
        post_disp3d &= ~0x30u;  // no opaque/AA polygons exist
        if (!(clear_flags & kFog)) post_disp3d &= ~0x80u;
    }
    finish(post_disp3d);
    if (std::exchange(g_kept_checked, false)) {
        const bool right = g_back.color == g_front.color && g_back.alpha == g_front.alpha && g_back.sprite == g_front.sprite;
        (right ? g_kept_right : g_kept_wrong)++;
        if (!right || g_kept_right % 1000 == 0)
            NTR_LOG("[3d] kept %s: %llu right, %llu wrong\n", right ? "right" : "not what is drawn",
                    (unsigned long long)g_kept_right, (unsigned long long)g_kept_wrong);
    }
    return true;
}

// ============================================================================================
// Frames for the native renderer (gpu3d_backend.h, docs/graphics/NATIVE-3D.md)
// ============================================================================================

Gpu3dBackend* g_backend = nullptr;
int g_samples = 1;             // supersampling asked for
bool g_back_native = false;    // with g_backend_front: g_back is that frame at native size (draw_native_back)
bool g_native_stale = false;   // g_native (and g_depth) are not of the frame on screen: ensure_native
bool g_backend_front = false;  // the frame on screen was drawn by the backend
uint64_t g_native_renders = 0;  // times ensure_native drew

// With the options that change the look of the 3D, g_native is a sample of a picture the DS would not have made. What the
// game can read (a display capture) or a savestate keeps is drawn as the DS does.
bool g_native_changed = false;
bool g_depth_native = false;  // g_depth is of the native picture that restore_native drew
bool changes_look() { return g_smooth_models || g_clean_textures || g_soft_corners || sky_on(); }

uint32_t packed_texel(const Texel& t) { return uint32_t(t.r | t.g << 5 | t.b << 10 | t.a << 15); }

// The texture as the graphics card reads it when it has HD letters: a word per texel, then the
// blocks of the texels with a piece of a letter, whose word is kGpu3dLetterBlock | the block's
// place. A block is the texel's place in the letter (column | row << 8), then its 8x8 parts: an
// HD letter has 8 samples per game pixel (text_hd_value), so nothing sample() shows is lost.
void bake_letters(DecodedTexEntry& entry) {
    if (!entry.baked.empty()) return;
    constexpr int kParts = 8;
    const size_t count = entry.texels.size();
    entry.baked.resize(count);
    for (size_t at = 0; at < count; at++) {
        entry.baked[at] = packed_texel(entry.texels[at]);
        const uint32_t tag = entry.letters.tags[at];
        if (!tag) continue;
        std::array<uint32_t, kParts * kParts> parts;
        bool changes = false;
        for (int i = 0; i < kParts * kParts; i++) {
            const int value = text_hd_value(tag, (float(i % kParts) + 0.5f) / kParts, (float(i / kParts) + 0.5f) / kParts);
            const bool drawn = value >= 0 && entry.letters.subst[at * 4 + size_t(value)].a != kKeepGameTexel;
            parts[size_t(i)] = drawn ? packed_texel(entry.letters.subst[at * 4 + size_t(value)]) : entry.baked[at];
            changes |= parts[size_t(i)] != entry.baked[at];
        }
        if (!changes) continue;
        entry.baked[at] = kGpu3dLetterBlock | uint32_t(entry.baked.size());
        entry.baked.push_back((tag & 0x3F) | (tag & 0xFF00));
        entry.baked.insert(entry.baked.end(), parts.begin(), parts.end());
    }
    entry.baked_serial = next_texture_serial();
    g_tex_cache_bytes -= std::min(g_tex_cache_bytes, entry.bytes);
    entry.bytes = entry_bytes(entry);
    g_tex_cache_bytes += entry.bytes;
}

int log2_size(int32_t size) {
    int bits = 0;
    while ((1 << bits) < size) bits++;
    return bits;
}

// rasterize_triangle_band rejects a row beyond a level edge in double precision, before the test of
// each pixel in floats; the graphics card has only the latter, and they disagree on a row whose
// pixel centres lie on the edge. The rows that count are found here, with the former.
void trim_rows(TriSetup& t) {
    for (int i = 0; i < 3; i++) {
        if (t.ey[i] != 0) continue;
        auto beyond = [&](int y) {
            return double(t.ex[i]) * ((y + 0.5f) - t.oy[i]) * t.orient - double(t.limit[i]) * double(t.abs_area) < 0;
        };
        while (t.y0 <= t.y1 && beyond(t.y0)) t.y0++;
        while (t.y0 <= t.y1 && beyond(t.y1)) t.y1--;
    }
}

// Triangle numbers per 8x8 native-pixel tile, in drawing order, in front of the triangles.
void bin_triangles_to_tiles(Gpu3dScene& s) {
    const int tile = 8 * s.scale;
    s.tiles_x = uint32_t((s.width + tile - 1) / tile);
    const uint32_t tiles = s.tiles_x * uint32_t((s.height + tile - 1) / tile);
    static std::vector<std::pair<uint32_t, uint32_t>> hits;  // tile, triangle
    hits.clear();
    std::vector<uint32_t> counts(tiles, 0);
    for (uint32_t i = 0; i < uint32_t(g_tris.size()); i++) {
        TriSetup& t = g_tris[i];
        trim_rows(t);
        if (t.y0 > t.y1) continue;
        for (int ty = t.y0 / tile; ty <= t.y1 / tile; ty++) {
            for (int tx = t.x0 / tile; tx <= t.x1 / tile; tx++) {
                const float cx = (float(tx) + 0.5f) * float(tile), cy = (float(ty) + 0.5f) * float(tile);
                bool out = false;
                for (int e = 0; e < 3 && !out; e++) {
                    // The largest value of the edge function over the tile, and room for rounding.
                    const float a = t.ex[e] * (cy - t.oy[e]), b = t.ey[e] * (cx - t.ox[e]);
                    const float reach = (std::fabs(t.ex[e]) + std::fabs(t.ey[e])) * 0.5f * float(tile) +
                                        (std::fabs(a) + std::fabs(b)) * 1e-5f;
                    out = (a - b) * t.inv_area + reach * std::fabs(t.inv_area) < t.limit[e];
                }
                if (out) continue;
                const uint32_t at = uint32_t(ty) * s.tiles_x + uint32_t(tx);
                hits.push_back({at, i});
                counts[at]++;
            }
        }
    }
    s.lists_at = tiles * 2;
    s.tris_at = s.lists_at + uint32_t(hits.size());
    s.tris = uint32_t(g_tris.size());
    s.words.resize(s.tris_at + size_t(s.tris) * Gpu3dScene::kTriWords);
    uint32_t first = 0;
    for (uint32_t i = 0; i < tiles; i++) {
        s.words[i * 2] = first;
        s.words[i * 2 + 1] = counts[i];
        first += std::exchange(counts[i], first);  // from here on: where the tile's next entry goes
    }
    for (const auto& [at, tri] : hits) s.words[s.lists_at + counts[at]++] = tri;
}

// Supersampling that fits: the frame's buffers stay under what every graphics card allows.
int fitting_samples(int scale, int margin) {
    int samples = std::clamp(g_samples, 1, 4);
    const double most = g_soft_corners || sky_on() || g_sky_ready ? 8e6 : 10.5e6;  // the shadows and the sky take a word more a pixel
    auto pixels = [&] { return double(kScreenWidth + 2 * margin) * kScreenHeight * scale * scale * samples * samples; };
    while (samples > 1 && pixels() > most) samples--;
    return samples;
}

// The soft shadows of a frame, ready for the graphics card. The depth is counted from the far plane there: the inverse
// of the projection takes one large number from another near it, which floats do not have the digits for.
void describe_corners(Gpu3dScene& s, bool w_depth, uint32_t scene) {
    const uint32_t opaque = count_opaque(scene);
    light::Camera camera;
    if (!opaque || !camera.find(*g_lit_from, s.width, s.height, s.scale, g_corners_economy)) return;
    Gpu3dScene::Corners& c = s.corners;
    c.opaque = opaque;
    c.cell = uint32_t(camera.step), c.cells_x = uint32_t(camera.w), c.cells_y = uint32_t(camera.h);
    c.w_depth = w_depth;
    for (int k = 0; k < 4; k++) {
        const double z = camera.back.m[8 + k], one = camera.back.m[12 + k];
        c.across[k] = float(camera.back.m[k]), c.up[k] = float(camera.back.m[4 + k]);
        c.away[k] = float(w_depth ? one + 0.9 * z : z), c.base[k] = float(w_depth ? one - z : one + z);
        c.distance[k] = camera.to_w[k];
    }
    c.view[0] = camera.zoom, c.view[1] = 1.5f / float(s.height), c.view[2] = -0.75f * float(s.width) / float(s.height);
}

// The same for the hour and the weather.
void describe_sky(Gpu3dScene& s, bool w_depth, uint32_t scene) {
    const sky::Picture picture = {nullptr, nullptr, nullptr, nullptr, s.width, s.height, s.scale, w_depth, s.clear_depth};
    if (g_sky.field()) g_sky.begin_field(picture, g_sky_look, g_sky_time);
    else if (!g_sky.begin(*g_sky_from, picture, g_sky_look, g_sky_time, g_sky_match)) return;
    s.sky.scene = scene;
    g_sky.describe(s.sky);
}

// What render_frame draws, as a frame for the backend: the same textures and triangle setup.
Gpu3dScene build_scene(std::vector<Polygon>& list, int margin, int out_scale, int samples) {
    Gpu3dScene s;
    const int saved_scale = g_scale, saved_width = g_width, saved_height = g_height;
    s.out_scale = out_scale;
    s.samples = samples;
    s.margin = margin;
    s.scale = g_scale = out_scale * samples;
    s.width = g_width = (kScreenWidth + 2 * margin) * g_scale;
    s.height = g_height = kScreenHeight * g_scale;
    s.disp3d = draw_reg16(0x60);
    s.alpha_ref = draw_reg16(0x340) & 31;
    const uint32_t clear = draw_reg32(0x350), clear_depth15 = draw_reg16(0x354) & 0x7FFF;
    s.clear_depth = clear_depth15 * 0x200 + ((clear_depth15 + 1) / 0x8000) * 0x1FF;
    s.clear_flags = ((clear >> 24) & 63) | (clear & 0x8000 ? kFog : 0);
    s.clear_color = clear & 0x7FFF;
    s.clear_alpha = (clear >> 16) & 31;
    s.smooth = g_smooth_textures && g_scale >= kTextureCacheScale;  // as the processor renderer
    for (uint32_t i = 0; i < 32; i++) s.toon[i] = g_toon_table[i] = draw_reg16(0x380 + i * 2);
    for (uint32_t i = 0; i < 8; i++) s.edge[i] = draw_reg16(0x330 + i * 2) & 0x7FFF;
    const uint32_t fog = draw_reg32(0x358);
    s.fog_color = fog & 0x7FFF;
    s.fog_alpha = (fog >> 16) & 31;
    s.fog_offset = draw_reg16(0x35C) & 0x7FFF;
    s.fog_shift = (s.disp3d >> 8) & 15;
    std::copy_n(draw_io(0x360), 32, s.fog_table);

    g_texture_vram = &draw_vram(VramArea::Texture);
    g_palette_vram = &draw_vram(VramArea::TexPalette);
    g_tris.clear();
    if (list.empty()) g_lifted.clear(), g_window_letters.clear();
    else {
        BandPool& pool = band_pool();
        prepare_textures(list, pool, g_threads_override > 0 ? std::min(g_threads_override, pool.bands()) : pool.bands());
        attach_host_textures(list);
        widen_veils(list, margin);
        if (!g_page_shown && !g_nothing_beside) widen_backdrop(list, margin, kScreenWidth, kScreenHeight);
        for (Polygon& p : list) p.sprite = looks_like_sprite(p), p.glow = glows(p), p.window = window(p);
        lift_polygons(list, margin);
        lift_letters(list, margin);
        draw_words(list, pool, pool.bands());
        if (g_redraw_sprites) redraw_sprites(list, pool, pool.bands());
        if (g_clean_textures && g_scale >= kTextureCacheScale) clean_textures(list);
        build_triangles(list, s.disp3d, s.alpha_ref);
    }
    if (g_tris.empty()) {  // as render_frame: nothing to mark or smooth, and fog only on a clear plane that has it
        s.disp3d &= ~0x30u;
        if (!(s.clear_flags & kFog)) s.disp3d &= ~0x80u;
    }
    const bool large = s.scale > 1 && !g_tris.empty();
    const uint32_t scene = large && g_sky_from ? part_scene() : uint32_t(g_tris.size());
    bin_triangles_to_tiles(s);
    if (large && g_lit_from) describe_corners(s, list.front().w_depth, scene);
    if (large && g_sky_from && scene) describe_sky(s, list.front().w_depth, scene);

    // The texture of each polygon: its serial, texels and how much larger it is than the game's.
    constexpr int kLetters = 7;  // in place of the shift: a texture with letter blocks
    struct Source {
        uint32_t index = ~0u;
        int shift = 0;
    };
    std::unordered_map<uint64_t, uint32_t> known;
    auto place = [&](uint64_t serial, const Texel* texels, size_t count) {
        const auto [it, added] = known.try_emplace(serial, uint32_t(s.textures.size()));
        if (added) s.textures.push_back({serial, reinterpret_cast<const uint8_t*>(texels), nullptr, count});
        return it->second;
    };
    static_assert(sizeof(Texel) == 4);
    auto source = [&](const Polygon& p) -> Source {
        if (p.host_tex) {
            const HostTexture& t = g_host_textures[p.host_tex - 1];
            return {place(t.serial, t.texels.data(), t.texels.size()), 0};
        }
        // At the DS's size the processor renderer shows the game's own texels.
        const bool enlarged = g_scale >= kTextureCacheScale;
        if (p.hd_texels && enlarged) {
            const auto pic = g_scene_pictures.find(p.hd_texels);
            if (pic != g_scene_pictures.end()) return {place(pic->second.first, p.hd_texels, pic->second.second), p.hd_shift};
        }
        const auto it = g_tex_cache.find(texture_key(p));
        if (it == g_tex_cache.end()) return {};
        DecodedTexEntry& entry = it->second;
        if (p.letters && enlarged) {
            bake_letters(entry);
            const auto [it, added] = known.try_emplace(entry.baked_serial, uint32_t(s.textures.size()));
            if (added) s.textures.push_back({entry.baked_serial, nullptr, entry.baked.data(), entry.baked.size()});
            return {it->second, kLetters};
        }
        return {place(entry.serial, entry.texels.data(), entry.texels.size()), 0};
    };

    s.tri_texture.resize(g_tris.size());
    const Polygon* last = nullptr;
    Source src;
    for (size_t i = 0; i < g_tris.size(); i++) {
        const TriSetup& t = g_tris[i];
        const Polygon& p = *t.poly;
        if (&p != last) src = t.textured ? source(p) : Source{};
        last = &p;
        s.tri_texture[i] = src.index;
        uint32_t* w = s.words.data() + s.tris_at + i * Gpu3dScene::kTriWords;
        auto put = [&w](const float* v, int n) {
            std::memcpy(w, v, size_t(n) * 4);
            w += n;
        };
        put(t.ex, 3), put(t.ey, 3), put(t.ox, 3), put(t.oy, 3), put(t.to_pixels, 3), put(t.limit, 3);
        put(&t.inv_area, 1), put(&t.z0, 1), put(&t.dz1, 1), put(&t.dz2, 1);
        put(t.inv_w, 3), put(&t.diw1, 1), put(&t.diw2, 1);
        for (int v = 0; v < 3; v++) put(t.rgb_w[v], 3);
        put(t.u_w, 3), put(t.v_w, 3);
        const PolySetup& ps = t.ps;
        const uint32_t tex = p.teximage;
        *w++ = uint32_t(t.outline[0]) | uint32_t(t.outline[1]) << 1 | uint32_t(t.outline[2]) << 2 |
               uint32_t(t.textured && src.index != ~0u) << 3 | uint32_t(p.w_depth) << 4 | uint32_t(p.sprite) << 5 |
               uint32_t(ps.wireframe) << 6 | uint32_t(ps.depth_equal) << 7 | uint32_t(ps.update_depth) << 8 |
               uint32_t(ps.shadow_mask) << 9 | uint32_t(ps.axis_aligned) << 10 | uint32_t(ps.shared_edges) << 11 |
               ps.mode << 12 | ps.alpha << 14 | ps.id << 19 | uint32_t(t.fog_flag != 0) << 25 | uint32_t(p.glow) << 26 | uint32_t(p.window) << 27;
        *w++ = 0;  // where the texture is: the backend's
        *w++ = uint32_t(log2_size(tex_width(tex))) | uint32_t(log2_size(tex_height(tex))) << 4 | ((tex >> 16) & 15) << 8 |
               uint32_t(src.shift) << 12;
        *w++ = uint32_t(t.x0) | uint32_t(t.x1) << 16;
        *w++ = uint32_t(t.y0) | uint32_t(t.y1) << 16;
        *w++ = t.equal_tol;
    }
    g_scale = saved_scale, g_width = saved_width, g_height = saved_height;
    return s;
}

bool backend_draws() { return g_backend != nullptr && g_scale_forced == 0 && (!sky_on() || g_backend->draws_sky()); }

// While it lives, `list` has the polygons of its models cut into pieces (smooth_models.h), in the same order; then it is
// the game's again. Nothing at native size, which is what the game can read.
class Rounded {
public:
    Rounded(std::vector<Polygon>& list, const Rounding& from, int margin) : list_(list) {
        if (list.empty() || from.of.size() != list.size()) return;
        // NTR_GPU_COMPARE counts the pixels that differ: without what the two renderers round differently.
        const bool counted = backend_draws() && g_gpu3d_compare;
        if (g_soft_corners && !counted) g_lit_from = &from.frame;
        if (sky_on() && !g_photo_drawing && !counted) g_sky_from = &from.frame;
        if (!g_smooth_models) return;
        if (!(backend_draws() ? g_scale_wanted > 1 : scale_to_draw() > 1)) return;
        make(from, margin);
        std::swap(list_, pieces_);
        on_ = true;
    }
    ~Rounded() {
        g_lit_from = g_sky_from = nullptr;
        if (on_) std::swap(list_, pieces_);
    }
    Rounded(const Rounded&) = delete;
    Rounded& operator=(const Rounded&) = delete;

private:
    std::vector<Polygon>& list_;
    static inline std::vector<Polygon> pieces_;  // one at a time
    bool on_ = false;

    void make(const Rounding& from, int margin) {
        static smooth::Smoother smoother;
        static std::vector<smooth::Smoother::Piece> cut;
        const smooth::Frame& f = from.frame;
        smoother.prepare(f, kScreenHeight * (backend_draws() ? g_scale_wanted : scale_to_draw()));
        pieces_.clear();
        const bool w_depth = list_.front().w_depth;
        const auto add = [&](size_t source) {
            cut.clear();
            if (!smoother.pieces(source, cut)) return false;
            const smooth::Poly& p = f.polys[source];
            for (const auto& piece : cut) {
                Vertex verts[3];
                for (int k = 0; k < 3; k++) {
                    const smooth::Corner& c = piece.corner[k];
                    std::copy(c.clip, c.clip + 4, verts[k].clip);
                    std::copy(c.rgb, c.rgb + 3, verts[k].rgb);
                    verts[k].u = c.u, verts[k].v = c.v;
                }
                Dropped why;
                if (clip_and_project(pieces_, verts, 3, p.attr, p.teximage, p.palette, {p.vp[0], p.vp[1], p.vp[2], p.vp[3]}, margin, why))
                    pieces_.back().w_depth = w_depth;
            }
            return true;
        };
        // What the game does not show may have a piece that turns to the viewer: first, under what it does show.
        std::vector<bool> shown(f.polys.size(), false);
        for (uint32_t of : from.of) {
            if (of) shown[of - 1] = true;
        }
        for (size_t i = 0; i < f.polys.size(); i++) {
            if (!shown[i] && !is_translucent(f.polys[i].attr, f.polys[i].teximage) && smoother.beside(i, shown)) add(i);
        }
        for (size_t i = 0; i < list_.size(); i++) {
            const uint32_t of = from.of[i];
            if (!of || list_[i].host_tex || !add(of - 1)) pieces_.push_back(list_[i]);
        }
    }
};

// Hands the list to the backend as the frame of `slot`; false (and no backend any more) when it
// refuses.
bool backend_scene(std::vector<Polygon>& list, int margin, int slot) {
    const uint64_t since = SDL_GetTicksNS();
    const bool ok = g_backend->scene(slot, build_scene(list, margin, g_scale_wanted, fitting_samples(g_scale_wanted, margin)));
    if (!ok) g_backend = nullptr;
    gpu_add_scaled_work(SDL_GetTicksNS() - since, true);
    return ok;
}

// The native copy: one sample per native pixel, at its centre (of the 4:3 part).
void sample_native(const Frame& from, int scale, int width, int margin) {
    if (g_native.sprite.size() != g_native.color.size()) g_native.sprite.assign(g_native.color.size(), 0);
    const bool has_sprite = from.sprite.size() == from.color.size();
    const int half = scale / 2;
    for (int y = 0; y < kScreenHeight; y++) {
        const size_t src_row = size_t(y * scale + half) * width + size_t(margin) * scale + half;
        for (int x = 0; x < kScreenWidth; x++) {
            const size_t at = src_row + size_t(x) * scale;
            const size_t dst = size_t(y) * kScreenWidth + x;
            g_native.color[dst] = from.color[at];
            g_native.alpha[dst] = from.alpha[at];
            g_native.sprite[dst] = has_sprite ? from.sprite[at] : 0;
        }
    }
}

// The frame on screen drawn by the processor from its list, for a frame the backend had or a
// savestate without its picture.
void draw_front_list() {
    std::swap(gx.frozen, g_front_list);
    {
        const Rounded rounded(gx.frozen, g_round_front, g_front_list_margin);
        render_frame(g_front_list_margin);
    }
    std::swap(gx.frozen, g_front_list);
    std::swap(g_front, g_back);
    g_scale_shown = g_scale;
    g_margin_shown = g_margin;
    if (g_native_stale) sample_native(g_front, g_scale, g_width, g_margin), g_native_changed = g_scale > 1 && changes_look();
    g_backend_front = g_native_stale = false;
}

// A frame drawn by the processor, as the backend takes it (a savestate's).
Gpu3dScene scene_of_pixels(const Frame& f, int scale, int margin) {
    Gpu3dScene s;
    s.scale = s.out_scale = scale;
    s.margin = margin;
    s.width = (kScreenWidth + 2 * margin) * scale;
    s.height = kScreenHeight * scale;
    s.pixels.resize(f.color.size());
    for (size_t i = 0; i < s.pixels.size(); i++) {
        s.pixels[i] = uint32_t(f.color[i] & 0x7FFF) | uint32_t(f.alpha[i] & 31) << 15 |
                      uint32_t(f.sprite.size() == f.color.size() && f.sprite[i]) << 20;
    }
    return s;
}

// The frame on screen drawn by the processor at native size, into g_back.
void draw_native_back() {
    std::vector<WindowGlyph> letters = std::move(g_window_letters);
    std::vector<Gpu3dLifted> shown = std::move(g_lifted);  // with the mods' pictures, which a native one has not
    const int saved_scale = g_scale, saved_margin = g_margin;
    std::swap(gx.frozen, g_front_list);
    g_scale_forced = 1;
    render_frame(g_front_list_margin);
    g_scale_forced = 0;
    g_lifted = std::move(shown);
    g_window_letters = std::move(letters);
    std::swap(gx.frozen, g_front_list);
    g_scale = saved_scale, g_margin = saved_margin;
    g_back_native = true;
    g_native_renders++;
}

// The backend's picture stays on the graphics card. When the processor needs the 3D after all
// (display capture, an HD letter over it, a savestate), it draws the frame itself at native size:
// what the game can read never depends on the graphics card.
void ensure_native() {
    if (!g_native_stale) return;
    g_native_stale = false;
    if (!g_front_list_valid) return;
    draw_native_back();
    sample_native(g_back, 1, g_width, (g_width - kScreenWidth) / 2);
}

void restore_native() {
    if (!std::exchange(g_native_changed, false) || !g_front_list_valid || g_native_stale) return;
    draw_native_back();
    g_back_native = false;  // g_front is still the picture on screen
    g_depth_native = true;
    sample_native(g_back, 1, g_width, (g_width - kScreenWidth) / 2);
}

bool tween_shown() { return g_tween_shown; }

// The polygons of the picture `at` of the way (0 to 1), drawn into g_tween_frame or the backend's slot 1.
// Culled, clipped and sorted as the game's own are.
// The pieces lifted from the picture in between are not those of the game's own frame, which may still be the one shown.
struct TweenPieces {
    std::vector<Gpu3dLifted> own = std::move(g_lifted);
    TweenPieces() = default;
    TweenPieces(const TweenPieces&) = delete;
    TweenPieces& operator=(const TweenPieces&) = delete;
    ~TweenPieces() { g_tween_lifted = std::move(g_lifted), g_lifted = std::move(own); }
};

bool render_tween(const between::Frame& from, const between::Frame& to, const between::Plan& plan, double at) {
    Tween& tw = g_tween;
    // Never drawn when it cannot be shown (native x1 scale, light catch-up frame, or fast forward).
    if (g_scale_wanted <= 1 || host_fast_forward() || host_light_frame()) return false;
    const TweenPieces pieces;
    tw.list.clear();
    tw.rounding.clear();
    for (size_t i = 0; i < to.objects.size(); i++) {
        const between::Object& object = to.objects[i];
        for (uint32_t k = 0; k < object.count; k++) {
            const between::Poly& p = to.polys[object.first + k];
            Vertex verts[10];
            for (int v = 0; v < p.count; v++) {
                const between::Vertex b = between::between_vertex(from, to, plan, i, k, v, at);
                std::copy(b.clip, b.clip + 4, verts[v].clip);
                std::copy(b.rgb, b.rgb + 3, verts[v].rgb);
                verts[v].u = b.u;
                verts[v].v = b.v;
            }
            if (keeps_corners() && object.projection) tw.rounding.add(verts, p.count, p.attr, p.teximage, p.palette, p.vp, to.projections[object.projection - 1].data());
            Dropped why;
            if (!clip_and_project(tw.list, verts, p.count, p.attr, p.teximage, p.palette, {p.vp[0], p.vp[1], p.vp[2], p.vp[3]},
                                  to.margin, why))
                continue;
            tw.list.back().host_tex = p.host_tex;
            tw.list.back().piece = p.piece;
            tw.list.back().w_depth = to.w_depth;
            if (keeps_corners()) tw.rounding.of.push_back(object.projection ? uint32_t(tw.rounding.frame.polys.size()) : 0);
        }
    }
    sort_into(tw.list, to.manual, tw.sorted, keeps_corners() ? &tw.rounding.of : nullptr);
    const Rounded rounded(tw.sorted, tw.rounding, to.margin);
    g_tween_shown = false;
    tw.drawn_textures = draw_vram(VramArea::Texture).generation;
    tw.drawn_palettes = draw_vram(VramArea::TexPalette).generation;
    tw.drawn_at = at;
    tw.rendered++;
    g_sky_time = double(tw.clock) + tw.offset;
    if (backend_draws()) {
        if (!backend_scene(tw.sorted, to.margin, 1)) {
            gpu3d_backend_failed();  // the frame on screen was the backend's: the processor draws it again
            return false;
        }
        g_tween_scale = g_scale_wanted;
        g_tween_margin = to.margin;
        tw.compared = g_gpu3d_compare && g_front_compared;
        if (!tw.compared) return true;
    }
    // The size and the depth of the game's own frame are put back: the marks of the players online are hidden by it.
    const int scale = g_scale, margin = g_margin, width = g_width, height = g_height;
    const bool w_depth = g_last_w_depth;
    std::swap(g_depth, g_tween_depth);
    std::vector<Polygon> real = std::move(gx.frozen);
    gx.frozen = std::move(tw.sorted);
    render_frame(to.margin);
    tw.sorted = std::move(gx.frozen);
    gx.frozen = std::move(real);
    std::swap(g_tween_frame, g_back);
    g_tween_scale = g_scale;
    g_tween_margin = g_margin;
    std::swap(g_depth, g_tween_depth);
    g_scale = scale, g_margin = margin, g_width = width, g_height = height;
    g_last_w_depth = w_depth;
    return true;
}

// The 3D frame that was frozen is on screen from this DS frame on: its pair takes over.
void tween_frame_start() {
    Tween& tw = g_tween;
    if (!tw.pending) {  // sent while the option was off
        tw.has_to = false;
        tw.span = 0;
        return;
    }
    tw.pending = false;
    std::swap(tw.plan, tw.next_plan);
    const int was = tw.from;
    tw.from = tw.to;
    tw.to = tw.next;
    tw.next = was;
    const uint64_t span = tw.clock - tw.since;
    tw.span = tw.has_to && tw.plan.usable && span <= uint64_t(kLongestSpan) ? int(span) : 0;
    tw.since = tw.clock;
    tw.has_to = true;
    // Drawn at the swap, before the textures or the way there changed: drawn again.
    if (tw.drawn_at >= 0 && (tw.drawn_textures != vram_view(VramArea::Texture).generation ||
                             tw.drawn_palettes != vram_view(VramArea::TexPalette).generation))
        tw.drawn_at = -1;
    if (tw.span && !(tw.span == 1 && tw.step == 1)) hold_inputs();
}

// Savestate helpers: plain values and vectors of plain values, in order.
template <class T>
void sync(StateIo& io, T& v) {
    io.value(v);
}
template <class T>
void sync(StateIo& io, std::vector<T>& v) {
    io.vector(v);
}
template <class... T>
void sync_all(StateIo& io, T&... v) {
    (sync(io, v), ...);
}

// Pixels of draw_back (colour in the low 15 bits) to ARGB8888, samples x samples of them per pixel.
void average_samples(const std::vector<uint32_t>& from, int width, int height, int samples, std::vector<uint32_t>& out) {
    out.resize(size_t(width) * size_t(height));
    const uint32_t count = uint32_t(samples * samples);
    for (int y = 0; y < height; y++) {
        for (int x = 0; x < width; x++) {
            uint32_t sum[3] = {};
            for (int j = 0; j < samples; j++) {
                const uint32_t* row = from.data() + size_t(y * samples + j) * size_t(width * samples) + size_t(x * samples);
                for (int i = 0; i < samples; i++) {
                    for (int c = 0; c < 3; c++) {
                        const uint32_t v = (row[i] >> (5 * c)) & 31;
                        sum[c] += v << 3 | v >> 2;
                    }
                }
            }
            for (uint32_t& v : sum) v = (v + count / 2) / count;
            out[size_t(y) * size_t(width) + size_t(x)] = 0xFF000000u | sum[0] << 16 | sum[1] << 8 | sum[2];
        }
    }
}

// Photo mode: the last frozen frame (g_photo_frozen) seen by the free camera, drawn at `scale`
// into `out` (ARGB8888, (256 + 2 * margin) * scale by 192 * scale). The render planes in use are
// set aside meanwhile and put back, so the game's own frames are untouched.
bool photo_render(const PhotoView& view, int scale, std::vector<uint32_t>& out, int& width, int& height) {
    const PhotoFrame& f = g_photo_frozen;
    if (f.polys.empty()) return false;
    // The projections as doubles, which ones are perspective ones, and the pivot: the median
    // depth (clip w) of the perspective vertices in front of the camera.
    std::vector<std::array<double, 16>> projs(f.projs.size());
    std::vector<char> perspective(f.projs.size());
    for (size_t i = 0; i < f.projs.size(); i++) {
        for (int k = 0; k < 16; k++) projs[i][size_t(k)] = f.projs[i][size_t(k)] / 4096.0;
        perspective[i] = photo_is_perspective(projs[i].data());
    }
    std::vector<double> depths;
    for (const PhotoPoly& p : f.polys) {
        if (!perspective[p.proj]) continue;
        for (int i = 0; i < p.count; i++) {
            if (p.vert[i].clip[3] > 0) depths.push_back(p.vert[i].clip[3] / 4096.0);
        }
    }
    if (std::getenv("NTR_LOG_PHOTO")) {
        for (size_t i = 0; i < projs.size(); i++) {
            size_t n = 0;
            for (const PhotoPoly& p : f.polys) n += p.proj == i;
            const double* m = projs[i].data();
            NTR_LOG("[photo] projection %zu: %zu polygons, %s, [%g %g %g %g / %g %g %g %g / %g %g %g %g / %g %g %g %g]\n", i, n,
                    perspective[i] ? "perspective" : "flat", m[0], m[1], m[2], m[3], m[4], m[5], m[6], m[7], m[8], m[9],
                    m[10], m[11], m[12], m[13], m[14], m[15]);
        }
    }
    double pivot = 1.0;
    if (!depths.empty()) {
        std::nth_element(depths.begin(), depths.begin() + std::ptrdiff_t(depths.size() / 2), depths.end());
        pivot = std::max(1e-3, depths[depths.size() / 2]);
    }
    std::vector<std::array<double, 16>> change(f.projs.size());
    for (size_t i = 0; i < f.projs.size(); i++) photo_clip_matrix(projs[i].data(), view, pivot, change[i].data());
    // The polygons again, through the free camera.
    std::vector<Polygon> list, sorted;
    list.reserve(f.polys.size());
    Rounding seen;  // the same for the hour and the weather: they find the place of each pixel from the camera
    std::vector<std::array<int32_t, 16>> cameras(f.projs.size());
    for (size_t i = 0; i < cameras.size() && sky_on(); i++) {
        double m[16];
        photo_mul(projs[i].data(), change[i].data(), m);
        for (size_t k = 0; k < 16; k++) cameras[i][k] = int32_t(std::llround(std::clamp(m[k] * 4096, -2147483000.0, 2147483000.0)));
    }
    constexpr double kClipLimit = 2147483000.0;
    for (const PhotoPoly& p : f.polys) {
        if (!perspective[p.proj] && view.hide_flat) continue;
        Vertex verts[4];
        for (int i = 0; i < p.count; i++) {
            verts[i] = p.vert[i];
            const double c[4] = {double(p.vert[i].clip[0]), double(p.vert[i].clip[1]), double(p.vert[i].clip[2]),
                                 double(p.vert[i].clip[3])};
            double n[4];
            photo_apply(c, change[p.proj].data(), n);
            for (int k = 0; k < 4; k++) verts[i].clip[k] = int32_t(std::llround(std::clamp(n[k], -kClipLimit, kClipLimit)));
        }
        if (sky_on()) seen.add(verts, p.count, p.attr, p.teximage, p.palette, &p.vp.x1, cameras[p.proj].data());
        Dropped why = Dropped::Culled;
        if (list.size() < kMostPolygons && clip_and_project(list, verts, p.count, p.attr, p.teximage, p.palette, p.vp, f.margin, why))
            list.back().piece = p.piece, list.back().host_tex = p.host_tex;
    }
    for (Polygon& p : list) p.w_depth = f.w_depth;
    sort_into(list, f.manual, sorted);
    struct Sky {  // for this picture only, with all of its weather
        explicit Sky(const smooth::Frame& frame) : from(frame.polys.empty() ? nullptr : &frame) { use(); }
        ~Sky() { g_sky_from = nullptr, g_sky.ease = ease; }
        void use() const { g_sky_from = from; }
        const smooth::Frame* from;
        const float ease = std::exchange(g_sky.ease, 0.0f);
    } const sky(seen.frame);

    if (g_backend && (!sky_on() || g_backend->draws_sky())) {
        width = (kScreenWidth + 2 * f.margin) * scale;
        height = kScreenHeight * scale;
        const int samples = fitting_samples(scale, f.margin);
        const bool w_depth = g_last_w_depth;
        std::vector<uint32_t> drawn;
        const bool ok = g_backend->draw_back(build_scene(sorted, f.margin, scale, samples), drawn);
        g_last_w_depth = w_depth;
        if (ok) {
            average_samples(drawn, width, height, samples, out);
            return true;
        }
        g_backend = nullptr;  // the processor draws this one, and the game's from the next on
        gpu3d_backend_failed();
        sky.use();  // the game's picture was drawn again meanwhile
    }
    // Set the planes in use aside, draw, then put them back.
    const int saved_scale = g_scale, saved_margin = g_margin, saved_w = g_width, saved_h = g_height;
    const bool saved_w_depth = g_last_w_depth;
    const int saved_bands = g_last_active_bands;
    Frame back = std::move(g_back), spare = std::move(g_spare);
    std::vector<uint32_t> depth = std::move(g_depth), spare_depth = std::move(g_spare_depth);
    std::vector<uint16_t> flags = std::move(g_flags), spare_flags = std::move(g_spare_flags);
    std::vector<Coverage> coverage = std::move(g_coverage), spare_coverage = std::move(g_spare_coverage);
    std::vector<uint8_t> tid = std::move(g_translucent_id), spare_tid = std::move(g_spare_translucent_id);
    g_back = {};
    g_spare = {};
    g_depth = {}, g_spare_depth = {};
    g_flags = {}, g_spare_flags = {};
    g_coverage = {}, g_spare_coverage = {};
    g_translucent_id = {}, g_spare_translucent_id = {};
    std::vector<Polygon> game_list = std::move(gx.frozen);
    gx.frozen = std::move(sorted);
    g_scale_forced = std::clamp(scale, 1, kMaxPhotoScale);
    g_photo_drawing = true;
    render_frame(f.margin);
    g_photo_drawing = false;
    g_scale_forced = 0;
    width = g_width;
    height = g_height;
    out.resize(size_t(width) * size_t(height));
    for (size_t i = 0; i < out.size(); i++) {
        const uint16_t c = g_back.color[i];
        const uint32_t r = c & 31, g = (c >> 5) & 31, b = (c >> 10) & 31;
        out[i] = 0xFF000000u | (r << 3 | r >> 2) << 16 | (g << 3 | g >> 2) << 8 | (b << 3 | b >> 2);
    }
    gx.frozen = std::move(game_list);
    g_back = std::move(back), g_spare = std::move(spare);
    g_depth = std::move(depth), g_spare_depth = std::move(spare_depth);
    g_flags = std::move(flags), g_spare_flags = std::move(spare_flags);
    g_coverage = std::move(coverage), g_spare_coverage = std::move(spare_coverage);
    g_translucent_id = std::move(tid), g_spare_translucent_id = std::move(spare_tid);
    g_scale = saved_scale, g_margin = saved_margin, g_width = saved_w, g_height = saved_h;
    g_last_w_depth = saved_w_depth;
    g_last_active_bands = saved_bands;
    return true;
}

// `rewind`: the list comes from this session, whose host textures are still in their places.
void forget_render_pointers(std::vector<Polygon>& list, bool rewind = false) {
    for (Polygon& p : list) {
        p.decoded = nullptr, p.letters = nullptr, p.hd_texels = nullptr;
        if (!rewind) p.host_tex = 0;
    }
}

}  // namespace

// ============================================================================================
// Interface
// ============================================================================================

void gpu3d_write(uint32_t addr, uint32_t value) {
    if (addr < 0x04000440) {  // 0x04000400-0x0400043F all reach GXFIFO
        fifo_push(value);
    } else if (addr < 0x04000600) {
        port_push((addr - 0x04000400) >> 2, value);
    }
}

void gpu3d_write_gxstat(uint32_t value) {
    if (value & 0x8000) {  // acknowledges a matrix stack error
        gx.stack_error = false;
        gx.proj_sp = 0;
    }
}

uint32_t gpu3d_read(uint32_t addr, uint32_t stored) {
    if (addr == 0x04000600) {  // GXSTAT
        uint32_t v = stored & 0xC0000000;
        if (gx.box_visible) v |= 2;
        v |= (gx.model_sp & 31) << 8;
        v |= (gx.proj_sp & 1) << 13;
        if (gx.stack_error) v |= 0x8000;
        return v | 0x06000000;  // FIFO empty and below half full, geometry engine idle
    }
    if (addr == 0x04000604) {  // RAM_COUNT (clamped to DS hardware bitfield ceilings)
        const uint32_t polys = uint32_t(std::min<size_t>(gx.building.size(), kMaxPolygons));
        const uint32_t verts = std::min<uint32_t>(gx.vertex_total, kMaxVertices);
        return polys | (verts << 16);
    }
    if (addr >= 0x04000620 && addr < 0x04000630) return uint32_t(gx.pos_out[(addr - 0x04000620) >> 2]);
    if (addr >= 0x04000630 && addr < 0x04000638) {  // VEC_RESULT, 16 bits each
        const uint32_t i = (addr - 0x04000630) >> 1;
        if (i >= 3) return 0;  // 0x04000636: past the three results, nothing to read
        const uint32_t high = i + 1 < 3 ? uint32_t(uint16_t(gx.vec_out[i + 1])) << 16 : 0;
        return uint16_t(gx.vec_out[i]) | high;
    }
    if (addr >= 0x04000640 && addr < 0x04000680) return uint32_t(clip_matrix()[(addr - 0x04000640) >> 2]);
    if (addr >= 0x04000680 && addr < 0x040006A4) {  // the directional matrix, 3x3
        const uint32_t i = (addr - 0x04000680) >> 2;
        return uint32_t(gx.dir[(i / 3) * 4 + i % 3]);
    }
    return stored;
}

// Saved: the geometry state, the list under construction, the frame on screen and, between
// SWAP_BUFFERS and the next frame start, the list waiting to be drawn. The depth and attribute
// buffers are cleared before every render and the texture cache is rebuilt, so neither is.
// A rewind state (io.light()) keeps the native copy the game reads, but not the enlarged frame:
// the list it was drawn from is drawn again on load (3 bytes a pixel, 20 MB at x10, against a
// few hundred KB). The frame is kept whole when it is native size or its list is not known.
void gpu3d_state(StateIo& io) {
    if (io.loading()) {
        g_front_keepable = false;
        tween_restart();  // in-between frames resume from the next 3D frame
        clear_tex_cache();
        g_lifted.clear(), g_tween_lifted.clear();  // of the game before
        g_round_building.clear(), g_round_frozen.clear(), g_round_front.clear();  // saved for the sky only: else from the next 3D frame on
    }
    // A rewind state has the list the picture is drawn from: the copy at the DS's size is made again when it is asked for.
    const bool copy_later = io.light() && g_front_list_valid && (g_scale_shown > 1 || g_backend_front);
    if (io.loading()) g_native_changed = false;
    else if (!copy_later) restore_native();
    io.section("GPU3");
    sync_all(io, gx.matrix_mode, gx.proj, gx.model, gx.dir, gx.texm, gx.proj_slot, gx.model_stack, gx.dir_stack,
             gx.tex_slot, gx.proj_sp, gx.model_sp, gx.tex_sp, gx.stack_error, gx.clip, gx.clip_stale);
    sync_all(io, gx.position, gx.rgb, gx.raw_u, gx.raw_v, gx.u, gx.v, gx.normal, gx.attr_written, gx.attr, gx.teximage,
             gx.palette, gx.diffuse, gx.ambient, gx.specular, gx.emission, gx.use_shine_table, gx.shine_table, gx.lights);
    sync_all(io, gx.in_list, gx.prim_type, gx.pending, gx.strip_emitted, gx.vp_x1, gx.vp_y1, gx.vp_x2, gx.vp_y2);
    sync_all(io, gx.building, gx.vertex_total, gx.frozen, gx.render_due);
    sync_all(io, gx.fifo_ids, gx.fifo_ids_left, gx.fifo_args, gx.port_args, gx.port_id);
    sync_all(io, gx.box_visible, gx.pos_out, gx.vec_out);
    // The hour and the weather need the corners of the picture they are painted on: without them, the first one after a
    // load, and each one of the rewind, would be as bright as the game's.
    uint8_t with_corners = sky_on();
    io.value(with_corners);
    if (with_corners) {
        for (Rounding* r : {&g_round_building, &g_round_frozen, &g_round_front}) {
            sync_all(io, r->frame.corners, r->frame.polys, r->frame.projs, r->of);
            if (io.loading() && !r->sound()) return io.fail("bad 3D corners");
        }
    }
    if (io.loading()) {  // saved pointers mean nothing now
        for (std::vector<Polygon>* list : {&gx.building, &gx.frozen}) {
            // A state of another session: what the host drew with its own pictures is left out until the next 3D frame.
            std::vector<uint32_t>& of = (list == &gx.building ? g_round_building : g_round_frozen).of;
            if (!io.light() && of.size() == list->size()) {
                size_t at = 0;
                std::erase_if(of, [&](uint32_t) { return (*list)[at++].host_tex != 0; });
            }
            if (!io.light()) std::erase_if(*list, [](const Polygon& p) { return p.host_tex != 0; });
            forget_render_pointers(*list, io.light());
        }
    }

    uint8_t redraw = io.light() && g_front_list_valid && (g_scale_shown > 1 || g_backend_front);
    if (io.light()) io.value(redraw);
    if (g_backend_front && !io.loading() && !redraw) {
        // The picture is on the graphics card: the state gets the frame drawn at native size.
        ensure_native();
        if (!g_back_native && g_front_list_valid) draw_native_back();  // the preview's: only the picture was drawn again
        int native = 1;
        Frame f;
        f.reset(size_t(kScreenWidth + 2 * g_margin_shown) * kScreenHeight);
        if (g_back.color.size() == f.color.size()) f = g_back;  // as draw_native_back left it
        sync_all(io, native, f.color, f.alpha, g_native.color, g_native.alpha);
    } else if (redraw) {
        uint8_t stale = g_native_stale || g_native_changed;
        io.value(stale);
        if (io.loading()) g_native_stale = stale;
        sync_all(io, g_front_list_margin, g_front_list, g_native.color, g_native.alpha);
    } else {
        sync_all(io, g_scale_shown, g_front.color, g_front.alpha, g_native.color, g_native.alpha);
    }
    if (io.loading()) {
        g_light_front = false;
        g_light_list.clear();
        g_front_list_valid = false;
        g_backend_front = false;
        if (!redraw) {
            g_front_list.clear();
            g_native_stale = false;
        }
    }
    int scale = g_scale;
    io.value(scale);
    if (!io.loading() || !io.ok()) return;
    // The saved frame is 4:3 or widescreen: its size tells.
    auto has_size = [](const Frame& f, int s, int margin) {
        const size_t n = size_t(kScreenWidth + 2 * margin) * kScreenHeight * s * s;
        return f.color.size() == n && f.alpha.size() == n;
    };
    constexpr int kMargins[] = {0, kWide1610Margin, kWideMargin, kUltrawideMargin};
    const bool scales_ok = scale >= 1 && scale <= kMax3dScale &&
                           (redraw || (g_scale_shown >= 1 && g_scale_shown <= kMax3dScale));
    if (!scales_ok || !has_size(g_native, 1, 0)) return io.fail("bad 3D frame sizes");
    if (redraw) {
        if (std::find(std::begin(kMargins), std::end(kMargins), g_front_list_margin) == std::end(kMargins) ||
            g_front_list.size() > kMostPolygons) {
            return io.fail("bad 3D frame list");
        }
        // Drawn again at the resolution chosen now, as the game had drawn it.
        forget_render_pointers(g_front_list, true);
        g_front_list_valid = true;
        const auto by_backend = [] {
            const Rounded rounded(g_front_list, g_round_front, g_front_list_margin);
            return backend_scene(g_front_list, g_front_list_margin, 0);
        };
        if (backend_draws() && by_backend()) {
            g_backend_front = true;
            g_back_native = g_front_compared = false;
            g_scale = g_scale_shown = g_scale_wanted;
            g_margin = g_margin_shown = g_front_list_margin;
        } else {
            draw_front_list();
        }
    } else {
        g_margin_shown = -1;
        for (int margin : kMargins) {
            if (has_size(g_front, g_scale_shown, margin)) g_margin_shown = margin;
        }
        if (g_margin_shown < 0) return io.fail("bad 3D frame sizes");
        g_scale = scale;
        g_front.sprite.assign(g_front.color.size(), 0);  // not saved: no polygon is taken for a sprite
        if (backend_draws() && !g_backend->scene(0, scene_of_pixels(g_front, g_scale_shown, g_margin_shown))) g_backend = nullptr;
    }
    g_margin = g_margin_shown;
    g_building_margin = g_margin_shown;
    g_frozen_margin = g_margin_shown;
    g_light_margin = g_margin_shown;
    g_native.sprite.assign(g_native.color.size(), 0);
    fit_buffers();
}

void gpu3d_frame_inputs(StateIo& io) {
    sync_all(io, gx.frozen, g_frozen_margin);
    sync_all(io, g_round_frozen.frame.corners, g_round_frozen.frame.polys, g_round_frozen.frame.projs, g_round_frozen.of);
    if (!io.loading()) return;
    forget_render_pointers(gx.frozen);
    gx.render_due = true;
}

void release_spare_buffers() {
    g_spare = Frame{};
    std::vector<uint32_t>{}.swap(g_spare_depth);
    std::vector<uint16_t>{}.swap(g_spare_flags);
    std::vector<Coverage>{}.swap(g_spare_coverage);
    std::vector<uint8_t>{}.swap(g_spare_translucent_id);
}

void release_tween_frame() {
    g_tween_frame = Frame{};
    g_tween_shown = false;
    g_tween_scale = 0;
    g_tween_margin = 0;
    g_tween.drawn_at = -1;
}

void release_tween_buffers() {
    release_tween_frame();
    Tween& tw = g_tween;
    std::vector<uint32_t>{}.swap(g_tween_depth);
    std::vector<Polygon>{}.swap(tw.list);
    std::vector<Polygon>{}.swap(tw.sorted);
    for (between::Frame& f : tw.frames) f = {};
    g_between_new = {};
    tw.planner = {};
    g_held = {};
}

void gpu3d_set_interpolate(bool on) {
    if (on == g_tween_setting) return;
    NTR_LOG("[3d] frames in between (interpolate_3d): %s\n", on ? "on" : "off");
    g_tween_setting = on;
    g_tween.guard.reset();
    tween_restart();  // resumes from the next 3D frame
    if (!on) release_tween_buffers();
}

void gpu3d_set_smooth_textures(bool on) {
    static const char* forced = std::getenv("NTR_SMOOTH_TEXTURES");
    g_smooth_textures = forced && forced[0] ? forced[0] == '1' : on;
}

void gpu3d_set_soft_corners(bool on) { g_soft_corners = on; }
bool gpu3d_sky_on() { return sky_on() || g_sky_ready; }
float gpu3d_sky_time() { return float(std::fmod(double(g_tween.clock), 72000.0)); }
int gpu3d_scale_wanted() { return g_scale_wanted; }
void gpu3d_set_sky(const sky::Look& look, bool match, uint32_t place, bool ready) {
    static uint32_t shown = 0;
    if (!look.any() && !ready) place = 0;
    if (place != shown) g_sky.tracks.clear(), g_sky.pitch.clear(), g_sky.forget_mist();  // the footprints of another place
    shown = place, g_sky_look = look, g_sky_match = match, g_sky_ready = ready;
}
bool gpu3d_sky_by_processor() { return sky_on() && g_scale_shown > 1 && !backend_draws(); }
void gpu3d_set_sky_ease(float ease) { g_sky.ease = ease; }
void gpu3d_set_smooth_models(bool on) { g_smooth_models = on; }
void gpu3d_set_clean_textures(bool on, bool wait) { g_clean_textures = on, g_clean_wait = wait; }
void gpu3d_set_redraw(bool on) { g_redraw_sprites = on; }
void gpu3d_set_redraw_scenery(bool on) { g_redraw_scenery = on; }

void gpu3d_set_scale(int scale) {
    const int wanted = std::clamp(scale, 1, kMax3dScale);
    // In the log, so that a pacing log tells which resolution each second had.
    if (wanted != g_scale_wanted) {
        NTR_LOG("[3d] resolution: x%d\n", wanted);
        // The spare buffers may be of the old size: freed.
        release_spare_buffers();
        if (wanted < g_scale_wanted && g_tween_scale > wanted) release_tween_frame();
        if (wanted == 1 || g_scale_wanted == 1) tween_restart();
        if (wanted == 1) {
            clear_tex_cache();
            clear_ready_name_pictures();
            release_tween_buffers();
        }
    }
    g_scale_wanted = wanted;
}

void gpu3d_set_widescreen(int margin) {
    const int wanted = std::clamp(margin, 0, kUltrawideMargin);
    if (wanted != g_margin_wanted) {
        release_spare_buffers();
        if (wanted < g_margin_wanted && g_tween_margin > wanted) release_tween_frame();
        g_margin_wanted = wanted;
    }
}

int gpu3d_margin() { return g_margin_shown; }

int gpu3d_widescreen() { return g_margin_wanted; }

int gpu3d_wide_perspective_margin() {
    const int margin = gx.building.empty() ? g_margin_wanted : g_building_margin;
    if (!widescreen_viewport(margin, gx.vp_x1, gx.vp_x2)) return 0;
    // Column 3 of gx.proj (after MTX_LOAD_4x4 proj and optional MTX_MULT_4x3 cam) is (0, 0, 0, 1)
    // for orthographic views and has at least one non-zero entry in rows 0..2 for any perspective
    // camera orientation.
    const bool perspective = gx.proj[3] != 0 || gx.proj[7] != 0 || gx.proj[11] != 0;
    return perspective ? margin : 0;
}

void gpu3d_set_swap_hook(Gpu3dSwapHook hook) { g_swap_hook = hook; }

uint16_t gpu3d_host_texture_capture(uint32_t teximage, uint32_t palette, uint64_t* hash_out) {
    const uint32_t format = tex_format(teximage);
    if (format == 0 || format == 5) return 0;  // none, or 4x4-compressed (not needed)
    g_texture_vram = &draw_vram(VramArea::Texture);
    g_palette_vram = &draw_vram(VramArea::TexPalette);
    const int32_t w = tex_width(teximage), h = tex_height(teximage);
    if (w * h > 64 * 64) return 0;
    std::vector<Texel> texels(size_t(w) * h);
    uint64_t hash = 1469598103934665603ull ^ (uint64_t(teximage & 0x3FF00000u) << 8);
    for (int32_t t = 0; t < h; t++) {
        for (int32_t s = 0; s < w; s++) {
            const Texel x = read_texel(teximage, palette, s, t);
            texels[size_t(t) * w + s] = x;
            hash = (hash ^ uint64_t(x.r | x.g << 5 | x.b << 10 | x.a << 15)) * 1099511628211ull;
        }
    }
    if (hash_out) *hash_out = hash;
    if (auto it = g_host_texture_slots.find(hash); it != g_host_texture_slots.end()) return it->second;
    if (g_host_textures.size() >= kMaxHostTextures) return 0;
    g_host_textures.push_back({hash, teximage, std::move(texels)});
    const uint16_t slot = uint16_t(g_host_textures.size());
    g_host_texture_slots.emplace(hash, slot);
    return slot;
}

uint16_t gpu3d_host_texture_add(uint32_t teximage, const uint8_t* rgba5, size_t texels, uint64_t key) {
    const size_t w = size_t(tex_width(teximage)), h = size_t(tex_height(teximage));
    // Host pictures and VRAM captures share the table: a key of their own (the top bit set).
    key |= 1ull << 63;
    if (auto it = g_host_texture_slots.find(key); it != g_host_texture_slots.end()) {
        return g_host_textures[it->second - 1].texels.size() == w * h ? it->second : 0;
    }
    if (!rgba5 || texels != w * h || w * h > 256 * 256) return 0;  // (no picture: only a lookup)
    if (g_host_textures.size() >= kMaxHostTextures) return 0;
    std::vector<Texel> data(texels);
    for (size_t i = 0; i < texels; i++) {
        data[i] = {uint8_t(rgba5[i * 4] & 31), uint8_t(rgba5[i * 4 + 1] & 31), uint8_t(rgba5[i * 4 + 2] & 31),
                   uint8_t(rgba5[i * 4 + 3] & 31)};
    }
    g_host_textures.push_back({key, teximage, std::move(data)});
    const uint16_t slot = uint16_t(g_host_textures.size());
    g_host_texture_slots.emplace(key, slot);
    return slot;
}

void gpu3d_set_pieces(Gpu3dPieces pieces) { g_pieces = pieces; }
void gpu3d_set_lift(Gpu3dLift lift) { g_lift = lift; }

const std::vector<Gpu3dLifted>& gpu3d_lifted() { return g_tween_shown ? g_tween_lifted : g_lifted; }

int gpu3d_left_to_the_game(bool (*ours)(uint16_t place)) {
    const std::vector<Polygon>& list = g_tween_shown ? g_tween.sorted : g_light_front ? g_light_list : g_front_list;
    if (list.empty() && !gpu3d_lifted().empty()) return -1;  // its polygons were not kept (native size)
    return int(std::count_if(list.begin(), list.end(), [&](const Polygon& p) {
        return !p.lifted && p.count >= 3 && p.teximage >> 26 & 7 && ours(uint16_t(p.teximage));
    }));
}
const std::vector<WindowGlyph>& gpu3d_window_letters() { return g_window_letters; }

void gpu3d_read_texture(uint32_t teximage, uint32_t palette, std::vector<uint8_t>& rgba, int& w, int& h) {
    g_texture_vram = &draw_vram(VramArea::Texture);
    g_palette_vram = &draw_vram(VramArea::TexPalette);
    w = tex_width(teximage), h = tex_height(teximage);
    rgba.resize(size_t(w) * size_t(h) * 4);
    uint8_t* out = rgba.data();
    for (int t = 0; t < h; t++) {
        for (int s = 0; s < w; s++) {
            const Texel x = read_texel(teximage, palette, s, t);
            *out++ = wide5(x.r), *out++ = wide5(x.g), *out++ = wide5(x.b), *out++ = wide5(x.a);
        }
    }
}

size_t gpu3d_pending_polygons() { return gx.building.size(); }

bool gpu3d_pending_polygon(size_t index, Gpu3dPolygonView& out) {
    if (index >= gx.building.size()) return false;
    const Polygon& p = gx.building[index];
    out.count = std::min(p.count, 10);
    out.attr = p.attr;
    out.teximage = p.teximage;
    out.palette = p.palette;
    out.translucent = p.translucent;
    out.margin = g_building_margin;
    for (int i = 0; i < out.count; i++) {
        out.x[i] = p.vert[i].x;
        out.y[i] = p.vert[i].y;
        out.w[i] = p.vert[i].w;
        out.u[i] = p.vert[i].u;
        out.v[i] = p.vert[i].v;
    }
    std::copy(p.vert[0].rgb, p.vert[0].rgb + 3, out.rgb);
    return true;
}

bool gpu3d_add_host_triangle(const Gpu3dHostCorner corners[3], uint32_t attr, uint32_t teximage, uint16_t host_tex) {
    if (!host_tex) return false;
    Vertex verts[3] = {};
    for (int i = 0; i < 3; i++) {
        std::copy(corners[i].clip, corners[i].clip + 4, verts[i].clip);
        std::copy(corners[i].rgb, corners[i].rgb + 3, verts[i].rgb);
        verts[i].u = corners[i].u, verts[i].v = corners[i].v;
    }
    // It stands in the place, whatever flat panel the game drew last.
    Mat4 now;
    std::memcpy(now, gx.proj, sizeof(Mat4));
    std::memcpy(gx.proj, g_scene_proj, sizeof(Mat4));
    const size_t before = gx.building.size(), kept = g_between_new.polys.size(), photo = g_photo_building.polys.size();
    emit_polygon_as(verts, 3, attr, teximage, 0, true);
    std::memcpy(gx.proj, now, sizeof(Mat4));
    // Kept for the pictures drawn from elsewhere even when it is turned away here.
    if (g_between_new.polys.size() > kept) g_between_new.polys.back().host_tex = host_tex;
    if (g_photo_building.polys.size() > photo) g_photo_building.polys.back().host_tex = host_tex;
    if (gx.building.size() == before) return false;
    gx.building.back().host_tex = host_tex;
    return true;
}

void gpu3d_begin_host_object() { g_between_new.open = false; }

bool gpu3d_clone_pending_polygon(size_t index, const int32_t clip_delta[4], const float* u, const float* v,
                                 int uv_count, uint16_t host_tex, uint32_t teximage, int alpha) {
    if (index >= gx.building.size()) return false;
    const Polygon src = gx.building[index];  // a copy: emitting may grow the list
    if (src.host_tex) return false;          // never a copy of a copy
    Vertex verts[10];
    const int n = std::min(src.count, 10);
    for (int i = 0; i < n; i++) {
        verts[i] = src.vert[i];
        for (int k = 0; k < 4; k++) {
            const int64_t c = int64_t(verts[i].clip[k]) + clip_delta[k];
            verts[i].clip[k] = int32_t(std::clamp<int64_t>(c, std::numeric_limits<int32_t>::min(),
                                                           std::numeric_limits<int32_t>::max()));
        }
        if (u && v && uv_count == n) {
            verts[i].u = u[i];
            verts[i].v = v[i];
        }
    }
    const uint32_t tex = host_tex && teximage ? teximage : src.teximage;
    const size_t before = gx.building.size();
    // Fainter than the original: the polygon's own alpha (attribute bits 16-20), never 0 (wireframe).
    const uint32_t a = (src.attr >> 16) & 31;
    const uint32_t faint = std::max<uint32_t>(1, a * uint32_t(std::clamp(alpha, 1, 31)) / 31);
    const uint32_t attr = a ? (src.attr & ~(31u << 16)) | faint << 16 : src.attr;
    emit_polygon_as(verts, n, attr, tex, src.palette);
    if (gx.building.size() == before) return false;
    gx.building.back().host_tex = host_tex;
    if (const uint32_t of = g_between_of.back(); of && of <= g_between_new.polys.size()) g_between_new.polys[of - 1].host_tex = host_tex;
    return true;
}

bool gpu3d_retexture_pending_polygon(size_t index, const float* u, const float* v, int uv_count, uint16_t host_tex) {
    if (index >= gx.building.size() || !host_tex || !u || !v) return false;
    Polygon& p = gx.building[index];
    if (p.host_tex || uv_count != p.count) return false;
    for (int i = 0; i < p.count && i < 10; i++) {
        p.vert[i].u = u[i];
        p.vert[i].v = v[i];
    }
    p.host_tex = host_tex;
    if (const uint32_t of = index < g_between_of.size() ? g_between_of[index] : 0; of && of <= g_between_new.polys.size()) {
        between::Poly& kept = g_between_new.polys[of - 1];
        if (kept.count == p.count) {  // not clipped: the same corners
            for (uint32_t i = 0; i < kept.count; i++) g_between_new.verts[kept.first + i].u = u[i], g_between_new.verts[kept.first + i].v = v[i];
            kept.host_tex = host_tex;
        }
    }
    if (const uint32_t of = g_photo_armed && index < g_photo_of.size() ? g_photo_of[index] : 0; of && of <= g_photo_building.polys.size()) {
        PhotoPoly& kept = g_photo_building.polys[of - 1];
        if (kept.count == p.count) {
            for (int i = 0; i < kept.count; i++) kept.vert[i].u = u[i], kept.vert[i].v = v[i];
            kept.host_tex = host_tex;
        }
    }
    return true;
}

int gpu3d_depth_hidden(float x, float y, const int32_t clip_near[4]) {
    if (!g_front_list_valid || clip_near[3] <= 0) return -1;
    ensure_native();
    const int scale = g_backend_front || g_depth_native ? 1 : std::max(1, g_scale);  // the depth buffer is the last render's
    const int px = int(std::floor(x * scale)), py = int(std::floor(y * scale));
    if (px < 0 || py < 0 || px >= g_width || py >= g_height) return -1;
    const uint32_t* row = gpu3d_depth_row(uint32_t(py));
    if (!row) return -1;
    const float w = float(clip_near[3]);
    const uint32_t expected = g_last_w_depth ? depth_of_w(w) : depth_of_z(float(clip_near[2]) / w);
    return row[px] < expected ? 1 : 0;
}

void gpu3d_note_sprite_cull(bool wide_kept) {
    gx.n_sprite_culls++;
    if (wide_kept) gx.n_sprite_wide_kept++;
}

int gpu3d_scale() { return g_scale_shown; }

namespace {
uint64_t g_scaled_work_ns = 0;
bool g_drew_3d = false;
}  // namespace

void gpu_add_scaled_work(uint64_t ns, bool drew_3d) {
    g_scaled_work_ns += ns;
    g_drew_3d |= drew_3d;
}

uint64_t gpu_take_scaled_work(bool& drew_3d) {
    drew_3d = std::exchange(g_drew_3d, false);
    return std::exchange(g_scaled_work_ns, 0);
}

void gpu3d_init() {
    g_building_margin = g_margin_wanted;
    g_frozen_margin = g_margin_wanted;
    g_light_margin = g_margin_wanted;
    clear_tex_cache();
    g_tex_cache_hits = 0;
    g_tex_cache_misses = 0;
    g_tex_cache_evictions = 0;
    tween_restart();
    g_tween.made = g_tween.rendered = g_tween.skipped = g_tween.partial = g_tween.paused = 0;
    g_tween.guard.reset();
    g_tween.slow_logs = 0;
    g_tween_shown = false;
    g_front_list.clear();
    g_front_list_valid = g_front_keepable = false;
    if (g_depth.empty()) {
        fit_buffers();
        g_front = g_back;
    }
    mat4_identity(gx.proj);
    mat4_identity(gx.model);
    mat4_identity(gx.dir);
    mat4_identity(gx.texm);
}

// A frame that is shown without a new 3D frame, after a light frame drew the last one at native
// size: that list is drawn again, enlarged (g_light_list). The game already read the native copy.
void redraw_light_front() {
    if (!g_light_front || host_light_frame() || host_fast_forward()) return;
    g_light_front = g_front_keepable = false;
    if (backend_draws()) {  // chosen since: the kept list becomes its first frame
        const Rounded rounded(g_light_list, g_round_front, g_light_margin);
        if (!backend_scene(g_light_list, g_light_margin, 0)) return;
    }
    if (backend_draws()) {
        std::swap(g_front_list, g_light_list);
        g_light_list.clear();
        g_front_list_margin = g_light_margin;
        g_front_list_valid = g_backend_front = g_native_stale = true;
        g_front_compared = false;
        g_scale = g_scale_shown = g_scale_wanted;
        g_margin = g_margin_shown = g_light_margin;
        return;
    }
    std::swap(gx.frozen, g_light_list);  // gx.frozen is empty between a render and the next swap
    const uint64_t since = SDL_GetTicksNS();
    {
        const Rounded rounded(gx.frozen, g_round_front, g_light_margin);
        render_frame(g_light_margin);
    }
    gpu_add_scaled_work(SDL_GetTicksNS() - since, true);
    std::swap(gx.frozen, g_light_list);
    std::swap(g_front_list, g_light_list);
    g_front_list_margin = g_light_margin;
    g_front_list_valid = true;
    g_light_list.clear();
    std::swap(g_front, g_back);
    g_scale_shown = g_scale;
    g_margin_shown = g_margin;
}

void (*g_frame_dump_3d)() = nullptr;  // frame_dump.h

bool gpu3d_compare_due() { return g_gpu3d_compare && (g_tween_shown ? g_tween.compared : g_front_compared); }

// The frame start with the backend. Nothing is drawn yet: the frame is described, with the
// textures as they are now, and only drawn when a picture is asked for (so a light frame and the
// frames fast forward skips cost no drawing, and there is nothing to draw again).
static bool backend_frame_start() {
    g_front_keepable = false;
    {
        const Rounded rounded(gx.frozen, g_round_frozen, g_frozen_margin);
        if (!backend_scene(gx.frozen, g_frozen_margin, 0)) return false;
        static uint64_t frames = 0;
        g_front_compared = g_gpu3d_compare && frames++ % uint64_t(g_gpu3d_compare_every) == 0;
        if (g_front_compared) {
            render_frame(g_frozen_margin);
            std::swap(g_front, g_back);
        }
    }
    std::swap(g_round_front, g_round_frozen);
    g_round_frozen.clear();
    std::swap(g_front_list, gx.frozen);
    gx.frozen.clear();
    g_front_list_margin = g_frozen_margin;
    g_front_list_valid = true;
    g_light_front = false;
    g_backend_front = true;
    g_back_native = false;
    g_scale = g_scale_shown = g_scale_wanted;
    g_margin = g_margin_shown = g_frozen_margin;
    g_native_stale = true;
    // The display capture armed for this frame reads the 3D: drawn now, with the same textures.
    if (reg32(0x64) & 0x80000000u) ensure_native();
    return true;
}

static void draw_front(bool due);
static bool page_over_scene(const std::vector<Polygon>& list);
static bool nothing_beside(const std::vector<Polygon>& list, bool& neither);

void gpu3d_frame_start() {
    g_tween_shown = false;
    g_tween.clock++;
    g_sky_time = double(g_tween.clock);
    const bool due = gx.render_due;
    if (due && tween_enabled()) tween_frame_start();
    draw_front(due);
    if (tween_enabled()) gpu3d_show_between(g_tween.offset);
}

void gpu3d_set_between_step(double step, double offset, double next_offset) {
    g_tween.step = step;
    g_tween.offset = offset;
    g_tween.next_offset = next_offset;
}

bool gpu3d_show_between(double offset) {
    Tween& tw = g_tween;
    g_tween_shown = false;
    if (!tw.span || !tw.has_to || g_scale_shown <= 1 || !tween_enabled() || host_light_frame() || host_fast_forward()) return false;
    const double at = tween_progress(tw.since, tw.clock, offset, tw.span);
    if (at > 0.995) return false;
    if (std::fabs(at - tw.drawn_at) > 0.005 || g_tween_scale != g_scale_shown || g_tween_margin != g_margin_shown) {
        const uint64_t start = SDL_GetTicksNS();
        g_use_held = g_held.valid;
        const bool drawn = render_tween(tw.frames[tw.from], tw.frames[tw.to], tw.plan, at);
        g_use_held = false;
        gpu_add_scaled_work(SDL_GetTicksNS() - start, false);
        if (!drawn) return false;
    }
    g_tween_shown = g_tween_scale == g_scale_shown && g_tween_margin == g_margin_shown;
    return g_tween_shown;
}

bool gpu3d_between_on() { return tween_enabled(); }

void gpu3d_pause_between(uint64_t rest_ns) {
    Tween& tw = g_tween;
    tw.guard.pause(SDL_GetTicksNS(), rest_ns);
    tw.span = 0;
    tw.plan.usable = tw.next_plan.usable = false;
    tw.drawn_at = -1;
    tw.planner.forget();
    g_tween_shown = false;
}

void gpu3d_forget_between_pause() { g_tween.guard.reset(); }

double gpu3d_between_shown() { return g_tween_shown ? g_tween.drawn_at : 1; }

static void draw_front_picture(bool due) {
    if (!due) return redraw_light_front();
    gx.render_due = false;
    if (g_frame_dump_3d) g_frame_dump_3d();
    if (g_sky_look.lying() > 0 && !g_round_frozen.frame.polys.empty()) g_sky.walk(g_round_frozen.frame, g_tween.clock, g_sky_match);
    static const char* const knows = std::getenv("NTR_WEATHER_VOLUME");  // 0: without it, to compare (docs/graphics/SKY.md)
    g_sky.volume = !knows || knows[0] != '0';
    if (g_sky.volume && g_sky_look.fog > 0 && !g_sky_match && !g_round_frozen.frame.polys.empty()) g_sky.breathe(g_round_frozen.frame, g_tween.clock);
    g_page_shown = g_frozen_margin > 0 && page_over_scene(gx.frozen);  // its textures are the game's now
    g_nothing_beside = g_frozen_margin > 0 && nothing_beside(gx.frozen, g_menu_only);
    if (backend_draws() && backend_frame_start()) return;
    const uint64_t since = SDL_GetTicksNS();
    bool drawn;
    {
        const Rounded rounded(gx.frozen, g_round_frozen, g_frozen_margin);
        drawn = render_frame(g_frozen_margin, true);
    }
    std::swap(g_round_front, g_round_frozen);
    g_round_frozen.clear();
    gpu_add_scaled_work(SDL_GetTicksNS() - since, true);
    if (!drawn) {  // the picture, its depths and the native copy are the same
        std::swap(g_front_list, gx.frozen);
        gx.frozen.clear();
        return;
    }
    // Drawn at native size for a light frame while a larger 3D is wanted: kept for the next frame.
    g_light_front = g_scale < g_scale_wanted && host_light_frame() && !host_fast_forward();
    if (g_light_front) {
        std::swap(g_light_list, gx.frozen);
        g_light_margin = g_frozen_margin;
        g_front_list = g_light_list;
    } else {
        std::swap(g_front_list, gx.frozen);
    }
    g_front_list_margin = g_frozen_margin;
    g_front_list_valid = true;
    gx.frozen.clear();
    std::swap(g_front, g_back);  // the next render clears and redraws the whole back buffer
    g_scale_shown = g_scale;
    g_margin_shown = g_margin;
    g_backend_front = g_native_stale = false;
    sample_native(g_front, g_scale, g_width, g_margin);
    g_native_changed = g_scale > 1 && changes_look();
    g_depth_native = false;
}
static void draw_front(bool due) {
    draw_front_picture(due);
    if (reg32(0x64) & 0x80000000u) restore_native();  // the display capture armed for this frame reads it, new 3D or not
}

// The games draw their 2D with the 3D engine too. A page of it (the notices of the start, the prologue's
// panel) is one opaque rectangle over exactly the DS's screen, in front of a place already loaded.
static bool page_over_scene(const std::vector<Polygon>& list) {
    const auto near = [](float a, float b) { return std::fabs(a - b) < 0.01f; };
    for (size_t i = list.size(); i-- > 0;) {
        const Polygon& p = list[i];
        if (p.count != 4 || p.translucent || p.host_tex || ((p.attr >> 16) & 31) != 31 || p.y_top > 0.01f ||
            !near(p.y_bottom, kScreenHeight) || !is_axis_aligned_screen_poly(p))
            continue;
        const auto [left, right] = std::minmax_element(p.vert, p.vert + 4, [](const Vertex& a, const Vertex& b) { return a.x < b.x; });
        if (!near(left->x, float(g_frozen_margin)) || !near(right->x, float(g_frozen_margin + kScreenWidth))) continue;
        const bool behind = std::any_of(list.begin(), list.end(), [&](const Polygon& q) {  // the place is in front of it
            return std::all_of(q.vert, q.vert + q.count, [&](const Vertex& v) { return v.z < p.vert[0].z; }) &&
                   std::any_of(q.vert, q.vert + q.count, [&](const Vertex& v) { return v.x < left->x || v.x > right->x; });
        });
        if (behind) continue;
        if (!tex_format(p.teximage)) return true;
        const auto [u0, u1] = std::minmax({p.vert[0].u, p.vert[1].u, p.vert[2].u, p.vert[3].u});
        const auto [v0, v1] = std::minmax({p.vert[0].v, p.vert[1].v, p.vert[2].v, p.vert[3].v});
        Polygon bare = p;  // without what only holds while the list renders
        bare.decoded = bare.hd_texels = nullptr;
        bare.letters = nullptr;
        bool whole = u1 - u0 <= 1024 && v1 - v0 <= 1024;
        for (float v = std::floor(v0) + 0.5f; whole && v < v1; v++)
            for (float u = std::floor(u0) + 0.5f; whole && u < u1; u++) whole = sample(bare, u, v).a == 31;
        if (whole) return true;
    }
    return false;
}

// A menu: everything at the same distance, as an orthographic projection puts it, and only the end of a
// line or two past the DS's screen. A match is drawn that way too, but its pitch fills both sides.
static bool nothing_beside(const std::vector<Polygon>& list, bool& neither) {
    neither = false;
    const float w = list.empty() ? 1 : list[0].vert[0].w;
    const float from = float(g_frozen_margin), to = from + kScreenWidth;
    float left = 0, right = 0;  // how much of each side the polygons cover, in pixels
    for (const Polygon& p : list) {
        float x0 = p.vert[0].x, x1 = x0;
        for (int i = 0; i < p.count; i++) {
            if (std::fabs(p.vert[i].w - w) > w * 1e-3f) return false;
            x0 = std::min(x0, p.vert[i].x);
            x1 = std::max(x1, p.vert[i].x);
        }
        left += std::max(0.0f, from - x0) * (p.y_bottom - p.y_top);
        right += std::max(0.0f, x1 - to) * (p.y_bottom - p.y_top);
    }
    const float some = from * kScreenHeight / 2;
    neither = !list.empty() && std::max(left, right) < some;
    return std::min(left, right) < some;
}

bool gpu3d_page_shown() { return g_page_shown; }
bool gpu3d_menu_shown() { return g_nothing_beside && !gx.frozen.empty(); }
bool gpu3d_menu_only() { return g_nothing_beside && g_menu_only; }
bool gpu3d_sides_empty() { return g_page_shown || g_nothing_beside; }

Gpu3dBackend* gpu3d_backend() { return g_backend; }

void gpu3d_drop_backend() { g_backend = nullptr; }

int gpu3d_shown_slot() { return g_tween_shown ? 1 : 0; }

uint64_t gpu3d_native_renders() { return g_native_renders; }

void gpu3d_backend_failed() {
    g_backend = nullptr;
    g_tween_shown = false;
    g_tween.drawn_at = -1;
    if (g_backend_front) draw_front_list();
}

void gpu3d_set_backend(Gpu3dBackend* backend) {
    if (backend == g_backend) return;
    if (!backend) return gpu3d_backend_failed();
    g_backend = backend;
    g_tween_shown = false;
    g_tween.drawn_at = -1;
    // The frame on screen was drawn by the processor: the backend gets its pixels.
    if (!g_backend->scene(0, scene_of_pixels(g_front, g_scale_shown, g_margin_shown))) g_backend = nullptr;
}

bool gpu3d_draw_again() {
    if (!g_front_list_valid) return false;
    g_light_front = false;  // it was waiting for the size asked for: that is what is drawn here
    g_light_list.clear();
    g_tween_shown = false;
    const auto by_backend = [] {
        const Rounded rounded(g_front_list, g_round_front, g_front_list_margin);
        return backend_scene(g_front_list, g_front_list_margin, 0);
    };
    if (backend_draws() && by_backend()) {
        g_backend_front = true;
        g_back_native = g_front_compared = false;
        g_scale = g_scale_shown = g_scale_wanted;
        g_margin = g_margin_shown = g_front_list_margin;
        return true;
    }
    // Also when fast forward is held: this picture is for the player to judge.
    g_scale_forced = g_scale_wanted;
    draw_front_list();
    g_scale_forced = 0;
    return true;
}

void gpu3d_set_supersampling(int samples) { g_samples = std::clamp(samples, 1, 4); }

int gpu3d_supersampling() { return g_samples; }

int gpu3d_supersampling_drawn() { return fitting_samples(g_scale_wanted, g_margin_shown); }

size_t gpu3d_shown_polygons() { return g_front_list_valid ? g_front_list.size() : 0; }

bool gpu3d_measure(Gpu3dBackend* backend, int scale, int samples, Gpu3dMeasure& out, int most_runs, bool with_sky) {
    out = {};
    if (!gpu3d_shown_polygons()) return false;
    if (with_sky && sky_on() && !g_round_front.frame.polys.empty()) g_sky_from = &g_round_front.frame;
    constexpr uint64_t kLongest = 400'000'000;  // ns
    const int margin = g_front_list_margin, saved_scale = g_scale, saved_margin = g_margin;
    std::vector<Polygon> list = g_front_list;
    auto by_processor = [&] {
        std::swap(gx.frozen, list);
        g_scale_forced = scale;
        render_frame(margin);
        g_scale_forced = 0;
        std::swap(gx.frozen, list);
    };
    bool ok = true;
    if (backend) {
        std::vector<uint32_t> drawn;
        ok = backend->draw_back(build_scene(list, margin, scale, samples), drawn);
        if (ok && samples == 1) {
            by_processor();
            const Gpu3dScene right = scene_of_pixels(g_back, scale, margin);
            size_t wrong = 0;
            for (size_t i = 0; i < drawn.size(); i++) wrong += drawn[i] != right.pixels[i];
            out.differ_ppm = double(wrong) * 1e6 / double(drawn.size());
        }
    } else {
        by_processor();  // the textures decoded, the buffers there
    }
    uint64_t processor = 0, card = 0;
    const uint64_t since = SDL_GetTicksNS();
    while (ok && out.runs < most_runs && SDL_GetTicksNS() - since < kLongest) {
        const uint64_t start = SDL_GetTicksNS();
        if (backend) {
            Gpu3dScene s = build_scene(list, margin, scale, samples);
            processor += SDL_GetTicksNS() - start;
            const uint64_t ns = backend->draw_timed(std::move(s));
            ok = ns != 0;
            card += ns;
        } else {
            by_processor();
            processor += SDL_GetTicksNS() - start;
        }
        out.runs++;
    }
    g_sky_from = nullptr;
    out.processor_ms = double(processor) / 1e6 / std::max(1, out.runs);
    out.card_ms = double(card) / 1e6 / std::max(1, out.runs);
    g_scale = saved_scale, g_margin = saved_margin;
    fit_buffers();
    if (g_backend_front) g_native_stale = true;  // its depth buffer is gone
    return ok;
}

double gpu3d_check_backend(Gpu3dBackend& backend, uint32_t seed) {
    // Every kind of polygon over the whole screen, with made-up registers and textures. The
    // registers, the list and the renderer's own settings are put back afterwards.
    std::array<uint8_t, 0x400> io;
    std::copy_n(memory().io.data(), io.size(), io.begin());
    auto set = [](uint32_t off, uint32_t v, int bytes) {
        for (int i = 0; i < bytes; i++) memory().io[off + uint32_t(i)] = uint8_t(v >> (8 * i));
    };
    set(0x60, 0x00BF | 3 << 8, 2);  // textures, alpha test, blending, anti-aliasing, edge marking, fog
    set(0x340, 2, 2);
    set(0x350, 0x001F0000u | 0x8000 | 0x1CE7, 4);
    set(0x354, 0x7FFF, 2);
    set(0x358, 0x001F0000u | 0x5294, 4);
    set(0x35C, 0x2000, 2);
    for (uint32_t i = 0; i < 8; i++) set(0x330 + i * 2, 0x0C63 * i, 2);
    for (uint32_t i = 0; i < 32; i++) set(0x360 + i, i * 4, 1), set(0x380 + i * 2, i | (31 - i) << 5 | i << 10, 2);

    const size_t host_textures = g_host_textures.size();
    uint32_t random = 12345 + seed * 7919;
    auto next = [&random](uint32_t n) {
        random = random * 1664525u + 1013904223u;
        return (random >> 8) % n;
    };
    bool w_depth = false, smooth = false;
    int check_scale = 2, margin = 0;
    if (seed) {
        next(1);
        set(0x60, (next(0x1000) & ~1u) | (next(4) != 0), 2);
        set(0x340, next(12), 2);
        set(0x350, next(0x8000) | next(2) << 15 | next(32) << 16 | next(64) << 24, 4);
        set(0x354, next(3) ? 0x7FFF : next(0x8000), 2);
        set(0x358, next(0x8000) | next(32) << 16, 4);
        set(0x35C, next(0x8000), 2);
        for (uint32_t i = 0; i < 32; i++) set(0x360 + i, next(128), 1), set(0x380 + i * 2, next(0x8000), 2);
        for (uint32_t i = 0; i < 8; i++) set(0x330 + i * 2, next(0x8000), 2);
        w_depth = next(2);
        check_scale = 1 + int(next(4));
        smooth = check_scale > 1 && next(3) == 0;
        margin = next(3) == 0 ? kWideMargin : 0;
    }
    constexpr uint32_t kTex = 2u << 20 | 2u << 23 | 7u << 26;  // 32x32, direct colour
    for (int k = 0; k < 2; k++) {
        HostTexture& t = g_host_textures.emplace_back();
        t.teximage = kTex;
        for (int i = 0; i < 32 * 32; i++) {
            t.texels.push_back({uint8_t(next(32)), uint8_t(next(32)), uint8_t(next(32)), uint8_t(k ? next(32) : next(4) ? 31 : 0)});
        }
    }
    std::vector<Polygon> list;
    for (int i = 0; i < 160; i++) {
        Polygon& p = list.emplace_back();
        p.count = 3 + int(next(3));
        const uint32_t mode = next(6) == 0 ? 3 : next(3), alpha = next(3) == 0 ? next(32) : 31;
        p.attr = mode << 4 | next(2) << 11 | (next(8) == 0 ? 1u << 14 : 0) | next(2) << 15 | alpha << 16 | next(64) << 24;
        if (mode == 3 && i % 2) p.attr &= ~(63u << 24);  // a shadow volume
        p.teximage = next(4) == 0 ? 0 : kTex | next(16) << 16;
        p.host_tex = p.teximage ? uint16_t(host_textures + 1 + next(2)) : 0;
        // The second texture has solid and translucent texels, as formats A3I5 and A5I3 do (decals keep the polygon's alpha).
        const bool mixed = alpha == 31 && mode != 1 && p.host_tex == host_textures + 2;
        p.translucent = (alpha > 0 && alpha < 31) || mixed;
        p.w_depth = w_depth;
        const float cx = float(next(256)), cy = float(next(192)), r = 6 + float(next(70)), turn = float(next(628)) / 100;
        p.y_top = 1e9f, p.y_bottom = -1e9f;
        for (int v = 0; v < p.count; v++) {
            Vertex& q = p.vert[v];
            const float angle = turn + 6.2831853f * float(v) / float(p.count);
            q.x = std::clamp(cx + r * std::cos(angle), 0.0f, 256.0f);
            q.y = std::clamp(cy + r * std::sin(angle), 0.0f, 192.0f);
            q.z = float(next(2000)) / 1000.0f - 1.0f;
            q.w = 4096.0f + float(next(40000));
            q.u = float(next(1024)) / 8.0f - 64.0f, q.v = float(next(1024)) / 8.0f - 64.0f;
            for (float& c : q.rgb) c = float(next(32));
            p.y_top = std::min(p.y_top, q.y), p.y_bottom = std::max(p.y_bottom, q.y);
        }
    }

    const bool saved_smooth = std::exchange(g_smooth_textures, smooth);
    Gpu3dBackend* const saved_backend = std::exchange(g_backend, nullptr);
    // With the soft shadows (gpu3d_compare --soft-corners): a camera for them, and a color step of difference allowed.
    smooth::Frame scene;
    const smooth::Frame* const saved_lit = g_lit_from;
    const bool lit = seed && g_soft_corners && check_scale > 1;
    if (lit) {
        const float far_plane = 20 + float(next(400)), z = (far_plane + 1) / (1 - far_plane), w = 2 * far_plane / (1 - far_plane);
        const float turn = float(next(628)) / 100, c = std::cos(turn), t = std::sin(turn);
        const auto fixed = [](float v) { return int32_t(std::lround(v * 4096)); };
        scene.projs.push_back({fixed(1.5f * c), 0, fixed(-t * z), fixed(t), 0, fixed(2), 0, 0, fixed(1.5f * t), 0, fixed(c * z), fixed(-c), 0, 0, fixed(w), 0});
        scene.polys.resize(20);
        for (smooth::Poly& p : scene.polys) p.proj = 0, p.count = 4;
        g_lit_from = &scene;
    }
    std::vector<uint32_t> drawn;
    double differ = 1.0;
    if (backend.draw_back(build_scene(list, margin, check_scale, 1), drawn)) {
        std::swap(gx.frozen, list);
        const int saved_scale = g_scale, saved_margin = g_margin;
        g_scale_forced = check_scale;
        render_frame(margin);
        g_scale_forced = 0;
        std::swap(gx.frozen, list);
        const Gpu3dScene right = scene_of_pixels(g_back, check_scale, margin);
        size_t wrong = 0;
        const auto apart = [&](uint32_t a, uint32_t b) {
            if (a == b || !lit || (a ^ b) >> 15) return a != b;
            bool far = false;
            for (int shift = 0; shift < 15; shift += 5) far |= std::abs(int(a >> shift & 31) - int(b >> shift & 31)) > 1;
            return far;
        };
        for (size_t i = 0; i < right.pixels.size(); i++) wrong += apart(drawn[i], right.pixels[i]);
        differ = double(wrong) / double(right.pixels.size());
        g_scale = saved_scale, g_margin = saved_margin;
        fit_buffers();
    }
    g_lit_from = saved_lit;
    g_backend = saved_backend;
    g_smooth_textures = saved_smooth;
    g_host_textures.resize(host_textures);
    std::copy(io.begin(), io.end(), memory().io.data());
    return differ;
}

void gpu3d_irq_check() {
    // GXSTAT bits 30-31 ask for an IRQ while the FIFO is less than half full (1) or empty (2).
    // It is always empty here, so either holds.
    if (reg32(0x600) >> 30 & 3) raise_irq(1u << 21);
}

const uint16_t* gpu3d_line_color(uint32_t line) {
    ensure_native();
    return g_native.color.data() + line * kScreenWidth;
}
const uint8_t* gpu3d_line_alpha(uint32_t line) {
    ensure_native();
    return g_native.alpha.data() + line * kScreenWidth;
}
const uint8_t* gpu3d_line_sprite(uint32_t line) {
    ensure_native();
    if (g_native.sprite.size() != g_native.color.size()) return nullptr;
    return g_native.sprite.data() + line * kScreenWidth;
}

const uint16_t* gpu3d_hi_row_color(uint32_t row) {
    const Frame& f = g_tween_shown ? g_tween_frame : g_front;
    return f.color.data() + size_t(row) * (kScreenWidth + 2 * g_margin_shown) * g_scale_shown;
}
const uint8_t* gpu3d_hi_row_alpha(uint32_t row) {
    const Frame& f = g_tween_shown ? g_tween_frame : g_front;
    return f.alpha.data() + size_t(row) * (kScreenWidth + 2 * g_margin_shown) * g_scale_shown;
}
const uint8_t* gpu3d_hi_row_sprite(uint32_t row) {
    const Frame& f = g_tween_shown ? g_tween_frame : g_front;
    if (f.sprite.size() != f.color.size()) return nullptr;  // a frame loaded from a savestate
    return f.sprite.data() + size_t(row) * (kScreenWidth + 2 * g_margin_shown) * g_scale_shown;
}

const uint32_t* gpu3d_depth_row(uint32_t row) {
    if (g_depth.size() != size_t(g_width) * g_height || row >= uint32_t(g_height)) return nullptr;
    return g_depth.data() + size_t(row) * g_width;
}

void gpu3d_set_threads(int threads) { g_threads_override = threads > 0 ? std::clamp(threads, 1, 16) : 0; }

int gpu3d_active_threads() { return g_last_active_bands; }
uint64_t gpu3d_pictures_kept() { return g_kept_right; }

void gpu3d_invalidate_textures() {
    clear_tex_cache();
    clear_ready_name_pictures();
}

Gpu3dTexCacheStats gpu3d_tex_cache_stats() {
    return {g_tex_cache_hits, g_tex_cache_misses, g_tex_cache_evictions,
            g_tex_cache.size(), g_tex_cache_bytes, g_tex_cache_max_bytes};
}

void gpu3d_tex_cache_set_limit(size_t max_bytes, size_t max_entries) {
    g_tex_cache_max_bytes = max_bytes ? max_bytes : kDefaultTexCacheMaxBytes;
    g_tex_cache_max_entries = max_entries ? max_entries : kDefaultTexCacheMaxEntries;
}

size_t gpu3d_buffer_capacity_bytes() {
    return g_back.capacity_bytes() + g_front.capacity_bytes() + g_spare.capacity_bytes() +
           g_tween_frame.capacity_bytes() +
           g_depth.capacity() * sizeof(uint32_t) + g_flags.capacity() * sizeof(uint16_t) +
           g_coverage.capacity() * sizeof(Coverage) + g_translucent_id.capacity() +
           g_spare_depth.capacity() * sizeof(uint32_t) + g_spare_flags.capacity() * sizeof(uint16_t) +
           g_spare_coverage.capacity() * sizeof(Coverage) + g_spare_translucent_id.capacity() +
           g_tween_depth.capacity() * sizeof(uint32_t);
}

Gpu3dTweenStats gpu3d_tween_stats() {
    return {g_tween.made,
            g_tween.rendered,
            g_tween.skipped,
            g_tween.paused,
            g_tween.frames[0].verts.size() + g_tween.frames[1].verts.size() + g_tween.frames[2].verts.size(),
            g_tween_frame.capacity_bytes(),
            g_tween_shown};
}

// Photo mode (photo_camera.h, host.cpp run_photo).
void gpu3d_photo_arm(bool on) {
    g_photo_armed = on;
    if (!on) {
        g_photo_building = {};
        g_photo_frozen = {};
    }
}

bool gpu3d_photo_armed() { return g_photo_armed; }

uint64_t gpu3d_photo_generation() { return g_photo_generation; }

size_t gpu3d_photo_polygons() { return g_photo_frozen.polys.size(); }

bool gpu3d_photo_render(const PhotoView& view, int scale, std::vector<uint32_t>& out, int& width, int& height) {
    return photo_render(view, scale, out, width, height);
}

}  // namespace ntr
