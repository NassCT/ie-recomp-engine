// Multi-threaded horizontal scanline-band 3D rasterizer unit + benchmark tests (roadmap 1.8.b)
// and DS 2D/3D render audit regression tests (R-06, R-15, R-22, R-24, R-29, R-30).
//
// Compiled directly against runtime/src/gpu3d.cpp, runtime/src/gpu2d.cpp, and runtime/src/pool.cpp
// by tools/tests/test_gpu3d_mt.py.
// Prints benchmark timings and "ok" on success, or FAIL lines and exits with 1.
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdarg>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <string>
#include <vector>

#include "art2d.h"
#include "pool.h"
#include "runtime.h"
#include "widescreen.h"

namespace ntr {

// --- Minimal runtime stubs for standalone gpu3d.cpp + gpu2d.cpp testing ----------------------

uint8_t* g_read_pages[1u << 20];
uint8_t* g_write_pages[1u << 20];
uint32_t slow_read32(uint32_t) { return 0; }
uint16_t slow_read16(uint32_t) { return 0; }
uint8_t slow_read8(uint32_t) { return 0; }
void slow_write32(uint32_t, uint32_t) {}
void slow_write16(uint32_t, uint16_t) {}
void slow_write8(uint32_t, uint8_t) {}
void log_printf(const char*, ...) {}
void raise_irq(uint32_t) {}

std::filesystem::path fs_path(const std::string& utf8) { return std::filesystem::path(utf8); }

Memory& memory() {
    static Memory m;
    return m;
}

VramView g_test_vram[int(VramArea::Count)];

const VramView& vram_view(VramArea area) { return g_test_vram[int(area)]; }
uint8_t* vram_lcdc_bank(int) { return nullptr; }

bool mods_have_hd_textures() { return false; }
bool mods_hd_texture_exists(const std::string&) { return false; }
bool mods_hd_texture(const std::string&, std::vector<uint8_t>&) { return false; }

bool text_hd_drawing() { return false; }
bool text_hd_window() { return false; }
bool text_hd_traces() { return false; }
bool text_hd_followed(uint32_t tag) { return text_hd_value(tag, 0.5f, 0.5f) >= 0; }
bool text_window_glyph(const TextGlyph&, WindowGlyph&) { return false; }
bool text_hd_debug() { return false; }
uint32_t text_tag(const uint8_t*, int) { return 0; }
const TextGlyph* text_glyph(uint32_t) { return nullptr; }
int text_glyph_value(const TextGlyph&, uint32_t) { return 0; }
int text_hd_value(uint32_t, float, float) { return -1; }
uint32_t text_hd_names_font(int) { return 0; }
bool text_hd_name_size(size_t) { return false; }
uint64_t text_hd_name_key(const uint8_t*, size_t) { return 0; }
bool text_hd_name_picture(uint64_t, uint32_t, const uint8_t*, int, int, int, std::vector<uint8_t>&) { return false; }

bool g_test_ff = false;
bool g_test_light = false;
double g_test_load = 0.0;
bool host_fast_forward() { return g_test_ff; }
bool host_fast_forward_shows() { return false; }
bool host_light_frame() { return g_test_light; }
double host_frame_load() { return g_test_load; }

struct PresentedFrame {
    std::vector<uint32_t> top;
    int top_scale = 0, top_margin = 0;
    std::vector<uint32_t> bottom;
    int bottom_scale = 0, bottom_margin = 0;
};
PresentedFrame g_presented;
void (*g_while_presenting)() = nullptr;  // called while the window has the frame

void host_present(const uint32_t* top, int top_scale, int top_margin, const uint32_t* bottom, int bottom_scale,
                  int bottom_margin) {
    const size_t top_n = size_t(kScreenWidth + 2 * top_margin) * kScreenHeight * top_scale * top_scale;
    const size_t bot_n = size_t(kScreenWidth + 2 * bottom_margin) * kScreenHeight * bottom_scale * bottom_scale;
    g_presented.top.assign(top, top + top_n);
    g_presented.top_scale = top_scale;
    g_presented.top_margin = top_margin;
    g_presented.bottom.assign(bottom, bottom + bot_n);
    g_presented.bottom_scale = bottom_scale;
    g_presented.bottom_margin = bottom_margin;
    if (g_while_presenting) g_while_presenting();
}

}  // namespace ntr

namespace {

using namespace ntr;

int g_failures = 0;

void expect(bool ok, const char* what) {
    if (!ok) {
        std::printf("FAIL: %s\n", what);
        g_failures++;
    }
}

void write_io16(uint32_t off, uint16_t v) {
    memory().io[off] = uint8_t(v);
    memory().io[off + 1] = uint8_t(v >> 8);
}

void write_io32(uint32_t off, uint32_t v) { store32(memory().io.data() + off, v); }

void gx_cmd(uint32_t id) { gpu3d_write(0x04000400u + id * 4u, 0); }
void gx_cmd(uint32_t id, uint32_t a0) { gpu3d_write(0x04000400u + id * 4u, a0); }
void gx_cmd(uint32_t id, uint32_t a0, uint32_t a1) {
    gpu3d_write(0x04000400u + id * 4u, a0);
    gpu3d_write(0x04000400u + id * 4u, a1);
}

uint32_t pack_vtx16_xy(int16_t x, int16_t y) { return uint32_t(uint16_t(x)) | (uint32_t(uint16_t(y)) << 16); }

void set_identity_matrices() {
    for (uint32_t mode = 0; mode < 4; mode++) {
        gx_cmd(0x10, mode);
        gx_cmd(0x15);
    }
    gx_cmd(0x60, 0u | (0u << 8) | (255u << 16) | (191u << 24));
}

void vtx16(int16_t x, int16_t y, int16_t z) { gx_cmd(0x23, pack_vtx16_xy(x, y), uint16_t(z)); }

void texcoord(int16_t s12_4, int16_t t12_4) {
    gx_cmd(0x22, uint32_t(uint16_t(s12_4)) | (uint32_t(uint16_t(t12_4)) << 16));
}

void color555(uint16_t bgr) { gx_cmd(0x20, bgr); }

void setup_test_vram() {
    // Provide a 64 KiB texture bank (direct-color 32x32 + 16x16 textures) and 16 KiB OBJ bank.
    auto& vram = memory().vram;
    std::fill(vram.begin(), vram.end(), 0);
    // Texture 0 at offset 0: 32x32 direct color (format 7), checkerboard with transparent holes.
    for (int y = 0; y < 32; y++) {
        for (int x = 0; x < 32; x++) {
            const bool hole = (x == 0 && y == 0) || (x == 15 && y == 15);
            const uint16_t r = uint16_t((x * 31) / 31);
            const uint16_t g = uint16_t((y * 31) / 31);
            const uint16_t b = uint16_t(((x ^ y) & 31));
            const uint16_t c = hole ? 0u : uint16_t(0x8000u | r | (g << 5) | (b << 10));
            const size_t off = size_t(y * 32 + x) * 2;
            vram[off] = uint8_t(c);
            vram[off + 1] = uint8_t(c >> 8);
        }
    }
    VramView tex{};
    tex.size = 0x10000;
    tex.generation = 1;
    for (int i = 0; i < 4; i++) tex.granule[i] = vram.data() + i * 0x4000;
    g_test_vram[int(VramArea::Texture)] = tex;

    VramView pal{};
    pal.size = 0x4000;
    pal.generation = 1;
    pal.granule[0] = vram.data() + 0x10000;
    g_test_vram[int(VramArea::TexPalette)] = pal;

    // Engine A and B OBJ VRAM at separate offsets for Engine B bit 22 test.
    VramView aobj{};
    aobj.size = 0x20000;
    for (int i = 0; i < 8; i++) aobj.granule[i] = vram.data() + 0x20000 + i * 0x4000;
    g_test_vram[int(VramArea::AObj)] = aobj;

    VramView bobj{};
    bobj.size = 0x20000;
    for (int i = 0; i < 8; i++) bobj.granule[i] = vram.data() + 0x40000 + i * 0x4000;
    g_test_vram[int(VramArea::BObj)] = bobj;
}

void setup_3d_registers(bool enable_post) {
    // Clear color: dark navy, alpha 0, clear poly ID 0, clear fog enabled (bit 15).
    write_io32(0x350, 0x00008081u);
    write_io16(0x354, 0x7FFFu);  // far depth
    write_io16(0x340, 2u);       // alpha test ref = 2
    // DISP3DCNT: textures(1) | alpha_test(4) | blending(8) | AA(0x10) | edge(0x20) | fog(0x80) | fog_shift=2(0x200).
    const uint16_t disp3d = enable_post ? uint16_t(0x02BDu) : uint16_t(0x000Du);
    write_io16(0x60, disp3d);
    // Edge color table: distinct colors per ID group.
    for (int i = 0; i < 8; i++) {
        write_io16(0x330 + i * 2, uint16_t(((i * 4) & 31) | (((31 - i * 3) & 31) << 5) | (24u << 10)));
    }
    // Fog color, offset, and density ramp.
    write_io32(0x358, (16u << 16) | 0x4210u);
    write_io16(0x35C, 0x2000u);
    for (int i = 0; i < 32; i++) memory().io[0x360 + i] = uint8_t(i * 4);
    // Toon table.
    for (int i = 0; i < 32; i++) {
        write_io16(0x380 + i * 2, uint16_t(i | ((31 - i) << 5) | ((i / 2) << 10)));
    }
}

void setup_2d_engine_a_3d() {
    // POWCNT1: LCD on (1) | 2D A (2) | 3D render (4) | 3D geo (8) | 2D B (0x200) | A on top (0x8000).
    write_io32(0x304, 0x820Fu);
    // Engine A DISPCNT: mode 0, BG0 3D (bit 3), BG0 enabled (bit 8), normal display (bit 16).
    write_io32(0x000, 0x00010108u);
    write_io16(0x008, 0x0000u);  // BG0CNT prio 0
    write_io16(0x010, 0x0000u);  // BG0HOFS = 0
    write_io16(0x050, 0x0000u);  // BLDCNT off
    write_io16(0x06C, 0x0000u);  // MASTER_BRIGHT off
    // Engine B off.
    write_io32(0x1000, 0x00000000u);
}

// Submits a comprehensive scene with opaque textured/untextured/toon triangles, 3D sprites,
// translucent overlapping polygons, shadow volume + shadow quad, wireframe outline, and
// wide-margin geometry spanning all horizontal scanline bands.
void submit_complex_scene(int extra_grid_polys, uint32_t swap_arg = 0) {
    set_identity_matrices();
    const uint32_t tex_direct_32 = (7u << 26) | (2u << 20) | (2u << 23) | (1u << 16) | (1u << 17);  // 32x32 repeat

    // 1. Perspective-textured background triangles spanning full width (including widescreen margins)
    // and crossing all 4 horizontal bands with varying poly IDs (triggers edge marking & fog & AA).
    gx_cmd(0x2A, tex_direct_32);
    for (int row = 0; row < 4; row++) {
        for (int col = 0; col < 4; col++) {
            const uint32_t id = uint32_t(1 + ((row * 4 + col) % 12));
            // Front+back (0xC0), far-clip (0x1000), fog (0x8000), opaque alpha=31 (31<<16), poly ID.
            gx_cmd(0x29, 0x000090C0u | (31u << 16) | (id << 24));
            gx_cmd(0x40, 0);  // triangles
            const int16_t x0 = int16_t(-5200 + col * 2600);
            const int16_t x1 = int16_t(x0 + 2900);
            const int16_t y0 = int16_t(-3800 + row * 1900);
            const int16_t y1 = int16_t(y0 + 2150);
            const int16_t z0 = int16_t(-1200 + row * 400 + col * 150);
            const int16_t z1 = int16_t(z0 + 500);
            color555(uint16_t(31 | ((col * 7) << 5) | ((row * 7) << 10)));
            texcoord(-5 * 16 - 7, -3 * 16 - 5);  // before the texture's start: it repeats
            vtx16(x0, y0, z0);
            color555(uint16_t((col * 6) | (31 << 5) | ((31 - row * 6) << 10)));
            texcoord(32 * 16, 0);
            vtx16(x1, y0, z1);
            color555(uint16_t((row * 7) | ((31 - col * 6) << 5) | (31 << 10)));
            texcoord(16 * 16, 32 * 16);
            vtx16(int16_t((x0 + x1) / 2), y1, int16_t((z0 + z1) / 2));
            gx_cmd(0x41);
        }
    }

    // 2. Extra dense overlapping polygons for stress / benchmark coverage.
    for (int i = 0; i < extra_grid_polys; i++) {
        const uint32_t id = uint32_t(16 + (i % 16));
        const uint32_t mode = uint32_t(i % 3);  // 0=modulate, 1=decal, 2=toon
        gx_cmd(0x29, 0x000090C0u | (mode << 4) | (31u << 16) | (id << 24));
        gx_cmd(0x40, 0);
        const int gx_i = i % 16, gy_i = (i / 16) % 12;
        const int16_t cx = int16_t(-3600 + gx_i * 480);
        const int16_t cy = int16_t(-3400 + gy_i * 600);
        const int16_t r = 520;
        const int16_t z = int16_t(-2000 + (i % 7) * 280);
        color555(uint16_t(((i * 5) & 31) | (((i * 7) & 31) << 5) | (((i * 11) & 31) << 10)));
        texcoord(0, 0);
        vtx16(int16_t(cx - r), int16_t(cy - r), z);
        texcoord(32 * 16, 0);
        vtx16(int16_t(cx + r), int16_t(cy - r / 2), int16_t(z + 80));
        texcoord(16 * 16, 32 * 16);
        vtx16(cx, int16_t(cy + r), int16_t(z - 80));
        gx_cmd(0x41);
    }

    // 3. A 3D polygon drawn like a 2D sprite (screen-parallel, 1:1 texel-to-native pixel mapping):
    // 32x32 native pixels centered at screen (128, 96) => clip coords x in [-512, +512], y in [-683, +683].
    // Check: x_screen = (clip_x + 4096) * 256 / 8192 = 128 + clip_x / 32 => width 32 px is clip_x in [-512, 512].
    // y_screen = 192 - (clip_y + 4096) * 192 / 8192 = 96 - clip_y * 3 / 128 => height 32 px is clip_y in [-683, 683].
    gx_cmd(0x2A, tex_direct_32);
    gx_cmd(0x29, 0x000010C0u | (31u << 16) | (40u << 24));  // opaque, ID 40, no fog
    gx_cmd(0x40, 1);  // quad
    color555(0x7FFFu);
    texcoord(0, 0);
    vtx16(-512, 683, -3200);
    texcoord(32 * 16, 0);
    vtx16(512, 683, -3200);
    texcoord(32 * 16, 32 * 16);
    vtx16(512, -683, -3200);
    texcoord(0, 32 * 16);
    vtx16(-512, -683, -3200);
    gx_cmd(0x41);

    // 4. Shadow volume mask (mode=3, id=0) + shadow receiver (mode=3, id=45) crossing the center band boundary.
    gx_cmd(0x2A, 0);  // untextured
    gx_cmd(0x29, 0x000010C0u | (3u << 4) | (31u << 16) | (0u << 24));  // shadow mask
    gx_cmd(0x40, 1);
    color555(0x0000u);
    vtx16(-1800, 1400, 1800);  // behind background -> fails depth -> sets kShadowMask
    vtx16(1800, 1400, 1800);
    vtx16(1800, -1400, 1800);
    vtx16(-1800, -1400, 1800);
    gx_cmd(0x41);

    gx_cmd(0x29, 0x000010C0u | (3u << 4) | (16u << 16) | (45u << 24));  // translucent shadow, id 45
    gx_cmd(0x40, 1);
    color555(0x0421u);
    vtx16(-1600, 1200, -2800);
    vtx16(1600, 1200, -2800);
    vtx16(1600, -1200, -2800);
    vtx16(-1600, -1200, -2800);
    gx_cmd(0x41);

    // 5. Two overlapping translucent polygons (different IDs + same ID test) crossing band boundaries.
    gx_cmd(0x29, 0x000090C0u | (14u << 16) | (50u << 24));  // translucent alpha=14, id=50, fog
    gx_cmd(0x40, 1);
    color555(0x001Fu);  // red
    vtx16(-2600, 2400, -2600);
    vtx16(600, 2400, -2600);
    vtx16(600, -2400, -2600);
    vtx16(-2600, -2400, -2600);
    gx_cmd(0x41);

    gx_cmd(0x29, 0x000090C0u | (18u << 16) | (51u << 24) | (1u << 11));  // translucent alpha=18, id=51, depth write
    gx_cmd(0x40, 1);
    color555(0x7C00u);  // blue
    vtx16(-600, 2200, -2900);
    vtx16(2600, 2200, -2900);
    vtx16(2600, -2200, -2900);
    vtx16(-600, -2200, -2900);
    gx_cmd(0x41);

    // 6. Wireframe polygon (alpha = 0) spanning across bands.
    gx_cmd(0x29, 0x000010C0u | (0u << 16) | (55u << 24));
    gx_cmd(0x40, 0);
    color555(0x03FFu);  // yellow
    vtx16(-3000, -2800, -3500);
    vtx16(3000, -2000, -3500);
    vtx16(200, 2800, -3500);
    gx_cmd(0x41);

    gx_cmd(0x50, swap_arg);
}

struct Snapshot {
    std::vector<uint16_t> hi_color;
    std::vector<uint8_t> hi_alpha;
    std::vector<uint8_t> hi_sprite;
    std::vector<uint32_t> depth;
    std::vector<uint16_t> native_color;
    std::vector<uint8_t> native_alpha;
    std::vector<uint8_t> native_sprite;
    std::vector<uint32_t> presented_top;
    int active_threads = 0;
};

Snapshot capture_scene(int scale, int margin, int threads, int extra_polys, bool enable_post, bool smooth_tex,
                       uint32_t swap_arg = 0) {
    gpu3d_set_scale(scale);
    gpu3d_set_widescreen(margin);
    gpu3d_set_smooth_textures(smooth_tex);
    gpu3d_set_threads(threads);
    setup_3d_registers(enable_post);
    setup_2d_engine_a_3d();
    submit_complex_scene(extra_polys, swap_arg);
    gpu3d_frame_start();

    // Also run all 192 scanlines + VBlank through gpu2d to verify composed output & 3D mask byte.
    for (uint32_t y = 0; y < kScreenHeight; y++) gpu_render_line(y);
    gpu_vblank();

    Snapshot s;
    s.active_threads = gpu3d_active_threads();
    const int w = (kScreenWidth + 2 * margin) * scale;
    const int h = kScreenHeight * scale;
    s.hi_color.resize(size_t(w) * h);
    s.hi_alpha.resize(size_t(w) * h);
    s.hi_sprite.resize(size_t(w) * h);
    s.depth.resize(size_t(w) * h);
    for (int y = 0; y < h; y++) {
        std::memcpy(s.hi_color.data() + size_t(y) * w, gpu3d_hi_row_color(y), size_t(w) * sizeof(uint16_t));
        std::memcpy(s.hi_alpha.data() + size_t(y) * w, gpu3d_hi_row_alpha(y), size_t(w));
        const uint8_t* sp = gpu3d_hi_row_sprite(y);
        if (sp) std::memcpy(s.hi_sprite.data() + size_t(y) * w, sp, size_t(w));
        const uint32_t* dr = gpu3d_depth_row(y);
        if (dr) std::memcpy(s.depth.data() + size_t(y) * w, dr, size_t(w) * sizeof(uint32_t));
    }
    s.native_color.resize(size_t(kScreenWidth) * kScreenHeight);
    s.native_alpha.resize(size_t(kScreenWidth) * kScreenHeight);
    s.native_sprite.resize(size_t(kScreenWidth) * kScreenHeight);
    for (int y = 0; y < kScreenHeight; y++) {
        std::memcpy(s.native_color.data() + size_t(y) * kScreenWidth, gpu3d_line_color(y),
                    size_t(kScreenWidth) * sizeof(uint16_t));
        std::memcpy(s.native_alpha.data() + size_t(y) * kScreenWidth, gpu3d_line_alpha(y), size_t(kScreenWidth));
        const uint8_t* sp = gpu3d_line_sprite(y);
        if (sp) std::memcpy(s.native_sprite.data() + size_t(y) * kScreenWidth, sp, size_t(kScreenWidth));
    }
    s.presented_top = g_presented.top;
    return s;
}

uint64_t fnv1a_bytes(const void* data, size_t bytes, uint64_t h = 0xCBF29CE484222325ull) {
    const auto* p = static_cast<const uint8_t*>(data);
    for (size_t i = 0; i < bytes; i++) h = (h ^ p[i]) * 0x100000001B3ull;
    return h;
}

uint64_t snapshot_hash(const Snapshot& s) {
    uint64_t h = 0xCBF29CE484222325ull;
    h = fnv1a_bytes(s.hi_color.data(), s.hi_color.size() * sizeof(uint16_t), h);
    h = fnv1a_bytes(s.hi_alpha.data(), s.hi_alpha.size(), h);
    h = fnv1a_bytes(s.hi_sprite.data(), s.hi_sprite.size(), h);
    h = fnv1a_bytes(s.depth.data(), s.depth.size() * sizeof(uint32_t), h);
    h = fnv1a_bytes(s.native_color.data(), s.native_color.size() * sizeof(uint16_t), h);
    h = fnv1a_bytes(s.native_alpha.data(), s.native_alpha.size(), h);
    h = fnv1a_bytes(s.native_sprite.data(), s.native_sprite.size(), h);
    h = fnv1a_bytes(s.presented_top.data(), s.presented_top.size() * sizeof(uint32_t), h);
    return h;
}

void compare_snapshots(const Snapshot& a, const Snapshot& b, const char* label) {
    char msg[192];
    std::snprintf(msg, sizeof msg, "%s: hi_color bit-for-bit identical", label);
    expect(a.hi_color == b.hi_color, msg);
    std::snprintf(msg, sizeof msg, "%s: hi_alpha bit-for-bit identical", label);
    expect(a.hi_alpha == b.hi_alpha, msg);
    std::snprintf(msg, sizeof msg, "%s: hi_sprite bit-for-bit identical", label);
    expect(a.hi_sprite == b.hi_sprite, msg);
    std::snprintf(msg, sizeof msg, "%s: depth buffer bit-for-bit identical", label);
    expect(a.depth == b.depth, msg);
    std::snprintf(msg, sizeof msg, "%s: native_color bit-for-bit identical", label);
    expect(a.native_color == b.native_color, msg);
    std::snprintf(msg, sizeof msg, "%s: native_alpha bit-for-bit identical", label);
    expect(a.native_alpha == b.native_alpha, msg);
    std::snprintf(msg, sizeof msg, "%s: native_sprite bit-for-bit identical", label);
    expect(a.native_sprite == b.native_sprite, msg);
    std::snprintf(msg, sizeof msg, "%s: presented ARGB8888 + 3D mask bit-for-bit identical", label);
    expect(a.presented_top == b.presented_top, msg);
}

void test_bit_identical_modes() {
    struct Case {
        const char* name;
        int scale;
        int margin;
        bool post;
        bool smooth;
        uint32_t swap_arg;
    };
    const Case cases[] = {
        {"1x_4_3_post", 1, 0, true, false, 0},
        {"2x_4_3_post_smooth", 2, 0, true, true, 0},
        {"2x_16_10_post", 2, kWide1610Margin, true, false, 0},
        {"2x_16_9_nopost", 2, kWideMargin, false, true, 0},
        {"4x_4_3_post_wbuf", 4, 0, true, false, 2},  // W-buffer + edge/AA/fog
        {"4x_16_9_post_smooth", 4, kWideMargin, true, true, 0},
        {"4x_16_10_nopost", 4, kWide1610Margin, false, false, 0},
    };
    for (const Case& c : cases) {
        const Snapshot s1 = capture_scene(c.scale, c.margin, 1, c.scale == 1 ? 96 : 24, c.post, c.smooth, c.swap_arg);
        const Snapshot s4 = capture_scene(c.scale, c.margin, 4, c.scale == 1 ? 96 : 24, c.post, c.smooth, c.swap_arg);
        const Snapshot s3 = capture_scene(c.scale, c.margin, 3, c.scale == 1 ? 96 : 24, c.post, c.smooth, c.swap_arg);
        compare_snapshots(s1, s4, c.name);
        compare_snapshots(s1, s3, c.name);
        if (c.scale == 1) {
            const char* share = std::getenv("NTR_3D_SHARE_SMALL");
            expect(s1.active_threads == 1, "threads=1 runs single-threaded");
            expect(s4.active_threads == (share && share[0] == '1' ? 3 : 1), "a light picture at scale 1 is shared only when asked, between 3 threads");
        } else {
            expect(s1.active_threads == 1, "threads=1 runs single-threaded");
            expect(s4.active_threads == 4, "scale >= 2 with >= 16 polys uses 4 bands");
            expect(s3.active_threads == 3, "scale >= 2 with >= 16 polys uses 3 bands");
        }
    }
    {  // At scale 1, a picture covered several times over is shared by itself, unless told not to.
        const char* share = std::getenv("NTR_3D_SHARE_SMALL");
        const Snapshot alone = capture_scene(1, 0, 1, 700, true, false), shared = capture_scene(1, 0, 4, 700, true, false);
        compare_snapshots(alone, shared, "1x_heavy");
        expect(alone.active_threads == 1, "threads=1 runs single-threaded");
        expect(shared.active_threads == (share && share[0] == '0' ? 1 : 3), "a heavy picture at scale 1 is shared between 3 threads");
    }
    // Threshold check: < 16 polygons stays single-threaded even at 4x with threads=4.
    gpu3d_set_scale(4);
    gpu3d_set_widescreen(0);
    gpu3d_set_threads(4);
    setup_3d_registers(false);
    set_identity_matrices();
    gx_cmd(0x2A, 0);
    gx_cmd(0x29, 0x000010C0u | (31u << 16) | (1u << 24));
    for (int i = 0; i < 6; i++) {
        gx_cmd(0x40, 0);
        color555(0x03E0u);
        vtx16(-1000, -1000, 0);
        vtx16(1000, -1000, 0);
        vtx16(0, 1000, 0);
        gx_cmd(0x41);
    }
    gx_cmd(0x50, 0);
    gpu3d_frame_start();
    expect(gpu3d_active_threads() == 1, "small polygon count (< 16) stays single-threaded at 4x");
}

void test_sprite_mask_1x_and_hires() {
    // R-06: 3D sprites must be excluded from the 3D post-process alpha mask (0x00) at 1x AND 2x,
    // while normal 3D polygons keep alpha 0xFF.
    for (int scale : {1, 2}) {
        const Snapshot s = capture_scene(scale, 0, 4, 0, false, false, 0);
        const int w = kScreenWidth * scale;
        // Center pixel (128, 96) lies inside the 32x32 3D sprite quad (not a transparent hole).
        const int sx = 124 * scale + scale / 2;
        const int sy = 92 * scale + scale / 2;
        const uint32_t sprite_px = s.presented_top[size_t(sy) * w + sx];
        expect((sprite_px >> 24) == 0x00u, scale == 1 ? "R-06: 3D sprite pixel has alpha 0 at 1x"
                                                      : "R-06: 3D sprite pixel has alpha 0 at 2x");
        expect(s.native_sprite[92 * kScreenWidth + 124] == 1, "R-06: native sprite flag set for 3D sprite");
        // Corner pixel (20, 20) lies on a perspective background triangle (not a 3D sprite).
        const int bx = 20 * scale + scale / 2;
        const int by = 20 * scale + scale / 2;
        const uint32_t bg_px = s.presented_top[size_t(by) * w + bx];
        expect((bg_px >> 24) == 0xFFu, scale == 1 ? "R-06: perspective 3D pixel has alpha 0xFF at 1x"
                                                  : "R-06: perspective 3D pixel has alpha 0xFF at 2x");
    }
}

// [video] filter = redrawn: the polygon drawn like a sprite gets its outlines drawn again, nothing else changes.
void test_redrawn_sprite() {
    const Snapshot plain = capture_scene(4, 0, 4, 24, false, false);
    gpu3d_set_redraw(true);
    const Snapshot one = capture_scene(4, 0, 1, 24, false, false);
    const Snapshot four = capture_scene(4, 0, 4, 24, false, false);
    gpu3d_set_redraw(false);
    const Snapshot after = capture_scene(4, 0, 4, 24, false, false);
    expect(one.hi_color == four.hi_color, "redrawn: the same picture with 1 and 4 threads");
    expect(plain.hi_color == after.hi_color, "redrawn: off again, the picture is the game's");
    size_t inside = 0, outside = 0;
    for (size_t i = 0; i < plain.hi_color.size(); i++) {
        if (plain.hi_color[i] == four.hi_color[i]) continue;
        const size_t x = i % (kScreenWidth * 4) / 4, y = i / (kScreenWidth * 4) / 4;
        (x >= 112 && x < 144 && y >= 80 && y < 112 ? inside : outside)++;
    }
    expect(inside > 0, "redrawn: the sprite's outlines are drawn again");
    gpu3d_set_redraw(true);
    gpu3d_set_redraw_scenery(true);
    const Snapshot all = capture_scene(4, 0, 4, 24, false, false);
    gpu3d_set_redraw_scenery(false);
    const Snapshot sprites = capture_scene(4, 0, 4, 24, false, false);
    gpu3d_set_redraw(false);
    expect(all.hi_color != four.hi_color, "redrawn: the scenery's textures too when asked");
    expect(sprites.hi_color == four.hi_color, "redrawn: the sprites alone again");
    expect(outside == 0, "redrawn: the other polygons do not change");
}

// The narrow end of a triangle stays inside its sides, next to another one of its model (one ID): a hospital's sign had
// spikes. Between two models it still fills the far half of the edge's pixels.
void test_no_spike_inside_a_model() {
    const auto beyond = [](uint32_t other) {
        gpu3d_set_scale(4);
        gpu3d_set_widescreen(0);
        gpu3d_set_threads(1);
        setup_3d_registers(false);
        write_io16(0x60, 0x0010u);  // anti-aliasing alone
        set_identity_matrices();
        gx_cmd(0x2A, 0);
        gx_cmd(0x29, 0x000000C0u | (31u << 16) | (other << 24));
        gx_cmd(0x40, 0);
        color555(0x7C00u);  // blue, below the diagonal
        vtx16(-2048, -2048, 0), vtx16(2048, -2048, 0), vtx16(2048, 2048, 0);
        gx_cmd(0x41);
        gx_cmd(0x29, 0x000000C0u | (31u << 16) | (8u << 24));
        gx_cmd(0x40, 0);
        color555(0x001Fu);  // red, narrow, above it
        vtx16(-2048, -2048, 0), vtx16(2048, 2048, 0), vtx16(-2048, -1600, 0);
        gx_cmd(0x41);
        gx_cmd(0x50, 0);
        gpu3d_frame_start();
        int red = 0;
        for (int y = 48 * 4; y < 144 * 4; y++) {
            for (int x = 64 * 4; x < 192 * 4; x++) {  // the diagonal goes from (64, 144) to (192, 48)
                const bool below = (float(x) + 0.5f - 256) * 96 + (float(y) + 0.5f - 576) * 128 > 1;
                red += below && (gpu3d_hi_row_color(y)[x] & 31) > 0;
            }
        }
        return red;
    };
    expect(beyond(8) == 0, "a side inside a model: nothing beyond it");
    expect(beyond(16) > 0, "a side between two models: its pixels are filled");
}

void test_w_buffer_depth_equal_tolerance() {
    // R-24: W-buffer DEPTH_TEST_EQUAL tolerance is +/-0xFF (not 0x200).
    // Render base opaque quad at w = 0x1000 (depth 4096), then a second quad with DEPTH_TEST_EQUAL
    // at w = 0x1180 (delta = 0x180 = 384: > 0xFF, <= 0x200). It must FAIL in W-buffer mode!
    gpu3d_set_scale(1);
    gpu3d_set_widescreen(0);
    gpu3d_set_threads(1);
    setup_3d_registers(false);
    set_identity_matrices();
    gx_cmd(0x2A, 0);
    // Base red quad at w = 0x1000 (proj = identity -> clip w = 0x1000).
    gx_cmd(0x29, 0x000010C0u | (31u << 16) | (1u << 24));
    gx_cmd(0x40, 1);
    color555(0x001Fu);  // red
    vtx16(-2000, 2000, 0);
    vtx16(2000, 2000, 0);
    vtx16(2000, -2000, 0);
    vtx16(-2000, -2000, 0);
    gx_cmd(0x41);

    // Load projection matrix scaling w to 0x1180 (m[15] = 0x1180, m[0] = m[5] = 0x1180 so NDC x,y stay same).
    gx_cmd(0x10, 0);  // PROJ
    uint32_t proj_m[16] = {};
    proj_m[0] = proj_m[5] = proj_m[10] = proj_m[15] = 0x1180u;
    for (uint32_t w : proj_m) gpu3d_write(0x04000400u + 0x16u * 4u, w);

    // Green quad with DEPTH_TEST_EQUAL (bit 14 = 0x4000).
    gx_cmd(0x29, 0x000050C0u | (31u << 16) | (2u << 24));
    gx_cmd(0x40, 1);
    color555(0x03E0u);  // green
    vtx16(-2000, 2000, 0);
    vtx16(2000, 2000, 0);
    vtx16(2000, -2000, 0);
    vtx16(-2000, -2000, 0);
    gx_cmd(0x41);

    gx_cmd(0x50, 2u);  // W-buffer
    gpu3d_frame_start();
    const uint16_t center = gpu3d_line_color(96)[128];
    expect(center == 0x001Fu, "R-24: W-buffer DEPTH_TEST_EQUAL rejects delta 0x180 (> 0xFF)");
}

void test_engine_b_bit22_and_savestate_big_lines() {
    // R-22: Engine B 1D bitmap sprite ignores DISPCNT bit 22 (always 128-byte tile stride, not 256).
    auto& vram = memory().vram;
    const size_t bobj_base = 0x40000;
    std::memset(vram.data() + bobj_base, 0, 0x4000);
    // Tile 1 at 128-byte stride = offset 128 -> red (0x801F); at 256-byte stride = offset 256 -> blue (0xFC00).
    for (int i = 0; i < 64; i++) {
        const size_t o128 = bobj_base + 128 + size_t(i) * 2;
        vram[o128] = uint8_t(0x801Fu);
        vram[o128 + 1] = uint8_t(0x801Fu >> 8);
        const size_t o256 = bobj_base + 256 + size_t(i) * 2;
        vram[o256] = uint8_t(0xFC00u);
        vram[o256 + 1] = uint8_t(0xFC00u >> 8);
    }
    // Engine B OAM at offset 0x400: 8x8 bitmap sprite (kind=3) at (0,0), tile=1, alpha=15.
    std::fill(memory().oam.begin(), memory().oam.end(), 0);
    uint8_t* oam_b = memory().oam.data() + 0x400;
    const uint16_t attr0 = (3u << 10);       // y=0, kind=bitmap(3), shape=square(0)
    const uint16_t attr1 = 0u;               // x=0, size=8x8
    const uint16_t attr2 = (15u << 12) | 1u; // alpha=15, tile=1
    oam_b[0] = uint8_t(attr0); oam_b[1] = uint8_t(attr0 >> 8);
    oam_b[2] = uint8_t(attr1); oam_b[3] = uint8_t(attr1 >> 8);
    oam_b[4] = uint8_t(attr2); oam_b[5] = uint8_t(attr2 >> 8);
    // Engine B DISPCNT: normal display (bit 16), OBJ on (bit 12), 1D bitmap (bit 6), bit 22 SET!
    write_io32(0x304, 0x820Fu);
    write_io32(0x1000, (1u << 16) | (1u << 12) | (1u << 6) | (1u << 22));
    write_io16(0x106C, 0);  // MASTER_BRIGHT off
    gpu3d_set_scale(1);
    gpu3d_set_widescreen(0);
    gpu_render_line(0);
    gpu_vblank();
    const uint32_t px = g_presented.bottom[0] & 0xFFFFFFu;
    expect(px == 0xFF0000u, "R-22: Engine B 1D bitmap sprite uses 128-byte tile stride ignoring bit 22");

    // R-15: Saving a native frame (big_frame == false) and loading it over a 2x state must clear
    // stale big_lines and restore native presentation cleanly.
    std::vector<uint8_t> native_state;
    {
        StateIo save_io(native_state, false);
        gpu2d_state(save_io);
        gpu3d_state(save_io);
        expect(save_io.ok(), "R-15: save native gpu2d/gpu3d state succeeds");
    }
    // Render a 2x frame so e.big_lines is populated.
    (void)capture_scene(2, 0, 1, 0, false, false, 0);
    // Load native_state back and verify subsequent native vblank runs cleanly without stale lines.
    {
        StateIo load_io(native_state, true);
        gpu2d_state(load_io);
        gpu3d_state(load_io);
        expect(load_io.ok(), "R-15: load native gpu2d/gpu3d state over 2x succeeds");
    }
    gpu3d_set_scale(1);
    gpu3d_set_widescreen(0);
    gpu_render_line(0);
    gpu_vblank();
    expect(g_presented.top_scale == 1, "R-15: native presentation cleanly restored after load");
}

// The pause menu's preview (display_preview.h): the frame the window has, drawn again with other settings
// while the game stands still, is the one the game would have drawn with them; going back gives the first one
// again, and the game goes on as if the menu had not been opened.
struct Look {
    int scale;
    bool smooth, redraw;
};
Look g_from, g_to;
PresentedFrame g_again, g_back;
bool g_again_ok = false;

void apply_look(const Look& k) {
    gpu3d_set_scale(k.scale);
    gpu3d_set_smooth_textures(k.smooth);
    gpu2d_set_redraw(k.redraw);
}

PresentedFrame scene_frame(int margin) {
    gpu3d_set_widescreen(margin);
    setup_3d_registers(true);
    setup_2d_engine_a_3d();
    submit_complex_scene(24);
    gpu3d_frame_start();
    for (uint32_t y = 0; y < kScreenHeight; y++) gpu_render_line(y);
    gpu_vblank();
    return g_presented;
}

bool same_frame(const PresentedFrame& a, const PresentedFrame& b) {
    return a.top_scale == b.top_scale && a.top_margin == b.top_margin && a.top == b.top && a.bottom_scale == b.bottom_scale &&
           a.bottom_margin == b.bottom_margin && a.bottom == b.bottom;
}

void preview_in_the_menu() {
    g_while_presenting = nullptr;  // `show` below is host_present
    const PresentedFrame window = g_presented;
    g_again_ok = gpu2d_frame_kept() && gpu2d_shows_3d() && gpu2d_3d_on_top();
    apply_look(g_to);
    g_again_ok = g_again_ok && gpu3d_draw_again() && gpu2d_show_again(host_present);
    g_again = g_presented;
    apply_look(g_from);
    g_again_ok = g_again_ok && gpu3d_draw_again() && gpu2d_show_again(host_present);
    g_back = g_presented;
    g_presented = window;
}

void test_preview_draws_the_frame_again() {
    gpu3d_set_threads(4);
    expect(!gpu2d_frame_kept() && !gpu2d_show_again(host_present), "preview: nothing kept, nothing shown");
    const Look looks[] = {{1, false, false}, {2, false, false}, {2, true, false}, {4, false, false}, {1, false, true}, {2, true, true}};
    // The second round: in widescreen, with the pictures in between of Smooth 3D (nothing moves here).
    for (const int margin : {0, kWideMargin}) {
        gpu3d_set_interpolate(margin > 0);
        for (const Look& from : looks) {
            if (margin && &from != &looks[1] && &from != &looks[5]) continue;
            for (const Look& to : looks) {
                char what[160];
                std::snprintf(what, sizeof what, "preview: margin %d, x%d%s%s to x%d%s%s", margin, from.scale, from.smooth ? " smooth" : "",
                              from.redraw ? " redrawn" : "", to.scale, to.smooth ? " smooth" : "", to.redraw ? " redrawn" : "");
                apply_look(to);
                const PresentedFrame wanted = scene_frame(margin);
                apply_look(from);
                const PresentedFrame first = scene_frame(margin);
                g_from = from, g_to = to;
                gpu2d_keep_frame(true);
                g_while_presenting = preview_in_the_menu;
                const PresentedFrame window = scene_frame(margin);
                gpu2d_keep_frame(false);
                const PresentedFrame next = scene_frame(margin);
                const std::string name = what;
                expect(same_frame(first, window), (name + ": the frame is the same while it is kept").c_str());
                expect(g_again_ok, (name + ": drawn again").c_str());
                expect(&from == &to || !same_frame(wanted, first), (name + ": the setting changes the picture").c_str());
                expect(same_frame(wanted, g_again), (name + ": as the game would draw it").c_str());
                expect(same_frame(first, g_back), (name + ": and back").c_str());
                expect(same_frame(first, next), (name + ": the game goes on").c_str());
            }
        }
    }
    apply_look({1, false, false});
    gpu3d_set_interpolate(false);
    gpu3d_set_widescreen(0);
}

void benchmark_4x() {
    // Benchmark 1-thread vs 4-thread rasterization at 4x (1024x768) with ~280 polygons + post-processing.
    constexpr int kPolys = 256;
    constexpr int kWarmup = 2;
    constexpr int kIters = 10;

    auto measure = [&](int threads) -> double {
        gpu3d_set_scale(4);
        gpu3d_set_widescreen(0);
        gpu3d_set_smooth_textures(false);
        gpu3d_set_threads(threads);
        setup_3d_registers(true);
        for (int i = 0; i < kWarmup; i++) {
            submit_complex_scene(kPolys, 0);
            gpu3d_frame_start();
        }
        double total_ms = 0.0;
        for (int i = 0; i < kIters; i++) {
            submit_complex_scene(kPolys, 0);
            const auto t0 = std::chrono::steady_clock::now();
            gpu3d_frame_start();
            const auto t1 = std::chrono::steady_clock::now();
            total_ms += std::chrono::duration<double, std::milli>(t1 - t0).count();
        }
        return total_ms / double(kIters);
    };

    const double ms_1t = measure(1);
    const double ms_4t = measure(4);
    const double speedup = ms_4t > 0.0 ? ms_1t / ms_4t : 0.0;
    std::printf("bench 4x (1024x768, ~280 polys): 1T=%.2f ms/frame  4T=%.2f ms/frame  speedup=%.2fx\n", ms_1t, ms_4t,
                speedup);
}

void test_vram_mutation_bit_identical() {
    // R-31: verify bit-for-bit identity both on unchanged VRAM (cache hits) and after VRAM
    // mutation between frames (generation bump invalidates cache cleanly).
    gpu3d_invalidate_textures();
    const auto st0 = gpu3d_tex_cache_stats();
    const Snapshot cold = capture_scene(2, kWideMargin, 1, 24, true, false, 0);
    const auto st1 = gpu3d_tex_cache_stats();
    expect(st1.misses > st0.misses, "R-31 mt: cold frame decodes texture into cache");

    const Snapshot cached_1t = capture_scene(2, kWideMargin, 1, 24, true, false, 0);
    const Snapshot cached_4t = capture_scene(2, kWideMargin, 4, 24, true, false, 0);
    const auto st2 = gpu3d_tex_cache_stats();
    expect(st2.hits > st1.hits && st2.misses == st1.misses,
           "R-31 mt: unchanged VRAM reuses cached texture without re-decoding");
    compare_snapshots(cold, cached_1t, "R-31_unchanged_1t");
    compare_snapshots(cold, cached_4t, "R-31_unchanged_4t");

    // Mutate Texture VRAM in-place and bump its generation (as vram_remap() does).
    auto& vram = memory().vram;
    std::vector<uint8_t> saved(vram.begin(), vram.begin() + 32 * 32 * 2);
    for (int y = 0; y < 32; y++) {
        for (int x = 0; x < 32; x++) {
            const uint16_t c = uint16_t(0x8000u | ((31 - x) & 31) | (((y ^ 15) & 31) << 5) | (28u << 10));
            const size_t off = size_t(y * 32 + x) * 2;
            vram[off] = uint8_t(c);
            vram[off + 1] = uint8_t(c >> 8);
        }
    }
    g_test_vram[int(VramArea::Texture)].generation++;
    const Snapshot mut_4t = capture_scene(2, kWideMargin, 4, 24, true, false, 0);
    const auto st3 = gpu3d_tex_cache_stats();
    expect(st3.misses > st2.misses, "R-31 mt: mutated VRAM generation triggers cache invalidation");
    expect(mut_4t.hi_color != cold.hi_color, "R-31 mt: mutated VRAM visibly changes rendered pixels");

    gpu3d_invalidate_textures();
    const Snapshot fresh_1t = capture_scene(2, kWideMargin, 1, 24, true, false, 0);
    compare_snapshots(fresh_1t, mut_4t, "R-31_mutated_4t_vs_fresh_1t");

    // Restore original texture for benchmark_4x().
    std::copy(saved.begin(), saved.end(), vram.begin());
    g_test_vram[int(VramArea::Texture)].generation++;
}

// The same scene twice, then with one thing changed at a time: the hash of each picture (NTR_KEEP_3D).
int still_pictures() {
    uint64_t last = 0;
    const auto show = [&](const char* what, bool changed, int margin = 0) {
        setup_2d_engine_a_3d();
        submit_complex_scene(24, 0);
        gpu3d_frame_start();
        const int w = kScreenWidth + 2 * margin;
        uint64_t hash = 0xCBF29CE484222325ull;
        for (int y = 0; y < kScreenHeight; y++) {
            hash = fnv1a_bytes(gpu3d_hi_row_color(y), size_t(w) * sizeof(uint16_t), hash);
            hash = fnv1a_bytes(gpu3d_hi_row_alpha(y), size_t(w), hash);
            hash = fnv1a_bytes(gpu3d_hi_row_sprite(y), size_t(w), hash);
            hash = fnv1a_bytes(gpu3d_depth_row(y), size_t(w) * sizeof(uint32_t), hash);
            hash = fnv1a_bytes(gpu3d_line_color(y), size_t(kScreenWidth) * sizeof(uint16_t), hash);
            hash = fnv1a_bytes(gpu3d_line_alpha(y), size_t(kScreenWidth), hash);
        }
        std::printf("%s %016llx\n", what, (unsigned long long)hash);
        expect((hash != last) == changed, what);
        last = hash;
    };
    gpu3d_set_scale(1);
    gpu3d_set_widescreen(0);
    gpu3d_set_smooth_textures(false);
    gpu3d_set_threads(1);
    setup_3d_registers(true);
    show("first", true);
    show("again", false);
    const struct { const char* what; uint32_t at, count; uint16_t value; } registers[] = {
        {"clear color", 0x350, 1, 0x7C01}, {"clear depth", 0x354, 1, 0x3000}, {"edge colors", 0x330, 8, 0x03FF},
        {"fog color", 0x358, 1, 0x001F},   {"fog offset", 0x35C, 1, 0x0000},  {"fog table", 0x360, 16, 0x1010},
        {"toon table", 0x380, 32, 0x7FFF}, {"display", 0x60, 1, 0x000D}};
    for (const auto& r : registers) {
        for (uint32_t i = 0; i < r.count; i++) write_io16(r.at + i * 2, r.value);
        show(r.what, true);
        show("again", false);
    }
    memory().vram[32 * 8 * 2 + 20] ^= 31;  // a texel
    g_test_vram[int(VramArea::Texture)].generation++;
    show("texture", true);
    g_test_vram[int(VramArea::Texture)].generation++;  // written elsewhere
    show("again", false);
    gpu3d_set_widescreen(kWideMargin);
    show("wide", true, kWideMargin);
    show("again", false, kWideMargin);
    gpu3d_set_scale(2);
    gpu3d_set_widescreen(0);
    submit_complex_scene(24, 0);
    gpu3d_frame_start();
    gpu3d_set_scale(1);
    show("back from twice the size", true);
    show("again", false);
    std::fprintf(stderr, "kept %llu\n", (unsigned long long)gpu3d_pictures_kept());
    return g_failures != 0;
}

}  // namespace

int main(int argc, char** argv) {
    setup_test_vram();
    gpu_init();
    gpu3d_init();

    // Optional --hash mode for cross-process NTR_3D_THREADS verification.
    if (argc > 1 && std::strcmp(argv[1], "--hash") == 0) {
        // threads = 0 -> honors NTR_3D_THREADS env var (or auto clamp(hw, 1, 4)).
        const Snapshot s = capture_scene(4, kWideMargin, 0, 24, true, true, 0);
        uint64_t hash = snapshot_hash(s);
        // The textures' own texels, the depth by w, and the DS's size.
        for (const auto& [scale, swap_arg] : {std::pair(3, 0u), std::pair(3, 2u), std::pair(1, 0u), std::pair(1, 2u)})
            hash = hash * 0x100000001B3ull ^ snapshot_hash(capture_scene(scale, 0, 0, 24, true, false, swap_arg));
        std::printf("hash=%016llx bands=%d pool=%d\n", static_cast<unsigned long long>(hash),
                    s.active_threads, band_pool().bands());
        return 0;
    }

    if (argc > 1 && std::strcmp(argv[1], "--still") == 0) return still_pictures();

    test_bit_identical_modes();
    test_sprite_mask_1x_and_hires();
    test_redrawn_sprite();
    test_w_buffer_depth_equal_tolerance();
    test_engine_b_bit22_and_savestate_big_lines();
    test_vram_mutation_bit_identical();
    test_preview_draws_the_frame_again();
    test_no_spike_inside_a_model();
    benchmark_4x();

    if (g_failures == 0) {
        std::printf("ok\n");
        return 0;
    }
    std::printf("%d failure(s)\n", g_failures);
    return 1;
}

namespace ntr {
double field_zoom_shown() { return 1; }  // the game's own view
}
