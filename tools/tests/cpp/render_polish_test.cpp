// DS render polish & widescreen unit tests (roadmap 1.7.c, 1.8.b):
// - R-09: side_pixel backdrop/layer reset + obj_window exclusion in widescreen side columns
// - R-14: wide_touch lifted_beyond smooth left drag + wide_touch_reset() state clearing
// - R-15: gpu2d big_lines clearing on native load, truncated big_lines guard, and gpu_init reset
// - R-29/R-30: 3D rasterizer bit-for-bit identity across 1T/3T/4T, highlight/decal/toon/shadow/
//   translucent/W-buffer/Z-buffer coverage, zero-polygon & off-screen-polygon fast paths
// - AUD-DS-5: AudioPacer fast-forward exit fade-in continuity
// - The 2D redrawn ([video] filter = redrawn, art2d.cpp)
// - The town map's sides in widescreen, and smooth 3D over a menu drawn with the 3D engine
//
// Compiled directly against runtime/src/gpu3d.cpp, runtime/src/gpu2d.cpp,
// runtime/src/wide_touch.cpp, and runtime/src/pool.cpp by tools/tests/test_render_polish.py.
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <string>
#include <utility>
#include <vector>

#include "art2d.h"
#include "audio_pacer.h"
#include "game.h"
#include "pool.h"
#include "runtime.h"
#include "widescreen.h"

namespace ntr {

// --- Minimal runtime stubs for standalone gpu3d + gpu2d + wide_touch testing -----------------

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

bool g_test_touch_down = false;
int g_test_touch_x = 0, g_test_touch_y = 0;
int g_test_touch_reach = 0;
bool g_test_overlay_active = true;
std::vector<std::pair<uint32_t, uint32_t>> g_sprite_calls;

bool host_touch_wide(int& x, int& y) {
    widescreen_clamp_touch_wide(g_test_touch_x, g_test_touch_y, g_test_touch_reach, x, y);
    return g_test_touch_down;
}
int host_touch_reach() { return g_test_touch_reach; }

bool overlay_active_at(uint32_t overlay_id, uint32_t) { return g_test_overlay_active && overlay_id == 0; }
void call_address(Cpu& c, uint32_t target) {
    if (target == NTR_WIDE_BAG_SET_SHOWN) g_sprite_calls.push_back({c.r[0], c.r[1]});
}

struct Presented {
    std::vector<uint32_t> top;
    int top_scale = 0, top_margin = 0;
    std::vector<uint32_t> bottom;
    int bottom_scale = 0, bottom_margin = 0;
};
Presented g_presented;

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
}

void hle_wide_touch_poll(Cpu& c, GuestFn orig);
void hle_wide_bag_fit(Cpu& c, GuestFn orig);
void hle_wide_bag_set(Cpu& c, GuestFn orig);
void hle_wide_bag_get(Cpu& c, GuestFn orig);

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

uint32_t pack16(int16_t lo, int16_t hi) { return uint32_t(uint16_t(lo)) | (uint32_t(uint16_t(hi)) << 16); }

void set_identity_matrices() {
    for (uint32_t mode = 0; mode < 4; mode++) {
        gx_cmd(0x10, mode);
        gx_cmd(0x15);
    }
    gx_cmd(0x60, 0u | (0u << 8) | (255u << 16) | (191u << 24));
}

void vtx16(int16_t x, int16_t y, int16_t z) { gx_cmd(0x23, pack16(x, y), uint16_t(z)); }
void texcoord(int16_t s, int16_t t) { gx_cmd(0x22, pack16(s, t)); }

void setup_vram() {
    auto& vram = memory().vram;
    std::fill(vram.begin(), vram.end(), 0);
    // 16x16 direct-color texture at offset 0 with mixed opaque/transparent pixels.
    for (int y = 0; y < 16; y++) {
        for (int x = 0; x < 16; x++) {
            const bool hole = (x == 3 && y == 3);
            const uint16_t c = hole ? 0u : uint16_t(0x8000u | (x * 2) | ((y * 2) << 5) | (((x + y) & 31) << 10));
            const size_t off = size_t(y * 16 + x) * 2;
            vram[off] = uint8_t(c);
            vram[off + 1] = uint8_t(c >> 8);
        }
    }
    VramView tex{};
    tex.size = 0x10000;
    for (int i = 0; i < 4; i++) tex.granule[i] = vram.data() + i * 0x4000;
    g_test_vram[int(VramArea::Texture)] = tex;

    // Engine A OBJ VRAM at 0x20000: tile 1 is a solid 8x8 4bpp tile (index 1 everywhere) for OBJ window tests.
    VramView aobj{};
    aobj.size = 0x20000;
    for (int i = 0; i < 8; i++) aobj.granule[i] = vram.data() + 0x20000 + i * 0x4000;
    std::memset(vram.data() + 0x20000 + 32, 0x11, 32);
    g_test_vram[int(VramArea::AObj)] = aobj;

    VramView pal{};
    pal.size = 0x4000;
    pal.granule[0] = vram.data() + 0x10000;
    g_test_vram[int(VramArea::TexPalette)] = pal;
}

// --- 1. R-14: wide_touch lifted_beyond + wide_touch_reset -----------------------------------

void test_r14_wide_touch_lifted_beyond_and_reset() {
    map_main_ram();
    wide_touch_reset();
    gpu3d_set_widescreen(kUltrawideMargin);
    g_test_touch_reach = kUltrawideMargin;
    g_test_overlay_active = true;

    constexpr uint32_t kMenu = 0x02120000;
    constexpr uint32_t kSaveBase = 0x020D3B60;
    constexpr uint32_t kMenuTouchCopy = 0x02121100;

    static int s_lent_x = -1;
    GuestFn noop = [](Cpu&) {};
    GuestFn capture_point_x = [](Cpu& cpu) { s_lent_x = int16_t(rd16(cpu.r[1])); };

    auto set_tp = [](uint16_t x, uint16_t y, uint16_t down) {
        wr16(NTR_WIDE_TOUCH_DATA + 0, x);
        wr16(NTR_WIDE_TOUCH_DATA + 2, y);
        wr16(NTR_WIDE_TOUCH_DATA + 4, down);
    };

    Cpu c{};
    wr16(kMenu + NTR_WIDE_BAG_ICON_X, 224);
    wr16(kMenu + NTR_WIDE_BAG_ICON_X + 2, 4);
    wr8(kMenu + NTR_WIDE_BAG_SPRITE + 8, 1);
    wr16(kMenu + NTR_WIDE_BAG_SPRITE, 0x18);  // the bag's touch area and button
    wr16(kMenu + NTR_WIDE_BAG_SPRITE + 2, 0x400);

    // Drag bag into right margin -> lands at x = 304.
    g_test_touch_down = true;
    g_test_touch_x = 320;
    g_test_touch_y = 20;
    set_tp(254, 20, 1);
    wr16(kMenuTouchCopy, 320);
    c.r[0] = kSaveBase;
    c.r[1] = 224;
    c.r[9] = kMenuTouchCopy;
    c.r[10] = kMenu;
    c.r[14] = NTR_WIDE_BAG_DRAG_RET;
    hle_wide_bag_set(c, noop);
    expect(int16_t(rd16(kMenu + NTR_WIDE_BAG_ICON_X)) == 304, "R-14: bag dragged into right margin follows the stylus");

    // Lift at the 4:3 border (touch copy drops to 254): lifted_beyond preserves x = 304.
    g_test_touch_down = false;
    set_tp(254, 20, 0);
    wr16(kMenuTouchCopy, 254);
    c.r[1] = 224;
    hle_wide_bag_set(c, noop);
    expect(int16_t(rd16(kMenu + NTR_WIDE_BAG_ICON_X)) == 304, "R-14: lifted_beyond preserves 304 on stylus release");

    // Actively drag bag BACK LEFT across every column of the 255..248 zone (previously stuck).
    g_test_touch_down = true;
    for (int tx : {255, 254, 252, 250, 248, 240}) {
        g_test_touch_x = tx;
        set_tp(uint16_t(tx), 20, 1);
        wr16(kMenuTouchCopy, uint16_t(tx));
        c.r[1] = 224;
        hle_wide_bag_set(c, noop);
        expect(int16_t(rd16(kMenu + NTR_WIDE_BAG_ICON_X)) == tx - 16,
               "R-14: active left drag moves smoothly through 248..255 without sticking");
    }

    // Re-drag to 254 and prime active wide touch + bag touch state, then simulate savestate load via wide_touch_reset().
    g_test_touch_down = true;
    g_test_touch_x = 270;
    g_test_touch_y = 20;
    set_tp(254, 20, 1);
    wr16(kMenuTouchCopy, 270);
    c.r[1] = 224;
    hle_wide_bag_set(c, noop);
    expect(int16_t(rd16(kMenu + NTR_WIDE_BAG_ICON_X)) == 254, "R-14: bag positioned at 254 before reset");

    // Prime tracker + g_touch_wide + g_bag_touch_down/on.
    hle_wide_touch_poll(c, noop);
    c.r[0] = kMenu;
    c.r[1] = NTR_WIDE_TOUCH_DATA;
    s_lent_x = -1;
    hle_wide_bag_fit(c, capture_point_x);
    expect(s_lent_x == 270, "R-14: active bag touch lends wide x=270 before reset");

    // Reset (as savestate load does).
    wide_touch_reset();

    // After reset:
    // 1) Lagged game sample at border x=254 with host_down=false must NOT emit stale buffered 270.
    g_test_touch_down = false;
    set_tp(254, 20, 1);
    hle_wide_touch_poll(c, noop);
    s_lent_x = -1;
    c.r[0] = kMenu;
    c.r[1] = NTR_WIDE_TOUCH_DATA;
    wr16(kMenu + NTR_WIDE_BAG_ICON_X, 100);  // loaded savestate has bag at x=100 (inside 4:3)
    hle_wide_bag_fit(c, capture_point_x);
    expect(s_lent_x == 254, "R-14: wide_touch_reset clears buffered wide tracker state");

    // 2) g_bag_wide is cleared, so a border lift at touch_x=254 resolves to 238, not stale 254.
    wr16(kMenuTouchCopy, 254);
    c.r[0] = kSaveBase;
    c.r[1] = 224;
    c.r[9] = kMenuTouchCopy;
    c.r[10] = kMenu;
    c.r[14] = NTR_WIDE_BAG_DRAG_RET;
    set_tp(254, 20, 0);
    hle_wide_bag_set(c, noop);
    expect(int16_t(rd16(kMenu + NTR_WIDE_BAG_ICON_X)) == 238,
           "R-14: wide_touch_reset clears g_bag_wide so lift does not jump to stale 254");

    // 3) g_bag_touch_down/on are cleared: a fresh touch starting away from the bag does NOT lend wide x.
    wide_touch_reset();
    wr16(kMenu + NTR_WIDE_BAG_ICON_X, 248);  // savestate loaded with bag at 248
    g_test_touch_down = true;
    g_test_touch_x = 120;
    g_test_touch_y = 120;
    set_tp(120, 120, 1);
    hle_wide_touch_poll(c, noop);
    c.r[0] = kMenu;
    c.r[1] = NTR_WIDE_TOUCH_DATA;
    hle_wide_bag_fit(c, noop);  // also restores g_bag_wide = 248 from icon position
    g_test_touch_x = 290;
    set_tp(254, 120, 1);
    hle_wide_touch_poll(c, noop);
    s_lent_x = -1;
    hle_wide_bag_fit(c, capture_point_x);
    expect(s_lent_x == 254, "R-14: field drag after reset never borrows wide x from stale bag state");

    // Verify hle_wide_bag_fit restored g_bag_wide = 248 for the loaded savestate.
    g_test_touch_down = false;
    set_tp(254, 20, 0);
    wr16(kMenuTouchCopy, 254);
    c.r[0] = kSaveBase;
    c.r[1] = 224;
    c.r[9] = kMenuTouchCopy;
    c.r[10] = kMenu;
    c.r[14] = NTR_WIDE_BAG_DRAG_RET;
    hle_wide_bag_set(c, noop);
    expect(int16_t(rd16(kMenu + NTR_WIDE_BAG_ICON_X)) == 248,
           "R-14: hle_wide_bag_fit restores g_bag_wide=248 after savestate reset");

    wide_touch_reset();
}

// --- 2. R-09: gpu2d side_pixel + obj_window exclusion in widescreen side columns -------------

void test_r09_side_pixel_and_obj_window_widescreen() {
    // Part A: Direct side_pixel verification for color[1], layer[1], obj_blend.
    {
        BigPixel edge{};
        edge.color[0] = 0x7E00;  // sky behind 3D
        edge.layer[0] = 2;
        edge.key[0] = 9;
        edge.color[1] = 0x03E0;  // sprite in slot 1
        edge.layer[1] = kSideSprites;
        edge.key[1] = 12;
        edge.window = 0x3F;
        edge.obj_blend = 0xFF;
        const BigPixel s = side_pixel(edge, 7, 0x001F, false);
        expect(s.layer[0] == 2 && s.color[0] == 0x7E00, "R-09: sky behind 3D preserved in slot 0");
        expect(s.layer[1] == kSideBackdrop && s.color[1] == 0x001F && s.key[1] == kBackdropKey,
               "R-09: slot 1 sprite replaced with backdrop color and layer");
        expect(s.obj_blend == 0, "R-09: obj_blend cleared in side_pixel");
    }

    // Part B: End-to-end gpu2d + gpu3d widescreen test with OBJ window sprites touching x=0 and x=255.
    gpu_init();
    gpu3d_init();
    gpu3d_set_scale(2);
    gpu3d_set_widescreen(kWideMargin);
    gpu3d_set_threads(1);

    std::fill(memory().io.begin(), memory().io.end(), 0);
    std::fill(memory().palette.begin(), memory().palette.end(), 0);
    std::fill(memory().oam.begin(), memory().oam.end(), 0);

    // Backdrop = green (0x03E0).
    memory().palette[0] = uint8_t(0x03E0u);
    memory().palette[1] = uint8_t(0x03E0u >> 8);

    // 3D clear color = bright red (0x001F), opaque alpha 31 (31 << 16).
    write_io32(0x350, (31u << 16) | 0x001Fu);
    write_io16(0x354, 0x7FFFu);
    write_io16(0x60, 0x0000u);
    set_identity_matrices();
    gx_cmd(0x50, 0);
    gpu3d_frame_start();

    // Place two 8x8 OBJ window sprites (kind=2) at (0, 0) and (248, 0) covering x=0..7 and x=248..255.
    auto set_obj_win = [](int idx, int x, int y) {
        uint8_t* o = memory().oam.data() + idx * 8;
        const uint16_t a0 = uint16_t((y & 0xFF) | (2u << 10));  // kind=2 (OBJ window), 4bpp, square
        const uint16_t a1 = uint16_t(x & 0x1FF);                // 8x8
        const uint16_t a2 = 1u;                                 // tile 1 (solid non-zero nibbles)
        o[0] = uint8_t(a0); o[1] = uint8_t(a0 >> 8);
        o[2] = uint8_t(a1); o[3] = uint8_t(a1 >> 8);
        o[4] = uint8_t(a2); o[5] = uint8_t(a2 >> 8);
    };
    set_obj_win(0, 0, 0);
    set_obj_win(1, 248, 0);

    // POWCNT1: LCD + 2D A + 3D + A on top.
    write_io32(0x304, 0x820Fu);
    // DISPCNT A: BG0 3D (bit 3) | BG0 on (bit 8) | OBJ on (bit 12) | OBJWIN on (bit 15) | normal (bit 16) | 1D OBJ (bit 4).
    write_io32(0x000, (1u << 16) | (1u << 15) | (1u << 12) | (1u << 8) | (1u << 4) | (1u << 3));
    // WINOUT: outside allows BG0+effects (0x21), inside OBJ window disables BG0 (0x00 in high byte).
    write_io16(0x04A, 0x0021u);

    for (uint32_t y = 0; y < kScreenHeight; y++) gpu_render_line(y);
    gpu_vblank();

    const int scale = 2;
    const int margin = kWideMargin;
    const int stride = (kScreenWidth + 2 * margin) * scale;
    expect(g_presented.top_scale == scale && g_presented.top_margin == margin,
           "R-09: widescreen 2x presentation active");

    // Inside 4:3 at x=0 (covered by OBJ window sprite): BG0/3D is hidden -> green backdrop (0x00FF00), mask 0x00.
    const uint32_t px_edge_left = g_presented.top[size_t(0) * stride + size_t(margin * scale)];
    const uint32_t px_edge_right = g_presented.top[size_t(0) * stride + size_t((margin + 255) * scale)];
    expect((px_edge_left & 0xFFFFFFu) == 0x00FF00u && (px_edge_left >> 24) == 0x00u,
           "R-09: OBJ window hides 3D at x=0 inside 4:3");
    expect((px_edge_right & 0xFFFFFFu) == 0x00FF00u && (px_edge_right >> 24) == 0x00u,
           "R-09: OBJ window hides 3D at x=255 inside 4:3");

    // In left and right widescreen margins: OBJ window must NOT smear -> red 3D (0xFF0000), mask 0xFF!
    const uint32_t px_wide_left = g_presented.top[size_t(0) * stride + size_t((margin - 10) * scale)];
    const uint32_t px_wide_right = g_presented.top[size_t(0) * stride + size_t((margin + 265) * scale)];
    expect((px_wide_left & 0xFFFFFFu) == 0xFF0000u && (px_wide_left >> 24) == 0xFFu,
           "R-09: left widescreen side column resets obj_window so 3D renders cleanly");
    expect((px_wide_right & 0xFFFFFFu) == 0xFF0000u && (px_wide_right >> 24) == 0xFFu,
           "R-09: right widescreen side column resets obj_window so 3D renders cleanly");

    // Also verify rectangular Window 0 covering x=0..16 still masks left side column as expected.
    write_io32(0x000, (1u << 16) | (1u << 15) | (1u << 13) | (1u << 12) | (1u << 8) | (1u << 4) | (1u << 3));
    write_io16(0x040, (0u << 8) | 16u);   // WIN0H: [0, 16)
    write_io16(0x044, (0u << 8) | 8u);    // WIN0V: [0, 8)
    write_io16(0x048, 0x0000u);           // WIN0IN: BG0 disabled
    for (uint32_t y = 0; y < kScreenHeight; y++) gpu_render_line(y);
    gpu_vblank();
    const uint32_t px_win0_left = g_presented.top[size_t(0) * stride + size_t((margin - 10) * scale)];
    const uint32_t px_win0_right = g_presented.top[size_t(0) * stride + size_t((margin + 265) * scale)];
    expect((px_win0_left & 0xFFFFFFu) == 0x00FF00u, "R-09: rectangular WIN0 at x=0 still applies to left margin");
    expect((px_win0_right & 0xFFFFFFu) == 0xFF0000u, "R-09: right margin still ignores OBJ window when WIN0 only covers left");
}

// --- 3. R-15: gpu2d big_lines reset on native load, bad big_lines guard, and gpu_init --------

void test_r15_big_lines_reset_and_bounds() {
    gpu_init();
    gpu3d_init();
    std::fill(memory().io.begin(), memory().io.end(), 0);
    write_io32(0x304, 0x820Fu);
    write_io32(0x000, 0x00010108u);
    write_io32(0x350, (31u << 16) | 0x7C00u);  // blue clear
    write_io16(0x354, 0x7FFFu);

    // Save a native (scale=1, margin=0, big_frame=false) state.
    gpu3d_set_scale(1);
    gpu3d_set_widescreen(0);
    set_identity_matrices();
    gx_cmd(0x50, 0);
    gpu3d_frame_start();
    for (uint32_t y = 0; y < kScreenHeight; y++) gpu_render_line(y);
    std::vector<uint8_t> native_payload;
    {
        StateIo saver(native_payload, false);
        gpu2d_state(saver);
        expect(saver.ok(), "R-15: native gpu2d_state save ok");
    }
    gpu_vblank();

    // Populate big_lines via a 2x widescreen frame.
    gpu3d_set_scale(2);
    gpu3d_set_widescreen(kWideMargin);
    gx_cmd(0x50, 0);
    gpu3d_frame_start();
    for (uint32_t y = 0; y < kScreenHeight; y++) gpu_render_line(y);
    // Do not call gpu_vblank yet: e.big_frame is true and e.big_lines has 192 entries.

    // Load native_payload (big_frame=false) over the live 2x state -> stale big_lines must be cleared!
    {
        StateIo loader(native_payload, true);
        gpu2d_state(loader);
        expect(loader.ok(), "R-15: loading native gpu2d_state over 2x state succeeds");
    }
    gpu_vblank();
    expect(g_presented.top_scale == 1 && g_presented.top_margin == 0,
           "R-15: loaded native state presents 1x 4:3 with no stale big_lines");

    // Synthesize a corrupted gpu2d_state where big_frame=true but big_lines has only 4 entries (not 192).
    // Must not crash on load or subsequent gpu_vblank at 2x!
    std::vector<uint8_t> bad_payload;
    {
        StateIo w(bad_payload, false);
        w.section("GPU2");
        int32_t z2[2] = {};
        std::vector<uint32_t> scr(kScreenWidth * kScreenHeight, 0);
        for (int eng = 0; eng < 2; eng++) {
            w.value(z2);
            w.value(z2);
            w.bytes(scr.data(), scr.size() * sizeof(uint32_t));
            bool bf = (eng == 0);
            w.value(bf);
            if (bf) {
                uint64_t bad_count = 4;  // invalid: != 192
                w.value(bad_count);
                std::vector<uint8_t> dummy(size_t(bad_count) * 5668u, 0);
                w.bytes(dummy.data(), dummy.size());
            }
        }
        bool cap = false;
        w.value(cap);
    }
    {
        StateIo loader(bad_payload, true);
        gpu2d_state(loader);
        expect(loader.ok(), "R-15: truncated big_lines payload loads safely");
    }
    gpu_vblank();
    expect(g_presented.top_scale == 1 && g_presented.top_margin == 0,
           "R-15: incomplete big_lines table safely falls back to native without OOB access");

    // Verify gpu_init() resets big_frame/big_lines cleanly.
    gpu3d_set_scale(2);
    gpu3d_set_widescreen(kWideMargin);
    gx_cmd(0x50, 0);
    gpu3d_frame_start();
    for (uint32_t y = 0; y < kScreenHeight; y++) gpu_render_line(y);
    gpu_init();
    gpu_vblank();
    expect(g_presented.top_scale == 1 && g_presented.top_margin == 0,
           "R-15: gpu_init clears pending big_frame and big_lines");
}

// --- 4. R-29 & R-30: 3D empty/off-screen fast paths + multi-mode bit-for-bit identity --------

uint64_t fnv1a(const void* data, size_t n, uint64_t h = 0xCBF29CE484222325ull) {
    const auto* p = static_cast<const uint8_t*>(data);
    for (size_t i = 0; i < n; i++) h = (h ^ p[i]) * 0x100000001B3ull;
    return h;
}

uint64_t hash_3d_frame(int scale, int margin) {
    const int w = (kScreenWidth + 2 * margin) * scale;
    const int h = kScreenHeight * scale;
    uint64_t hash = 0xCBF29CE484222325ull;
    for (int y = 0; y < h; y++) {
        hash = fnv1a(gpu3d_hi_row_color(y), size_t(w) * sizeof(uint16_t), hash);
        hash = fnv1a(gpu3d_hi_row_alpha(y), size_t(w), hash);
        if (const uint8_t* sp = gpu3d_hi_row_sprite(y)) hash = fnv1a(sp, size_t(w), hash);
        if (const uint32_t* dr = gpu3d_depth_row(y)) hash = fnv1a(dr, size_t(w) * sizeof(uint32_t), hash);
    }
    return hash;
}

void test_r29_r30_empty_offscreen_and_bit_identical() {
    gpu3d_init();
    std::fill(memory().io.begin(), memory().io.end(), 0);
    write_io16(0x354, 0x7FFFu);
    write_io16(0x340, 1u);
    write_io32(0x358, (20u << 16) | 0x4210u);  // fog color/alpha
    write_io16(0x35C, 0x1000u);                // fog offset
    for (int i = 0; i < 32; i++) memory().io[0x360 + i] = uint8_t(i * 4);
    for (int i = 0; i < 8; i++) write_io16(0x330 + i * 2, uint16_t(0x7C00u | (i * 3)));
    for (int i = 0; i < 32; i++) write_io16(0x380 + i * 2, uint16_t(i | ((31 - i) << 5) | (15u << 10)));

    // A) Zero polygons at 4x with threads=4: never wakes workers, handles clear fog off & on bit-identically.
    for (bool clear_fog : {false, true}) {
        write_io32(0x350, (clear_fog ? 0x8000u : 0u) | (24u << 16) | 0x0210u);
        write_io16(0x60, 0x02BDu);  // textures + alpha test + blend + AA + edge + fog
        gpu3d_set_scale(4);
        gpu3d_set_widescreen(0);

        gpu3d_set_threads(1);
        set_identity_matrices();
        gx_cmd(0x50, 0);
        gpu3d_frame_start();
        const uint64_t h1 = hash_3d_frame(4, 0);

        gpu3d_set_threads(4);
        set_identity_matrices();
        gx_cmd(0x50, 0);
        gpu3d_frame_start();
        const uint64_t h4 = hash_3d_frame(4, 0);

        expect(gpu3d_active_threads() == 1, "R-30: zero polygons keeps active_threads == 1");
        expect(h1 == h4, clear_fog ? "R-30: zero polygons + clear fog 1T == 4T"
                                   : "R-30: zero polygons without clear fog 1T == 4T");
    }

    // B) 24 degenerate zero-area polygons at 4x with threads=4: g_tris is empty -> active_threads == 1.
    write_io32(0x350, (0u << 16) | 0x0000u);
    write_io16(0x60, 0x00BDu);
    gpu3d_set_scale(4);
    gpu3d_set_widescreen(0);
    gpu3d_set_threads(4);
    set_identity_matrices();
    gx_cmd(0x2A, 0);
    gx_cmd(0x29, 0x001F10C0u);
    for (int i = 0; i < 24; i++) {
        gx_cmd(0x40, 0);
        vtx16(0, 0, 0);
        vtx16(0, 0, 0);
        vtx16(0, 0, 0);
        gx_cmd(0x41);
    }
    gx_cmd(0x50, 0);
    gpu3d_frame_start();
    expect(gpu3d_active_threads() == 1, "R-30: all-degenerate polygons yield empty g_tris and active_threads == 1");

    // C) Multi-mode scene (highlight + toon + decal + modulate + overlapping same-ID translucent + W/Z buffer):
    //    verify 1T == 3T == 4T bit-for-bit across both highlight (DISP3DCNT bit 1) and toon modes.
    for (uint16_t disp3d : {uint16_t(0x02BDu), uint16_t(0x02BFu)}) {
        for (uint32_t swap_arg : {0u, 2u}) {
            auto run_mode = [&](int threads) {
                write_io32(0x350, 0x00008081u);
                write_io16(0x60, disp3d);
                gpu3d_set_scale(2);
                gpu3d_set_widescreen(kWide1610Margin);
                gpu3d_set_threads(threads);
                set_identity_matrices();
                const uint32_t tex16 = (7u << 26) | (1u << 20) | (1u << 23) | (1u << 16) | (1u << 17);
                gx_cmd(0x2A, tex16);
                for (int i = 0; i < 24; i++) {
                    const uint32_t mode = uint32_t(i % 3);  // modulate, decal, toon/highlight
                    const uint32_t id = uint32_t(1 + (i % 8));
                    gx_cmd(0x29, 0x000090C0u | (mode << 4) | (31u << 16) | (id << 24));
                    gx_cmd(0x40, 0);
                    const int16_t x0 = int16_t(-4000 + (i % 6) * 1400);
                    const int16_t y0 = int16_t(-3600 + (i / 6) * 1800);
                    const int16_t z0 = int16_t(-1500 + (i % 5) * 400);
                    gx_cmd(0x20, uint16_t(((i * 7) & 31) | (20u << 5) | (12u << 10)));
                    texcoord(0, 0);
                    vtx16(x0, y0, z0);
                    texcoord(16 * 16, 0);
                    vtx16(int16_t(x0 + 1800), int16_t(y0 + 300), int16_t(z0 + 200));
                    texcoord(8 * 16, 16 * 16);
                    vtx16(int16_t(x0 + 700), int16_t(y0 + 2000), int16_t(z0 - 100));
                    gx_cmd(0x41);
                }
                // Two overlapping translucent quads with the SAME poly ID (exercises early same-ID reject).
                gx_cmd(0x2A, 0);
                gx_cmd(0x29, 0x000090C0u | (15u << 16) | (30u << 24));
                for (int q = 0; q < 2; q++) {
                    gx_cmd(0x40, 1);
                    gx_cmd(0x20, q == 0 ? 0x001Fu : 0x7C00u);
                    const int16_t z = int16_t(-2500 - q * 200);
                    vtx16(-2000, 2000, z);
                    vtx16(2000, 2000, z);
                    vtx16(2000, -2000, z);
                    vtx16(-2000, -2000, z);
                    gx_cmd(0x41);
                }
                gx_cmd(0x50, swap_arg);
                gpu3d_frame_start();
                return hash_3d_frame(2, kWide1610Margin);
            };
            const uint64_t h1 = run_mode(1);
            const uint64_t h3 = run_mode(3);
            const uint64_t h4 = run_mode(4);
            expect(h1 == h3 && h1 == h4, "R-29/R-30: multi-mode highlight/decal/toon/same-ID translucent 1T == 3T == 4T");
        }
    }
}

// --- 5. AUD-DS-5: Fast-forward exit fade-in continuity ---------------------------------------

void test_aud_ds5_fast_forward_exit_fade() {
    constexpr int kTarget = 2182;
    // Case 1: Exiting FF after a pushed (faded-out) FF frame -> next normal frame fades in.
    {
        AudioPacer p(kTarget, 1.0);
        const AudioPacer::Decision d_ff = p.next(0, 547, true, 0);
        expect(d_ff.push && d_ff.fade_in && d_ff.fade_out, "AUD-DS-5: pushed FF frame fades in and out");
        const AudioPacer::Decision d_norm = p.next(547, 547, false, 0);
        expect(d_norm.push && d_norm.fade_in && !d_norm.fade_out,
               "AUD-DS-5: first normal frame after pushed FF frame fades in");
        std::vector<int16_t> samples(547 * 2, 16000);
        audio_fade(samples.data(), 547, d_norm.fade_in, d_norm.fade_out);
        expect(samples[0] == 0 && samples[1] == 0 && samples[546 * 2] == 16000,
               "AUD-DS-5: audio_fade ramps smoothly from 0 at FF exit");
    }
    // Case 2: Exiting FF after a dropped FF frame (queue full) -> next normal frame still fades in.
    {
        AudioPacer p(kTarget, 1.0);
        const AudioPacer::Decision d_ff = p.next(kTarget + 500, 547, true, 0);
        expect(!d_ff.push, "AUD-DS-5: FF frame dropped when queue already at target");
        const AudioPacer::Decision d_norm = p.next(kTarget, 547, false, 0);
        expect(d_norm.push && d_norm.fade_in && !d_norm.fade_out,
               "AUD-DS-5: first normal frame after dropped FF frame also fades in");
    }
}

// --- 6. The 2D redrawn at a higher resolution ------------------------------------------------

void test_art2d_outlines() {
    using namespace art2d;
    constexpr uint16_t kInk = 0x8000 | 0x001F, kInk2 = 0x8000 | 0x7C00;
    Layer layer;
    auto fill = [&](auto&& f) {
        for (int y = 0; y < kHeight; y++)
            for (int x = 0; x < kWidth; x++) layer.row(y)[x] = f(x, y);
        layer.find(0, kHeight);
        layer.keep();
    };
    auto cuts = [&] {
        int n = 0;
        for (int y = 0; y < kHeight; y++)
            for (int x = 0; x < kWidth; x++)
                for (int q = 0; q < 4; q++) n += cut_of(layer.corners(y)[x], q) != 0;
        return n;
    };
    // A frame keeps its square corners, whatever is behind it, and a straight line stays straight.
    fill([&](int x, int y) { return uint16_t(x >= 40 && x < 90 && y >= 30 && y < 60 ? kInk : 0); });
    expect(cuts() == 0, "art2d: a rectangle keeps its corners");
    fill([&](int x, int y) { return uint16_t(x == 40 || y == 30 ? kInk : kInk2); });
    expect(cuts() == 0, "art2d: thin straight lines stay as they are");
    // The letters' thin strokes: the bar of a t and the foot of an I meet the stem at square corners.
    fill([&](int x, int y) {
        const bool t = (x == 40 && y >= 30 && y < 38) || (y == 32 && x >= 39 && x <= 41);
        const bool foot = (x == 60 && y >= 30 && y < 38) || (y == 37 && x >= 59 && x <= 61);
        return uint16_t(t || foot ? kInk : kInk2);
    });
    expect(cuts() == 0, "art2d: where thin strokes meet stays square");
    // A diagonal: each step becomes a 45 degree line, on both of its sides, the same in its four mirrors.
    int first = -1;
    for (int m = 0; m < 4; m++) {
        fill([&](int x, int y) { return uint16_t((m & 1 ? 255 - x : x) > (m & 2 ? 191 - y : y) ? kInk : kInk2); });
        bool slants = true;
        for (int i = 10; i < 180; i++) {
            const Corners c = layer.corners(m & 2 ? 191 - i : i)[m & 1 ? 255 - i : i];
            slants &= cut_of(c, m ^ 2) == kSlant || cut_of(c, m) == kSlant || cut_of(c, m ^ 1) == kSlant || cut_of(c, m ^ 3) == kSlant;
        }
        expect(slants, "art2d: every step of a diagonal is a slant");
        if (first < 0) first = cuts();
        expect(cuts() == first && first > 300, "art2d: a diagonal is the same in its mirrors");
    }
    // Two pixels along for one down: flatter lines.
    fill([&](int x, int y) { return uint16_t(x / 2 > y ? kInk : kInk2); });
    int flat = 0, steep = 0;
    for (int y = 10; y < 100; y++)
        for (int x = 0; x < kWidth; x++)
            for (int q = 0; q < 4; q++) {
                const uint32_t k = cut_of(layer.corners(y)[x], q);
                flat += k == kFlat;
                steep += k == kSteep;
            }
    expect(flat > 100 && steep == 0, "art2d: a gentle slope is drawn with flat cuts");

    // The part of a pixel a cut takes: an eighth for the slant, a quarter for the others, whatever the size.
    for (int scale : {2, 4, 5, 8}) {
        for (int q = 0; q < 4; q++) {
            const double part[5] = {0, 0.125, 0.25, 0.25, 1.0 / 3};
            for (uint32_t k = 0; k < 5; k++) {
                double sum = 0;
                for (int i = 0; i < scale * scale; i++) sum += cover(scale, k, q)[i] / 256.0;
                expect(std::fabs(sum / (scale * scale) - part[k]) < 0.02, "art2d: the cover of a cut is its area");
            }
        }
    }
}

// A picture of the 2D with sprites of every sort over a clear 3D, `seed` moving some of them.
void draw_redraw_scene(uint32_t seed, bool with_3d = true) {
    auto& vram = memory().vram;
    uint32_t rnd = 12345;
    auto next = [&rnd] { return rnd = rnd * 1664525u + 1013904223u, rnd >> 16; };
    for (int i = 0; i < 64 * 32; i++) {  // tiles with large areas and ragged edges
        const uint32_t v = next();
        vram[size_t(0x20000 + i)] = uint8_t((v & 3) == 0 ? 0 : (v & 3) == 1 ? 0x11 : (v & 0x33));
    }
    for (int i = 1; i < 0x200; i++) {
        const uint16_t c = uint16_t(next() & 0x7FFF);
        memory().palette[size_t(i * 2)] = uint8_t(c);
        memory().palette[size_t(i * 2 + 1)] = uint8_t(c >> 8);
    }
    for (int i = 0; i < 128; i++) {
        uint8_t* o = memory().oam.data() + i * 8;
        const uint32_t v = next(), w = next();
        const uint32_t mode = i % 9 == 0 ? 1 : i % 13 == 0 ? 2 : 0;  // translucent, window
        const uint16_t a0 = uint16_t(((v & 0xFF) + (i < 20 ? seed : 0)) & 0xFF) | uint16_t(mode << 10);
        const uint16_t a1 = uint16_t((w & 0x1FF) | (1u << 14));  // 16x16
        const uint16_t a2 = uint16_t((v >> 8 & 0x1F) | (w & 3) << 10 | (w >> 4 & 7) << 12);
        const uint16_t entry[3] = {a0, a1, a2};
        for (int k = 0; k < 3; k++) o[k * 2] = uint8_t(entry[k]), o[k * 2 + 1] = uint8_t(entry[k] >> 8);
    }
    write_io32(0x304, 0x820Fu);
    write_io32(0x000, (1u << 16) | (1u << 15) | (1u << 12) | (1u << 4) | (with_3d ? (1u << 8) | (1u << 3) : 0u));
    write_io16(0x048, 0x3F3F);
    write_io16(0x04A, 0x2F3F);
    write_io16(0x050, 0x3F50);  // sprites over everything
    write_io16(0x052, 0x0808);
    write_io32(0x350, (31u << 16) | 0x2108u);
    write_io16(0x354, 0x7FFFu);
    set_identity_matrices();
    gx_cmd(0x50, 0);
    gpu3d_frame_start();
    for (uint32_t y = 0; y < kScreenHeight; y++) gpu_render_line(y);
    gpu_vblank();
}

void test_redrawn_picture() {
    auto start = [](bool redraw, int scale, int margin) {
        gpu_init();
        gpu3d_init();
        std::fill(memory().io.begin(), memory().io.end(), 0);
        gpu3d_set_scale(scale);
        gpu3d_set_widescreen(margin);
        gpu2d_set_redraw(redraw);
    };
    start(false, 1, 0);
    draw_redraw_scene(0);
    const std::vector<uint32_t> native = g_presented.top;
    expect(g_presented.top_scale == 1, "redrawn: the native picture is native");

    // The middle of each redrawn pixel keeps the colour of the DS's pixel, some of the rest changes.
    start(true, 5, 0);
    draw_redraw_scene(0);
    expect(g_presented.top_scale == 5, "redrawn: the picture is enlarged");
    size_t wrong = 0, changed = 0;
    for (int y = 0; y < kScreenHeight; y++)
        for (int x = 0; x < kScreenWidth; x++) {
            const uint32_t want = native[size_t(y * kScreenWidth + x)] & 0xFFFFFF;
            for (int k = 0; k < 25; k++) {
                const uint32_t got = g_presented.top[size_t((y * 5 + k / 5) * kScreenWidth * 5 + x * 5 + k % 5)] & 0xFFFFFF;
                if (k == 12) wrong += got != want;
                else changed += got != want;
            }
        }
    expect(wrong == 0, "redrawn: the middle of every pixel keeps its colour");
    expect(changed > 1000, "redrawn: outlines are redrawn");

    // At the DS's 3D resolution the 2D is still redrawn, four times finer; also in widescreen.
    start(true, 1, 0);
    draw_redraw_scene(0);
    expect(g_presented.top_scale == 4 && g_presented.top_margin == 0, "redrawn: four times finer over a native 3D");
    start(true, 2, kWideMargin);
    draw_redraw_scene(0);
    expect(g_presented.top_scale == 4 && g_presented.top_margin == kWideMargin, "redrawn: with the widescreen columns");

    // Keeping what did not change gives the picture made from nothing.
    draw_redraw_scene(3);
    const std::vector<uint32_t> kept = g_presented.top;
    start(true, 2, kWideMargin);
    draw_redraw_scene(3);
    expect(kept == g_presented.top, "redrawn: the kept rows are the ones that did not change");

    // From the field to a still menu (narrower) during the fast-forward: its end gives memory back, not a black picture.
    g_test_ff = true;
    draw_redraw_scene(3);
    draw_redraw_scene(3, false);
    const std::vector<uint32_t> menu = g_presented.top;
    expect(g_presented.top_margin == 0, "redrawn: no widescreen columns without 3D");
    g_test_ff = false;
    draw_redraw_scene(3, false);
    expect(menu == g_presented.top, "redrawn: a still picture stays when the fast-forward ends");
    gpu2d_set_redraw(false);
    start(false, 1, 0);
}

// --- The town map (a picture behind an empty or flat 3D) in widescreen --------------------------

// BG3 as a 256x256 picture of direct colors behind the 3D, `color(x, y)`; `scene` sends the 3D.
// `registers` changes how it is shown.
template <class Color, class Scene>
void draw_picture_scene(Color color, Scene scene, void (*registers)() = nullptr) {
    auto& vram = memory().vram;
    VramView bg{};
    bg.size = 0x20000;
    for (int i = 0; i < 8; i++) bg.granule[i] = vram.data() + 0x40000 + i * 0x4000;
    g_test_vram[int(VramArea::ABg)] = bg;
    for (int y = 0; y < 256; y++) {
        for (int x = 0; x < 256; x++) {
            const uint16_t c = uint16_t(0x8000u | color(x, y));
            vram[size_t(0x40000 + (y * 256 + x) * 2)] = uint8_t(c);
            vram[size_t(0x40000 + (y * 256 + x) * 2 + 1)] = uint8_t(c >> 8);
        }
    }
    gpu_init();
    gpu3d_init();
    std::fill(memory().io.begin(), memory().io.end(), 0);
    std::fill(memory().oam.begin(), memory().oam.end(), 0);
    gpu3d_set_scale(2);
    gpu3d_set_widescreen(kWideMargin);
    write_io32(0x304, 0x820Fu);
    write_io32(0x000, (1u << 16) | (1u << 11) | (1u << 8) | (1u << 3) | 5u);  // mode 5, BG0 the 3D, BG3
    write_io16(0x00E, 3u | (1u << 2) | (1u << 7) | (1u << 14));               // BG3: direct colors, 256x256, last
    write_io16(0x030, 0x100), write_io16(0x036, 0x100);                       // BG3 as it is
    write_io32(0x350, 0);                                                     // the 3D is clear where nothing is drawn
    write_io16(0x354, 0x7FFFu);
    if (registers) registers();
    gpu_vblank();  // takes BG3's reference point
    set_identity_matrices();
    scene();
    gx_cmd(0x50, 0);
    gpu3d_frame_start();
    for (uint32_t y = 0; y < kScreenHeight; y++) gpu_render_line(y);
    gpu_vblank();
}

// Pixels of the side columns that are not black, and whether the 4:3 part shows the picture.
template <class Color>
int lit_sides(Color color) {
    const int stride = (kScreenWidth + 2 * kWideMargin) * 2;
    expect(g_presented.top_scale == 2 && g_presented.top_margin == kWideMargin, "picture: widescreen 2x");
    int lit = 0;
    for (int y = 0; y < kScreenHeight * 2; y++) {
        for (int x = 0; x < stride; x++) {
            const bool side = x < kWideMargin * 2 || x >= (kWideMargin + kScreenWidth) * 2;
            lit += side && (g_presented.top[size_t(y * stride + x)] & 0xFFFFFFu) != 0;
        }
    }
    const uint32_t red = g_presented.top[size_t(150 * 2 * stride + (kWideMargin + 20) * 2)] >> 19 & 31;
    expect(red == uint32_t(color(20, 150) & 31), "picture: the 4:3 part is not touched");
    return lit;
}

void test_picture_sides() {
    constexpr int kAll = kWideMargin * 2 * 2 * kScreenHeight * 2;
    auto quad = [](int16_t x0, int16_t x1) {
        gx_cmd(0x29, 0x001F00C0u);
        gx_cmd(0x2A, 0u);
        gx_cmd(0x20, 0x7FFFu);
        gx_cmd(0x40, 1u);
        vtx16(x0, 2000, 0), vtx16(x0, 1000, 0), vtx16(x1, 1000, 0), vtx16(x1, 2000, 0);
        gx_cmd(0x41);
    };
    auto map = [](int x, int y) { return uint16_t(((x * 7 + y * 13) % 23 + 4) | ((x * y) % 19 + 6) << 5 | 9 << 10); };
    auto sky = [](int x, int y) { return uint16_t((8 + y / 16 + ((x ^ y) & 1)) | 12 << 5 | 20 << 10); };  // dithered
    auto nothing = [] {};
    auto labels = [&] { quad(-3000, -1000), quad(500, 2500); };
    auto place = [&] {
        quad(-7168, 7168);
        gx_cmd(0x29, 0x001F00C0u), gx_cmd(0x20, 0x7FFFu), gx_cmd(0x40, 1u);
        vtx16(-7168, 900, 0), vtx16(-7168, -4096, 0), vtx16(7168, -4096, 0), vtx16(7168, 900, 0);
        gx_cmd(0x41);
    };
    draw_picture_scene(map, nothing);
    expect(lit_sides(map) == 0, "picture: a map with no 3D over it has black sides");
    draw_picture_scene(map, labels);
    expect(lit_sides(map) == 0, "picture: a map with names drawn by the 3D engine has black sides");
    draw_picture_scene(sky, nothing);
    expect(lit_sides(sky) == kAll, "picture: a plain sky goes on over the sides");
    draw_picture_scene(sky, labels);
    expect(lit_sides(sky) == kAll, "picture: a plain sky goes on beside a menu");
    draw_picture_scene(map, place);
    expect(gpu3d_sides_empty() == false, "picture: a place fills the sides");
    const int stride = (kScreenWidth + 2 * kWideMargin) * 2;
    expect((g_presented.top[size_t(150 * 2 * stride + 10)] & 0xFFFFFFu) == 0xFFFFFFu, "picture: the 3D of a place keeps its sides");

    // A fade to white goes over the black sides too, and so does a curtain in front of the map.
    auto sides_are = [&](uint32_t want, const char* what) {
        bool all = true;
        for (int y : {0, 90, 191}) {
            for (int x : {0, kWideMargin * 2 - 1, (kWideMargin + kScreenWidth) * 2, stride - 1})
                all &= (g_presented.top[size_t(y * 2 * stride + x)] & 0xFFFFFFu) == want;
        }
        expect(all, what);
    };
    draw_picture_scene(map, nothing, [] {
        write_io16(0x050, 0x00BFu);  // every layer brighter
        write_io16(0x054, 16u);      // to white
    });
    sides_are(0xFFFFFFu, "picture: a fade to white covers the black sides");
    draw_picture_scene(map, nothing, [] {
        // BG2 in front of the 3D: one pixel of the map's last row, never on the screen, enlarged over all of it.
        memory().vram[0x40000 + 255 * 512] = 0x1F, memory().vram[0x40000 + 255 * 512 + 1] = 0x80;
        write_io32(0x000, load32(memory().io.data()) | (1u << 10));
        write_io16(0x008, 1u);                                                    // the 3D after BG2
        write_io16(0x00C, (1u << 2) | (1u << 7) | (1u << 14));  // BG2: 256x256, first
        write_io16(0x020, 0), write_io16(0x026, 0);
        write_io32(0x028, 0), write_io32(0x02C, 255u << 8);
    });
    sides_are(0xFF0000u, "picture: a curtain in front of the map covers its sides");
    g_test_vram[int(VramArea::ABg)] = {};
}

// --- Smooth 3D over a menu drawn with the 3D engine ---------------------------------------------

// The course list of the training place: choosing another line changes the order the game draws its parts in.
// The picture in between shows each part at its new place, never on its way from another one's.
void test_menu_between() {
    gpu_init();
    gpu3d_init();
    std::fill(memory().io.begin(), memory().io.end(), 0);
    write_io32(0x350, 0);
    write_io16(0x354, 0x7FFFu);
    write_io16(0x060, 1u);  // textures
    for (int i = 0; i < 40 * 64; i++) {  // 40 textures of 8x8, one color each
        const uint16_t c = uint16_t(0x8000u | (i / 64 * 823 + 77));
        memory().vram[size_t(i * 2)] = uint8_t(c);
        memory().vram[size_t(i * 2 + 1)] = uint8_t(c >> 8);
    }
    gpu3d_set_scale(2);
    gpu3d_set_widescreen(0);
    gpu3d_set_interpolate(true);
    auto part = [](int x, int y, int w, int h, int texture) {  // native pixels from the centre
        gx_cmd(0x10, 1);
        gx_cmd(0x11);
        gx_cmd(0x1C, uint32_t(x * 32));
        gx_cmd(0x1C, uint32_t(y * 4096 / 96), 0);
        gx_cmd(0x29, 0x001F00C0u);
        gx_cmd(0x2A, 7u << 26 | uint32_t(texture * 16));
        gx_cmd(0x20, 0x7FFFu);
        gx_cmd(0x40, 1u);
        const int cx[4] = {-1, -1, 1, 1}, cy[4] = {1, -1, -1, 1};
        for (int i = 0; i < 4; i++) {
            texcoord(int16_t(cx[i] < 0 ? 0 : 128), int16_t(cy[i] > 0 ? 0 : 128));
            vtx16(int16_t(cx[i] * w * 16), int16_t(cy[i] * h * 4096 / 192), 0);
        }
        gx_cmd(0x41);
        gx_cmd(0x12, 1);
    };
    auto menu = [&](int chosen) {
        set_identity_matrices();
        part(-70, 40, 80, 70, chosen);  // its picture
        for (int i = 0; i < 6; i++) {
            if (i != chosen) part(60, 70 - i * 24, 90, 16, 10 + i);
        }
        part(60, 70 - chosen * 24, 90, 16, 20 + chosen);  // the chosen line, last
        part(-70, -50, 80, 30, 30 + chosen);              // its words
        gx_cmd(0x50, 0);
    };
    auto shown = [] {
        std::vector<uint16_t> out;
        for (uint32_t y = 0; y < kScreenHeight * 2; y++) {
            const uint16_t* color = gpu3d_hi_row_color(y);
            const uint8_t* alpha = gpu3d_hi_row_alpha(y);
            for (int x = 0; x < kScreenWidth * 2; x++) out.push_back(alpha[x] ? color[x] | 0x8000u : 0);
        }
        return out;
    };
    menu(0);
    gpu3d_frame_start();
    gpu3d_frame_start();
    for (int chosen : {1, 2, 5, 0, 4}) {
        menu(chosen);
        gpu3d_frame_start();
        const std::vector<uint16_t> between = shown();
        expect(gpu3d_between_shown() < 1, "menu: a picture in between is shown");
        gpu3d_frame_start();
        const std::vector<uint16_t> after = shown();
        expect(std::count(after.begin(), after.end(), 0) == 512 * 384 - 66560, "menu: all its parts are drawn");
        expect(between == after, "menu: nothing slides when another line is chosen");
    }
    gpu3d_set_interpolate(false);
    gpu3d_set_scale(1);
    setup_vram();
}

}  // namespace

int main() {
    setup_vram();
    test_r14_wide_touch_lifted_beyond_and_reset();
    test_r09_side_pixel_and_obj_window_widescreen();
    test_r15_big_lines_reset_and_bounds();
    test_r29_r30_empty_offscreen_and_bit_identical();
    test_aud_ds5_fast_forward_exit_fade();
    test_art2d_outlines();
    test_redrawn_picture();
    test_picture_sides();
    test_menu_between();

    if (g_failures == 0) {
        std::printf("ok\n");
        return 0;
    }
    std::printf("%d failure(s)\n", g_failures);
    return 1;
}
