// DS Wave 9 unit tests (roadmap 1.8.b, 1.7.c):
// - R-31: 3D decoded texture cache with per-granule VRAM/palette generation invalidation,
//         bit-for-bit identity vs fresh decode, format 7/3/5 coverage, DMA upload, savestate load
//         invalidation, and bounded LRU memory/entry eviction.
// - R-50: persistent LCS scratch buffer in blend_segments() across dynamic-object interpolation
//         frames and cleanup on disable.
// - R-21: int64_t clip_to_plane() with extreme INT32_MIN/INT32_MAX clip coordinates under ASan/UBSan.
// - R-32: 3D and 2D high-res buffer capacity release on scale/widescreen downscale and 1x fallback.
//
// Compiled directly against runtime/src/vram.cpp, runtime/src/memory.cpp, runtime/src/io.cpp,
// runtime/src/gpu3d.cpp, runtime/src/gpu2d.cpp, and runtime/src/pool.cpp by
// tools/tests/test_vram_cache.py (both -O2 and ASan/UBSan).
#include <algorithm>
#include <climits>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <string>
#include <vector>

#include "pool.h"
#include "pxi.h"
#include "runtime.h"
#include "widescreen.h"

namespace ntr {

// --- Minimal runtime stubs for standalone vram + memory + io + gpu3d + gpu2d testing ---------

void log_printf(const char*, ...) {}
void raise_irq(uint32_t) {}
uint32_t trace_last() { return 0; }
void trace_dump_ring() {}
Cpu& cpu() {
    static Cpu c{};
    return c;
}

uint32_t pxi_recv_word() { return 0; }
uint32_t pxi_sync_from_arm7() { return 0; }
uint32_t pxi_fifo_status() { return 0; }
void pxi_send_word(uint32_t) {}
void pxi_clear_send_fifo() {}
void pxi_sync_from_arm9(uint32_t, bool) {}

uint16_t timer_read_counter(int) { return 0; }
void timer_write(int, uint16_t, uint16_t) {}
void advance_time(uint64_t) {}
uint32_t current_vcount() { return 0; }
bool in_hblank() { return false; }
uint32_t rom_read32(uint32_t) { return 0; }
uint16_t host_keyinput() { return 0x03FFu; }

std::filesystem::path fs_path(const std::string& utf8) { return std::filesystem::path(utf8); }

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
void text_tags_copy(uint32_t, uint32_t, uint32_t) {}
void text_tags_clear(uint32_t, uint32_t) {}

bool g_test_ff = false;
bool g_test_light = false;
double g_test_load = 0.0;
bool host_fast_forward() { return g_test_ff; }
bool host_fast_forward_shows() { return false; }
bool host_light_frame() { return g_test_light; }
double host_frame_load() { return g_test_load; }

struct Presented {
    std::vector<uint32_t> top;
    int top_scale = 0, top_margin = 0;
};
Presented g_presented;

void host_present(const uint32_t* top, int top_scale, int top_margin, const uint32_t*, int, int) {
    const size_t n = size_t(kScreenWidth + 2 * top_margin) * kScreenHeight * top_scale * top_scale;
    g_presented.top.assign(top, top + n);
    g_presented.top_scale = top_scale;
    g_presented.top_margin = top_margin;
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

// Write a VRAMCNT byte through the real MMIO path (triggers vram_remap()).
void write_vramcnt(uint32_t io_off, uint8_t val) {
    wr8(0x04000000u + io_off, val);
}

void gx_cmd(uint32_t id) { gpu3d_write(0x04000400u + id * 4u, 0); }
void gx_cmd(uint32_t id, uint32_t a0) { gpu3d_write(0x04000400u + id * 4u, a0); }
void gx_cmd(uint32_t id, uint32_t a0, uint32_t a1) {
    gpu3d_write(0x04000400u + id * 4u, a0);
    gpu3d_write(0x04000400u + id * 4u, a1);
}

uint32_t pack16(int16_t lo, int16_t hi) { return uint32_t(uint16_t(lo)) | (uint32_t(uint16_t(hi)) << 16); }
void vtx16(int16_t x, int16_t y, int16_t z) { gx_cmd(0x23, pack16(x, y), uint16_t(z)); }
void texcoord(int16_t s, int16_t t) { gx_cmd(0x22, pack16(s, t)); }

void set_identity_matrices() {
    for (uint32_t mode = 0; mode < 4; mode++) {
        gx_cmd(0x10, mode);
        gx_cmd(0x15);
    }
    gx_cmd(0x60, 0u | (0u << 8) | (255u << 16) | (191u << 24));
}

void setup_basic_3d() {
    write_io32(0x350, 0x00000000u);  // black clear, alpha 0
    write_io16(0x354, 0x7FFFu);
    write_io16(0x340, 0u);
    write_io16(0x60, 0x0001u);  // textures enabled
}

uint64_t fnv1a(const void* data, size_t n, uint64_t h = 0xCBF29CE484222325ull) {
    const auto* p = static_cast<const uint8_t*>(data);
    for (size_t i = 0; i < n; i++) h = (h ^ p[i]) * 0x100000001B3ull;
    return h;
}

uint64_t hash_hi_frame(int scale, int margin) {
    const int w = (kScreenWidth + 2 * margin) * scale;
    const int h = kScreenHeight * scale;
    uint64_t hval = 0xCBF29CE484222325ull;
    for (int y = 0; y < h; y++) {
        hval = fnv1a(gpu3d_hi_row_color(y), size_t(w) * sizeof(uint16_t), hval);
        hval = fnv1a(gpu3d_hi_row_alpha(y), size_t(w), hval);
    }
    return hval;
}

void submit_textured_quad(uint32_t teximage, uint32_t palette, int16_t x0, int16_t x1, int16_t y0, int16_t y1,
                          int16_t tex_w, int16_t tex_h) {
    gx_cmd(0x2A, teximage);
    gx_cmd(0x2B, palette);
    gx_cmd(0x29, 0x001F10C0u | (1u << 24));
    gx_cmd(0x40, 1);  // quad
    gx_cmd(0x20, 0x7FFFu);
    texcoord(0, 0);
    vtx16(x0, y1, 0);
    texcoord(int16_t(tex_w * 16), 0);
    vtx16(x1, y1, 0);
    texcoord(int16_t(tex_w * 16), int16_t(tex_h * 16));
    vtx16(x1, y0, 0);
    texcoord(0, int16_t(tex_h * 16));
    vtx16(x0, y0, 0);
    gx_cmd(0x41);
}

void fill_lcdc_direct32(uint32_t lcdc_addr, uint16_t color) {
    const uint16_t px = uint16_t(0x8000u | (color & 0x7FFFu));
    for (uint32_t i = 0; i < 32u * 32u; i++) wr16(lcdc_addr + i * 2u, px);
}

void fill_lcdc_4bpp32(uint32_t lcdc_addr, uint8_t nibble) {
    const uint8_t pair = uint8_t((nibble & 0xFu) | ((nibble & 0xFu) << 4));
    for (uint32_t i = 0; i < 32u * 32u / 2u; i++) wr8(lcdc_addr + i, pair);
}

// --- 1. R-31: Cache hits, per-granule VRAM & palette invalidation, DMA, format 5 ------------

void test_r31_cache_hit_and_invalidation() {
    std::fill(memory().io.begin(), memory().io.end(), 0);
    std::fill(memory().vram.begin(), memory().vram.end(), 0);
    memory_init();
    gpu_init();
    gpu3d_init();
    gpu3d_tex_cache_set_limit(0, 0);
    gpu3d_set_scale(2);
    gpu3d_set_widescreen(0);
    gpu3d_set_threads(2);
    setup_basic_3d();

    // Map Banks A, B, E to LCDC to upload initial textures and palette via real CPU writes.
    write_vramcnt(0x240, 0x80u);  // Bank A LCDC (0x06800000)
    write_vramcnt(0x241, 0x80u);  // Bank B LCDC (0x06820000)
    write_vramcnt(0x244, 0x80u);  // Bank E LCDC (0x06880000)

    // Bank A offset 0x0000: 32x32 direct-color RED (0x001F).
    fill_lcdc_direct32(0x06800000u, 0x001Fu);
    // Bank A offset 0x4000: 32x32 4bpp paletted (index 1 everywhere).
    fill_lcdc_4bpp32(0x06804000u, 1u);
    // Bank B offset 0x0000 (Texture 0x20000): 32x32 direct-color GREEN (0x03E0).
    fill_lcdc_direct32(0x06820000u, 0x03E0u);
    // Bank E offset 0x0000 (TexPalette 0x0000): palette slot 0, entry 1 = BLUE (0x7C00).
    wr16(0x06880002u, 0x7C00u);

    // Map Bank A -> Texture slot 0 (MST=3, OFS=0), Bank B -> Texture slot 1 (MST=3, OFS=1),
    // Bank E -> TexPalette (MST=3).
    write_vramcnt(0x240, 0x83u);
    write_vramcnt(0x241, 0x8Bu);
    write_vramcnt(0x244, 0x83u);

    // Teximage params (32x32 -> size bits 2 and 2).
    const uint32_t tex_a_direct = (7u << 26) | (2u << 20) | (2u << 23) | (0x00000u >> 3);
    const uint32_t tex_a_pal4 = (3u << 26) | (2u << 20) | (2u << 23) | (0x04000u >> 3);
    const uint32_t tex_b_direct = (7u << 26) | (2u << 20) | (2u << 23) | (0x20000u >> 3);

    auto draw_three = [&]() {
        set_identity_matrices();
        submit_textured_quad(tex_a_direct, 0, -3800, -1400, -2000, 2000, 32, 32);
        submit_textured_quad(tex_b_direct, 0, -1200, 1200, -2000, 2000, 32, 32);
        submit_textured_quad(tex_a_pal4, 0, 1400, 3800, -2000, 2000, 32, 32);
        gx_cmd(0x50, 0);
        gpu3d_frame_start();
    };

    // Frame 1: cold cache -> 3 misses, 0 hits.
    draw_three();
    auto st = gpu3d_tex_cache_stats();
    expect(st.misses == 3 && st.hits == 0 && st.entries == 3, "R-31: cold frame decodes 3 unique textures");
    const uint64_t h1 = hash_hi_frame(2, 0);
    expect(gpu3d_line_color(96)[40] == 0x001Fu, "R-31: Bank A direct texture renders RED");
    expect(gpu3d_line_color(96)[128] == 0x03E0u, "R-31: Bank B direct texture renders GREEN");
    expect(gpu3d_line_color(96)[216] == 0x7C00u, "R-31: Bank A paletted texture renders BLUE");

    // Frame 2: unchanged VRAM -> 3 hits, 0 new misses, bit-for-bit identical output.
    draw_three();
    st = gpu3d_tex_cache_stats();
    expect(st.hits == 3 && st.misses == 3, "R-31: unchanged VRAM achieves 100% cache hit rate");
    expect(hash_hi_frame(2, 0) == h1, "R-31: cached frame is 100% bit-for-bit identical to cold decode");

    // Frame 3: remap unrelated Bank H (Engine B BG) -> Texture/TexPalette generations unchanged.
    write_vramcnt(0x248, 0x81u);
    draw_three();
    st = gpu3d_tex_cache_stats();
    expect(st.hits == 6 && st.misses == 3, "R-31: unrelated Bank H remap does not flush 3D texture cache");
    expect(hash_hi_frame(2, 0) == h1, "R-31: output still bit-identical after Bank H remap");

    // Frame 4: mutate ONLY Bank B (slot 1) via VRAMCNT -> LCDC -> write YELLOW (0x03FF) -> Texture.
    write_vramcnt(0x241, 0x80u);
    fill_lcdc_direct32(0x06820000u, 0x03FFu);
    write_vramcnt(0x241, 0x8Bu);
    draw_three();
    st = gpu3d_tex_cache_stats();
    expect(st.hits == 8 && st.misses == 4,
           "R-31: mutating Bank B invalidates only Bank B texture while Bank A textures stay cached");
    const uint64_t h4 = hash_hi_frame(2, 0);
    expect(h4 != h1 && gpu3d_line_color(96)[128] == 0x03FFu, "R-31: mutated Bank B renders YELLOW");
    gpu3d_invalidate_textures();
    draw_three();
    expect(hash_hi_frame(2, 0) == h4, "R-31: mutated Bank B frame matches fresh decode bit-for-bit");

    // Frame 5: mutate ONLY TexPalette Bank E -> paletted texture misses, direct-color textures hit!
    st = gpu3d_tex_cache_stats();
    const uint64_t hits_before_pal = st.hits;
    const uint64_t misses_before_pal = st.misses;
    write_vramcnt(0x244, 0x80u);
    wr16(0x06880002u, 0x7C1Fu);  // MAGENTA
    write_vramcnt(0x244, 0x83u);
    draw_three();
    st = gpu3d_tex_cache_stats();
    expect(st.hits == hits_before_pal + 2 && st.misses == misses_before_pal + 1,
           "R-31: TexPalette write invalidates paletted texture only, keeping format-7 direct textures cached");
    const uint64_t h5 = hash_hi_frame(2, 0);
    expect(gpu3d_line_color(96)[216] == 0x7C1Fu, "R-31: mutated palette renders MAGENTA");
    gpu3d_invalidate_textures();
    draw_three();
    expect(hash_hi_frame(2, 0) == h5, "R-31: mutated palette frame matches fresh decode bit-for-bit");

    // Frame 6: DMA upload to Bank A (slot 0) via REG_DMA0 -> CYAN (0x7FE0).
    for (uint32_t i = 0; i < 32u * 32u; i++) wr16(0x02010000u + i * 2u, 0xFFE0u);  // alpha|CYAN in main RAM
    write_vramcnt(0x240, 0x80u);  // Bank A LCDC
    wr32(0x040000B0u, 0x02010000u);  // DMA0SAD
    wr32(0x040000B4u, 0x06800000u);  // DMA0DAD (Bank A LCDC)
    wr32(0x040000B8u, 0x84000000u | (32u * 32u / 2u));  // enable | 32-bit | 512 words
    write_vramcnt(0x240, 0x83u);  // Bank A Texture
    draw_three();
    expect(gpu3d_line_color(96)[40] == 0x7FE0u, "R-31: DMA upload to Bank A invalidates cache and renders CYAN");

    // Frame 7: Format 5 (4x4 compressed) texture depends on Bank A texels, Bank B slot-1 info, and TexPalette.
    // Put an 8x8 format-5 texture at Bank A offset 0x8000 (16 bytes), whose slot-1 info lives at
    // 0x20000 + (0x8000 >> 1) = 0x24000 (Bank B offset 0x4000).
    write_vramcnt(0x240, 0x80u);
    write_vramcnt(0x241, 0x80u);
    write_vramcnt(0x244, 0x80u);
    for (uint32_t i = 0; i < 16; i++) wr8(0x06808000u + i, 0x00u);  // all code 0 -> color(0)
    for (uint32_t i = 0; i < 4; i++) wr16(0x06824000u + i * 2u, uint16_t(0x8000u | 0u));  // mode 2, pal offset 0
    wr16(0x06880100u, 0x001Fu);  // pal 0x10 (0x100) color 0 = RED
    wr16(0x06880108u, 0x03E0u);  // pal 0x10 + 2*4 color 0 = GREEN
    write_vramcnt(0x240, 0x83u);
    write_vramcnt(0x241, 0x8Bu);
    write_vramcnt(0x244, 0x83u);
    const uint32_t tex_fmt5 = (5u << 26) | (0u << 20) | (0u << 23) | (0x08000u >> 3);  // 8x8 format 5
    auto draw_fmt5 = [&]() {
        set_identity_matrices();
        submit_textured_quad(tex_fmt5, 0x10u, -2000, 2000, -2000, 2000, 8, 8);
        gx_cmd(0x50, 0);
        gpu3d_frame_start();
    };
    draw_fmt5();
    expect(gpu3d_line_color(96)[128] == 0x001Fu, "R-31: format-5 compressed texture renders RED");
    const uint64_t f5_hits0 = gpu3d_tex_cache_stats().hits;
    draw_fmt5();
    expect(gpu3d_tex_cache_stats().hits == f5_hits0 + 1, "R-31: unchanged format-5 texture hits cache");
    // Change ONLY slot-1 palette-index word in Bank B to point +2*4 bytes -> GREEN!
    write_vramcnt(0x241, 0x80u);
    for (uint32_t i = 0; i < 4; i++) wr16(0x06824000u + i * 2u, uint16_t(0x8000u | 2u));
    write_vramcnt(0x241, 0x8Bu);
    draw_fmt5();
    expect(gpu3d_line_color(96)[128] == 0x03E0u, "R-31: format-5 invalidates when slot-1 info in Bank B changes");
    // Change ONLY TexPalette Bank E -> WHITE!
    write_vramcnt(0x244, 0x80u);
    wr16(0x06880108u, 0x7FFFu);
    write_vramcnt(0x244, 0x83u);
    draw_fmt5();
    expect(gpu3d_line_color(96)[128] == 0x7FFFu, "R-31: format-5 invalidates when TexPalette changes");
}

// --- 2. R-31: Savestate load invalidates texture cache even with identical VRAMCNT ----------

void test_r31_savestate_invalidation() {
    std::fill(memory().io.begin(), memory().io.end(), 0);
    std::fill(memory().vram.begin(), memory().vram.end(), 0);
    memory_init();
    gpu_init();
    gpu3d_init();
    gpu3d_set_scale(2);
    gpu3d_set_widescreen(0);
    gpu3d_set_threads(1);
    setup_basic_3d();

    write_vramcnt(0x240, 0x80u);
    fill_lcdc_direct32(0x06800000u, 0x001Fu);  // RED
    write_vramcnt(0x240, 0x83u);

    const uint32_t tex0 = (7u << 26) | (2u << 20) | (2u << 23);
    auto draw = [&]() {
        set_identity_matrices();
        submit_textured_quad(tex0, 0, -2000, 2000, -2000, 2000, 32, 32);
        gx_cmd(0x50, 0);
        gpu3d_frame_start();
    };

    draw();
    expect(gpu3d_line_color(96)[128] == 0x001Fu, "R-31 savestate: initial render is RED");

    std::vector<uint8_t> saved;
    {
        StateIo saver(saved, false);
        memory_state(saver);
        gpu3d_state(saver);
        expect(saver.ok(), "R-31 savestate: save succeeds");
    }

    // Overwrite Bank A with GREEN and render so cache holds GREEN at VRAMCNT_A = 0x83.
    write_vramcnt(0x240, 0x80u);
    fill_lcdc_direct32(0x06800000u, 0x03E0u);  // GREEN
    write_vramcnt(0x240, 0x83u);
    draw();
    expect(gpu3d_line_color(96)[128] == 0x03E0u, "R-31 savestate: overwritten render is GREEN");

    // Load RED savestate back (VRAMCNT_A is 0x83 both before and after load!).
    {
        StateIo loader(saved, true);
        memory_state(loader);
        gpu3d_state(loader);
        expect(loader.ok(), "R-31 savestate: load succeeds");
    }
    draw();
    expect(gpu3d_line_color(96)[128] == 0x001Fu,
           "R-31 savestate: gpu3d_state load invalidates texture cache and renders RED");
}

// --- 3. R-31/R-32: Bounded LRU memory and entry eviction ------------------------------------

void test_r31_lru_cap() {
    std::fill(memory().io.begin(), memory().io.end(), 0);
    std::fill(memory().vram.begin(), memory().vram.end(), 0);
    memory_init();
    gpu_init();
    gpu3d_init();
    gpu3d_set_scale(2);
    gpu3d_set_widescreen(0);
    gpu3d_set_threads(1);
    setup_basic_3d();

    // Populate 10 distinct 32x32 direct-color textures (2 KiB raw each, 4 KiB decoded each) in Bank A.
    write_vramcnt(0x240, 0x80u);
    for (uint32_t idx = 0; idx < 10; idx++) {
        fill_lcdc_direct32(0x06800000u + idx * 2048u, uint16_t(1u + idx * 3u));
    }
    write_vramcnt(0x240, 0x83u);

    // Cap cache to 16 KiB (4 decoded 32x32 textures) and 4 entries.
    constexpr size_t kCapBytes = 16u * 1024u;
    constexpr size_t kCapEntries = 4;
    gpu3d_tex_cache_set_limit(kCapBytes, kCapEntries);

    auto draw_idx = [&](uint32_t idx) {
        const uint32_t tex = (7u << 26) | (2u << 20) | (2u << 23) | ((idx * 2048u) >> 3);
        set_identity_matrices();
        submit_textured_quad(tex, 0, -2000, 2000, -2000, 2000, 32, 32);
        gx_cmd(0x50, 0);
        gpu3d_frame_start();
    };

    // Load textures 0, 1, 2, 3 -> fills cap exactly (4 entries, 16 KiB).
    for (uint32_t i = 0; i < 4; i++) draw_idx(i);
    auto st = gpu3d_tex_cache_stats();
    expect(st.entries == 4 && st.bytes <= kCapBytes && st.evictions == 0,
           "R-31 LRU: 4 textures fill 16 KiB cap with 0 evictions");

    // Touch texture 0 so texture 1 becomes least-recently-used.
    draw_idx(0);
    st = gpu3d_tex_cache_stats();
    expect(st.hits == 1, "R-31 LRU: touching texture 0 is a cache hit");

    // Load texture 4 -> must evict texture 1 (LRU), keeping texture 0 hot!
    draw_idx(4);
    st = gpu3d_tex_cache_stats();
    expect(st.entries <= kCapEntries && st.bytes <= kCapBytes && st.evictions == 1,
           "R-31 LRU: loading 5th texture evicts 1 entry and stays within cap");

    // Texture 0 should still be a hit; texture 1 should now be a miss.
    const uint64_t hits_before = st.hits, misses_before = st.misses;
    draw_idx(0);
    st = gpu3d_tex_cache_stats();
    expect(st.hits == hits_before + 1 && st.misses == misses_before,
           "R-31 LRU: recently refreshed texture 0 survives eviction");
    draw_idx(1);
    st = gpu3d_tex_cache_stats();
    expect(st.misses == misses_before + 1, "R-31 LRU: least-recently-used texture 1 was evicted");

    // Sweep remaining textures 5..9 and verify bounds always hold.
    for (uint32_t i = 5; i < 10; i++) {
        draw_idx(i);
        st = gpu3d_tex_cache_stats();
        expect(st.entries <= kCapEntries && st.bytes <= kCapBytes, "R-31 LRU: cap strictly respected on every frame");
    }
    gpu3d_tex_cache_set_limit(0, 0);
}

// --- 4. R-50: Persistent LCS buffer in blend_segments() + release on disable ----------------

void test_r50_persistent_lcs_and_release() {
    std::fill(memory().io.begin(), memory().io.end(), 0);
    memory_init();
    gpu_init();
    gpu3d_init();
    gpu3d_set_scale(2);
    gpu3d_set_widescreen(0);
    gpu3d_set_threads(1);
    gpu3d_set_interpolate(true);
    setup_basic_3d();

    auto submit_objects = [&](int count, int16_t dx, bool include_extra) {
        set_identity_matrices();
        gx_cmd(0x10, 1);  // MODELVIEW
        gx_cmd(0x2A, 0);
        for (int i = 0; i < count; i++) {
            if (include_extra && i == 4) {
                // An object of another shape in the middle of the list.
                gx_cmd(0x11);
                gx_cmd(0x29, 0x001F10C0u | (9u << 24));
                gx_cmd(0x40, 0);  // triangle (different shape from quads)
                gx_cmd(0x20, 0x03E0u);
                vtx16(int16_t(-400 + dx), 400, 0);
                vtx16(int16_t(400 + dx), 400, 0);
                vtx16(dx, -400, 0);
                gx_cmd(0x41);
                gx_cmd(0x12, 1);
            }
            gx_cmd(0x11);  // MTX_PUSH
            gx_cmd(0x29, 0x001F10C0u | (uint32_t(1 + (i % 7)) << 24));
            gx_cmd(0x40, 1);  // quad
            gx_cmd(0x20, uint16_t(0x001Fu + i));
            const int16_t ox = int16_t(-3000 + i * 400 + dx);
            vtx16(ox, 800, 0);
            vtx16(int16_t(ox + 300), 800, 0);
            vtx16(int16_t(ox + 300), -800, 0);
            vtx16(ox, -800, 0);
            gx_cmd(0x41);
            gx_cmd(0x12, 1);  // MTX_POP
        }
        gx_cmd(0x50, 0);
        gpu3d_frame_start();
        gpu3d_frame_start();  // shown for two DS frames, as the games do
    };

    submit_objects(12, 0, false);
    submit_objects(12, 40, true);   // an object more
    submit_objects(12, 80, false);  // and gone again
    const size_t cap_with_interp = gpu3d_buffer_capacity_bytes();
    expect(cap_with_interp > 0, "R-50: interpolation allocates the frame in between");

    gpu3d_set_interpolate(false);
    const size_t cap_without_interp = gpu3d_buffer_capacity_bytes();
    expect(cap_without_interp < cap_with_interp,
           "R-50/R-32: disabling interpolate_3d releases it and the kept frames");
}

// --- 5. R-21: clip_to_plane int64_t safety with extreme INT32_MIN/INT32_MAX under UBSan -----

void test_r21_clip_to_plane_extreme_coords() {
    std::fill(memory().io.begin(), memory().io.end(), 0);
    memory_init();
    gpu_init();
    gpu3d_init();
    gpu3d_set_scale(1);
    gpu3d_set_threads(1);
    setup_basic_3d();
    write_io16(0x60, 0x0000u);  // untextured

    for (int margin : {0, kWideMargin, kUltrawideMargin}) {
        gpu3d_set_widescreen(margin);
        set_identity_matrices();
        // Load a projection matrix whose components push clip coordinates to INT32_MAX / INT32_MIN.
        // With VTX_16 = (-32768, 32767, 0) and M[0]=0x10000000:
        // (-32768 * 0x10000000LL) >> 12 = -0x80000000LL == INT32_MIN!
        gx_cmd(0x10, 0);  // PROJ
        uint32_t proj[16] = {};
        proj[0] = 0x10000000u;
        proj[5] = 0x10000000u;
        proj[10] = 0x10000000u;
        proj[15] = 0x00001000u;
        for (uint32_t word : proj) gpu3d_write(0x04000400u + 0x16u * 4u, word);

        gx_cmd(0x2A, 0);
        // Bit 12 = far-plane clipping allowed; front + back faces enabled.
        gx_cmd(0x29, 0x001F10C0u | (1u << 24));
        gx_cmd(0x40, 0);  // triangle spanning [-INT32_MIN, +INT32_MAX] across all clip planes
        gx_cmd(0x20, 0x001Fu);
        vtx16(INT16_MIN, INT16_MIN, INT16_MIN);
        vtx16(INT16_MAX, INT16_MIN, INT16_MAX);
        vtx16(0, INT16_MAX, 0);
        gx_cmd(0x41);

        // Second triangle with huge negative w and positive w to exercise crossing w=0 + clip edges.
        proj[15] = 0x7FFFFFFFu;
        gx_cmd(0x10, 0);
        for (uint32_t word : proj) gpu3d_write(0x04000400u + 0x16u * 4u, word);
        gx_cmd(0x40, 0);
        gx_cmd(0x20, 0x03E0u);
        vtx16(INT16_MIN, 0, INT16_MIN);
        vtx16(INT16_MAX, 0, INT16_MAX);
        vtx16(0, INT16_MAX, 0);
        gx_cmd(0x41);

        gx_cmd(0x50, 0);
        gpu3d_frame_start();
        // Center pixel of the giant front-facing triangle must be drawn without crash/UB.
        expect(gpu3d_line_alpha(96)[128] == 31, "R-21: extreme INT32_MIN/INT32_MAX triangle clips cleanly");
    }
}

// --- 6. R-32: 3D & 2D buffer capacities shrink when downscaling / disabling widescreen ------

void test_r32_buffer_capacity_shrinks() {
    std::fill(memory().io.begin(), memory().io.end(), 0);
    memory_init();
    gpu_init();
    gpu3d_init();
    gpu3d_set_threads(1);
    setup_basic_3d();
    write_io32(0x304, 0x820Fu);     // POWCNT1: LCD + 2D A + 3D + A on top
    write_io32(0x000, 0x00010108u); // Engine A: BG0 3D enabled
    write_io32(0x350, (31u << 16) | 0x001Fu);

    auto run_frames = [&](int scale, int margin, int count) {
        gpu3d_set_scale(scale);
        gpu3d_set_widescreen(margin);
        for (int f = 0; f < count; f++) {
            set_identity_matrices();
            gx_cmd(0x2A, 0);
            gx_cmd(0x29, 0x001F10C0u | (1u << 24));
            gx_cmd(0x40, 1);
            gx_cmd(0x20, 0x03E0u);
            vtx16(-2000, 2000, 0);
            vtx16(2000, 2000, 0);
            vtx16(2000, -2000, 0);
            vtx16(-2000, -2000, 0);
            gx_cmd(0x41);
            gx_cmd(0x50, 0);
            gpu3d_frame_start();
            for (uint32_t y = 0; y < kScreenHeight; y++) gpu_render_line(y);
            gpu_vblank();
        }
    };

    // High-res 4x ultrawide (448*4 x 192*4) -> large 3D + 2D buffers.
    run_frames(4, kUltrawideMargin, 2);
    const size_t cap3d_4x = gpu3d_buffer_capacity_bytes();
    const size_t cap2d_4x = gpu2d_big_capacity_bytes();
    expect(cap3d_4x > (20u << 20), "R-32: 4x ultrawide allocates > 20 MiB of 3D buffers");
    expect(cap2d_4x > (5u << 20), "R-32: 4x ultrawide allocates > 5 MiB of 2D enlarged buffers");

    // Downscale to 2x 4:3 -> both 3D and 2D buffers must shrink capacity dramatically!
    // (2D keeps its fixed 192-line BigLine metadata per engine while >4 MiB of pixel buffer drops.)
    run_frames(2, 0, 2);
    const size_t cap3d_2x = gpu3d_buffer_capacity_bytes();
    const size_t cap2d_2x = gpu2d_big_capacity_bytes();
    expect(cap3d_2x < cap3d_4x / 4, "R-32: lowering 4x ultrawide -> 2x 4:3 shrinks 3D buffer capacity by >4x");
    expect(cap2d_2x < cap2d_4x / 2 && (cap2d_4x - cap2d_2x) > (4u << 20),
           "R-32: lowering 4x ultrawide -> 2x 4:3 shrinks 2D enlarged pixel buffer by >4 MiB");

    // Downscale to 1x 4:3 -> 2D enlarged buffers freed completely, 3D cache cleared, 3D capacity shrunk.
    run_frames(1, 0, 2);
    const size_t cap3d_1x = gpu3d_buffer_capacity_bytes();
    const size_t cap2d_1x = gpu2d_big_capacity_bytes();
    const auto st = gpu3d_tex_cache_stats();
    expect(cap2d_1x == 0, "R-32: native 1x 4:3 releases all 2D enlarged buffers");
    expect(st.entries == 0 && st.bytes == 0, "R-32: native 1x releases 3D texture cache");
    expect(cap3d_1x < cap3d_2x / 2, "R-32: lowering 2x -> 1x shrinks 3D buffer capacity by >2x");
}

}  // namespace

int main() {
    test_r31_cache_hit_and_invalidation();
    test_r31_savestate_invalidation();
    test_r31_lru_cap();
    test_r50_persistent_lcs_and_release();
    test_r21_clip_to_plane_extreme_coords();
    test_r32_buffer_capacity_shrinks();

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
