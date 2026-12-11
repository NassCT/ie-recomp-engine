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
// each side (340x192 for 16:9, 448x192 for 21:9). Polygons are clipped against wider left and
// right planes instead of the DS's, so whatever the game sends beyond the edges of its 4:3
// view shows in those columns; the 4:3 picture itself does not move or change. The game's
// matrices, tests and the native copy are left alone, so it keeps seeing a 4:3 screen (it
// does not draw what it culls itself as off screen: that is missing from the sides).
#include <algorithm>
#include <array>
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
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

#include <SDL3/SDL.h>
#if defined(__SSE2__)
#include <emmintrin.h>
#endif

#include "frame_pacer.h"
#include "pool.h"
#include "runtime.h"

#if defined(__GNUC__)
#define GPU3D_INLINE [[gnu::always_inline]] inline
#else
#define GPU3D_INLINE inline
#endif

namespace ntr {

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
    float y_top = 0, y_bottom = 0;  // screen extent
    // Only valid while the list renders:
    const Texel* decoded = nullptr;          // the texture, decoded (texture cache)
    const TextureLetters* letters = nullptr;  // its HD letters (text_hd.cpp), if any
    const Texel* hd_texels = nullptr;         // a mod's replacement picture, 2^hd_shift times larger
    int hd_shift = 0;
    bool sprite = false;  // drawn like a 2D sprite (looks_like_sprite), in the padding of the layout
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
    float acc[3] = {gx.emission[0], gx.emission[1], gx.emission[2]};
    for (int i = 0; i < 4; i++) {
        if (!(gx.attr & (1u << i))) continue;
        const Light& light = gx.lights[i];
        float dot = light.dir[0] * n[0] + light.dir[1] * n[1] + light.dir[2] * n[2];
        float diffuse = std::max(0.0f, -dot);
        // Half vector between the light and the line of sight (0, 0, -1).
        float half[3] = {light.dir[0] / 2, light.dir[1] / 2, (light.dir[2] - 1.0f) / 2};
        float shine = std::max(0.0f, -(half[0] * n[0] + half[1] * n[1] + half[2] * n[2]));
        shine = std::min(1.0f, shine * shine);
        if (gx.use_shine_table) shine = gx.shine_table[std::min(127, int(shine * 127.0f))] / 255.0f;
        for (int c = 0; c < 3; c++) {
            float lc = light.rgb[c] / 31.0f;
            acc[c] += gx.specular[c] * lc * shine + gx.diffuse[c] * lc * diffuse + gx.ambient[c] * lc;
        }
    }
    for (int c = 0; c < 3; c++) gx.rgb[c] = std::min(31.0f, acc[c]);
}

// ============================================================================================
// Polygons: culling, clipping, projection, assembly
// ============================================================================================

constexpr size_t kMaxPolygons = 2048;
constexpr uint32_t kMaxVertices = 6144;

bool is_translucent(uint32_t attr, uint32_t teximage) {
    const uint32_t alpha = (attr >> 16) & 31;
    if (alpha > 0 && alpha < 31) return true;
    const uint32_t format = (teximage >> 26) & 7;
    const bool alpha_texture = format == 1 || format == 6;  // A3I5, A5I3
    return alpha_texture && ((attr >> 4) & 3) != 1;          // not in decal mode
}

// One clipping step: keeps the part of the polygon where side * clip[axis] <= reach * w.
int clip_to_plane(const Vertex* in, int n, Vertex* out, int axis, int side, float reach) {
    int kept = 0;
    for (int i = 0; i < n; i++) {
        const Vertex& cur = in[i];
        const Vertex& next = in[(i + 1) % n];
        float d_cur = reach * float(cur.clip[3]) - side * float(cur.clip[axis]);
        float d_next = reach * float(next.clip[3]) - side * float(next.clip[axis]);
        if (d_cur >= 0) out[kept++] = cur;
        if ((d_cur >= 0) != (d_next >= 0) && kept < 10) {
            float t = d_cur / (d_cur - d_next);
            Vertex& v = out[kept++];
            for (int k = 0; k < 4; k++) v.clip[k] = int32_t(cur.clip[k] + (next.clip[k] - cur.clip[k]) * t);
            for (int k = 0; k < 3; k++) v.rgb[k] = cur.rgb[k] + (next.rgb[k] - cur.rgb[k]) * t;
            v.u = cur.u + (next.u - cur.u) * t;
            v.v = cur.v + (next.v - cur.v) * t;
        }
        if (kept >= 10) break;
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

int g_margin_wanted = 0;  // gpu3d_set_widescreen

void emit_polygon(const Vertex* verts, int n) {
    if (gx.building.size() >= kMaxPolygons) return;
    const uint32_t attr = gx.attr;
    const bool front = faces_front(verts);
    if (!(attr & (front ? 0x80u : 0x40u))) {  // bit 7: draw front faces, bit 6: back faces
        gx.n_culled++;
        return;
    }
    // A polygon reaching past the far plane is dropped unless bit 12 lets it be clipped.
    if (!(attr & 0x1000)) {
        for (int i = 0; i < n; i++) {
            if (verts[i].clip[2] > verts[i].clip[3]) return;
        }
    }

    // Near, far, left, right, bottom, top.
    static constexpr int kPlanes[6][2] = {{2, -1}, {2, 1}, {0, -1}, {0, 1}, {1, -1}, {1, 1}};
    Vertex buf[2][10];
    int count = std::min(n, 10);
    std::copy(verts, verts + count, buf[0]);
    // Widescreen: a viewport as wide as the screen reaches into the extra columns too.
    const int margin = g_margin_wanted;
    const bool full_width = gx.vp_x1 == 0 && gx.vp_x2 == kScreenWidth - 1;
    const float x_reach = margin && full_width ? float(kScreenWidth + 2 * margin) / kScreenWidth : 1.0f;
    int cur = 0;
    for (const auto& plane : kPlanes) {
        count = clip_to_plane(buf[cur], count, buf[cur ^ 1], plane[0], plane[1], plane[0] == 0 ? x_reach : 1.0f);
        cur ^= 1;
        if (count < 3) {
            gx.n_clipped++;
            return;
        }
    }

    Polygon& poly = gx.building.emplace_back();
    poly.count = count;
    poly.attr = attr;
    poly.teximage = gx.teximage;
    poly.palette = gx.palette;
    poly.translucent = is_translucent(attr, gx.teximage);
    const float vw = float(gx.vp_x2 - gx.vp_x1 + 1), vh = float(gx.vp_y2 - gx.vp_y1 + 1);
    poly.y_top = 1e9f;
    poly.y_bottom = -1e9f;
    for (int i = 0; i < count; i++) {
        Vertex& v = buf[cur][i];
        float w = v.clip[3] > 0 ? float(v.clip[3]) : 1.0f;
        v.x = (float(v.clip[0]) + w) * vw / (2 * w) + float(gx.vp_x1 + margin);
        v.y = 192.0f - ((float(v.clip[1]) + w) * vh / (2 * w) + float(gx.vp_y1));
        v.z = float(v.clip[2]) / w;
        v.w = w;
        poly.vert[i] = v;
        poly.y_top = std::min(poly.y_top, v.y);
        poly.y_bottom = std::max(poly.y_bottom, v.y);
    }
    gx.vertex_total += count;
}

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
    if (!gx.in_list || gx.vertex_total >= kMaxVertices) return;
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
    bool visible = true;
    for (int axis = 0; axis < 3; axis++) {
        for (int side = -1; side <= 1; side += 2) {
            bool any_inside = false;
            for (const auto& c : corner) any_inside |= side * int64_t(c[axis]) <= c[3];
            if (!any_inside) visible = false;
        }
    }
    gx.box_visible = visible;
}

// ============================================================================================
// Command execution
// ============================================================================================

void execute(uint32_t id, const uint32_t* args);
void build_tween(uint32_t swap_arg);
void render_tween();

// The order the hardware draws in: opaque polygons first, then translucent ones, each group by
// bottom screen line and then top line, ties in submission order; translucent polygons keep
// their submission order when the game asks for manual sorting. The order matters for the
// 2D-style menus drawn in 3D: digits drawn on a panel at the same depth only show because they
// end higher on screen and so come first.
void sort_into(std::vector<Polygon>& from, bool manual, std::vector<Polygon>& to) {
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
    from.clear();
}

bool tween_enabled();
bool tween_replaying();

void cmd_swap_buffers(uint32_t arg) {
    gx.render_due = true;
    for (Polygon& p : gx.building) p.w_depth = arg & 2;
    static const bool log = std::getenv("NTR_LOG_3D");
    if (log && gx.n_swaps++ % 60 == 0) {
        NTR_LOG("[3d] swap: %zu polygons drawn, %u vertices, %u culled, %u clipped away; DISP3DCNT %04X\n",
                gx.building.size(), gx.n_vertices, gx.n_culled, gx.n_clipped, reg16(0x60));
        NTR_LOG("[3d] commands:");
        for (uint32_t id = 0; id < 256; id++) {
            if (gx.n_by_command[id]) NTR_LOG(" %02X:%u", id, gx.n_by_command[id]);
        }
        NTR_LOG("\n");
    }
    gx.n_vertices = gx.n_culled = gx.n_clipped = 0;
    std::fill(std::begin(gx.n_by_command), std::end(gx.n_by_command), 0u);
    sort_into(gx.building, arg & 1, gx.frozen);
    gx.vertex_total = 0;
    if (tween_enabled() && !tween_replaying()) {
        build_tween(arg);
        const uint64_t since = SDL_GetTicksNS();
        render_tween();
        gpu_add_scaled_work(SDL_GetTicksNS() - since, false);
    }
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
// The game renders its 3D at 30 frames a second, and two consecutive 3D frames nearly always
// send the same commands in the same order, only the matrices being different. So every
// frame's commands are logged; at SWAP_BUFFERS, when the log lines up with the previous one,
// the previous frame is replayed from the state it started from, with every matrix (and, in
// matches, every vertex) halfway between the two frames. The resulting list is rendered right
// away and shown, one frame late, in place of the first of the two displays of the real frame.
// Only the host's large picture (scale > 1) shows it: the native copy read by the 2D engine
// and display capture is always the game's own.

struct Tween {
    // Commands of this 3D frame and of the previous one: each id followed by its
    // arg_count(id) parameters.
    std::vector<uint32_t> log, prev_log;
    GxState log_start, prev_start;  // the geometry state each log started from
    bool has_prev = false;
    bool replaying = false;
    std::vector<Polygon> list;  // the sorted list of the in-between frame
    bool list_ready = false;
    std::vector<uint32_t> blended;  // the in-between frame's commands
    uint64_t made = 0, skipped = 0, partial = 0;  // partial: made with objects that came or went
    uint64_t paused = 0;    // not made: the machine is too slow for them (tween_paused)
    bool slow = false;      // tween_paused: paused until the shown frames are cheap again
    unsigned slow_logs = 0;
};
Tween g_tween;

bool g_tween_setting = false;  // video.interpolate_3d

bool tween_enabled() {
    static const char* forced = std::getenv("NTR_INTERPOLATE");
    if (forced && forced[0]) return forced[0] == '1';
    return g_tween_setting;
}

bool tween_replaying() { return g_tween.replaying; }

void tween_restart() {
    g_tween.has_prev = false;
    g_tween.list_ready = false;
    g_tween.log.clear();
}

int64_t env_limit(const char* name, int64_t fallback) {
    const char* e = std::getenv(name);
    return e && e[0] ? std::atoll(e) : fallback;
}

// A vertex moving further than this (in 1/32768 of a model unit) between two 3D frames is not
// the same vertex (the objects were drawn in another order): no in-between frame.
int64_t max_vertex_step() {
    static const int64_t limit = env_limit("NTR_INTERP_VJUMP", int64_t(1) << 15);
    return limit;
}

// Averaging two rotation matrices shrinks the model by cos(angle / 2). It becomes visible past
// roughly 60 degrees between two 3D frames (a rotation element changing by more than 1.0), so
// such fast turns get no in-between frame.
int64_t max_rotation_step() {
    static const int64_t limit = env_limit("NTR_INTERP_TURN", int64_t(1) << 12);
    return limit;
}

// A loaded matrix whose translation moves further than this (20.12) is a camera cut.
constexpr int64_t kMaxTranslationStep = int64_t(64) << 12;

bool is_matrix_command(uint32_t id) { return id >= 0x16 && id <= 0x1C; }

// How parameter `index` of a vertex command packs coordinates: number of fields, field width,
// and the size of one step in 1/32768 of a model unit. count 0: not a coordinate.
struct CoordPacking {
    int count, bits, unit;
};
CoordPacking coord_packing(uint32_t id, size_t index) {
    switch (id) {
        case 0x23: return {index == 0 ? 2 : 1, 16, 8};  // VTX_16: x y, then z
        case 0x24: return {3, 10, 64 * 8};              // VTX_10
        case 0x25:                                      // VTX_XY
        case 0x26:                                      // VTX_XZ
        case 0x27: return {2, 16, 8};                   // VTX_YZ
        case 0x28: return {3, 10, 1};                   // VTX_DIFF
        default: return {0, 0, 0};
    }
}

// Every packed field halfway from `from` to `to`; `step` grows to the largest field change.
uint32_t midpoint_fields(CoordPacking pk, uint32_t from, uint32_t to, int64_t& step) {
    const uint32_t mask = (1u << pk.bits) - 1;
    uint32_t out = 0;
    for (int f = 0; f < pk.count; f++) {
        const int shift = f * pk.bits;
        const int32_t x = sign_extend((from >> shift) & mask, pk.bits);
        const int32_t y = sign_extend((to >> shift) & mask, pk.bits);
        step = std::max(step, int64_t(std::abs(x - y)) * pk.unit);
        out |= (uint32_t((x + y) / 2) & mask) << shift;
    }
    return out;
}

// Blends old[o, o + len) with cur[c, c + len), which must be the same commands with other
// parameters, appending the result to `out`: matrices and vertex coordinates halfway, anything
// else as in `cur`. False when the commands differ, at a camera cut or a fast turn.
bool blend_commands(const std::vector<uint32_t>& old, size_t o, const std::vector<uint32_t>& cur, size_t c, size_t len,
                    std::vector<uint32_t>& out, int64_t& step) {
    auto change = [&](size_t k) { return std::llabs(int64_t(int32_t(old[o + k])) - int64_t(int32_t(cur[c + k]))); };
    size_t i = 0;
    while (i < len) {
        const uint32_t id = cur[c + i];
        if (old[o + i] != id) return false;
        const size_t n = size_t(arg_count(id));
        if (i + 1 + n > len) return false;
        const size_t first = i + 1;  // offset of the first parameter
        if (id == 0x16 || id == 0x17) {  // MTX_LOAD: the translation row
            const size_t row = first + (id == 0x16 ? 12 : 9);
            for (size_t k = row; k < row + 3; k++) {
                if (change(k) > kMaxTranslationStep) return false;
            }
        }
        if (id >= 0x16 && id <= 0x1A) {  // the 3x3 rotation part (rows of 4 in the 4x4 forms)
            const size_t stride = (id == 0x16 || id == 0x18) ? 4 : 3;
            for (size_t r = 0; r < 3; r++) {
                for (size_t col = 0; col < 3; col++) {
                    if (change(first + r * stride + col) > max_rotation_step()) return false;
                }
            }
        }
        out.push_back(id);
        const bool matrix = is_matrix_command(id);
        for (size_t k = 0; k < n; k++) {
            const uint32_t from = old[o + first + k], to = cur[c + first + k];
            if (matrix) {
                out.push_back(uint32_t(int32_t((int64_t(int32_t(from)) + int64_t(int32_t(to))) / 2)));
            } else if (const CoordPacking pk = coord_packing(id, k); pk.count) {
                out.push_back(midpoint_fields(pk, from, to, step));
            } else {
                out.push_back(to);
            }
        }
        i = first + n;
    }
    return true;
}

// A frame's commands split at each MTX_PUSH and after each MTX_POP. The game draws every object
// between a push and the pop that restores the stack, objects nesting inside objects, and skips
// the ones out of view: when the camera moves, objects appear and disappear from one 3D frame to
// the next while the rest stays the same.
struct Segment {
    size_t start, len;
    uint64_t shape;  // FNV-1a hash of the command ids, parameters left out
    int depth;       // the change the segment makes to the matrix stack depth
};

constexpr uint64_t kFnvBasis = 0xCBF29CE484222325ull, kFnvPrime = 0x100000001B3ull;

bool split_segments(const std::vector<uint32_t>& cmds, std::vector<Segment>& out) {
    out.clear();
    Segment seg{0, 0, kFnvBasis, 0};
    auto finish = [&](size_t end) {
        if (end > seg.start) out.push_back({seg.start, end - seg.start, seg.shape, seg.depth});
        seg = {end, 0, kFnvBasis, 0};
    };
    size_t i = 0;
    while (i < cmds.size()) {
        const uint32_t id = cmds[i];
        const size_t next = i + 1 + size_t(arg_count(id));
        if (next > cmds.size()) return false;
        if (id == 0x11) {  // MTX_PUSH opens a segment
            finish(i);
            seg.depth++;
        }
        seg.shape = (seg.shape ^ id) * kFnvPrime;
        if (id == 0x12) {  // MTX_POP closes one; its count is signed
            seg.depth -= sign_extend(cmds[i + 1], 6);
            finish(next);
        }
        i = next;
    }
    finish(cmds.size());
    return true;
}

// The in-between frame when objects came or went. The segments of both frames are paired in
// order (longest common subsequence): paired ones are blended, one found only in the new frame
// is drawn as it is, one found only in the old frame is dropped. Every run of unpaired
// segments must leave the matrix stack as it found it (whole objects only). False otherwise,
// or when less than half of the new frame is paired (another scene).
bool blend_segments(const std::vector<uint32_t>& old, const std::vector<uint32_t>& cur, std::vector<uint32_t>& out,
                    int64_t& step) {
    std::vector<Segment> so, sc;
    if (!split_segments(old, so) || !split_segments(cur, sc)) return false;
    const size_t n = so.size(), m = sc.size();
    if (n == 0 || m == 0 || n * m > (size_t(1) << 22) || std::max(n, m) > 65000) return false;

    // A segment occurring a different number of times in the two frames (an object drawn one
    // more time each frame, like a trail) cannot be told from its copies: it is never paired.
    auto key = [](const Segment& s) { return s.shape ^ (uint64_t(s.len) << 40); };
    std::unordered_map<uint64_t, int> balance;  // occurrences in old minus in cur
    for (const Segment& s : so) balance[key(s)]++;
    for (const Segment& s : sc) balance[key(s)]--;
    std::vector<uint8_t> pairable(n);
    for (size_t i = 0; i < n; i++) pairable[i] = balance[key(so[i])] == 0;
    auto pairs = [&](size_t i, size_t j) { return pairable[i] && so[i].shape == sc[j].shape && so[i].len == sc[j].len; };

    // lcs[i][j]: the longest common subsequence of so[i..] and sc[j..].
    const size_t cols = m + 1;
    std::vector<uint16_t> lcs((n + 1) * cols, 0);
    for (size_t i = n; i-- > 0;) {
        uint16_t* row = &lcs[i * cols];
        const uint16_t* below = row + cols;
        for (size_t j = m; j-- > 0;) {
            row[j] = pairs(i, j) ? uint16_t(below[j + 1] + 1) : std::max(below[j], row[j + 1]);
        }
    }
    auto at = [&](size_t i, size_t j) { return lcs[i * cols + j]; };

    out.clear();
    size_t i = 0, j = 0, paired_words = 0;
    // Running stack depth through the unpaired segments so far, and its lowest point.
    int depth_old = 0, depth_cur = 0, low_old = 0, low_cur = 0;
    auto balanced = [&] { return depth_old == 0 && depth_cur == 0 && low_old >= 0 && low_cur >= 0; };
    while (i < n || j < m) {
        if (i < n && j < m && pairs(i, j) && at(i, j) == at(i + 1, j + 1) + 1) {
            if (!balanced()) return false;
            if (!blend_commands(old, so[i].start, cur, sc[j].start, sc[j].len, out, step)) return false;
            paired_words += sc[j].len;
            i++;
            j++;
        } else if (j < m && (i == n || at(i, j + 1) >= at(i + 1, j))) {  // new object: as drawn
            depth_cur += sc[j].depth;
            low_cur = std::min(low_cur, depth_cur);
            out.insert(out.end(), cur.begin() + sc[j].start, cur.begin() + sc[j].start + sc[j].len);
            j++;
        } else {  // object gone: dropped
            depth_old += so[i].depth;
            low_old = std::min(low_old, depth_old);
            i++;
        }
    }
    return balanced() && paired_words * 2 >= cur.size();
}

// Overloaded, the in-between frames go first. They draw a second full-size 3D frame every
// two frames (interpolate_3d doubles the 3D work at 3D x4), and when the shown frames take most
// of a frame's time the pacer keeps the game at speed by skipping pictures (light frames,
// frame_pacer.h): an in-between frame then costs as much as a real one, is often never shown
// (the next frame is light, at native size), and leaves fewer real pictures. Paused above 90 %
// of a frame, as the pacer's overload, until the shown frames are under 60 % (no back and forth);
// also on a light frame or in fast forward, whose 3D is native and shows no in-between frame.
bool tween_paused() {
    Tween& tw = g_tween;
    const double load = host_frame_load();
    const bool was = tw.slow;
    tw.slow = extra_frames_paused(was, load);
    if (tw.slow != was && tw.slow_logs < 10) {
        tw.slow_logs++;
        NTR_LOG(tw.slow ? "[3d] frames in between paused: the shown frames take %.0f %% of a frame\n"
                        : "[3d] frames in between resumed: the shown frames take %.0f %% of a frame\n",
                load * 100);
    }
    return tw.slow || host_light_frame() || host_fast_forward();
}

// Called at SWAP_BUFFERS (after the real list is frozen): builds the in-between list when the
// last two 3D frames line up, then rolls the logs over.
void build_tween(uint32_t swap_arg) {
    Tween& tw = g_tween;
    tw.list_ready = false;
    bool usable = false;
    const bool paused = tween_paused();
    if (paused) {
        tw.paused++;
    } else if (tw.has_prev) {
        int64_t step = 0;
        tw.blended.clear();
        usable = tw.prev_log.size() == tw.log.size() &&
                 blend_commands(tw.prev_log, 0, tw.log, 0, tw.log.size(), tw.blended, step);
        if (!usable) {
            step = 0;
            usable = blend_segments(tw.prev_log, tw.log, tw.blended, step);
            if (usable) tw.partial++;
        }
        if (step > max_vertex_step()) usable = false;
    }
    if (usable) {
        // Replay on a copy of the previous frame's starting state, then put the real state back.
        GxState real = std::move(gx);
        gx = tw.prev_start;
        tw.replaying = true;
        uint32_t args[32];
        for (size_t i = 0; i < tw.blended.size();) {
            const uint32_t id = tw.blended[i];
            const size_t n = size_t(arg_count(id));
            std::fill(std::begin(args), std::end(args), 0u);
            std::copy_n(tw.blended.begin() + i + 1, n, args);
            execute(id, args);
            i += 1 + n;
        }
        uint32_t swap_args[32] = {swap_arg};
        execute(0x50, swap_args);  // freezes and sorts the list like the game's swap
        tw.list = std::move(gx.frozen);
        tw.replaying = false;
        gx = std::move(real);
        tw.list_ready = true;
        tw.made++;
    } else if (!paused) {
        tw.skipped++;
    }
    if ((tw.made + tw.skipped + tw.paused) % 600 == 1) {
        NTR_LOG("[3d] frames in between: %llu made (%llu with objects that came or went), %llu skipped (another scene, a camera cut), "
                "%llu paused (too slow)\n",
                (unsigned long long)tw.made, (unsigned long long)tw.partial, (unsigned long long)tw.skipped,
                (unsigned long long)tw.paused);
    }
    std::swap(tw.prev_log, tw.log);
    tw.log.clear();  // keeps its capacity
    std::swap(tw.prev_start, tw.log_start);
    // The next log starts from the current state, without the frozen list.
    std::vector<Polygon> frozen = std::move(gx.frozen);
    tw.log_start = gx;
    gx.frozen = std::move(frozen);
    tw.has_prev = true;
}

// ============================================================================================
// FIFO and command ports
// ============================================================================================

void run_command(uint32_t id, std::vector<uint32_t>& args) {
    gx.n_by_command[id & 255]++;
    if (tween_enabled() && id != 0x50) {
        const size_t n = size_t(arg_count(id));
        g_tween.log.push_back(id);
        for (size_t k = 0; k < n; k++) g_tween.log.push_back(k < args.size() ? args[k] : 0);
    }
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

int g_scale_wanted = 1;  // gpu3d_set_scale
int g_scale = 1;         // of the frame being rendered (native while fast-forwarding)
int g_scale_shown = 1;   // of the frame on screen
int g_width = kScreenWidth, g_height = kScreenHeight;  // render size: native size times g_scale
int g_margin = 0;        // widescreen columns on each side of the frame being rendered (native)
int g_margin_shown = 0;  // of the frame on screen

struct Frame {
    std::vector<uint16_t> color;  // BGR555
    std::vector<uint8_t> alpha;   // 0-31
    std::vector<uint8_t> sprite;  // 1 where the top polygon is drawn like a 2D sprite (not in savestates)
    void reset(size_t n) {
        color.assign(n, 0);
        alpha.assign(n, 0);
        sprite.assign(n, 0);
    }
};
Frame g_back, g_front;    // render size
Frame g_tween_frame;      // the in-between frame, render size
bool g_tween_shown = false;
int g_tween_scale = 0;    // of g_tween_frame
int g_tween_margin = 0;
Frame g_native;           // g_front sampled at 256x192, for the 2D engine and display capture
Frame g_spare;            // the other size, while light frames alternate with enlarged ones
// A light frame drew the 3D at native size (render_frame): its list is kept, so that the next
// frame, if shown without a new 3D frame (the game draws its 3D at 30 frames/s), draws it again
// enlarged (redraw_light_front) instead of showing the native picture, which made the 3D blink
// between sharp and coarse (the picture "trembled") whenever the pacer skipped pictures.
std::vector<Polygon> g_light_list;
bool g_light_front = false;

// Per-pixel attributes, kept in separate planes: above native size the buffers exceed the
// caches and the clear and post-processing passes are memory-bound. Those passes only scan the
// flags; the coverage plane is only read where kAntialias is set, so it never needs clearing.
enum : uint16_t {
    kIdMask = 63,         // ID of the topmost opaque polygon (translucent ones leave it)
    kOpaque = 1 << 6,     // drawn by an opaque polygon (source of edge marking)
    kAntialias = 1 << 7,  // opaque pixel only partly covered by its polygon
    kFog = 1 << 8,
    kTranslucent = 1 << 9,
    kShadowMask = 1 << 10,
};
struct Coverage {
    uint16_t under_color;  // what the top opaque pixel was drawn over
    uint8_t under_alpha;
    uint8_t amount;  // 0-31 share of the pixel the polygon covers
};
std::vector<uint32_t> g_depth;
std::vector<uint16_t> g_flags;
std::vector<Coverage> g_coverage;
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
// allocated and cleared again (at 3D resolution 10, about 100 MB each time).
void fit_buffers() {
    g_width = (kScreenWidth + 2 * g_margin) * g_scale;
    g_height = kScreenHeight * g_scale;
    const size_t n = size_t(g_width) * g_height;
    // All three: a frame loaded from a savestate has no sprite flags (a 3D frame saved at the same
    // size would otherwise keep the native-size flags of a fresh start, and drawing overran them).
    if (!frame_has_size(g_back, n)) {
        std::swap(g_back, g_spare);
        if (!frame_has_size(g_back, n)) g_back.reset(n);
    }
    if (g_depth.size() != n) {
        std::swap(g_depth, g_spare_depth);
        std::swap(g_flags, g_spare_flags);
        std::swap(g_coverage, g_spare_coverage);
        std::swap(g_translucent_id, g_spare_translucent_id);
    }
    if (g_depth.size() != n || g_flags.size() != n || g_coverage.size() != n || g_translucent_id.size() != n) {
        g_depth.assign(n, 0);
        g_flags.assign(n, 0);
        g_coverage.assign(n, Coverage{});
        g_translucent_id.assign(n, 0);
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

// The 4x4-compressed texel at (s, t).
Texel compressed_texel(uint32_t base, uint32_t palette, int32_t w, int32_t s, int32_t t) {
    const uint32_t block = uint32_t((t / 4) * (w / 4) + s / 4);
    const uint32_t word = base + block * 4;
    const uint32_t code = (vram_tex8(word + (t & 3)) >> ((s & 3) * 2)) & 3;
    // The block's palette word sits in slot 1: the first half for slot 0, the second for slot 2.
    const uint32_t info_at = 0x20000 + ((word & 0x1FFFF) >> 1) + ((word >> 17) == 2 ? 0x10000 : 0);
    const uint16_t info = vram_tex16(info_at);
    const uint32_t pal_at = (palette << 4) + (info & 0x3FFF) * 4;
    auto color = [&](uint32_t k) { return vram_pal16(pal_at + k * 2); };
    switch (info >> 14) {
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
    for (size_t i = 0; i < count; i++) {
        const uint8_t* byte = g_texture_vram->ptr(base + uint32_t(nibbles ? i / 2 : i));
        const int nibble = nibbles ? int(i & 1) : 0;
        const uint32_t tag = text_tag(byte, nibble);
        if (!tag) continue;
        const uint32_t index = byte ? (nibbles ? (*byte >> (nibble * 4)) & 15 : *byte) : 0;
        const TextGlyph* glyph = text_glyph(tag);
        const int value = text_glyph_value(*glyph, tag);
        // The game drew over the letter since: its color is not the letter's any more.
        if (value ? index != glyph->colors[value] : index == glyph->colors[1]) continue;
        if (text_hd_value(tag, 0.5f, 0.5f) < 0) continue;  // no HD letter for it
        out.tags[i] = tag | uint32_t(value) << kTagValueShift;
        found = true;
    }
    if (!found) return false;
    out.subst.assign(count * 4, kClearTexel);
    auto value_of = [](uint32_t tag) { return (tag & kTagValueMask) >> kTagValueShift; };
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
            if (!hit) dst.a = kKeepGameTexel;
        }
    }
    return true;
}

// Texture cache: above native resolution every texel is sampled many times, so each texture
// the frame uses is decoded once, in parallel, before any polygon is drawn. Entries are keyed by
// what decides the texels (not the wrap and flip bits).
constexpr int kTextureCacheScale = 2;
std::unordered_map<uint64_t, std::vector<Texel>> g_decoded;
std::unordered_map<uint64_t, TextureLetters> g_letters;  // the textures of this frame with HD letters

uint64_t texture_key(const Polygon& p) {
    return uint64_t(p.teximage & 0x3FF0FFFF) << 32 | (tex_format(p.teximage) == 7 ? 0 : p.palette);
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
    std::vector<Texel> texels;
};
// Never destroyed: the loader thread may still be working when the program exits.
auto& g_hd_pictures = *new std::unordered_map<uint64_t, std::unique_ptr<HdPicture>>;  // by hash
std::unordered_set<uint64_t> g_dumped;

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
    if (!SDL_SavePNG(surface, path.c_str())) NTR_LOG("[hd] %s: %s\n", path.c_str(), SDL_GetError());
    SDL_DestroySurface(surface);
}

// Loads a mod's picture for a w x h texture into `out`.
void load_hd_picture(HdPicture& out, int32_t w, int32_t h, const std::string& name) {
    std::vector<uint8_t> png;
    if (!mods_hd_texture(name, png)) return;
    SDL_Surface* decoded = SDL_LoadPNG_IO(SDL_IOFromConstMem(png.data(), png.size()), true);
    SDL_Surface* rgba = decoded ? SDL_ConvertSurface(decoded, SDL_PIXELFORMAT_RGBA32) : nullptr;
    if (decoded) SDL_DestroySurface(decoded);
    if (!rgba) {
        NTR_LOG("[hd] hd/textures/%s.png: %s\n", name.c_str(), SDL_GetError());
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
        it->second = std::make_unique<HdPicture>();
        HdPicture* pic = it->second.get();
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
    const HdPicture* pic = it->second.get();
    return pic->ready.load(std::memory_order_acquire) && pic->shift >= 0 ? pic : nullptr;
}

// Technique names (text_hd.cpp, roadmap 1.7.c-22): a 4 bpp texture whose bytes are one of the
// game's name pictures is drawn again with the HD font, 2^shift times larger (the first power of
// two that reaches the 3D resolution, at most 8), on the loader thread; the game's picture is
// shown until then. By name, HD font and size.
auto& g_name_pictures = *new std::unordered_map<uint64_t, std::unique_ptr<HdPicture>>;

const HdPicture* name_picture(uint32_t teximage, const Texel* texels, uint32_t font) {
    const int32_t w = tex_width(teximage), h = tex_height(teximage);
    const size_t size = size_t(w) * h / 2;
    if (!text_hd_name_size(size)) return nullptr;
    std::vector<uint8_t> bytes(size);
    const uint32_t base = (teximage & 0xFFFF) << 3;
    for (size_t i = 0; i < size; i++) {
        const uint8_t* byte = g_texture_vram->ptr(base + uint32_t(i));
        bytes[i] = byte ? *byte : 0;
    }
    const uint64_t name = text_hd_name_key(bytes.data(), size);
    if (!name) return nullptr;
    int shift = 0;
    while ((1 << shift) < g_scale && shift < 3) shift++;
    const uint64_t key = name ^ uint64_t(font) << 40 ^ uint64_t(shift) << 60;
    auto [it, inserted] = g_name_pictures.try_emplace(key);
    if (inserted) {
        it->second = std::make_unique<HdPicture>();
        HdPicture* pic = it->second.get();
        std::vector<uint8_t> game(size_t(w) * h * 4);
        for (size_t i = 0; i < size_t(w) * h; i++) {
            game[i * 4] = texels[i].r, game[i * 4 + 1] = texels[i].g, game[i * 4 + 2] = texels[i].b;
            game[i * 4 + 3] = texels[i].a;
        }
        picture_loader().post([pic, name, game = std::move(game), w, h, shift] {
            std::vector<uint8_t> drawn;
            if (text_hd_name_picture(name, game.data(), w, h, shift, drawn)) {
                pic->texels.resize(drawn.size() / 4);
                for (size_t i = 0; i < pic->texels.size(); i++) {
                    pic->texels[i] = {drawn[i * 4], drawn[i * 4 + 1], drawn[i * 4 + 2], drawn[i * 4 + 3]};
                }
                pic->shift = shift;
            }
            pic->ready.store(true, std::memory_order_release);
        });
    }
    const HdPicture* pic = it->second.get();
    return pic->ready.load(std::memory_order_acquire) && pic->shift >= 0 ? pic : nullptr;
}

// Decodes every texture of the list into the cache and attaches the decoded texels, the HD
// letters and the mods' pictures to the polygons.
void prepare_textures(std::vector<Polygon>& list, BandPool& pool) {
    struct Job {
        uint32_t teximage, palette;
        Texel* out;
        TextureLetters* letters;
        uint64_t key, hash;
    };
    std::vector<Job> jobs;
    std::unordered_map<uint64_t, std::vector<Texel>> decoded;
    std::unordered_map<uint64_t, TextureLetters> letters;
    for (Polygon& p : list) {
        p.decoded = nullptr;
        p.letters = nullptr;
        p.hd_texels = nullptr;
        if (tex_format(p.teximage) == 0) continue;
        const uint64_t key = texture_key(p);
        auto it = decoded.find(key);
        if (it == decoded.end()) {
            std::vector<Texel> texels;
            if (auto last = g_decoded.find(key); last != g_decoded.end()) texels = std::move(last->second);  // reuse
            texels.resize(size_t(tex_width(p.teximage)) * tex_height(p.teximage));
            it = decoded.emplace(key, std::move(texels)).first;
            jobs.push_back({p.teximage, p.palette, it->second.data(), &letters[key], key, 0});
        }
        p.decoded = it->second.data();
    }
    g_decoded = std::move(decoded);

    const bool dump = dump_folder() != nullptr, packs = mods_have_hd_textures();
    pool.run([&](int band) {
        for (size_t i = size_t(band); i < jobs.size(); i += size_t(pool.bands())) {
            Job& job = jobs[i];
            const int32_t w = tex_width(job.teximage), h = tex_height(job.teximage);
            Texel* out = job.out;
            for (int32_t t = 0; t < h; t++) {
                for (int32_t s = 0; s < w; s++) *out++ = read_texel(job.teximage, job.palette, s, t);
            }
            if (!find_letters(job.teximage, job.out, *job.letters)) *job.letters = TextureLetters{};
            if (dump || packs) job.hash = texture_hash(job.out, w, h);
        }
    });

    std::unordered_map<uint64_t, const HdPicture*> pictures;  // by key
    if (dump || packs) {
        for (const Job& job : jobs) {
            const int32_t w = tex_width(job.teximage), h = tex_height(job.teximage);
            const std::string name = texture_name(job.hash, w, h);
            if (dump && g_dumped.insert(job.hash).second) dump_texture(job.out, w, h, name);
            if (!packs) continue;
            if (const HdPicture* pic = hd_picture(job.hash, w, h, name)) pictures[job.key] = pic;
        }
    }
    if (const uint32_t font = text_hd_names_font()) {
        for (const Job& job : jobs) {
            if (tex_format(job.teximage) != 3 || pictures.count(job.key)) continue;
            if (const HdPicture* pic = name_picture(job.teximage, job.out, font)) pictures[job.key] = pic;
        }
    }
    for (Polygon& p : list) {
        if (tex_format(p.teximage) == 0) continue;
        const uint64_t key = texture_key(p);
        if (auto pic = pictures.find(key); pic != pictures.end()) {
            p.hd_texels = pic->second->texels.data();
            p.hd_shift = pic->second->shift;
            continue;  // a mod's picture brings its own letters
        }
        if (auto it = letters.find(key); it != letters.end() && !it->second.tags.empty()) p.letters = &it->second;
    }
    g_letters = std::move(letters);
}

// video.smooth_textures: bilinear texture filtering (the DS has none), only with the texture
// cache (3D resolution 2 and up). The four closest texels are weighted by distance, leaving out
// the transparent ones so no dark fringe appears; the alpha stays the nearest texel's, so cut-out
// shapes (leaves, fences) keep a crisp edge. On a mod's picture, at its own resolution.
bool g_smooth_textures = false;

Texel sample_bilinear(const Polygon& p, float fs, float ft) {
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

inline Texel texture_at(const Polygon& p, float fs, float ft) {
    // A polygon drawn like a 2D sprite shows whole texels on whole native pixels: smoothing them
    // would only blur its pixel art (the characters on the field maps, the menus drawn in 3D).
    if (g_smooth_textures && p.decoded && !p.sprite) return sample_bilinear(p, fs, ft);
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
Texel shade(const Polygon& p, const float* vcol, float s, float t, uint32_t poly_alpha, uint32_t disp3d) {
    const uint32_t mode = (p.attr >> 4) & 3;
    uint32_t vr = uint32_t(vcol[0]), vg = uint32_t(vcol[1]), vb = uint32_t(vcol[2]);
    const bool textured = tex_format(p.teximage) != 0 && (disp3d & 1);
    if (mode == 2) {  // toon or highlight: the red component indexes the toon table
        const uint16_t toon = g_toon_table[std::min(vr, 31u)];
        const uint32_t tc[3] = {toon & 31u, (toon >> 5) & 31u, (toon >> 10) & 31u};
        if (disp3d & 2) {  // highlight: gray shade modulated, then the table color added
            const Texel tx = textured ? texture_at(p, s, t) : Texel{31, 31, 31, 31};
            const uint32_t tex_rgb[3] = {tx.r, tx.g, tx.b};
            const uint8_t shade5 = uint8_t(vr);
            uint8_t rgb[3];
            for (int i = 0; i < 3; i++) rgb[i] = uint8_t(std::min(31u, (modulate6(tex_rgb[i], shade5) + widen6(tc[i])) >> 1));
            return {rgb[0], rgb[1], rgb[2], uint8_t(modulate6(tx.a, poly_alpha) >> 1)};
        }
        vr = tc[0];
        vg = tc[1];
        vb = tc[2];
    }
    if (!textured) return {uint8_t(vr), uint8_t(vg), uint8_t(vb), uint8_t(poly_alpha)};
    const Texel tx = texture_at(p, s, t);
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

// 24-bit depth buffer value.
uint32_t depth_of(const Polygon& p, float z, float w) {
    if (p.w_depth) return uint32_t(std::clamp(w, 0.0f, float(0xFFFFFF)));
    float d = (z * 0x4000 + 0x3FFF) * 0x200;
    return uint32_t(std::clamp(d, 0.0f, float(0xFFFFFF)));
}

// ============================================================================================
// Rasterizer
// ============================================================================================

// What a polygon needs per pixel, worked out once.
struct PolySetup {
    uint32_t attr, alpha, mode, id, disp3d, alpha_ref;
    bool wireframe, alpha_test, blending, antialias, depth_equal, update_depth, shadow_mask;
    bool shared_edges;  // anti-aliased opaque polygon: also draws over the far half of its edge pixels
    float scale;
};

PolySetup setup_polygon(const Polygon& p) {
    PolySetup s;
    s.attr = p.attr;
    s.alpha = (p.attr >> 16) & 31;
    s.wireframe = s.alpha == 0;  // only the outline is drawn, opaque
    if (s.wireframe) s.alpha = 31;
    s.mode = (p.attr >> 4) & 3;
    s.id = (p.attr >> 24) & 63;
    s.disp3d = reg16(0x60);
    s.alpha_test = s.disp3d & 4;
    s.alpha_ref = reg16(0x340) & 31;
    s.blending = s.disp3d & 8;
    s.antialias = s.disp3d & 0x10;
    s.depth_equal = p.attr & (1u << 14);
    s.update_depth = !p.translucent || (p.attr & (1u << 11));
    s.shadow_mask = s.mode == 3 && s.id == 0;
    s.shared_edges = s.antialias && !p.translucent && !s.wireframe && s.mode != 3;
    s.scale = float(g_scale);
    return s;
}

// How far apart two polygons' depths may be for them to share an edge (as for DEPTH_TEST_EQUAL).
constexpr uint32_t kSharedEdgeDepth = 0x200;

// Draws fan triangle (0, k, k + 1) of the polygon, rows y with y % bands == band only.
void draw_fan_triangle(const Polygon& p, const PolySetup& ps, int k, int band, int bands) {
    const Vertex* v[3] = {&p.vert[0], &p.vert[k], &p.vert[k + 1]};
    float sx[3], sy[3];
    for (int i = 0; i < 3; i++) {
        sx[i] = v[i]->x * ps.scale;
        sy[i] = v[i]->y * ps.scale;
    }
    // Edge i lies opposite vertex i. Only the polygon's own sides count as its outline, not the
    // diagonals between fan triangles.
    const bool outline[3] = {true, k + 2 == p.count, k == 1};
    const float area = (sx[1] - sx[0]) * (sy[2] - sy[0]) - (sx[2] - sx[0]) * (sy[1] - sy[0]);
    if (std::fabs(area) < 1e-6f) return;
    // Edge i runs from vertex (i + 1) % 3 (its origin o) along (ex, ey).
    float ex[3], ey[3], ox[3], oy[3];
    float to_pixels[3];  // barycentric weight -> distance to the edge, in pixels
    for (int i = 0; i < 3; i++) {
        const int from = (i + 1) % 3, to = (i + 2) % 3;
        ex[i] = sx[to] - sx[from];
        ey[i] = sy[to] - sy[from];
        ox[i] = sx[from];
        oy[i] = sy[from];
        const float len = std::hypot(ex[i], ey[i]);
        to_pixels[i] = len > 0 ? std::fabs(area) / len : 0;
    }
    // Anti-aliasing blends a partly covered pixel with what lay under it when it was drawn. Where
    // two polygons of a surface share an edge, the pixel centre gives each edge pixel to one of
    // them only, so the first one's edge pixels kept the clear color under them and the seam
    // showed the 2D layers below as a thin dark line (IE2, the ground around the river pitch:
    // dotted at 1x, continuous lines at 2x and 4x). So the polygon also draws the pixels whose
    // centres lie within half a native pixel outside its outline (shared_edge below), over
    // another opaque polygon at the same depth only, with the rest of the coverage: the edge
    // pixel ends up a mix of the two polygons, as the coverage says.
    const float reach = ps.shared_edges ? 0.5f * ps.scale : 0.0f;  // in pixels, outside the outline
    float limit[3];  // smallest barycentric weight drawn: below 0 by reach on outline edges
    for (int i = 0; i < 3; i++) limit[i] = outline[i] && to_pixels[i] > 0 ? -reach / to_pixels[i] : 0.0f;
    const int x0 = std::max(0, int(std::floor(std::min({sx[0], sx[1], sx[2]}) - reach)));
    const int x1 = std::min(g_width - 1, int(std::ceil(std::max({sx[0], sx[1], sx[2]}) + reach)));
    const int y0 = std::max(0, int(std::floor(std::min({sy[0], sy[1], sy[2]}) - reach)));
    const int y1 = std::min(g_height - 1, int(std::ceil(std::max({sy[0], sy[1], sy[2]}) + reach)));
    // Attributes divided by w, for perspective-correct interpolation.
    float inv_w[3], rgb_w[3][3], u_w[3], v_w[3];
    for (int i = 0; i < 3; i++) {
        inv_w[i] = 1.0f / v[i]->w;
        for (int c = 0; c < 3; c++) rgb_w[i][c] = v[i]->rgb[c] * inv_w[i];
        u_w[i] = v[i]->u * inv_w[i];
        v_w[i] = v[i]->v * inv_w[i];
    }
    const int orient = area > 0 ? 1 : -1;
    const uint32_t fog_flag = (ps.attr >> 15) & 1 ? kFog : 0;

    for (int y = y0 + ((band - y0 % bands) % bands + bands) % bands; y <= y1; y += bands) {
        const float py = y + 0.5f;
        // The span of pixel centres inside all three edges, one pixel wider on each side; the
        // exact test below still decides each pixel.
        double lo = x0, hi = x1 + 1;
        for (int i = 0; i < 3; i++) {
            // The edge function, k - d * px, must have the sign of the area.
            const double d = double(ey[i]) * orient;
            const double kk = (double(ex[i]) * (py - oy[i]) + double(ey[i]) * ox[i]) * orient -
                              double(limit[i]) * std::fabs(area);
            if (d > 0) hi = std::min(hi, kk / d);
            else if (d < 0) lo = std::max(lo, kk / d);
            else if (kk < 0) lo = hi + 1;
        }
        if (lo > hi + 1) continue;
        const int xa = std::max(x0, int(std::floor(lo - 0.5)) - 1);
        const int xb = std::min(x1, int(std::ceil(hi - 0.5)) + 1);
        // Edge function e_i(px) = ex_i * (py - oy_i) - ey_i * (px - ox_i); its row part:
        float row_part[3];
        for (int i = 0; i < 3; i++) row_part[i] = ex[i] * (py - oy[i]);
        const size_t row_at = size_t(y) * g_width;

        for (int x = xa; x <= xb; x++) {
            const float px = x + 0.5f;
            float b[3];
            b[0] = (row_part[0] - ey[0] * (px - ox[0])) / area;
            if (b[0] < limit[0]) continue;
            b[1] = (row_part[1] - ey[1] * (px - ox[1])) / area;
            if (b[1] < limit[1]) continue;
            b[2] = (row_part[2] - ey[2] * (px - ox[2])) / area;
            if (b[2] < limit[2]) continue;
            const bool shared_edge = b[0] < 0 || b[1] < 0 || b[2] < 0;  // centre outside the outline
            float edge_dist = 1e9f;  // to the closest outline edge
            for (int i = 0; i < 3; i++) {
                if (outline[i]) edge_dist = std::min(edge_dist, b[i] * to_pixels[i]);
            }
            if (ps.wireframe && edge_dist >= ps.scale) continue;

            const size_t at = row_at + size_t(x);
            uint32_t& depth_px = g_depth[at];
            uint16_t& flags = g_flags[at];
            // Depth relative to the first vertex, so a flat polygon gets exactly its depth
            // whatever the rounding of b. The hardware interpolates in integers and two
            // coplanar polygons tie everywhere; a plain weighted sum would put one in front of
            // the other by a unit here and there along each diagonal (seen on IE2's formation
            // screen, where the background showed through the pitch in streaks).
            const float z = v[0]->z + b[1] * (v[1]->z - v[0]->z) + b[2] * (v[2]->z - v[0]->z);
            const float iw = inv_w[0] + b[1] * (inv_w[1] - inv_w[0]) + b[2] * (inv_w[2] - inv_w[0]);
            float w = 1.0f / iw;
            const uint32_t depth = depth_of(p, z, w);
            const uint32_t depth_gap = depth >= depth_px ? depth - depth_px : depth_px - depth;
            if (shared_edge && (!(flags & kOpaque) || (flags & kTranslucent) || depth_gap > kSharedEdgeDepth)) continue;
            const bool passes = shared_edge || (ps.depth_equal ? depth_gap <= 0x200 : depth < depth_px);
            if (ps.shadow_mask) {  // shadow volume: marks where it fails the depth test
                if (!passes) flags |= kShadowMask;
                continue;
            }
            if (!passes) continue;
            if (ps.mode == 3) {  // shadow: only inside the mask, not over its own ID
                if (!(flags & kShadowMask) || (flags & kIdMask) == ps.id) continue;
                flags &= ~kShadowMask;
            }

            if (shared_edge) {
                // Colors and texels from the closest point of the outline: past it, the texture
                // coordinates leave the polygon's part of the texture.
                for (float& bi : b) bi = std::max(bi, 0.0f);
                const float sum = b[0] + b[1] + b[2];
                for (float& bi : b) bi /= sum;
                w = 1.0f / (b[0] * inv_w[0] + b[1] * inv_w[1] + b[2] * inv_w[2]);
            }
            float col[3];
            for (int c = 0; c < 3; c++) col[c] = (b[0] * rgb_w[0][c] + b[1] * rgb_w[1][c] + b[2] * rgb_w[2][c]) * w;
            const float s = (b[0] * u_w[0] + b[1] * u_w[1] + b[2] * u_w[2]) * w;
            const float t = (b[0] * v_w[0] + b[1] * v_w[1] + b[2] * v_w[2]) * w;
            Texel out = shade(p, col, s, t, ps.alpha, ps.disp3d);
            if (out.a == 0 || (shared_edge && out.a < 31)) continue;
            if (ps.alpha_test && out.a <= ps.alpha_ref) continue;
            uint16_t color = pack555(out);
            if (out.a < 31) {
                // A translucent polygon never draws twice over its own ID.
                if ((flags & kTranslucent) && g_translucent_id[at] == ps.id) continue;
                const uint8_t under_a = g_back.alpha[at];
                if (ps.blending && under_a > 0) {
                    color = alpha_blend(color, g_back.color[at], out.a);
                    out.a = uint8_t(std::max<uint32_t>(out.a, under_a));
                }
                flags = (flags | kTranslucent) & ~kAntialias;  // fully covered
                g_translucent_id[at] = uint8_t(ps.id);
            } else {
                // Pixel centres within half a pixel of an outline edge are partly covered: 0.5
                // on the edge, 1 half a pixel inside, 0 half a pixel outside (shared edges).
                const float cover = ps.antialias ? std::clamp(0.5f + edge_dist / ps.scale, 0.0f, 1.0f) : 1.0f;
                const uint8_t amount = uint8_t(cover * 31 + 0.5f);
                flags = (flags & ~(kTranslucent | kAntialias)) | kOpaque | (amount < 31 ? kAntialias : 0);
                g_coverage[at] = {g_back.color[at], g_back.alpha[at], amount};
                // Edge marking and shadows compare opaque IDs only: a translucent polygon
                // leaves the one underneath in place.
                flags = (flags & ~kIdMask) | ps.id;
            }
            g_back.color[at] = color;
            g_back.alpha[at] = out.a;
            g_back.sprite[at] = p.sprite;
            if (ps.update_depth && !shared_edge) depth_px = depth;
            flags = (flags & ~kFog) | fog_flag;
        }
    }
}

// Draws the polygon's rows y with y % bands == band. The bands render in parallel, each drawing
// every polygon in list order, so the picture does not depend on their number.
void draw_polygon(const Polygon& p, int band, int bands) {
    const PolySetup ps = setup_polygon(p);
    for (int k = 1; k + 1 < p.count; k++) draw_fan_triangle(p, ps, k, band, bands);
}

// ============================================================================================
// Post-processing: edge marking, anti-aliasing, fog
// ============================================================================================
// Each pass changes only the pixel it looks at, reading the attribute planes, so rows are
// independent once every polygon is drawn.

constexpr int kNeighbors[4][2] = {{1, 0}, {-1, 0}, {0, 1}, {0, -1}};
constexpr uint32_t kEdgeCoverage = 16;  // edge pixels with anti-aliasing: 17/32 edge color

// Opaque pixels next to a different ID that lies farther away take the ID's edge color. The
// pass runs once every polygon is drawn, so the color replaces a translucent one drawn over the
// edge (GBATEK: "the edge-color is probably drawn as is"). With anti-aliasing on, the hardware
// also gives edge pixels a coverage of about half (GBATEK: "making the edges of Edge-Marked
// polygons translucent (with alpha=16 or so?)"): the edge is mixed 17/32 with what lies under
// the opaque pixel, and the anti-aliasing pass then leaves the pixel alone.
void edge_mark_row(int y, bool antialias) {
    for (int x = 0; x < g_width; x++) {
        const size_t at = size_t(y) * g_width + x;
        const uint16_t f = g_flags[at];
        if (!(f & kOpaque)) continue;
        // Neighbors one native pixel away: the outline is as thick as on hardware.
        for (const auto& d : kNeighbors) {
            const int nx = x + d[0] * g_scale, ny = y + d[1] * g_scale;
            if (nx < 0 || ny < 0 || nx >= g_width || ny >= g_height) continue;
            const size_t q = size_t(ny) * g_width + nx;
            if ((g_flags[q] & kIdMask) != (f & kIdMask) && g_depth[at] < g_depth[q]) {
                const uint16_t edge = reg16(0x330 + ((f & kIdMask) >> 3) * 2) & 0x7FFF;
                if (!antialias) {
                    g_back.color[at] = edge;
                    break;
                }
                Coverage& c = g_coverage[at];
                if (c.under_alpha > 0) g_back.color[at] = alpha_blend(edge, c.under_color, kEdgeCoverage);
                else g_back.color[at] = edge;
                g_back.alpha[at] = uint8_t((g_back.alpha[at] * (kEdgeCoverage + 1) + c.under_alpha * (31 - kEdgeCoverage)) / 32);
                c.amount = 31;  // the anti-aliasing pass keeps this pixel as it is
                c.under_alpha = 31;
                break;
            }
        }
    }
}

// Partly covered pixels are blended with what lies under them, on silhouettes only (where the
// polygon meets something other than its own model), so shared sides inside a model stay solid.
void antialias_row(int y) {
    for (int x = 0; x < g_width; x++) {
        const size_t at = size_t(y) * g_width + x;
        const uint16_t f = g_flags[at];
        if (!(f & kAntialias)) continue;
        bool silhouette = false;
        for (const auto& d : kNeighbors) {
            const int nx = x + d[0], ny = y + d[1];
            if (nx < 0 || ny < 0 || nx >= g_width || ny >= g_height) continue;
            const uint16_t q = g_flags[size_t(ny) * g_width + nx];
            if ((q & kIdMask) != (f & kIdMask) || !(q & kOpaque)) silhouette = true;
        }
        if (!silhouette) continue;
        const Coverage& c = g_coverage[at];
        if (c.under_alpha == 0) {
            g_back.alpha[at] = c.amount;  // the 2D layers below show through
        } else {
            g_back.color[at] = alpha_blend(g_back.color[at], c.under_color, c.amount);
        }
    }
}

struct FogParams {
    uint32_t color, alpha, offset, shift;
    bool alpha_only;
    const uint8_t* table;
};

// Fog density (0-128) at a 24-bit depth.
uint32_t fog_density(const FogParams& fp, uint32_t depth) {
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
    const size_t end = size_t(y + 1) * g_width;
    for (size_t at = size_t(y) * g_width; at < end; at++) {
        if (!(g_flags[at] & kFog)) continue;
        const uint32_t density = fog_density(fp, g_depth[at]);
        if (!fp.alpha_only) {
            const uint16_t c = g_back.color[at];
            uint16_t out = 0;
            for (int shift = 0; shift < 15; shift += 5) {
                const uint32_t pc = (c >> shift) & 31, fc = (fp.color >> shift) & 31;
                out |= uint16_t(((fc * density + pc * (128 - density)) >> 7) << shift);
            }
            g_back.color[at] = out;
        }
        g_back.alpha[at] = uint8_t((fp.alpha * density + g_back.alpha[at] * (128 - density)) >> 7);
    }
}

void post_process(int band, int bands) {
    const uint32_t disp3d = reg16(0x60);
    const uint32_t fog_reg = reg32(0x358);
    const FogParams fog{fog_reg, (fog_reg >> 16) & 31, reg16(0x35C) & 0x7FFFu, (disp3d >> 8) & 15, (disp3d & 0x40) != 0,
                        memory().io.data() + 0x360};
    for (int y = band; y < g_height; y += bands) {
        if (disp3d & 0x20) edge_mark_row(y, (disp3d & 0x10) != 0);
        if (disp3d & 0x10) antialias_row(y);
        if (disp3d & 0x80) fog_row(y, fog);
    }
}

// ============================================================================================
// Frame rendering
// ============================================================================================

// Large buffers are cleared with non-temporal stores: an ordinary store first reads the cache
// line it writes, which would bring these lines in from memory only to overwrite them.
constexpr int kStreamingClearScale = 4;

template <class T>
void fill_row(T* row, T value) {
#if defined(__SSE2__)
    // A row is (256 or 340) * scale elements: at scale 4 and above, a multiple of 16 bytes.
    if (g_scale >= kStreamingClearScale && (uintptr_t(row) & 15) == 0 && size_t(g_width) * sizeof(T) % 16 == 0) {
        alignas(16) T pattern[16 / sizeof(T)];
        std::fill(std::begin(pattern), std::end(pattern), value);
        const __m128i v = _mm_load_si128(reinterpret_cast<const __m128i*>(pattern));
        auto* out = reinterpret_cast<__m128i*>(row);
        const size_t chunks = size_t(g_width) * sizeof(T) / 16;
        for (size_t i = 0; i < chunks; i++) _mm_stream_si128(out + i, v);
        return;
    }
#endif
    std::fill_n(row, g_width, value);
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
// menus and its text boxes that way. Above native resolution they stay pixel art: no texture
// smoothing, and the host's anti-aliasing and FSR 1 leave them alone (gpu3d_hi_row_sprite).
bool looks_like_sprite(const Polygon& p) {
    if (tex_format(p.teximage) == 0 || p.count < 3 || p.hd_texels) return false;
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
    const float pixels = 1 / along;  // native pixels per texel
    const float whole = std::round(pixels);
    return whole >= 1 && whole <= 4 && std::fabs(pixels - whole) < 0.02f * pixels;
}

// Renders gx.frozen into g_back.
void render_frame() {
    // Fast forward shows few frames, and a light frame none: drawing them at native size keeps
    // the game at its speed (the game reads the same native picture at any size).
    g_scale = host_fast_forward() || host_light_frame() ? 1 : g_scale_wanted;
    g_margin = g_margin_wanted;
    fit_buffers();
    const uint32_t clear = reg32(0x350);
    const uint32_t clear_depth15 = reg16(0x354) & 0x7FFF;
    const uint32_t clear_depth = clear_depth15 * 0x200 + ((clear_depth15 + 1) / 0x8000) * 0x1FF;
    const uint16_t clear_flags = uint16_t((clear >> 24) & 63) | (clear & 0x8000 ? kFog : 0);
    const uint16_t clear_color = uint16_t(clear & 0x7FFF);
    const uint8_t clear_alpha = uint8_t((clear >> 16) & 31);
    g_texture_vram = &vram_view(VramArea::Texture);
    g_palette_vram = &vram_view(VramArea::TexPalette);
    for (int i = 0; i < 32; i++) g_toon_table[i] = reg16(0x380 + i * 2);
    BandPool& pool = band_pool();
    if (g_scale >= kTextureCacheScale) {
        prepare_textures(gx.frozen, pool);
    } else {
        for (Polygon& p : gx.frozen) p.decoded = nullptr, p.letters = nullptr, p.hd_texels = nullptr;
    }
    for (Polygon& p : gx.frozen) p.sprite = looks_like_sprite(p);
    pool.run([&](int band) {
        const int bands = pool.bands();
        for (int y = band; y < g_height; y += bands) {  // each band clears its own rows
            const size_t row = size_t(y) * g_width;
            fill_row(g_depth.data() + row, clear_depth);
            fill_row(g_flags.data() + row, clear_flags);
            fill_row(g_back.color.data() + row, clear_color);
            fill_row(g_back.alpha.data() + row, clear_alpha);
            std::fill_n(g_back.sprite.data() + row, g_width, uint8_t(0));
        }
        fence_streaming_stores();
        for (const Polygon& p : gx.frozen) draw_polygon(p, band, bands);
    });
    // Edge marking and anti-aliasing read the neighboring rows: every band must be done first.
    pool.run([&](int band) { post_process(band, pool.bands()); });
}

// Renders the in-between frame right at the swap rather than at the next frame start along with
// the real one: the frame the swap falls in renders nothing else, so the two renders land on
// different frames.
void render_tween() {
    if (!g_tween.list_ready) return;
    std::vector<Polygon> real = std::move(gx.frozen);  // rendered at the next frame start
    gx.frozen = std::move(g_tween.list);
    render_frame();
    gx.frozen = std::move(real);
    std::swap(g_tween_frame, g_back);
    g_tween_scale = g_scale;
    g_tween_margin = g_margin;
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

void forget_render_pointers(std::vector<Polygon>& list) {
    for (Polygon& p : list) p.decoded = nullptr, p.letters = nullptr, p.hd_texels = nullptr;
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
    if (addr == 0x04000604) return uint32_t(gx.building.size()) | gx.vertex_total << 16;  // RAM_COUNT
    if (addr >= 0x04000620 && addr < 0x04000630) return uint32_t(gx.pos_out[(addr - 0x04000620) >> 2]);
    if (addr >= 0x04000630 && addr < 0x04000638) {  // VEC_RESULT, 16 bits each
        const uint32_t i = (addr - 0x04000630) >> 1;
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
void gpu3d_state(StateIo& io) {
    if (io.loading()) tween_restart();  // in-between frames resume from the next 3D frame
    io.section("GPU3");
    sync_all(io, gx.matrix_mode, gx.proj, gx.model, gx.dir, gx.texm, gx.proj_slot, gx.model_stack, gx.dir_stack,
             gx.tex_slot, gx.proj_sp, gx.model_sp, gx.tex_sp, gx.stack_error, gx.clip, gx.clip_stale);
    sync_all(io, gx.position, gx.rgb, gx.raw_u, gx.raw_v, gx.u, gx.v, gx.normal, gx.attr_written, gx.attr, gx.teximage,
             gx.palette, gx.diffuse, gx.ambient, gx.specular, gx.emission, gx.use_shine_table, gx.shine_table, gx.lights);
    sync_all(io, gx.in_list, gx.prim_type, gx.pending, gx.strip_emitted, gx.vp_x1, gx.vp_y1, gx.vp_x2, gx.vp_y2);
    sync_all(io, gx.building, gx.vertex_total, gx.frozen, gx.render_due);
    sync_all(io, gx.fifo_ids, gx.fifo_ids_left, gx.fifo_args, gx.port_args, gx.port_id);
    sync_all(io, gx.box_visible, gx.pos_out, gx.vec_out);
    if (io.loading()) {  // saved pointers mean nothing now
        forget_render_pointers(gx.building);
        forget_render_pointers(gx.frozen);
    }

    sync_all(io, g_scale_shown, g_front.color, g_front.alpha, g_native.color, g_native.alpha);
    if (io.loading()) {
        g_light_front = false;
        g_light_list.clear();
    }
    int scale = g_scale;
    io.value(scale);
    if (!io.loading() || !io.ok()) return;
    // The saved frame is 4:3 or widescreen: its size tells.
    auto has_size = [](const Frame& f, int s, int margin) {
        const size_t n = size_t(kScreenWidth + 2 * margin) * kScreenHeight * s * s;
        return f.color.size() == n && f.alpha.size() == n;
    };
    const bool scales_ok = scale >= 1 && scale <= kMax3dScale && g_scale_shown >= 1 && g_scale_shown <= kMax3dScale;
    if (!scales_ok || !has_size(g_native, 1, 0)) return io.fail("bad 3D frame sizes");
    g_margin_shown = -1;
    for (int margin : {0, kWideMargin, kUltrawideMargin}) {
        if (has_size(g_front, g_scale_shown, margin)) g_margin_shown = margin;
    }
    if (g_margin_shown < 0) return io.fail("bad 3D frame sizes");
    g_scale = scale;
    g_margin = g_margin_shown;
    g_front.sprite.assign(g_front.color.size(), 0);  // not saved: no polygon is taken for a sprite
    fit_buffers();
}

void gpu3d_set_interpolate(bool on) {
    if (on == g_tween_setting) return;
    NTR_LOG("[3d] frames in between (interpolate_3d): %s\n", on ? "on" : "off");
    g_tween_setting = on;
    tween_restart();  // resumes from the next 3D frame
}

void gpu3d_set_smooth_textures(bool on) {
    static const char* forced = std::getenv("NTR_SMOOTH_TEXTURES");
    g_smooth_textures = forced && forced[0] ? forced[0] == '1' : on;
}

void gpu3d_set_scale(int scale) {
    const int wanted = std::clamp(scale, 1, kMax3dScale);
    // In the log, so that a pacing log tells which resolution each second had.
    if (wanted != g_scale_wanted) NTR_LOG("[3d] resolution: x%d\n", wanted);
    if (wanted != g_scale_wanted) {  // the spare buffers may be of the old size: freed
        g_spare = Frame{};
        g_spare_depth = {};
        g_spare_flags = {};
        g_spare_coverage = {};
        g_spare_translucent_id = {};
    }
    g_scale_wanted = wanted;
}

void gpu3d_set_widescreen(int margin) { g_margin_wanted = std::clamp(margin, 0, kUltrawideMargin); }

int gpu3d_margin() { return g_margin_shown; }

int gpu3d_widescreen() { return g_margin_wanted; }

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
    g_light_front = false;
    std::swap(gx.frozen, g_light_list);  // gx.frozen is empty between a render and the next swap
    const uint64_t since = SDL_GetTicksNS();
    render_frame();
    gpu_add_scaled_work(SDL_GetTicksNS() - since, true);
    std::swap(gx.frozen, g_light_list);
    g_light_list.clear();
    std::swap(g_front, g_back);
    g_scale_shown = g_scale;
    g_margin_shown = g_margin;
}

void gpu3d_frame_start() {
    g_tween_shown = false;
    if (!gx.render_due) return redraw_light_front();
    gx.render_due = false;
    const uint64_t since = SDL_GetTicksNS();
    render_frame();
    gpu_add_scaled_work(SDL_GetTicksNS() - since, true);
    // Drawn at native size for a light frame while a larger 3D is wanted: kept for the next frame.
    g_light_front = g_scale < g_scale_wanted && host_light_frame() && !host_fast_forward();
    if (g_light_front) std::swap(g_light_list, gx.frozen);
    gx.frozen.clear();
    std::swap(g_front, g_back);  // the next render clears and redraws the whole back buffer
    g_scale_shown = g_scale;
    g_margin_shown = g_margin;
    // The in-between frame (rendered at the swap, render_tween) is shown first.
    g_tween_shown = g_tween.list_ready && g_tween_scale == g_scale_shown && g_tween_margin == g_margin_shown &&
                    g_scale_shown > 1;
    g_tween.list_ready = false;
    // The native copy: one sample per native pixel, at its centre (of the 4:3 part).
    const int half = g_scale / 2;
    for (int y = 0; y < kScreenHeight; y++) {
        const size_t src_row = size_t(y * g_scale + half) * g_width + size_t(g_margin) * g_scale + half;
        for (int x = 0; x < kScreenWidth; x++) {
            const size_t from = src_row + size_t(x) * g_scale;
            g_native.color[y * kScreenWidth + x] = g_front.color[from];
            g_native.alpha[y * kScreenWidth + x] = g_front.alpha[from];
        }
    }
}

void gpu3d_irq_check() {
    // GXSTAT bits 30-31 ask for an IRQ while the FIFO is less than half full (1) or empty (2).
    // It is always empty here, so either holds.
    if (reg32(0x600) >> 30 & 3) raise_irq(1u << 21);
}

const uint16_t* gpu3d_line_color(uint32_t line) { return g_native.color.data() + line * kScreenWidth; }
const uint8_t* gpu3d_line_alpha(uint32_t line) { return g_native.alpha.data() + line * kScreenWidth; }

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

}  // namespace ntr
