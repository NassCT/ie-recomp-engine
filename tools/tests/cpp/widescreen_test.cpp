// Widescreen 3D geometry (BOX_TEST, frustum clipping, viewport projection, list headroom,
// per-frame margin consistency) and widescreen touch mapping / wide_touch hooks, compiled directly
// against runtime/src/gpu3d.cpp, runtime/src/wide_touch.cpp, runtime/src/pool.cpp and
// runtime/src/widescreen.h by tools/tests/test_widescreen.py.
// Prints "ok" on success, or one FAIL line per failed assertion and exits with 1.
#include <cmath>
#include <cstdarg>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <string>
#include <vector>

#include <SDL3/SDL.h>

#include "game.h"
#include "runtime.h"
#include "widescreen.h"

namespace ntr {

// --- Minimal runtime stubs for standalone gpu3d.cpp + wide_touch.cpp testing -----------------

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

bool g_test_hd_pack = false;  // a mod with a larger picture (g_mock_png) for every texture
bool mods_have_hd_textures() { return g_test_hd_pack; }
bool mods_hd_texture_exists(const std::string&) { return g_test_hd_pack; }
bool mods_hd_texture(const std::string&, std::vector<uint8_t>& png) {
    png.assign(1, 0);
    return g_test_hd_pack;
}

bool text_hd_drawing() { return false; }
bool text_hd_window() { return false; }
bool text_hd_traces() { return false; }
bool gpu2d_captures() { return false; }
bool text_hd_followed(uint32_t tag) { return text_hd_value(tag, 0.5f, 0.5f) >= 0; }
bool text_window_glyph(const TextGlyph&, WindowGlyph&) { return false; }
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

bool g_test_touch_down = false;
int g_test_touch_x = 0, g_test_touch_y = 0;
int g_test_touch_reach = 0;
bool g_test_overlay_active = true;
std::vector<std::pair<uint32_t, uint32_t>> g_sprite_calls;
struct WorldToScrStub {
    int calls = 0;
    int32_t ret = -1;
    int32_t sx = 0, sy = 0;
    bool write_outputs = true;
    uint32_t last_wx = 0, last_wy = 0, last_wz = 0;
    uint32_t last_sp = 0;
} g_wts_stub;

bool host_touch_wide(int& x, int& y) {
    widescreen_clamp_touch_wide(g_test_touch_x, g_test_touch_y, g_test_touch_reach, x, y);
    return g_test_touch_down;
}
int host_touch_reach() { return g_test_touch_reach; }

bool overlay_active_at(uint32_t overlay_id, uint32_t) { return g_test_overlay_active && overlay_id == 0; }
void call_address(Cpu& c, uint32_t target) {
    if (target == NTR_WIDE_BAG_SET_SHOWN) g_sprite_calls.push_back({c.r[0], c.r[1]});
#ifdef NTR_WIDE_WORLD_TO_SCR
    if (target == NTR_WIDE_WORLD_TO_SCR) {
        g_wts_stub.calls++;
        g_wts_stub.last_sp = c.r[13];
        g_wts_stub.last_wx = rd32(c.r[0] + 0u);
        g_wts_stub.last_wy = rd32(c.r[0] + 4u);
        g_wts_stub.last_wz = rd32(c.r[0] + 8u);
        if (g_wts_stub.write_outputs) {
            wr32(c.r[1], uint32_t(g_wts_stub.sx));
            wr32(c.r[2], uint32_t(g_wts_stub.sy));
        }
        c.r[0] = uint32_t(g_wts_stub.ret);
        c.budget -= 7;
    }
#endif
}

// Forward declarations of the HLE hooks defined in wide_touch.cpp.
void hle_wide_touch_poll(Cpu& c, GuestFn orig);
void hle_wide_bag_fit(Cpu& c, GuestFn orig);
void hle_wide_bag_set(Cpu& c, GuestFn orig);
void hle_wide_bag_get(Cpu& c, GuestFn orig);
void hle_wide_bag_draw(Cpu& c, GuestFn orig);
void hle_wide_sprite_cull(Cpu& c, GuestFn orig);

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

void map_main_ram() {
    auto& ram = memory().main_ram;
    for (uint32_t page = 0; page < (16u << 20) / 4096; page++) {
        uint8_t* at = ram.data() + (page % (kMainRamSize / 4096)) * 4096;
        g_read_pages[(0x02000000u >> 12) + page] = at;
        g_write_pages[(0x02000000u >> 12) + page] = at;
    }
}

// Writes one GX command and its arguments through the command port (0x04000400 + id * 4).
void gx_cmd(uint32_t id) { gpu3d_write(0x04000400u + id * 4u, 0); }
void gx_cmd(uint32_t id, uint32_t a0) { gpu3d_write(0x04000400u + id * 4u, a0); }
void gx_cmd(uint32_t id, uint32_t a0, uint32_t a1) {
    gpu3d_write(0x04000400u + id * 4u, a0);
    gpu3d_write(0x04000400u + id * 4u, a1);
}
void gx_cmd(uint32_t id, uint32_t a0, uint32_t a1, uint32_t a2) {
    gpu3d_write(0x04000400u + id * 4u, a0);
    gpu3d_write(0x04000400u + id * 4u, a1);
    gpu3d_write(0x04000400u + id * 4u, a2);
}

void gx_load_mtx44(const int32_t m[16]) {
    for (int i = 0; i < 16; i++) gpu3d_write(0x04000400u + 0x16u * 4u, uint32_t(m[i]));
}

void gx_viewport(int x1, int y1, int x2, int y2) {
    gx_cmd(0x60, uint32_t(x1 & 0xFF) | (uint32_t(y1 & 0xFF) << 8) | (uint32_t(x2 & 0xFF) << 16) |
                     (uint32_t(y2 & 0xFF) << 24));
}

uint32_t pack16(int16_t lo, int16_t hi) { return uint32_t(uint16_t(lo)) | (uint32_t(uint16_t(hi)) << 16); }

// Runs GX BOX_TEST (0x70) with 4.12 fixed-point origin (x, y, z) and extents (dx, dy, dz).
bool run_box_test(int16_t x, int16_t y, int16_t z, int16_t dx, int16_t dy, int16_t dz) {
    gx_cmd(0x70, pack16(x, y), pack16(z, dx), pack16(dy, dz));
    return (gpu3d_read(0x04000600, 0) & 2u) != 0;
}

// Fixed-point 4.12 helper.
int16_t fx16(double v) { return int16_t(std::llround(v * 4096.0)); }

// Sets an IE2-like 4:3 perspective projection matrix (m[0] = 8920, m[5] = 11892, m[11] = -4096)
// and identity model matrix. For a point at z = -2.0 (w = +2.0), clip x = (8920/4096) * world_x,
// so NDC x = clip_x / w = (8920 / 8192) * world_x ~= 1.08887 * world_x.
void load_perspective_camera() {
    static constexpr int32_t kProj[16] = {
        8920, 0,     0,     0,      //
        0,    11892, 0,     0,      //
        0,    0,     -4178, -4096,  //
        0,    0,     -820,  0,      //
    };
    gx_cmd(0x10, 0);  // MTX_MODE = PROJECTION
    gx_load_mtx44(kProj);
    gx_cmd(0x10, 1);  // MTX_MODE = POSITION
    gx_cmd(0x15);     // MTX_IDENTITY
}

void load_identity_camera() {
    gx_cmd(0x10, 0);
    gx_cmd(0x15);
    gx_cmd(0x10, 1);
    gx_cmd(0x15);
}

// Submits a front-and-back-facing opaque red triangle at z = 0 in clip space (identity camera).
void emit_ndc_triangle(double x0, double y0, double x1, double y1, double x2, double y2) {
    gx_cmd(0x29, 0x001F00C0u);  // POLYGON_ATTR: opaque alpha 31 (bits 16-20), front + back faces enabled
    gx_cmd(0x2A, 0);            // TEXIMAGE_PARAM: untextured
    gx_cmd(0x20, 0x001Fu);      // COLOR: red (31, 0, 0)
    gx_cmd(0x40, 0);            // BEGIN_VTXS: separate triangles
    gx_cmd(0x23, pack16(fx16(x0), fx16(y0)), pack16(0, 0));
    gx_cmd(0x23, pack16(fx16(x1), fx16(y1)), pack16(0, 0));
    gx_cmd(0x23, pack16(fx16(x2), fx16(y2)), pack16(0, 0));
    gx_cmd(0x41);               // END_VTXS
}

void test_gx_box_test_widescreen() {
    gpu3d_init();
    gx_viewport(0, 0, 255, 191);
    load_identity_camera();

    // 1. Identity camera (w = 1.0): exact NDC boundaries.
    // 4:3 reach = 1.0; 16:10 reach = 308/256 = 1.203125; 16:9 reach = 340/256 = 1.328125;
    // 21:9 reach = 448/256 = 1.75.

    // Inside 4:3: [-0.2, 0.2] -> visible in 4:3, 16:10, 16:9, 21:9.
    for (int m : {0, kWide1610Margin, kWideMargin, kUltrawideMargin}) {
        gpu3d_set_widescreen(m);
        expect(run_box_test(fx16(-0.2), fx16(-0.2), fx16(0.0), fx16(0.4), fx16(0.4), fx16(0.2)),
               "BOX_TEST center box visible in every aspect");
    }

    // Just outside 4:3 (inside 16:10 1.203125, 16:9, and 21:9): x in [1.05, 1.15] and [-1.15, -1.05].
    for (double x0 : {1.05, -1.15}) {
        gpu3d_set_widescreen(0);
        expect(!run_box_test(fx16(x0), fx16(-0.2), fx16(0.0), fx16(0.10), fx16(0.4), fx16(0.2)),
               "BOX_TEST 16:10 margin box rejected in 4:3");
        gpu3d_set_widescreen(kWide1610Margin);
        expect(run_box_test(fx16(x0), fx16(-0.2), fx16(0.0), fx16(0.10), fx16(0.4), fx16(0.2)),
               "BOX_TEST 16:10 margin box accepted in 16:10");
        gpu3d_set_widescreen(kWideMargin);
        expect(run_box_test(fx16(x0), fx16(-0.2), fx16(0.0), fx16(0.10), fx16(0.4), fx16(0.2)),
               "BOX_TEST 16:10 margin box accepted in 16:9");
        gpu3d_set_widescreen(kUltrawideMargin);
        expect(run_box_test(fx16(x0), fx16(-0.2), fx16(0.0), fx16(0.10), fx16(0.4), fx16(0.2)),
               "BOX_TEST 16:10 margin box accepted in 21:9");
    }

    // Outside 16:10 (1.203125) but inside 16:9 (1.328125): x in [1.24, 1.30] and [-1.30, -1.24].
    for (double x0 : {1.24, -1.30}) {
        gpu3d_set_widescreen(kWide1610Margin);
        expect(!run_box_test(fx16(x0), fx16(-0.2), fx16(0.0), fx16(0.06), fx16(0.4), fx16(0.2)),
               "BOX_TEST 16:9-only margin box rejected in 16:10");
        gpu3d_set_widescreen(kWideMargin);
        expect(run_box_test(fx16(x0), fx16(-0.2), fx16(0.0), fx16(0.06), fx16(0.4), fx16(0.2)),
               "BOX_TEST 16:9-only margin box accepted in 16:9");
    }

    // Just outside 4:3 right edge: x in [1.10, 1.25] (inside 16:9 1.328125 and 21:9 1.75).
    gpu3d_set_widescreen(0);
    expect(!run_box_test(fx16(1.10), fx16(-0.2), fx16(0.0), fx16(0.15), fx16(0.4), fx16(0.2)),
           "BOX_TEST right 16:9 margin box rejected in 4:3");
    gpu3d_set_widescreen(kWideMargin);
    expect(run_box_test(fx16(1.10), fx16(-0.2), fx16(0.0), fx16(0.15), fx16(0.4), fx16(0.2)),
           "BOX_TEST right 16:9 margin box accepted in 16:9");
    gpu3d_set_widescreen(kUltrawideMargin);
    expect(run_box_test(fx16(1.10), fx16(-0.2), fx16(0.0), fx16(0.15), fx16(0.4), fx16(0.2)),
           "BOX_TEST right 16:9 margin box accepted in 21:9");

    // Just outside 4:3 left edge: x in [-1.25, -1.10].
    gpu3d_set_widescreen(0);
    expect(!run_box_test(fx16(-1.25), fx16(-0.2), fx16(0.0), fx16(0.15), fx16(0.4), fx16(0.2)),
           "BOX_TEST left 16:9 margin box rejected in 4:3");
    gpu3d_set_widescreen(kWideMargin);
    expect(run_box_test(fx16(-1.25), fx16(-0.2), fx16(0.0), fx16(0.15), fx16(0.4), fx16(0.2)),
           "BOX_TEST left 16:9 margin box accepted in 16:9");
    gpu3d_set_widescreen(kUltrawideMargin);
    expect(run_box_test(fx16(-1.25), fx16(-0.2), fx16(0.0), fx16(0.15), fx16(0.4), fx16(0.2)),
           "BOX_TEST left 16:9 margin box accepted in 21:9");

    // Outside 16:9 (1.328125) but inside 21:9 (1.75): x in [1.45, 1.65] and [-1.65, -1.45].
    for (double x0 : {1.45, -1.65}) {
        gpu3d_set_widescreen(0);
        expect(!run_box_test(fx16(x0), fx16(-0.2), fx16(0.0), fx16(0.20), fx16(0.4), fx16(0.2)),
               "BOX_TEST 21:9-only box rejected in 4:3");
        gpu3d_set_widescreen(kWide1610Margin);
        expect(!run_box_test(fx16(x0), fx16(-0.2), fx16(0.0), fx16(0.20), fx16(0.4), fx16(0.2)),
               "BOX_TEST 21:9-only box rejected in 16:10");
        gpu3d_set_widescreen(kWideMargin);
        expect(!run_box_test(fx16(x0), fx16(-0.2), fx16(0.0), fx16(0.20), fx16(0.4), fx16(0.2)),
               "BOX_TEST 21:9-only box rejected in 16:9");
        gpu3d_set_widescreen(kUltrawideMargin);
        expect(run_box_test(fx16(x0), fx16(-0.2), fx16(0.0), fx16(0.20), fx16(0.4), fx16(0.2)),
               "BOX_TEST 21:9-only box accepted in 21:9");
    }

    // Outside 21:9 (1.75): x in [1.85, 2.00] and [-2.00, -1.85] -> rejected in all modes.
    for (double x0 : {1.85, -2.00}) {
        for (int m : {0, kWide1610Margin, kWideMargin, kUltrawideMargin}) {
            gpu3d_set_widescreen(m);
            expect(!run_box_test(fx16(x0), fx16(-0.2), fx16(0.0), fx16(0.15), fx16(0.4), fx16(0.2)),
                   "BOX_TEST box beyond 21:9 rejected in every mode");
        }
    }

    // Y and Z planes MUST NOT widen in 21:9.
    gpu3d_set_widescreen(kUltrawideMargin);
    expect(!run_box_test(fx16(0.0), fx16(1.05), fx16(0.0), fx16(0.2), fx16(0.2), fx16(0.2)),
           "BOX_TEST box above top Y plane still rejected in 21:9");
    expect(!run_box_test(fx16(0.0), fx16(-1.25), fx16(0.0), fx16(0.2), fx16(0.2), fx16(0.2)),
           "BOX_TEST box below bottom Y plane still rejected in 21:9");
    expect(!run_box_test(fx16(0.0), fx16(0.0), fx16(1.05), fx16(0.2), fx16(0.2), fx16(0.2)),
           "BOX_TEST box past far Z plane still rejected in 21:9");
    expect(!run_box_test(fx16(0.0), fx16(0.0), fx16(-1.25), fx16(0.2), fx16(0.2), fx16(0.2)),
           "BOX_TEST box before near Z plane still rejected in 21:9");

    // Sub-viewport (e.g. a 3D menu preview window) must keep strict 4:3 frustum.
    gx_viewport(16, 16, 200, 175);
    gpu3d_set_widescreen(kUltrawideMargin);
    expect(!run_box_test(fx16(1.10), fx16(-0.2), fx16(0.0), fx16(0.15), fx16(0.4), fx16(0.2)),
           "BOX_TEST on sub-viewport does not widen in 21:9");
    gx_viewport(0, 0, 255, 191);

    // 2. IE2-like perspective camera: at z = -2.0 (w = 2.0), world x = 1.05 -> NDC x ~= 1.143.
    load_perspective_camera();
    gpu3d_set_widescreen(0);
    expect(!run_box_test(fx16(1.05), fx16(-0.1), fx16(-2.1), fx16(0.15), fx16(0.2), fx16(0.2)),
           "perspective BOX_TEST side object rejected in 4:3");
    gpu3d_set_widescreen(kWideMargin);
    expect(run_box_test(fx16(1.05), fx16(-0.1), fx16(-2.1), fx16(0.15), fx16(0.2), fx16(0.2)),
           "perspective BOX_TEST side object accepted in 16:9");
    gpu3d_set_widescreen(kUltrawideMargin);
    expect(run_box_test(fx16(1.35), fx16(-0.1), fx16(-2.1), fx16(0.15), fx16(0.2), fx16(0.2)),
           "perspective BOX_TEST ultrawide side object accepted in 21:9");
    gpu3d_set_widescreen(kWideMargin);
    expect(!run_box_test(fx16(1.35), fx16(-0.1), fx16(-2.1), fx16(0.15), fx16(0.2), fx16(0.2)),
           "perspective BOX_TEST ultrawide side object rejected in 16:9");

    // 3. POS_TEST and CLIPMTX_RESULT stay 4:3 in widescreen so 2D markers stay aligned.
    gpu3d_set_widescreen(0);
    gx_cmd(0x71, pack16(fx16(1.0), fx16(0.25)), pack16(fx16(-2.0), 0));
    const uint32_t pos_x_43 = gpu3d_read(0x04000620, 0);
    const uint32_t clip_m0_43 = gpu3d_read(0x04000640, 0);
    gpu3d_set_widescreen(kUltrawideMargin);
    gx_cmd(0x71, pack16(fx16(1.0), fx16(0.25)), pack16(fx16(-2.0), 0));
    expect(gpu3d_read(0x04000620, 0) == pos_x_43, "POS_TEST result unchanged in widescreen");
    expect(gpu3d_read(0x04000640, 0) == clip_m0_43, "CLIPMTX_RESULT unchanged in widescreen");

    // 4. Negative w (behind camera) & large clip-space integers (no int64 overflow).
    const int32_t behind[8][4] = {
        {0, 0, -8192, -4096}, {0, 0, -8192, -4096}, {0, 0, -8192, -4096}, {0, 0, -8192, -4096},
        {0, 0, -8192, -4096}, {0, 0, -8192, -4096}, {0, 0, -8192, -4096}, {0, 0, -8192, -4096},
    };
    expect(!widescreen_box_in_frustum(behind, kUltrawideMargin, 0, 255),
           "box completely behind camera rejected in 21:9");

    const int32_t huge_w = 1000000000;
    const int32_t huge_x = 1200000000;  // 1.2 * w (outside 4:3, inside 16:9)
    int32_t huge_corners[8][4];
    for (int i = 0; i < 8; i++) {
        huge_corners[i][0] = huge_x;
        huge_corners[i][1] = 0;
        huge_corners[i][2] = 0;
        huge_corners[i][3] = huge_w;
    }
    expect(!widescreen_box_in_frustum(huge_corners, 0, 0, 255), "large clip coords rejected in 4:3 without overflow");
    expect(widescreen_box_in_frustum(huge_corners, kWideMargin, 0, 255),
           "large clip coords accepted in 16:9 without overflow");
}

void test_gx_widescreen_clipping_and_render() {
    gpu3d_init();
    gpu3d_set_scale(1);
    gx_viewport(0, 0, 255, 191);
    load_identity_camera();
    // Clear color = black, alpha = 0, depth = max.
    std::memset(memory().io.data(), 0, memory().io.size());
    memory().io[0x354] = 0xFF;
    memory().io[0x355] = 0x7F;

    // Triangles in left and right 16:9 margins: NDC x in [-1.25, -1.05] and [1.05, 1.25].
    // In 4:3, both are clipped away.
    gpu3d_set_widescreen(0);
    emit_ndc_triangle(-1.25, -0.5, -1.05, -0.5, -1.15, 0.5);
    emit_ndc_triangle(1.05, -0.5, 1.25, -0.5, 1.15, 0.5);
    expect((gpu3d_read(0x04000604, 0) & 0xFFFFu) == 0u, "side-margin triangles clipped away in 4:3");
    gx_cmd(0x50, 0);
    gpu3d_frame_start();

    // In 16:9, both survive clipping and render into left (x < 42) and right (x >= 298) margins
    // while leaving the 4:3 native copy completely clear.
    gpu3d_set_widescreen(kWideMargin);
    emit_ndc_triangle(-1.25, -0.5, -1.05, -0.5, -1.15, 0.5);
    emit_ndc_triangle(1.05, -0.5, 1.25, -0.5, 1.15, 0.5);
    expect((gpu3d_read(0x04000604, 0) & 0xFFFFu) == 2u, "side-margin triangles survive clipping in 16:9");
    gx_cmd(0x50, 0);
    gpu3d_frame_start();
    expect(gpu3d_margin() == kWideMargin, "rendered frame reports 16:9 margin");

    const uint16_t* mid_color = gpu3d_hi_row_color(96);
    const uint8_t* mid_alpha = gpu3d_hi_row_alpha(96);
    bool hit_left = false, hit_right = false;
    for (int x = 0; x < kWideMargin; x++) {
        if (mid_alpha[x] == 31 && mid_color[x] == 0x001Fu) hit_left = true;
    }
    for (int x = kWideMargin + kScreenWidth; x < kScreenWidth + 2 * kWideMargin; x++) {
        if (mid_alpha[x] == 31 && mid_color[x] == 0x001Fu) hit_right = true;
    }
    expect(hit_left, "left 16:9 margin triangle rendered in x < 42");
    expect(hit_right, "right 16:9 margin triangle rendered in x >= 298");

    const uint8_t* native_alpha = gpu3d_line_alpha(96);
    bool native_clean = true;
    for (int x = 0; x < kScreenWidth; x++) {
        if (native_alpha[x] != 0) native_clean = false;
    }
    expect(native_clean, "4:3 native copy untouched by side-margin triangles");

    // 21:9-only triangle (NDC x in [1.45, 1.65]): clipped in 16:9, rendered in 21:9 right margin.
    gpu3d_set_widescreen(kWideMargin);
    emit_ndc_triangle(1.45, -0.5, 1.65, -0.5, 1.55, 0.5);
    expect((gpu3d_read(0x04000604, 0) & 0xFFFFu) == 0u, "21:9-only triangle clipped in 16:9");
    gx_cmd(0x50, 0);
    gpu3d_frame_start();

    gpu3d_set_widescreen(kUltrawideMargin);
    emit_ndc_triangle(1.45, -0.5, 1.65, -0.5, 1.55, 0.5);
    expect((gpu3d_read(0x04000604, 0) & 0xFFFFu) == 1u, "21:9-only triangle kept in 21:9");
    gx_cmd(0x50, 0);
    gpu3d_frame_start();
    const uint8_t* uw_alpha = gpu3d_hi_row_alpha(96);
    bool hit_uw_right = false;
    for (int x = kUltrawideMargin + kScreenWidth + kWideMargin; x < kScreenWidth + 2 * kUltrawideMargin; x++) {
        if (uw_alpha[x] == 31) hit_uw_right = true;
    }
    expect(hit_uw_right, "21:9-only triangle rendered beyond 16:9 edge");

    // Mid-frame widescreen switch: polygons built at margin 0 must render at margin 0 (not shifted),
    // and the next frame picks up the new margin cleanly.
    gpu3d_set_widescreen(0);
    emit_ndc_triangle(-0.2, -0.5, 0.2, -0.5, 0.0, 0.5);
    gpu3d_set_widescreen(kWideMargin);  // toggled before SWAP_BUFFERS
    gx_cmd(0x50, 0);
    gpu3d_frame_start();
    expect(gpu3d_margin() == 0, "in-progress 4:3 list renders at margin 0 after mid-frame toggle");
    expect(gpu3d_line_alpha(96)[128] == 31, "centered triangle stays centered in native copy across toggle");
    emit_ndc_triangle(-0.2, -0.5, 0.2, -0.5, 0.0, 0.5);
    gx_cmd(0x50, 0);
    gpu3d_frame_start();
    expect(gpu3d_margin() == kWideMargin, "next frame picks up the new 16:9 margin");
    expect(gpu3d_line_alpha(96)[128] == 31, "centered triangle stays centered at 16:9");

    // Savestate saved in 4:3 with a frozen list pending render, then loaded while widescreen is 21:9:
    // the loaded frame still renders cleanly at 4:3 without shifting left by 96 pixels.
    gpu3d_set_widescreen(0);
    emit_ndc_triangle(-0.2, -0.5, 0.2, -0.5, 0.0, 0.5);
    gx_cmd(0x50, 0);
    gpu3d_frame_start();
    emit_ndc_triangle(-0.2, -0.5, 0.2, -0.5, 0.0, 0.5);
    gx_cmd(0x50, 0);  // render_due = true, frozen list has margin 0
    std::vector<uint8_t> saved;
    {
        StateIo saver(saved, false);
        gpu3d_state(saver);
        expect(saver.ok(), "gpu3d_state save ok");
    }
    gpu3d_set_widescreen(kUltrawideMargin);
    {
        StateIo loader(saved, true);
        gpu3d_state(loader);
        expect(loader.ok(), "gpu3d_state load ok");
    }
    gpu3d_frame_start();
    expect(gpu3d_margin() == 0, "loaded 4:3 frozen list renders at margin 0 even when 21:9 is wanted");
    expect(gpu3d_line_alpha(96)[128] == 31, "loaded 4:3 triangle stays centered in native copy");

    // Widescreen polygon headroom (>2048 polygons) with RAM_COUNT clamped to DS ceiling (2048).
    gpu3d_set_widescreen(kUltrawideMargin);
    for (int i = 0; i < 2100; i++) emit_ndc_triangle(-0.1, -0.1, 0.1, -0.1, 0.0, 0.1);
    const uint32_t ram_count = gpu3d_read(0x04000604, 0);
    expect((ram_count & 0xFFFFu) == 2048u, "RAM_COUNT polygon count clamped to DS 2048 ceiling");
    expect((ram_count >> 16) == 6144u, "RAM_COUNT vertex count clamped to DS 6144 ceiling");
    gx_cmd(0x50, 0);
    gpu3d_frame_start();
}

// A ground that goes on past both edges covers the last columns too, whatever its distance (clip w) is.
void test_gx_wide_edges_covered() {
    gpu3d_init();
    gpu3d_set_scale(1);
    gx_viewport(0, 0, 255, 191);
    for (const int margin : {kWide1610Margin, kWideMargin, kUltrawideMargin}) {
        for (const int w : {4096, 4099, 4401, 5003, 7919, 9001}) {
            gpu3d_set_widescreen(margin);
            load_identity_camera();
            gx_cmd(0x10, 0);  // the projection: w is a constant
            const int32_t m[16] = {4096, 0, 0, 0, 0, 4096, 0, 0, 0, 0, 4096, 0, 0, 0, 0, w};
            gx_load_mtx44(m);
            gx_cmd(0x10, 1);
            emit_ndc_triangle(-7.9, -7.9, 7.9, -7.9, 0.1, 7.9);
            gx_cmd(0x50, 0);
            gpu3d_frame_start();
            const uint8_t* alpha = gpu3d_hi_row_alpha(150);
            expect(alpha[0] == 31, "the first column of a widened frame is covered");
            expect(alpha[kScreenWidth + 2 * margin - 1] == 31, "the last column of a widened frame is covered");
        }
    }
    gpu3d_set_widescreen(0);
    load_identity_camera();
}

void test_wide_touch_tracker() {
    WideTouchTracker t;
    // Quick tap at 270 with 1-frame game lag and ADC right-edge rounding to 254.
    expect(t.update(true, false, 0, true, 270) == 0, "tracker buffers wide x before game_down rises");
    expect(t.update(true, true, 254, false, 270) == 270, "tracker returns buffered 270 on lagged ADC x=254");
    expect(t.update(true, false, 254, false, 270) == 0, "tracker clears once game_down ends");

    // Dragging slowly from 280 back to 254 (inside 4:3): lag expires after kMaxLagFrames so x=254 does not stick.
    expect(t.update(true, true, 254, true, 280) == 280, "tracker reports live wide x=280");
    expect(t.update(true, true, 254, true, 254) == 280, "tracker bridges lag frame 1 at border");
    expect(t.update(true, true, 254, true, 254) == 280, "tracker bridges lag frame 2 at border");
    expect(t.update(true, true, 254, true, 254) == 0, "tracker releases wide x after lag expires");

    // Left margin lag and inactive reset.
    expect(t.update(true, true, 0, true, -40) == -40, "tracker reports left margin x=-40");
    expect(t.update(true, true, 0, false, -40) == -40, "tracker bridges lift lag on left border");
    expect(t.update(false, true, 0, true, -40) == 0, "tracker resets when inactive");
}

void test_touch_mapping_and_clamping() {
    int tx = 0, ty = 0;

    // 4:3 screen in 512x384 rect at (0, 384) (stacked 2x layout).
    expect(!widescreen_map_touch(0, 384, 512, 384, 0, -1, 400, false, tx, ty),
           "4:3 press outside left edge rejected");
    expect(!widescreen_map_touch(0, 384, 512, 384, 0, 512, 400, false, tx, ty),
           "4:3 press on right edge rejected");
    expect(widescreen_map_touch(0, 384, 512, 384, 0, 196, 384 + 142, false, tx, ty) && tx == 98 && ty == 71,
           "4:3 press maps exact pixel (98, 71)");

    // 16:9 widened screen (340x192, margin 42) in 1920x1080 rect.
    expect(widescreen_map_touch(0, 0, 1920, 1080, kWideMargin, 0.0f, 0.0f, false, tx, ty) && tx == -42 && ty == 0,
           "16:9 top-left maps to (-42, 0)");
    expect(widescreen_map_touch(0, 0, 1920, 1080, kWideMargin, 1920.0f - 1e-4f, 1080.0f - 1e-4f, false, tx, ty) &&
               tx == 297 && ty == 191,
           "16:9 bottom-right near float boundary maps cleanly to (297, 191)");
    // 4:3 left edge sits at 42/340 of the rect width; right edge at 298/340.
    const float left_43 = 1920.0f * 42.0f / 340.0f;
    const float right_43 = 1920.0f * 298.0f / 340.0f;
    expect(widescreen_map_touch(0, 0, 1920, 1080, kWideMargin, left_43 - 1.0f, 540.0f, false, tx, ty) && tx == -1,
           "16:9 pixel just left of 4:3 edge maps to -1");
    expect(widescreen_map_touch(0, 0, 1920, 1080, kWideMargin, left_43 + 1.0f, 540.0f, false, tx, ty) && tx == 0,
           "16:9 pixel just inside 4:3 left edge maps to 0");
    expect(widescreen_map_touch(0, 0, 1920, 1080, kWideMargin, right_43 - 1.0f, 540.0f, false, tx, ty) && tx == 255,
           "16:9 pixel just inside 4:3 right edge maps to 255");
    expect(widescreen_map_touch(0, 0, 1920, 1080, kWideMargin, right_43 + 1.0f, 540.0f, false, tx, ty) && tx == 256,
           "16:9 pixel just right of 4:3 edge maps to 256");

    // 21:9 widened screen (448x192, margin 96) with letterbox offset.
    expect(!widescreen_map_touch(0, 100, 2560, 1097, kUltrawideMargin, 100, 50, false, tx, ty),
           "21:9 press in top letterbox bar rejected");
    expect(widescreen_map_touch(0, 100, 2560, 1097, kUltrawideMargin, -50, 50, true, tx, ty) && tx == -96 && ty == 0,
           "21:9 active drag past top-left clamps cleanly to (-96, 0)");
    expect(widescreen_map_touch(0, 100, 2560, 1097, kUltrawideMargin, 2700, 1400, true, tx, ty) && tx == 351 &&
               ty == 191,
           "21:9 active drag past bottom-right clamps cleanly to (351, 191)");
    expect(!widescreen_map_touch(0, 0, 0, 100, kWideMargin, 0, 0, true, tx, ty),
           "zero-width screen rect rejected safely");

    // Gamepad stylus float->pixel conversion uses floor (no truncation bug in negative left margin).
    expect(widescreen_stylus_pixel(-0.01f, -42, 297) == -1, "stylus -0.01 maps to column -1 (not 0)");
    expect(widescreen_stylus_pixel(-0.5f, -42, 297) == -1, "stylus -0.5 maps to column -1");
    expect(widescreen_stylus_pixel(-1.0f, -42, 297) == -1, "stylus -1.0 maps to column -1");
    expect(widescreen_stylus_pixel(-42.0f, -42, 297) == -42, "stylus -42.0 maps to column -42");
    expect(widescreen_stylus_pixel(0.0f, -42, 297) == 0, "stylus 0.0 maps to column 0");
    expect(widescreen_stylus_pixel(297.99f, -42, 297) == 297, "stylus 297.99 maps to column 297");

    // 4:3 vs wide touch clamping.
    int cx = 0, cy = 0;
    widescreen_clamp_touch_4_3(-80, 100, cx, cy);
    expect(cx == 0 && cy == 100, "4:3 clamp maps left margin touch to x=0");
    widescreen_clamp_touch_4_3(330, 40, cx, cy);
    expect(cx == 255 && cy == 40, "4:3 clamp maps right margin touch to x=255");
    widescreen_clamp_touch_wide(-80, 100, kWideMargin, cx, cy);
    expect(cx == -42 && cy == 100, "16:9 wide clamp caps left touch at -42");
    widescreen_clamp_touch_wide(330, 40, kUltrawideMargin, cx, cy);
    expect(cx == 330 && cy == 40, "21:9 wide clamp preserves x=330");
    widescreen_clamp_touch_wide(400, 40, kUltrawideMargin, cx, cy);
    expect(cx == 351 && cy == 40, "21:9 wide clamp caps right touch at 351");
}

void test_wide_touch_hooks() {
    map_main_ram();
    wide_touch_reset();
    gpu3d_set_widescreen(kUltrawideMargin);
    g_test_touch_reach = kUltrawideMargin;
    g_test_overlay_active = true;

    constexpr uint32_t kMenu = 0x02120000;
    constexpr uint32_t kSaveBase = 0x020D3B60;
    constexpr uint32_t kOutX = 0x02121000;
    constexpr uint32_t kMenuTouchCopy = 0x02121100;
    constexpr uint32_t kSentinelAddr = 0x02122000;

    static int s_seen_x = -1;
    static uint32_t s_saved_arg = 0;
    GuestFn noop = [](Cpu&) {};
    GuestFn record_point_x = [](Cpu& cpu) { s_seen_x = int16_t(rd16(cpu.r[1])); };
    GuestFn store_bag_place = [](Cpu& cpu) {
        s_saved_arg = cpu.r[1];
        wr16(cpu.r[0] + NTR_WIDE_BAG_PLACE, uint16_t(cpu.r[1]));
    };
    GuestFn load_bag_place = [](Cpu& cpu) { wr16(cpu.r[1], rd16(cpu.r[0] + NTR_WIDE_BAG_PLACE)); };

    auto set_game_tp = [](uint16_t x, uint16_t y, uint16_t down) {
        wr16(NTR_WIDE_TOUCH_DATA + 0, x);
        wr16(NTR_WIDE_TOUCH_DATA + 2, y);
        wr16(NTR_WIDE_TOUCH_DATA + 4, down);
    };

    // Place the bag in the right margin (254), mark its sprite visible and give it the bag's touch area and button.
    wr16(kMenu + NTR_WIDE_BAG_SPRITE, 0x18);
    wr16(kMenu + NTR_WIDE_BAG_SPRITE + 2, 0x400);
    wr16(kMenu + NTR_WIDE_BAG_ICON_X, 254);
    wr16(kMenu + NTR_WIDE_BAG_ICON_X + 2, 2);
    wr8(kMenu + NTR_WIDE_BAG_SPRITE + 8, 1);
    wr16(kSentinelAddr + NTR_WIDE_BAG_ICON_X, 0xBEEFu);

    // 1. Quick 1-frame tap at x=270 (center of bag at 254..285) with 1-frame ARM7->ARM9 lag
    //    and ADC-calibrated right edge game_x=254.
    Cpu c{};
    g_test_touch_down = true;
    g_test_touch_x = 270;
    g_test_touch_y = 18;
    set_game_tp(0, 0, 0);  // frame 1: game hasn't received the sample yet
    hle_wide_touch_poll(c, noop);

    g_test_touch_down = false;  // frame 2: finger lifted, game receives lagged sample (254, 18, down=1)
    set_game_tp(254, 18, 1);
    hle_wide_touch_poll(c, noop);
    s_seen_x = -1;
    c.r[0] = kMenu;
    c.r[1] = NTR_WIDE_TOUCH_DATA;
    hle_wide_bag_fit(c, record_point_x);
    expect(s_seen_x == 270, "lagged quick tap on widened bag (ADC x=254) lends wide x=270");
    expect(rd16(NTR_WIDE_TOUCH_DATA) == 254, "4:3 TPData restored after FieldMenu_OnTouch");

    // End touch cleanly.
    set_game_tp(254, 18, 0);
    hle_wide_touch_poll(c, noop);
    hle_wide_bag_fit(c, noop);

    // 2. Drag started on the field (x=128, not on bag) into the widened left/right margin:
    //    wide_touch_lend must NOT lend wide x (keeps 4:3 border so 8-bit walk math never wraps).
    g_test_touch_down = true;
    g_test_touch_x = 128;
    g_test_touch_y = 120;
    set_game_tp(128, 120, 1);
    hle_wide_touch_poll(c, noop);
    c.r[0] = kMenu;
    c.r[1] = NTR_WIDE_TOUCH_DATA;
    hle_wide_bag_fit(c, noop);

    g_test_touch_x = -60;
    set_game_tp(0, 120, 1);
    hle_wide_touch_poll(c, noop);
    s_seen_x = -999;
    hle_wide_bag_fit(c, record_point_x);
    expect(s_seen_x == 0, "field walk drag into left margin keeps DS x=0 (no 8-bit wrap)");

    g_test_touch_down = false;
    set_game_tp(0, 120, 0);
    hle_wide_touch_poll(c, noop);
    hle_wide_bag_fit(c, noop);

    // 3. Drag bag into right widened margin (x=351), lift with 4:3 copy falling back to 254:
    //    bag icon stops at 320, saved Bag_SetPlace stays 224, and lift preserves 320.
    //    Also verify the parameterized drag registers (IE2: r9/r10, IE1: r8/r9) never touch
    //    neighboring registers.
    wr16(kMenu + NTR_WIDE_BAG_ICON_X, 224);
    g_test_touch_down = true;
    g_test_touch_x = 351;
    g_test_touch_y = 20;
    set_game_tp(254, 20, 1);
    wr16(kMenuTouchCopy, 351);
    s_saved_arg = 0;
    c.r[0] = kSaveBase;
    c.r[1] = 224;
    c.r[8] = kSentinelAddr;
    c.r[9] = kSentinelAddr;
    c.r[10] = kSentinelAddr;
    c.r[NTR_WIDE_BAG_DRAG_TOUCH_REG] = kMenuTouchCopy;
    c.r[NTR_WIDE_BAG_DRAG_MENU_REG] = kMenu;
    c.r[14] = NTR_WIDE_BAG_DRAG_RET;
    hle_wide_bag_set(c, store_bag_place);
    expect(int16_t(rd16(kMenu + NTR_WIDE_BAG_ICON_X)) == 320, "bag dragged to 351 lands at x=320");
    expect(s_saved_arg == 224, "Bag_SetPlace keeps DS-valid x=224 in save");
    expect(rd16(kSentinelAddr + NTR_WIDE_BAG_ICON_X) == 0xBEEFu,
           "Bag_SetPlace uses configured drag menu register without touching adjacent register");

    // Lift frame: host_down=false, menu touch copy dropped to 254 -> bag stays at 320.
    g_test_touch_down = false;
    set_game_tp(254, 20, 0);
    wr16(kMenuTouchCopy, 254);
    c.r[1] = 224;
    hle_wide_bag_set(c, noop);
    expect(int16_t(rd16(kMenu + NTR_WIDE_BAG_ICON_X)) == 320, "bag stays at x=320 when lifted at border");

    // 4. Actively dragging bag LEFT from 320 through touch_x = 250 (want = 234):
    //    must move smoothly to 234 instead of freezing in the 248..255 dead zone.
    g_test_touch_down = true;
    g_test_touch_x = 250;
    g_test_touch_y = 20;
    set_game_tp(250, 20, 1);
    wr16(kMenuTouchCopy, 250);
    c.r[1] = 224;
    hle_wide_bag_set(c, noop);
    expect(int16_t(rd16(kMenu + NTR_WIDE_BAG_ICON_X)) == 234,
           "actively dragging bag left through x=250 moves smoothly to 234");

    // 4b. The same on the left: dragged to -96 the bag stops at -95 (its place saved as 1), stays there when the
    //     stylus is lifted, and comes back smoothly through 0..7.
    auto drag_to = [&](int x, bool down) {
        g_test_touch_down = down;
        g_test_touch_x = x;
        const uint16_t ds_x = uint16_t(std::clamp(x, 0, 255));
        set_game_tp(ds_x, 20, down);
        wr16(kMenuTouchCopy, down ? uint16_t(int16_t(x)) : ds_x);
        c.r[1] = uint32_t(std::clamp(int(int16_t(rd16(kMenuTouchCopy))) - 16, 1, 224));
        hle_wide_bag_set(c, store_bag_place);
        return int(int16_t(rd16(kMenu + NTR_WIDE_BAG_ICON_X)));
    };
    expect(drag_to(-40, true) == -56, "bag dragged into the left margin follows the stylus");
    expect(drag_to(-96, true) == -95, "bag dragged into the left margin stops at x=-95");
    expect(s_saved_arg == 1, "Bag_SetPlace saves x=1 for a bag in the left margin");
    expect(drag_to(0, false) == -95, "bag stays at x=-95 when lifted at the left border");
    expect(drag_to(5, true) == -11, "actively dragging bag right through x=5 moves smoothly to -11");
    s_saved_arg = 0;
    wr16(kOutX, 0);
    c.r[0] = kSaveBase;
    c.r[1] = kOutX;
    hle_wide_bag_get(c, load_bag_place);
    expect(int16_t(rd16(kOutX)) == -11, "Bag_GetPlace returns the wide x of the left margin");
    c.r[0] = kSaveBase;

    // 4c. Owner's test (2026-12-17): a drag that ends with the stylus past the stopped icon left the menu's drag
    //     flag set, so the next tap on the bag did not open the menu. The lent x stays on the icon, as on a DS
    //     (255 = 224 + 31).
    expect(wide_bag_touch_x(400, kUltrawideMargin, 224, 32) == 351, "21:9 drag past the icon lends x=351");
    expect(wide_bag_touch_x(270, kUltrawideMargin, 224, 32) == 270, "21:9 touch on the icon keeps its x");
    expect(wide_bag_touch_x(330, kWideMargin, 224, 32) == 297, "16:9 drag past the icon lends x=297");
    expect(wide_bag_touch_x(290, kWide1610Margin, 224, 32) == 281, "16:10 drag past the icon lends x=281");
    expect(wide_bag_touch_x(-60, kWideMargin, 224, 32) == -41, "16:9 drag past the icon on the left lends x=-41");
    expect(wide_bag_touch_x(300, 0, 224, 32) == 255 && wide_bag_touch_x(-3, 0, 224, 32) == 1, "4:3 keeps the DS's range");
    gpu3d_set_widescreen(kWideMargin);
    g_test_touch_reach = kWideMargin;
    wr16(kMenu + NTR_WIDE_BAG_ICON_X, 266);
    set_game_tp(0, 0, 0);
    hle_wide_touch_poll(c, noop);
    c.r[0] = kMenu;
    c.r[1] = NTR_WIDE_TOUCH_DATA;
    hle_wide_bag_fit(c, noop);  // stylus up: a new touch starts
    g_test_touch_down = true;
    g_test_touch_x = 270;
    g_test_touch_y = 20;
    set_game_tp(254, 20, 1);
    hle_wide_touch_poll(c, noop);
    hle_wide_bag_fit(c, noop);  // taken on the icon
    g_test_touch_x = 330;
    hle_wide_touch_poll(c, noop);
    s_seen_x = -1;
    hle_wide_bag_fit(c, record_point_x);
    expect(s_seen_x == 297, "drag past the stopped bag hands the game x=297, on the icon");
    expect(rd16(NTR_WIDE_TOUCH_DATA) == 254, "4:3 TPData restored after the clamped lend");
    g_test_touch_down = false;
    set_game_tp(254, 20, 0);
    hle_wide_touch_poll(c, noop);
    hle_wide_bag_fit(c, noop);
    gpu3d_set_widescreen(kUltrawideMargin);
    g_test_touch_reach = kUltrawideMargin;

    // 5. Bag_GetPlace restores wide x in widescreen and normalizes legacy wide saves (>224) to 224.
    wr16(kSaveBase + NTR_WIDE_BAG_PLACE, 249);
    c.r[0] = kSaveBase;
    c.r[1] = kOutX;
    hle_wide_bag_get(c, load_bag_place);
    expect(rd16(kSaveBase + NTR_WIDE_BAG_PLACE) == 224, "Bag_GetPlace normalizes legacy wide save to 224");
    expect(int16_t(rd16(kOutX)) == 249, "Bag_GetPlace returns wide x=249 in widescreen");

    // 6. Narrowing margin (e.g. 21:9 -> 16:10-like margin 20 -> max 244) and turning widescreen off
    //    both pull the bag back inside bounds and refresh its sprite.
    wr16(kMenu + NTR_WIDE_BAG_ICON_X, 254);
    g_sprite_calls.clear();
    gpu3d_set_widescreen(20);
    c.r[0] = kMenu;
    c.r[1] = NTR_WIDE_TOUCH_DATA;
    set_game_tp(0, 0, 0);
    hle_wide_bag_fit(c, noop);
    expect(int16_t(rd16(kMenu + NTR_WIDE_BAG_ICON_X)) == 244, "narrowed margin clamps bag icon to 224 + 20 = 244");
    expect(g_sprite_calls.size() == 2 && g_sprite_calls[0].second == 0 && g_sprite_calls[1].second == 1,
           "narrowed margin refreshes bag sprite (hide then show)");

    g_sprite_calls.clear();
    gpu3d_set_widescreen(0);
    hle_wide_bag_fit(c, noop);
    expect(int16_t(rd16(kMenu + NTR_WIDE_BAG_ICON_X)) == 224, "widescreen off brings bag icon back to 224");
    expect(g_sprite_calls.size() == 2, "widescreen off refreshes bag sprite");
    wr16(kMenu + NTR_WIDE_BAG_ICON_X, uint16_t(int16_t(-30)));
    hle_wide_bag_fit(c, noop);
    expect(int16_t(rd16(kMenu + NTR_WIDE_BAG_ICON_X)) == 1, "widescreen off brings a bag of the left margin back to 1");

    // 7. The dropped bag beyond the 4:3 picture is drawn turned by the smallest angle, for the call only; the other
    //    sprites, and the bag inside that picture or without widescreen, keep the game's own angle.
    constexpr uint32_t kManager = 0x02123000, kSpriteList = 0x02123100, kPart = 0x02123800;
    static int s_angle = -1;
    GuestFn seen_angle = [](Cpu& cpu) { s_angle = rd16(cpu.r[2] + 0x14); };
    wr32(kManager + 0x1C, kSpriteList);
    wr16(kMenu + NTR_WIDE_BAG_SPRITE + 6, 5);
    auto drawn_angle = [&](int bag_x, int margin, int sprite, uint16_t angle) {
        gpu3d_set_widescreen(margin);
        wr16(kMenu + NTR_WIDE_BAG_ICON_X, uint16_t(int16_t(bag_x)));
        c.r[0] = kMenu;
        c.r[1] = NTR_WIDE_TOUCH_DATA;
        hle_wide_bag_fit(c, noop);
        wr16(kPart + 0x14, angle);
        c.r[0] = kManager;
        c.r[1] = kSpriteList + 0x20 * uint32_t(sprite - 1);
        c.r[2] = kPart;
        hle_wide_bag_draw(c, seen_angle);
        expect(rd16(kPart + 0x14) == angle, "the sprite's own angle is back after the call");
        return s_angle;
    };
    expect(drawn_angle(266, kWideMargin, 5, 0) == 1, "bag in the right margin drawn turned by 1");
    expect(drawn_angle(-41, kWideMargin, 5, 0) == 1, "bag in the left margin drawn turned by 1");
    expect(drawn_angle(-41, kWideMargin, 5, 0x100) == 0x100, "a turned bag keeps its angle");
    expect(drawn_angle(-41, kWideMargin, 4, 0) == 0, "another sprite keeps its angle");
    expect(drawn_angle(100, kWideMargin, 5, 0) == 0, "bag inside the 4:3 picture keeps its angle");
    expect(drawn_angle(266, 0, 5, 0) == 0, "no widescreen: the bag keeps its angle");
    wide_touch_reset();
}

void test_wide_sprite_cull() {
    map_main_ram();
    gpu3d_init();
    gpu3d_set_scale(1);
    gx_viewport(0, 0, 255, 191);
    std::memset(memory().io.data(), 0, memory().io.size());
    memory().io[0x354] = 0xFF;
    memory().io[0x355] = 0x7F;

    // 1. 16:10 (margin 26, reach 308/256 = 1.203125) clipping and rendering into side margins.
    load_identity_camera();
    gpu3d_set_widescreen(kWide1610Margin);
    emit_ndc_triangle(-1.18, -0.5, -1.04, -0.5, -1.11, 0.5);
    emit_ndc_triangle(1.04, -0.5, 1.18, -0.5, 1.11, 0.5);
    expect((gpu3d_read(0x04000604, 0) & 0xFFFFu) == 2u, "16:10 side-margin triangles survive clipping");
    gx_cmd(0x50, 0);
    gpu3d_frame_start();
    expect(gpu3d_margin() == kWide1610Margin, "rendered frame reports 16:10 margin");
    const uint8_t* alpha_1610 = gpu3d_hi_row_alpha(96);
    bool hit_l1610 = false, hit_r1610 = false;
    for (int x = 0; x < kWide1610Margin; x++) {
        if (alpha_1610[x] == 31) hit_l1610 = true;
    }
    for (int x = kWide1610Margin + kScreenWidth; x < kScreenWidth + 2 * kWide1610Margin; x++) {
        if (alpha_1610[x] == 31) hit_r1610 = true;
    }
    expect(hit_l1610 && hit_r1610, "16:10 triangles render into both 26-px side margins");

    // A match's own question, on the 256 columns: x to x + w in the added ones gets an x that touches them.
    for (int m : {0, 26, 42, 96})
        for (int x = -300; x < 500; x++) {
            const int seen = wide_match_x(x, 32, m);
            const bool ds = x + 32 >= 0 && x < 256, wide = x + 32 >= -m && x < 256 + m;
            expect((seen + 32 >= 0 && seen < 256) == wide && (!ds || seen == x), "match: the added columns are on the screen");
        }
    // 2. Pure wide_sprite_on_screen bounds: [-16 - m, 272 + m) x [-32, 224).
    expect(wide_sprite_on_screen(-16, 0, 0), "4:3 sprite min x=-16 accepted");
    expect(!wide_sprite_on_screen(-17, 0, 0), "4:3 sprite x=-17 rejected");
    expect(wide_sprite_on_screen(271, 0, 0), "4:3 sprite max x=271 accepted");
    expect(!wide_sprite_on_screen(272, 0, 0), "4:3 sprite x=272 rejected");
    expect(wide_sprite_on_screen(-16 - kWide1610Margin, 90, kWide1610Margin), "16:10 left boundary accepted");
    expect(!wide_sprite_on_screen(-17 - kWide1610Margin, 90, kWide1610Margin), "16:10 past left boundary rejected");
    expect(wide_sprite_on_screen(271 + kWide1610Margin, 90, kWide1610Margin), "16:10 right boundary accepted");
    expect(!wide_sprite_on_screen(272 + kWide1610Margin, 90, kWide1610Margin), "16:10 past right boundary rejected");
    expect(wide_sprite_on_screen(-16 - kUltrawideMargin, 90, kUltrawideMargin), "21:9 left boundary accepted");
    expect(wide_sprite_on_screen(271 + kUltrawideMargin, 90, kUltrawideMargin), "21:9 right boundary accepted");
    expect(!wide_sprite_on_screen(128, -33, kUltrawideMargin), "21:9 Y above -32 still rejected");
    expect(!wide_sprite_on_screen(128, 224, kUltrawideMargin), "21:9 Y at 224 still rejected");

    // 3. gpu3d_wide_perspective_margin() distinguishes perspective vs orthographic, sub-viewport,
    //    and rotated camera orientations (e.g. camera looking along X where proj[11] == 0, proj[3] != 0).
    load_identity_camera();  // orthographic: column 3 = (0, 0, 0, 4096)
    gpu3d_set_widescreen(kUltrawideMargin);
    expect(gpu3d_wide_perspective_margin() == 0, "orthographic identity matrix does not widen sprite culling");

    load_perspective_camera();  // standard perspective: proj[11] = -4096
    expect(gpu3d_wide_perspective_margin() == kUltrawideMargin, "perspective camera returns active 21:9 margin");
    gpu3d_set_widescreen(0);
    expect(gpu3d_wide_perspective_margin() == 0, "4:3 mode returns margin 0 even with perspective camera");
    gpu3d_set_widescreen(kUltrawideMargin);
    gx_viewport(16, 16, 200, 175);
    expect(gpu3d_wide_perspective_margin() == 0, "sub-viewport returns margin 0 even with perspective camera");
    gx_viewport(0, 0, 255, 191);

    // Multiply a 90-degree yaw camera onto proj (so proj[11] becomes 0 and proj[3] becomes -4096).
    static constexpr int32_t kYaw90Cam[12] = {
        0, 0, 4096,     //
        0, 4096, 0,     //
        -4096, 0, 0,    //
        0, 0, 0,        //
    };
    gx_cmd(0x10, 0);  // MTX_MODE = PROJECTION
    for (int i = 0; i < 12; i++) gpu3d_write(0x04000400u + 0x19u * 4u, uint32_t(kYaw90Cam[i]));
    expect(gpu3d_wide_perspective_margin() == kUltrawideMargin,
           "90-degree rotated perspective camera (proj[11]==0, proj[3]!=0) stays recognized as perspective");

    // 4. End-to-end hle_wide_sprite_cull() hook tests.
    constexpr uint32_t kObj = 0x02124000u;
    constexpr uint32_t kPart = 0x02124100u;
    constexpr uint32_t kStack = 0x02125000u;  // 8-byte aligned guest stack
    wr32(kObj + 0x0Cu, 0x00010000u);
    wr32(kObj + 0x10u, 0x00020000u);
    wr32(kObj + 0x14u, 0x00030000u);
    wr32(kPart + 0x28u, 0x00000100u);
    wr32(kPart + 0x2Cu, 0x00000200u);
    wr32(kPart + 0x30u, 0x00000300u);

    static int s_orig_calls = 0;
    GuestFn fake_orig = [](Cpu& cpu) {
        s_orig_calls++;
        cpu.r[0] = 0x55u;
    };

    auto run_hook = [&](int margin, bool perspective, int32_t wts_ret, int32_t sx, int32_t sy) -> uint32_t {
        if (perspective) load_perspective_camera();
        else load_identity_camera();
        gpu3d_set_widescreen(margin);
        g_wts_stub = {};
        g_wts_stub.ret = wts_ret;
        g_wts_stub.sx = sx;
        g_wts_stub.sy = sy;
        Cpu c{};
        c.r[0] = 0x02123000u;
        c.r[1] = kObj;
        c.r[2] = kPart;
        c.r[4] = 0x11112222u;
        c.r[9] = 0x33334444u;
        c.r[13] = kStack;
        c.r[14] = 0x02096008u;
        c.budget = 100;
        hle_wide_sprite_cull(c, fake_orig);
        expect(c.r[4] == 0x11112222u && c.r[9] == 0x33334444u && c.r[13] == kStack && c.r[14] == 0x02096008u,
               "hle_wide_sprite_cull preserves callee-saved registers, SP, and LR");
        if (margin > 0 && perspective) {
            expect(c.budget == 93, "hle_wide_sprite_cull propagates guest budget across NNS_G3dWorldPosToScrPos");
            expect(g_wts_stub.calls == 1, "hle_wide_sprite_cull invokes NTR_WIDE_WORLD_TO_SCR once");
            expect((g_wts_stub.last_sp & 7u) == 0u, "hle_wide_sprite_cull keeps guest SP 8-byte aligned");
            expect(g_wts_stub.last_wx == 0x00010100u && g_wts_stub.last_wy == 0x00020200u &&
                       g_wts_stub.last_wz == 0x00030300u,
                   "hle_wide_sprite_cull passes obj->pos + part->offset to NNS_G3dWorldPosToScrPos");
        }
        return c.r[0];
    };

    // 4:3 and orthographic delegate straight to orig(c).
    s_orig_calls = 0;
    expect(run_hook(0, true, -1, 290, 90) == 0x55u && s_orig_calls == 1,
           "hle_wide_sprite_cull delegates to orig in 4:3");
    expect(run_hook(kUltrawideMargin, false, -1, 290, 90) == 0x55u && s_orig_calls == 2,
           "hle_wide_sprite_cull delegates to orig on orthographic projection");

    // Perspective side NPC at sx = 285 (outside 4:3 272, inside 16:10 298).
    expect(run_hook(kWide1610Margin, true, -1, 285, 90) == 1u, "side NPC sx=285 visible in 16:10");
    expect(run_hook(kWideMargin, true, -1, 285, 90) == 1u, "side NPC sx=285 visible in 16:9");
    expect(run_hook(kUltrawideMargin, true, -1, 285, 90) == 1u, "side NPC sx=285 visible in 21:9");

    // Perspective side NPC at sx = 305 (outside 16:10 298, inside 16:9 314).
    expect(run_hook(kWide1610Margin, true, -1, 305, 90) == 0u, "16:9-only NPC sx=305 culled in 16:10");
    expect(run_hook(kWideMargin, true, -1, 305, 90) == 1u, "16:9-only NPC sx=305 visible in 16:9");

    // Perspective ultrawide NPC at sx = -90 and sx = 340 (outside 16:9 [-58, 314), inside 21:9 [-112, 368)).
    expect(run_hook(kWideMargin, true, -1, -90, 90) == 0u, "21:9-only left NPC sx=-90 culled in 16:9");
    expect(run_hook(kUltrawideMargin, true, -1, -90, 90) == 1u, "21:9-only left NPC sx=-90 visible in 21:9");
    expect(run_hook(kWideMargin, true, -1, 340, 90) == 0u, "21:9-only right NPC sx=340 culled in 16:9");
    expect(run_hook(kUltrawideMargin, true, -1, 340, 90) == 1u, "21:9-only right NPC sx=340 visible in 21:9");

    // Far off-screen X or out-of-bounds Y stays culled even in 21:9.
    expect(run_hook(kUltrawideMargin, true, -1, 380, 90) == 0u, "far right NPC sx=380 culled in 21:9");
    expect(run_hook(kUltrawideMargin, true, -1, -120, 90) == 0u, "far left NPC sx=-120 culled in 21:9");
    expect(run_hook(kUltrawideMargin, true, -1, 300, -40) == 0u, "NPC above Y bounds culled in 21:9");
    expect(run_hook(kUltrawideMargin, true, -1, 300, 230) == 0u, "NPC below Y bounds culled in 21:9");

    // When NNS_G3dWorldPosToScrPos returns 0 (inside 4:3 screen), always visible.
    expect(run_hook(kUltrawideMargin, true, 0, 128, 96) == 1u, "in_43==0 sprite always visible in 21:9");

    // Behind-camera sprite (clip w <= 0): NitroSystem's NNS_G3dWorldPosToScrPos returns -1 without
    // writing *px / *py. Stale on-screen coordinates left on the guest stack from the previous call
    // must never make a behind-camera sprite pass the widened visibility check.
    {
        load_perspective_camera();
        gpu3d_set_widescreen(kUltrawideMargin);
        wr32(kStack - 0x18u, 96u);   // stale sy from previous call
        wr32(kStack - 0x14u, 128u);  // stale sx from previous call
        g_wts_stub = {};
        g_wts_stub.ret = -1;
        g_wts_stub.write_outputs = false;
        Cpu c{};
        c.r[0] = 0x02123000u;
        c.r[1] = kObj;
        c.r[2] = kPart;
        c.r[13] = kStack;
        c.r[14] = 0x02096008u;
        c.budget = 100;
        hle_wide_sprite_cull(c, fake_orig);
        expect(c.r[0] == 0u, "behind-camera sprite with unwritten outputs is culled even over stale stack coords");
        expect(c.r[13] == kStack, "behind-camera cull restores guest SP");
    }

    // 4-byte-aligned guest SP still aligns the scratch frame to 8 bytes for AAPCS callee.
    {
        load_perspective_camera();
        gpu3d_set_widescreen(kWideMargin);
        g_wts_stub = {};
        g_wts_stub.ret = -1;
        g_wts_stub.sx = 290;
        g_wts_stub.sy = 90;
        Cpu c{};
        c.r[0] = 0x02123000u;
        c.r[1] = kObj;
        c.r[2] = kPart;
        c.r[13] = kStack + 4u;
        c.r[14] = 0x02096008u;
        c.budget = 100;
        hle_wide_sprite_cull(c, fake_orig);
        expect(c.r[0] == 1u, "4-byte-aligned guest SP still evaluates widened side sprite");
        expect((g_wts_stub.last_sp & 7u) == 0u, "4-byte-aligned guest SP is rounded down to 8-byte alignment");
        expect(c.r[13] == kStack + 4u, "4-byte-aligned guest SP is restored exactly");
    }
}

void test_flipped_sprite_dialogue_edges() {
    gpu3d_init();
    gx_viewport(0, 0, 255, 191);
    load_identity_camera();

    // Build a 128x64 direct-color dialogue-box texture in VRAM:
    //   u = 0: transparent (bit 15 = 0)
    //   u = 1: dark blue outer outline
    //   u = 2: gold vertical border
    //   u = 3..127: gold on top row (v = 0), dark blue interior elsewhere (v = 1..63)
    constexpr uint16_t kDarkBlue = 0x20C4u;
    constexpr uint16_t kGold = 0x269Au;
    constexpr uint16_t kGreen = 0x0260u;
    auto& vram = memory().vram;
    std::fill(vram.begin(), vram.end(), 0);
    for (int v = 0; v < 64; v++) {
        for (int u = 0; u < 128; u++) {
            uint16_t c = 0u;
            if (u == 1) c = uint16_t(0x8000u | kDarkBlue);
            else if (u == 2) c = uint16_t(0x8000u | kGold);
            else if (u >= 3) c = uint16_t(0x8000u | (v == 0 ? kGold : kDarkBlue));
            const size_t off = size_t(v * 128 + u) * 2u;
            vram[off] = uint8_t(c);
            vram[off + 1] = uint8_t(c >> 8);
        }
    }
    VramView tex_view{};
    tex_view.size = 0x4000;
    tex_view.granule[0] = vram.data();
    g_test_vram[int(VramArea::Texture)] = tex_view;

    auto write_io16 = [](uint32_t off, uint16_t v) {
        memory().io[off] = uint8_t(v);
        memory().io[off + 1] = uint8_t(v >> 8);
    };
    auto write_io32 = [](uint32_t off, uint32_t v) { store32(memory().io.data() + off, v); };
    std::memset(memory().io.data(), 0, memory().io.size());
    // DISP3DCNT: textures(1) | alpha_test(4) | blending(8) | anti-aliasing(0x10).
    write_io16(0x060u, 0x001Du);
    write_io32(0x350u, uint32_t(kGreen) | (31u << 16));  // opaque green clear color
    write_io16(0x354u, 0x7FFFu);

    // Direct-color (fmt=7), 128x64 (s=4, t=3), repeat_s=1, repeat_t=1, flip=0, offset=0.
    constexpr uint32_t kDialogTex = (7u << 26) | (4u << 20) | (3u << 23) | (1u << 16) | (1u << 17);
    auto emit_quad = [&](int16_t cx0, int16_t cy0, int16_t cx1, int16_t cy1, int16_t u0, int16_t v0, int16_t u1,
                         int16_t v1, uint32_t texparam, uint16_t vtx_color = 0x7FFFu) {
        gx_cmd(0x29, 0x3F1F00C0u);  // opaque alpha=31, front+back faces
        gx_cmd(0x2A, texparam);
        gx_cmd(0x20, vtx_color);
        gx_cmd(0x40, 1u);  // BEGIN_VTXS: quads
        gx_cmd(0x22, pack16(u0, v0));
        gx_cmd(0x23, pack16(cx0, cy0), pack16(-2048, 0));
        gx_cmd(0x22, pack16(u0, v1));
        gx_cmd(0x23, pack16(cx0, cy1), pack16(-2048, 0));
        gx_cmd(0x22, pack16(u1, v1));
        gx_cmd(0x23, pack16(cx1, cy1), pack16(-2048, 0));
        gx_cmd(0x22, pack16(u1, v0));
        gx_cmd(0x23, pack16(cx1, cy0), pack16(-2048, 0));
        gx_cmd(0x41);
    };

    // The same texture twice as large, texel by texel, as tools/hd_textures.py upscale writes it.
    std::vector<uint8_t> large(256 * 128 * 4);
    for (int y = 0; y < 128; y++) {
        for (int x = 0; x < 256; x++) {
            const size_t off = size_t((y / 2) * 128 + x / 2) * 2u;
            const uint16_t c = uint16_t(vram[off] | vram[off + 1] << 8);
            uint8_t* px = &large[size_t(y * 256 + x) * 4];
            for (int i = 0; i < 3; i++) {
                const int v = c >> (5 * i) & 31;
                px[i] = uint8_t(v << 3 | v >> 2);
            }
            px[3] = c & 0x8000u ? 255 : 0;
        }
    }
    SDL_Surface picture{256, 128, 256 * 4, large.data()};
    g_mock_png = &picture;
#ifdef _WIN32
    _putenv_s("NTR_HD_TEXTURES_SYNC", "1");
#else
    setenv("NTR_HD_TEXTURES_SYNC", "1", 1);
#endif
    // The frame's pixels, all rows.
    auto pixels = [](int scale, int margin) {
        std::vector<uint16_t> out;
        for (int y = 0; y < 192 * scale; y++) {
            const uint16_t* row = gpu3d_hi_row_color(y);
            out.insert(out.end(), row, row + (256 + 2 * margin) * scale);
        }
        return out;
    };

    // 1. Mirrored 4-quadrant IE1/IE2 dialogue box with DS -0.5 flip bias:
    //    cx in [-4096, 0, +4096] -> x_43 in [0, 128, 256];
    //    cy in [-1280, -2688, -4096] -> y in [126, 159, 192].
    for (int scale : {1, 2, 4}) {
        for (int margin : {0, kWide1610Margin, kWideMargin, kUltrawideMargin}) {
            gpu3d_set_scale(scale);
            gpu3d_set_widescreen(margin);
            auto draw_box = [&] {
                // Top-left (unflipped): u=[0, 128], v=[0, 33]
                emit_quad(-4096, -1280, 0, -2688, 0, 0, 128 * 16, 33 * 16, kDialogTex);
                // Top-right (H-flipped with -0.5 bias): u=[127.5, -0.5], v=[0, 33]
                emit_quad(0, -1280, 4096, -2688, 128 * 16 - 8, 0, -8, 33 * 16, kDialogTex);
                // Bottom-left (V-flipped with -0.5 bias): u=[0, 128], v=[32.5, -0.5]
                emit_quad(-4096, -2688, 0, -4096, 0, 33 * 16 - 8, 128 * 16, -8, kDialogTex);
                // Bottom-right (HV-flipped with -0.5 bias): u=[127.5, -0.5], v=[32.5, -0.5]
                emit_quad(0, -2688, 4096, -4096, 128 * 16 - 8, 33 * 16 - 8, -8, -8, kDialogTex);
                gx_cmd(0x50, 0);
                gpu3d_frame_start();
            };
            // With a mod's larger picture (3D resolution 2 and up), the box lands on the same pixels.
            if (scale > 1) {
                draw_box();
                const std::vector<uint16_t> game = pixels(scale, margin);
                g_test_hd_pack = true;
                draw_box();
                expect(pixels(scale, margin) == game, "a dialogue box from an HD texture pack stays in place");
                g_test_hd_pack = false;
            }
            draw_box();

            const int left_px = margin * scale;
            // Check top gold row (126), interior (145), mid-box seam (158, 159), and bottom gold row (191).
            for (int ny : {126, 145, 158, 159, 191}) {
                for (int sy = 0; sy < scale; sy++) {
                    const uint16_t* row = gpu3d_hi_row_color(ny * scale + sy);
                    for (int sx = 0; sx < scale; sx++) {
                        // nx = 0 and nx = 255 must be pure green background (zero wrapped vertical line!).
                        expect(row[left_px + 0 * scale + sx] == kGreen,
                               "dialogue left gap nx=0 stays pure background");
                        expect(row[left_px + 255 * scale + sx] == kGreen,
                               "dialogue right gap nx=255 stays pure background (no wrapped vertical line)");
                        // nx = 1 and nx = 254 must be symmetric dark-blue outer outline.
                        expect(row[left_px + 1 * scale + sx] == kDarkBlue,
                               "dialogue left outline nx=1 is dark blue");
                        expect(row[left_px + 254 * scale + sx] == kDarkBlue,
                               "dialogue right outline nx=254 is dark blue");
                        // nx = 2 and nx = 253 must be symmetric gold border (restored even at 1x, zero seam notch!).
                        expect(row[left_px + 2 * scale + sx] == kGold,
                               "dialogue left border nx=2 is gold");
                        expect(row[left_px + 253 * scale + sx] == kGold,
                               "dialogue right border nx=253 is gold");
                        if (margin > 0) {
                            expect(row[left_px - 1] == kGreen && row[left_px + 256 * scale] == kGreen,
                                   "widescreen margins beside dialogue stay pure background");
                        }
                    }
                }
            }
        }
    }

    // 2. Flipped sprite with DS -1/16 (-0.0625) bias (e.g. character sprites) and repeat_s=1:
    //    u = [127.9375, -0.0625] -> raw [2047, -1] on x in [128, 256] must also never wrap at 1x/2x/4x.
    for (int scale : {1, 2, 4}) {
        gpu3d_set_scale(scale);
        gpu3d_set_widescreen(kWideMargin);
        emit_quad(0, -1280, 4096, -2688, 128 * 16 - 1, 0, -1, 33 * 16, kDialogTex);
        gx_cmd(0x50, 0);
        gpu3d_frame_start();
        const int left_px = kWideMargin * scale;
        const uint16_t* row = gpu3d_hi_row_color(145 * scale);
        for (int sx = 0; sx < scale; sx++) {
            expect(row[left_px + 255 * scale + sx] == kGreen, "-1/16 flipped sprite nx=255 does not wrap");
            expect(row[left_px + 253 * scale + sx] == kGold, "-1/16 flipped sprite nx=253 stays gold");
        }
    }

    // It is the larger picture that a pack draws: with other colours (and one texel of the game's changed, for
    // it to be another texture) the box changes.
    gpu3d_set_scale(2);
    gpu3d_set_widescreen(0);
    vram[size_t(20 * 128 + 60) * 2u] ^= 1;
    for (size_t i = 0; i < large.size(); i += 4) large[i] ^= 0xF8;
    emit_quad(-4096, -1280, 0, -2688, 0, 0, 128 * 16, 33 * 16, kDialogTex);
    gx_cmd(0x50, 0);
    gpu3d_frame_start();
    const std::vector<uint16_t> without = pixels(2, 0);
    g_test_hd_pack = true;
    emit_quad(-4096, -1280, 0, -2688, 0, 0, 128 * 16, 33 * 16, kDialogTex);
    gx_cmd(0x50, 0);
    gpu3d_frame_start();
    expect(pixels(2, 0) != without, "an HD texture pack's picture is the one drawn");
    g_test_hd_pack = false;
    g_mock_png = nullptr;

    // 3. Axis-aligned opaque screen-parallel quad (e.g. grey cutscene veil) with AA enabled:
    //    edges at x_43=0 and x_43=255 must keep exact solid color at 2x/4x (no dark AA vertical fringe),
    //    while a sloped triangle still receives AA blending on its diagonal edge.
    constexpr uint16_t kGrey = 0x14A5u;  // (5, 5, 5)
    write_io32(0x350u, 0x001F0000u);     // opaque black clear color
    for (int scale : {2, 4}) {
        gpu3d_set_scale(scale);
        gpu3d_set_widescreen(kWideMargin);
        emit_quad(-4096, 4096, 4096, -4096, 0, 0, 0, 0, 0u, kGrey);
        gx_cmd(0x50, 0);
        gpu3d_frame_start();
        const int left_px = kWideMargin * scale;
        const uint16_t* row = gpu3d_hi_row_color(96 * scale);
        expect(row[left_px] == kGrey, "axis-aligned screen veil left edge has no AA fringe");
        expect(row[left_px + 256 * scale - 1] == kGrey, "axis-aligned screen veil right edge has no AA fringe");
    }

    // Sloped triangle with AA still softens diagonal edge pixels (neither full white nor full black).
    gpu3d_set_scale(2);
    gpu3d_set_widescreen(0);
    gx_cmd(0x29, 0x011F00C0u);  // poly ID 1, opaque alpha 31
    gx_cmd(0x2A, 0u);
    gx_cmd(0x20, 0x7FFFu);  // white
    gx_cmd(0x40, 0u);       // triangles
    gx_cmd(0x23, pack16(-2048, 2048), pack16(0, 0));
    gx_cmd(0x23, pack16(2048, -2048), pack16(0, 0));
    gx_cmd(0x23, pack16(-2048, -2048), pack16(0, 0));
    gx_cmd(0x41);
    gx_cmd(0x50, 0);
    gpu3d_frame_start();
    bool saw_diagonal_aa = false;
    for (int y = 96; y < 288 && !saw_diagonal_aa; y++) {
        const uint16_t* row = gpu3d_hi_row_color(y);
        for (int x = 128; x < 384; x++) {
            if (row[x] != 0u && row[x] != 0x7FFFu) {
                saw_diagonal_aa = true;
                break;
            }
        }
    }
    expect(saw_diagonal_aa, "sloped 3D triangle retains diagonal anti-aliasing");
    g_test_vram[int(VramArea::Texture)] = {};
}

// The games' 2D drawn with the 3D engine: a page over the place behind it, a menu on its own, a match.
void test_pages_and_menus() {
    gpu3d_init();
    gx_viewport(0, 0, 255, 191);
    load_identity_camera();
    auto& vram = memory().vram;
    std::fill(vram.begin(), vram.end(), uint8_t(0xFF));  // opaque white, 64x64
    VramView tex_view{};
    tex_view.size = 0x4000;
    tex_view.granule[0] = vram.data();
    g_test_vram[int(VramArea::Texture)] = tex_view;
    std::memset(memory().io.data(), 0, memory().io.size());
    store32(memory().io.data() + 0x060u, 0x001Du);
    store32(memory().io.data() + 0x354u, 0x7FFFu);
    constexpr uint32_t kTexture = (7u << 26) | (3u << 20) | (3u << 23) | (1u << 16) | (1u << 17);
    constexpr int16_t kPage = -2048, kPlace = 1024, kEdge = 4096, kBeyond = 7168;
    auto quad = [](int16_t x0, int16_t y0, int16_t x1, int16_t y1, int16_t z, uint32_t texture = 0, uint32_t alpha = 31) {
        gx_cmd(0x29, 0x3F0000C0u | alpha << 16);
        gx_cmd(0x2A, texture);
        gx_cmd(0x20, 0x7FFFu);
        gx_cmd(0x40, 1u);
        const int16_t corner[4][2] = {{x0, y0}, {x0, y1}, {x1, y1}, {x1, y0}};
        for (const auto& c : corner) {
            gx_cmd(0x22, pack16(c[0] == x0 ? 0 : 64 * 16, c[1] == y0 ? 0 : 64 * 16));
            gx_cmd(0x23, pack16(c[0], c[1]), pack16(z, 0));
        }
        gx_cmd(0x41);
    };
    auto shown = [](bool page, bool empty, const char* what) {
        gx_cmd(0x50, 0);
        gpu3d_frame_start();
        expect(gpu3d_page_shown() == page, what);
        expect(gpu3d_sides_empty() == empty, what);
    };
    gpu3d_set_scale(1);
    for (int margin : {kWide1610Margin, kWideMargin, kUltrawideMargin}) {
        gpu3d_set_widescreen(margin);
        auto place = [&] { quad(-kBeyond, kEdge, kBeyond, -kEdge, kPlace); };
        place();
        shown(false, false, "a place alone fills the sides");
        place(), quad(-kEdge, kEdge, kEdge, -kEdge, kPage, kTexture);
        shown(true, true, "a page over a place");
        place(), quad(-kEdge, kEdge, kEdge, -kEdge, kPage, kTexture, 20);
        shown(false, false, "a veil lets the place through");
        place(), quad(-kEdge, kEdge, kEdge, -3000, kPage, kTexture);
        shown(false, false, "a page that is not whole");
        quad(-kBeyond, kEdge, kBeyond, -kEdge, -3000), quad(-kEdge, kEdge, kEdge, -kEdge, kPage, kTexture);
        shown(false, false, "a place in front of the page");
        quad(-kEdge, kEdge, kEdge, 0, kPage), quad(2000, 500, kBeyond, 0, kPage, kTexture);
        shown(false, true, "a menu with a line going on past the right edge");
    }
    vram[2 * (64 * 20 + 30) + 1] = 0;  // a hole
    gpu3d_set_widescreen(kWideMargin);
    quad(-kBeyond, kEdge, kBeyond, -kEdge, kPlace), quad(-kEdge, kEdge, kEdge, -kEdge, kPage, kTexture);
    shown(false, false, "a frame with a hole is no page");
    gpu3d_set_widescreen(0);
    quad(-kEdge, kEdge, kEdge, -kEdge, kPage);
    shown(false, false, "4:3 has no sides");
    g_test_vram[int(VramArea::Texture)] = {};
}

}  // namespace

int main() {
    test_gx_box_test_widescreen();
    test_gx_widescreen_clipping_and_render();
    test_gx_wide_edges_covered();
    test_wide_touch_tracker();
    test_touch_mapping_and_clamping();
    test_wide_touch_hooks();
    test_wide_sprite_cull();
    test_flipped_sprite_dialogue_edges();
    test_pages_and_menus();
    if (g_failures) return 1;
    std::printf("ok\n");
    return 0;
}
