// Headless C++ unit tests for DS Wave 12 (R-22, R-24, R-33, R-34, R-43, AUD-DS-12, DS-I11, DS-T01).
//
// Compiled directly against the real runtime modules (vram.cpp, memory.cpp, gpu2d.cpp,
// gpu3d.cpp, pool.cpp, arm7_sound.cpp, mod_music.cpp, timing.cpp, thread.cpp, fiber.cpp)
// under both Release (-O2) and ASan/UBSan by tools/tests/test_gpu2d_audio.py:
// - VRAM bank remapping, LCDC vs mapped windows, per-granule monotonic generations.
// - GPU2D: exhaustive bit-for-bit verification of all 32,768 BGR555 LUT entries, master
//   brightness, 2D layered composition / alpha blending / windows / display capture,
//   Engine A vs Engine B DISPCNT bit 22 masking (R-22), and zero-reallocation steady-state
//   build_big_line() with hoisted 2D/3D composition (R-34, R-33).
// - GPU3D: Z-buffer (+/-0x200) vs W-buffer (+/-0xFF) DEPTH_TEST_EQUAL boundaries (R-24),
//   BOX_TEST in 4:3, 16:9 full viewport, and sub-viewports, polygon clipping (including far
//   plane and extreme INT32 coordinates), POS_TEST / VEC_TEST, and SSE2 streaming clear
//   head/tail correctness at 16:10 / 16:9 odd & non-multiple-of-4 scales (R-33).
// - Audio stack (AUD-DS-12): IMA-ADPCM loop_start == 0 and == 4 without underflow (AUD-DS-2),
//   audio_fade symmetry and edge cases (AUD-DS-4), mod_music empty / length == 0 / bounds
//   (AUD-DS-6), bank_at strict uint32 / kRamEnd bounds (AUD-DS-9), and lock-free atomic
//   MusicLoadState handoff (AUD-DS-8).
// - Kernel (DS-I11): timing clock monotonicity, VCount/HBlank/VBlank/Timer IRQs, concurrent
//   atomic now_cycles() reader, near-UINT64_MAX advance_time & sound_advance saturation,
//   and OSThread fiber recycling across 300 distinct create/exit lifecycles without leaking.
#include <algorithm>
#include <atomic>
#include <chrono>
#include <climits>
#include <cmath>
#include <cstdarg>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <limits>
#include <map>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

#include "audio_pacer.h"
#include "fiber.h"
#include "pool.h"
#include "pxi.h"
#include "runtime.h"
#include "widescreen.h"

namespace ntr {

// Internal runtime functions exercised directly by unit tests.
std::string sound_bank_at(uint32_t addr, bool& music);
struct MusicLoadState;
std::shared_ptr<MusicLoadState> music_load_track_slot(const std::string& name);
bool music_slot_ready(const MusicLoadState& slot);
std::shared_ptr<const MusicTrack> music_slot_take(const MusicLoadState& slot);

void hle_os_save_context(Cpu& c, GuestFn);
void hle_os_load_context(Cpu& c, GuestFn);
void hle_os_init_context(Cpu& c, GuestFn orig);

// --- Minimal runtime stubs for standalone linked runtime modules -----------------------------

bool g_savestate_pending = false;
void savestate_poll() {}
#ifdef _WIN32
void diag_fatal_exception(void*, void*) {}
#endif
void check_interrupts(Cpu&) {}
void arm7_vblank() {}
void arm7_wm_line(uint32_t) {}
void irq_leave_for_switch() {}
void irq_resume_after_switch() {}

uint32_t io_read32(uint32_t addr) {
    if (addr >= 0x04000000u && addr - 0x04000000u + 4u <= kIoSize) {
        return load32(memory().io.data() + (addr - 0x04000000u));
    }
    return 0;
}
void io_write32(uint32_t addr, uint32_t value, uint32_t mask) {
    if (addr >= 0x04000000u && addr - 0x04000000u + 4u <= kIoSize) {
        uint8_t* dst = memory().io.data() + (addr - 0x04000000u);
        store32(dst, (load32(dst) & ~mask) | (value & mask));
    }
}

uint32_t trace_last() { return 0; }
void trace_dump_ring() {}

Cpu& cpu() {
    static Cpu c{};
    return c;
}

uint32_t cpsr_read(const Cpu& c) {
    return (c.n << 31) | (c.z << 30) | (c.c << 29) | (c.v << 28) | (c.q << 27) | (c.irq_off << 7) |
           (c.fiq_off << 6) | (c.thumb << 5) | (c.mode & 0x1Fu);
}

void cpsr_write(Cpu& c, uint32_t value, uint32_t mask) {
    const uint32_t v = (cpsr_read(c) & ~mask) | (value & mask);
    c.n = (v >> 31) & 1u;
    c.z = (v >> 30) & 1u;
    c.c = (v >> 29) & 1u;
    c.v = (v >> 28) & 1u;
    c.q = (v >> 27) & 1u;
    c.irq_off = (v >> 7) & 1u;
    c.fiq_off = (v >> 6) & 1u;
    c.thumb = (v >> 5) & 1u;
    c.mode = v & 0x1Fu;
}

std::mutex g_log_mutex;
std::string g_captured_logs;

void log_printf(const char* fmt, ...) {
    char buf[1024];
    va_list ap;
    va_start(ap, fmt);
    const int n = std::vsnprintf(buf, sizeof buf, fmt, ap);
    va_end(ap);
    if (n > 0) {
        std::lock_guard lock(g_log_mutex);
        g_captured_logs.append(buf, size_t(std::min<int>(n, int(sizeof buf - 1))));
    }
}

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

bool g_test_ff = false;
bool g_test_light = false;
double g_test_load = 0.0;
bool host_fast_forward() { return g_test_ff; }
bool host_fast_forward_shows() { return false; }
bool host_light_frame() { return g_test_light; }
double host_frame_load() { return g_test_load; }

struct PresentedState {
    std::vector<uint32_t> top;
    std::vector<uint32_t> bottom;
    const uint32_t* top_ptr = nullptr;
    const uint32_t* bottom_ptr = nullptr;
    int top_scale = 0, top_margin = 0;
    int bottom_scale = 0, bottom_margin = 0;
    uint32_t count = 0;
};
PresentedState g_presented;

void host_present(const uint32_t* top, int top_scale, int top_margin, const uint32_t* bottom, int bottom_scale,
                  int bottom_margin) {
    const size_t tn = size_t(kScreenWidth + 2 * top_margin) * kScreenHeight * top_scale * top_scale;
    const size_t bn = size_t(kScreenWidth + 2 * bottom_margin) * kScreenHeight * bottom_scale * bottom_scale;
    g_presented.top.assign(top, top + tn);
    g_presented.bottom.assign(bottom, bottom + bn);
    g_presented.top_ptr = top;
    g_presented.bottom_ptr = bottom;
    g_presented.top_scale = top_scale;
    g_presented.top_margin = top_margin;
    g_presented.bottom_scale = bottom_scale;
    g_presented.bottom_margin = bottom_margin;
    g_presented.count++;
}

PxiService g_snd_service;
void pxi_register_service(uint32_t tag, PxiService service) {
    if (tag == 7) g_snd_service = std::move(service);
}
std::vector<uint32_t> g_pxi_replies;
void pxi_reply(uint32_t, uint32_t data, bool) { g_pxi_replies.push_back(data); }

std::vector<int16_t> g_audio_out;
void host_audio_push(const int16_t* frames, size_t count) {
    g_audio_out.insert(g_audio_out.end(), frames, frames + count * 2);
}

std::map<std::string, std::vector<uint8_t>> g_mod_music;
bool mods_have_music() { return !g_mod_music.empty(); }
bool mods_music_exists(const std::string& name) { return g_mod_music.count(name) != 0; }
bool mods_music(const std::string& name, std::vector<uint8_t>& wav) {
    auto it = g_mod_music.find(name);
    if (it == g_mod_music.end()) return false;
    wav = it->second;
    return true;
}

const Fiber* g_pinned_task_fiber = nullptr;
bool task_uses_fiber(const Fiber* f) { return f != nullptr && f == g_pinned_task_fiber; }

// Programmable guest dispatch hook used by the thread fiber recycling tests.
void (*g_guest_dispatch)(Cpu&, uint32_t) = nullptr;
void call_address(Cpu& c, uint32_t target) {
    if (g_guest_dispatch) g_guest_dispatch(c, target);
}
[[noreturn]] void unhandled(Cpu&, uint32_t pc, const char* what) {
    std::printf("UNHANDLED at %08X: %s\n", pc, what);
    std::abort();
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

void set_vramcnt(uint32_t off, uint8_t val) {
    memory().io[off] = val;
    vram_remap();
}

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

uint32_t pack16(int16_t lo, int16_t hi) { return uint32_t(uint16_t(lo)) | (uint32_t(uint16_t(hi)) << 16); }
void vtx16(int16_t x, int16_t y, int16_t z) { gx_cmd(0x23, pack16(x, y), uint16_t(z)); }

void set_identity_matrices() {
    for (uint32_t mode = 0; mode < 4; mode++) {
        gx_cmd(0x10, mode);
        gx_cmd(0x15);
    }
    gx_cmd(0x60, 0u | (0u << 8) | (255u << 16) | (191u << 24));
}

void reset_video_state() {
    std::fill(memory().io.begin(), memory().io.end(), 0);
    std::fill(memory().vram.begin(), memory().vram.end(), 0);
    std::fill(memory().palette.begin(), memory().palette.end(), 0);
    std::fill(memory().oam.begin(), memory().oam.end(), 0);
    memory_init();
    gpu_init();
    gpu3d_init();
    gpu3d_set_scale(1);
    gpu3d_set_widescreen(0);
    gpu3d_set_threads(1);
    gpu3d_set_interpolate(false);
    gpu3d_set_smooth_textures(false);
}

uint32_t ref_bgr555_to_rgb888(uint16_t c) {
    uint32_t r = c & 31u, g = (c >> 5) & 31u, b = (c >> 10) & 31u;
    r = (r << 3) | (r >> 2);
    g = (g << 3) | (g >> 2);
    b = (b << 3) | (b >> 2);
    return (r << 16) | (g << 8) | b;
}

// ============================================================================================
// 1. VRAM + GPU2D (R-34, R-22, R-33, R-43)
// ============================================================================================

void test_vram_mapping_and_generations() {
    reset_video_state();
    // Bank A in LCDC mode: reachable via vram_lcdc_bank(0) and 0x06800000.
    set_vramcnt(0x240, 0x80u);
    expect(vram_lcdc_bank(0) == memory().vram.data(), "vram: bank A in LCDC mode exposes backing pointer");
    wr16(0x06800000u, 0x1234u);
    expect(rd16(0x06800000u) == 0x1234u, "vram: LCDC CPU write/read round-trips");

    // Remap Bank A to Engine A BG (MST=1, OFS=0): no longer in LCDC, visible at 0x06000000.
    const uint64_t gen_before = vram_view(VramArea::ABg).generation;
    set_vramcnt(0x240, 0x81u);
    expect(vram_lcdc_bank(0) == nullptr, "vram: bank A leaves LCDC when mapped to ABg");
    expect(rd16(0x06000000u) == 0x1234u, "vram: bank A contents visible in ABg window 0x06000000");
    expect(vram_view(VramArea::ABg).read16(0) == 0x1234u, "vram: ABg view reads mapped halfword");
    const uint64_t gen_after = vram_view(VramArea::ABg).generation;
    expect(gen_after > gen_before, "vram: remapping bank A bumps ABg generation");

    // Unrelated Bank C remap to BBg must not bump ABg generation.
    set_vramcnt(0x242, 0x84u);
    expect(vram_view(VramArea::ABg).generation == gen_after, "vram: unrelated bank remap keeps ABg generation stable");
    wr16(0x06200004u, 0x5678u);
    expect(vram_view(VramArea::BBg).read16(4) == 0x5678u, "vram: bank C mapped to BBg at 0x06200000");

    // Explicit vram_mark_dirty bumps both area and granule generations.
    const uint64_t g0_before = vram_view(VramArea::ABg).granule_gen[0];
    vram_mark_dirty(VramArea::ABg);
    expect(vram_view(VramArea::ABg).granule_gen[0] > g0_before, "vram: vram_mark_dirty bumps granule generation");
}

void test_gpu2d_bgr555_lut_exhaustive_32768() {
    reset_video_state();
    // Map Bank A to LCDC and use Engine A display mode 2 (direct VRAM display) so all 49,152
    // pixels go straight through gpu2d.cpp's kBgr555ToArgb LUT without palette indirection.
    set_vramcnt(0x240, 0x80u);
    uint8_t* bank_a = vram_lcdc_bank(0);
    expect(bank_a != nullptr, "R-34: bank A available in LCDC mode");
    for (uint32_t c = 0; c < 32768; ++c) {
        bank_a[c * 2] = uint8_t(c);
        bank_a[c * 2 + 1] = uint8_t(c >> 8);
    }
    // Also verify bit 15 is masked out (& 0x7FFF) on the remaining 16,384 pixels.
    for (uint32_t i = 0; i < 16384; ++i) {
        const uint16_t raw = uint16_t(0x8000u | i);
        const size_t idx = 32768u + i;
        bank_a[idx * 2] = uint8_t(raw);
        bank_a[idx * 2 + 1] = uint8_t(raw >> 8);
    }
    write_io32(0x304, 0x820Fu);  // POWCNT1: LCD + 2D A + 2D B + A on top
    write_io32(0x000, 2u << 16); // Engine A: display mode 2 (VRAM bank A)
    write_io16(0x06C, 0x0000u);  // MASTER_BRIGHT off
    for (uint32_t y = 0; y < kScreenHeight; ++y) gpu_render_line(y);
    gpu_vblank();

    bool all_exact = g_presented.top.size() == size_t(kScreenWidth) * kScreenHeight;
    for (uint32_t c = 0; c < 32768 && all_exact; ++c) {
        if (g_presented.top[c] != ref_bgr555_to_rgb888(uint16_t(c))) all_exact = false;
    }
    expect(all_exact, "R-34: kBgr555ToArgb LUT is 100% bit-for-bit identical across all 32,768 BGR555 values");

    bool bit15_masked = true;
    for (uint32_t i = 0; i < 16384 && bit15_masked; ++i) {
        if (g_presented.top[32768u + i] != ref_bgr555_to_rgb888(uint16_t(i))) bit15_masked = false;
    }
    expect(bit15_masked, "R-34: BGR555 LUT lookup cleanly masks bit 15");

    // MASTER_BRIGHT mode 1 with k=0 fast path matches unadjusted output; k=16 reaches white.
    write_io16(0x06C, 1u << 14);  // lighten, k = 0
    gpu_render_line(0);
    gpu_vblank();
    expect(g_presented.top[0x123] == ref_bgr555_to_rgb888(0x123), "R-34: MASTER_BRIGHT lighten k=0 keeps exact pixels");

    write_io16(0x06C, (1u << 14) | 16u);  // lighten, k = 16 -> pure white
    gpu_render_line(0);
    gpu_vblank();
    expect(g_presented.top[0] == 0x00FFFFFFu, "R-34: MASTER_BRIGHT lighten k=16 maps black to white");

    write_io16(0x06C, (2u << 14) | 16u);  // dim, k = 16 -> pure black
    gpu_render_line(127);
    gpu_vblank();
    expect(g_presented.top[127 * kScreenWidth + 255] == 0x00000000u,
           "R-34: MASTER_BRIGHT dim k=16 maps white to black");
}

void test_gpu2d_composition_windows_effects_and_engine_b_bit22() {
    reset_video_state();
    // Map Bank A to ABg, Bank B to AObj, Bank D to BObj.
    set_vramcnt(0x240, 0x81u);  // A -> ABg
    set_vramcnt(0x241, 0x82u);  // B -> AObj
    set_vramcnt(0x243, 0x84u);  // D -> BObj

    // Palette Engine A: backdrop=blue(0x7C00), index 1=red(0x001F), index 2=green(0x03E0).
    auto put_pal = [](uint32_t off, uint16_t c) {
        memory().palette[off] = uint8_t(c);
        memory().palette[off + 1] = uint8_t(c >> 8);
    };
    put_pal(0, 0x7C00u);  // backdrop = blue
    put_pal(2, 0x001Fu);  // index 1 = red
    put_pal(4, 0x03E0u);  // index 2 = green

    // BG1 (4bpp text, char base 0, map base 0x800): tile 1 filled with color index 1 (red).
    for (uint32_t i = 0; i < 32; ++i) wr8(0x06000000u + 32u + i, 0x11u);
    // BG2 (4bpp text, char base 0, map base 0x1000): tile 2 filled with color index 2 (green).
    for (uint32_t i = 0; i < 32; ++i) wr8(0x06000000u + 64u + i, 0x22u);
    for (uint32_t t = 0; t < 32; ++t) {
        wr16(0x06000800u + t * 2u, 1u);
        wr16(0x06001000u + t * 2u, 2u);
    }

    write_io32(0x304, 0x820Fu);  // POWCNT1: A on top, both 2D engines powered
    // Engine A: mode 0, BG1 (bit 9) + BG2 (bit 10) + WIN0 (bit 13), normal display (bit 16).
    write_io32(0x000, (1u << 16) | (1u << 13) | (1u << 10) | (1u << 9));
    write_io16(0x00A, (1u << 8) | 0u);  // BG1CNT: map 1 (0x800), prio 0
    write_io16(0x00C, (2u << 8) | 1u);  // BG2CNT: map 2 (0x1000), prio 1
    // Window 0: x in [32, 96), y in [0, 8): enables BG2 only (bit 2) and no effects.
    // Outside Window 0: enables BG1 + BG2 + effects (bit 1 | bit 2 | bit 5 = 0x26).
    write_io16(0x040, (32u << 8) | 96u);   // WIN0H
    write_io16(0x044, (0u << 8) | 8u);     // WIN0V
    write_io16(0x048, 0x0004u);            // WININ: WIN0 = BG2 only
    write_io16(0x04A, 0x0026u);            // WINOUT: BG1 + BG2 + effects
    // Alpha blend (mode 1): 1st target BG1 (bit 1), 2nd target BG2 (bit 2), eva=8, evb=8 -> 50/50 red+green.
    write_io16(0x050, (1u << 6) | (1u << 1) | (1u << 10));
    write_io16(0x052, (8u) | (8u << 8));
    write_io16(0x06C, 0u);

    gpu_render_line(0);
    gpu_vblank();

    // Outside WIN0 (x = 10): 50/50 blend of red(31,0,0) and green(0,31,0) -> (15,15,0) BGR555.
    const uint32_t expected_blend = ref_bgr555_to_rgb888(15u | (15u << 5));
    expect(g_presented.top[10] == expected_blend, "gpu2d: alpha blend BG1 over BG2 outside WIN0 matches hardware");
    // Inside WIN0 (x = 40): BG1 masked out, shows pure green BG2.
    expect(g_presented.top[40] == ref_bgr555_to_rgb888(0x03E0u), "gpu2d: WIN0 masks BG1 and shows BG2");

    // Display capture: capture Engine A composed line 0 into LCDC Bank C (bank index 2).
    set_vramcnt(0x242, 0x80u);  // Bank C -> LCDC
    write_io32(0x064, 0x80000000u | (2u << 16) | (3u << 20));  // enable, dest bank C, 256x192, source A
    gpu_render_line(0);
    const uint8_t* cap = vram_lcdc_bank(2);
    expect(cap != nullptr, "gpu2d: bank C available for display capture");
    const uint16_t cap_x10 = uint16_t(cap[10 * 2] | (cap[10 * 2 + 1] << 8));
    const uint16_t cap_x40 = uint16_t(cap[40 * 2] | (cap[40 * 2 + 1] << 8));
    expect((cap_x10 & 0x7FFFu) == (15u | (15u << 5)) && (cap_x40 & 0x7FFFu) == 0x03E0u,
           "gpu2d: display capture writes composed BGR555 scanline to LCDC VRAM");

    // R-22: 1D bitmap sprite bit 22 behavior on Engine A vs Engine B.
    // Put distinct colors at offset 128 (red 0x801F) and offset 256 (blue 0xFC00) in both AObj and BObj.
    for (uint32_t i = 0; i < 64; ++i) {
        wr16(0x06400000u + 128u + i * 2u, 0x801Fu);
        wr16(0x06400000u + 256u + i * 2u, 0xFC00u);
        wr16(0x06600000u + 128u + i * 2u, 0x801Fu);
        wr16(0x06600000u + 256u + i * 2u, 0xFC00u);
    }
    auto put_bitmap_oam = [](uint32_t oam_base) {
        const uint16_t attr0 = 3u << 10;         // y=0, kind=bitmap(3), square
        const uint16_t attr1 = 0u;               // x=0, 8x8
        const uint16_t attr2 = (15u << 12) | 1u; // alpha=15, tile=1
        memory().oam[oam_base + 0] = uint8_t(attr0);
        memory().oam[oam_base + 1] = uint8_t(attr0 >> 8);
        memory().oam[oam_base + 2] = uint8_t(attr1);
        memory().oam[oam_base + 3] = uint8_t(attr1 >> 8);
        memory().oam[oam_base + 4] = uint8_t(attr2);
        memory().oam[oam_base + 5] = uint8_t(attr2 >> 8);
    };
    put_bitmap_oam(0x000);
    put_bitmap_oam(0x400);

    // Bit 22 = 0 on both A and B -> both read tile 1 at 128-byte stride (red).
    write_io32(0x0000, (1u << 16) | (1u << 12) | (1u << 6));
    write_io32(0x1000, (1u << 16) | (1u << 12) | (1u << 6));
    write_io16(0x0050, 0);
    write_io16(0x1050, 0);
    gpu_render_line(0);
    gpu_vblank();
    expect(g_presented.top[0] == 0x00FF0000u && g_presented.bottom[0] == 0x00FF0000u,
           "R-22: 1D bitmap sprite with bit 22 = 0 uses 128-byte stride on both engines");

    // Bit 22 = 1 on both A and B -> Engine A switches to 256-byte stride (blue), Engine B ignores bit 22 (stays red).
    write_io32(0x0000, (1u << 16) | (1u << 12) | (1u << 6) | (1u << 22));
    write_io32(0x1000, (1u << 16) | (1u << 12) | (1u << 6) | (1u << 22));
    gpu_render_line(0);
    gpu_vblank();
    expect(g_presented.top[0] == 0x000000FFu, "R-22: Engine A honors DISPCNT bit 22 (256-byte 1D bitmap stride)");
    expect(g_presented.bottom[0] == 0x00FF0000u,
           "R-22: Engine B masks DISPCNT bit 22 and stays on 128-byte 1D bitmap stride");
}

void test_gpu2d_build_big_line_no_reallocation() {
    reset_video_state();
    set_vramcnt(0x240, 0x81u);  // Bank A -> ABg
    // Palette: backdrop=black, index 1=green (BG1), index 2=blue (BG2).
    memory().palette[2] = uint8_t(0x03E0u);
    memory().palette[3] = uint8_t(0x03E0u >> 8);
    memory().palette[4] = uint8_t(0x7C00u);
    memory().palette[5] = uint8_t(0x7C00u >> 8);
    for (uint32_t i = 0; i < 32; ++i) {
        wr8(0x06000000u + 32u + i, 0x11u);  // tile 1 = green
        wr8(0x06000000u + 64u + i, 0x22u);  // tile 2 = blue
    }
    // Put green BG1 on left half [0..7] tiles, blue BG2 on [0..3] tiles (so [0..31] has TWO 2D
    // layers in front of BG0 when BG0 prio=2, testing the hoisted bg0_key >= p.key[1] path!).
    for (uint32_t row = 0; row < 24; ++row) {
        for (uint32_t col = 0; col < 8; ++col) wr16(0x06000800u + (row * 32u + col) * 2u, 1u);
        for (uint32_t col = 0; col < 4; ++col) wr16(0x06001000u + (row * 32u + col) * 2u, 2u);
    }

    write_io32(0x304, 0x820Fu);  // POWCNT1
    // Engine A: BG0(3D, prio 2) + BG1(prio 0) + BG2(prio 1) + WIN0 masking BG0 in x=[192,240).
    write_io32(0x000, (1u << 16) | (1u << 13) | (1u << 10) | (1u << 9) | (1u << 8) | (1u << 3));
    write_io16(0x008, 2u);                // BG0CNT prio 2
    write_io16(0x00A, (1u << 8) | 0u);    // BG1CNT prio 0
    write_io16(0x00C, (2u << 8) | 1u);    // BG2CNT prio 1
    write_io16(0x040, (192u << 8) | 240u);
    write_io16(0x044, (0u << 8) | 192u);
    write_io16(0x048, 0x0006u);  // WIN0: BG1 + BG2 only (BG0 masked -> !bg0_allowed fast path)
    write_io16(0x04A, 0x003Fu);  // WINOUT: all layers
    write_io32(0x350, (31u << 16) | 0x001Fu);  // 3D clear: opaque red
    write_io16(0x354, 0x7FFFu);
    write_io16(0x060, 0x0000u);

    gpu3d_set_scale(2);
    gpu3d_set_widescreen(kWideMargin);  // 16:9 (340*2 x 192*2)
    gpu3d_set_threads(2);

    const uint32_t* first_ptr = nullptr;
    size_t first_cap = 0;
    bool stable_ptr = true;
    bool stable_cap = true;
    for (int frame = 0; frame < 5; ++frame) {
        set_identity_matrices();
        gx_cmd(0x50, 0);
        gpu3d_frame_start();
        for (uint32_t y = 0; y < kScreenHeight; ++y) gpu_render_line(y);
        gpu_vblank();
        if (frame == 0) {
            first_ptr = g_presented.top_ptr;
            first_cap = gpu2d_big_capacity_bytes();
        } else {
            stable_ptr &= (g_presented.top_ptr == first_ptr);
            stable_cap &= (gpu2d_big_capacity_bytes() == first_cap);
        }
    }
    expect(first_ptr != nullptr && stable_ptr,
           "R-34: build_big_line / gpu_vblank reuses exact e.big allocation with zero reallocations across frames");
    expect(stable_cap && first_cap > 0, "R-34: gpu2d_big_capacity_bytes stays exact and constant across frames");

    const int scale = 2;
    const int margin = kWideMargin;
    const int width = (kScreenWidth + 2 * margin) * scale;
    const int left = margin * scale;
    // x = 10 (inside [0..31]): two 2D layers in front of BG0 -> green BG1, 3D mask = 0x00.
    const uint32_t px_two_2d = g_presented.top[10 * scale * width + left + 10 * scale];
    expect(px_two_2d == 0x0000FF00u, "R-33/R-34: two 2D layers over BG0 compose cleanly with alpha 0x00");
    // x = 128 (open 3D area): opaque red 3D with 3D mask 0xFF.
    const uint32_t px_3d = g_presented.top[10 * scale * width + left + 128 * scale];
    expect(px_3d == 0xFFFF0000u, "R-33/R-34: open 3D area composes opaque red with 3D mask 0xFF");
    // x = 210 (inside WIN0 where BG0 is disallowed): backdrop black, 3D mask = 0x00.
    const uint32_t px_masked = g_presented.top[10 * scale * width + left + 210 * scale];
    expect(px_masked == 0x00000000u, "R-33/R-34: WIN0-masked BG0 takes hoisted path with alpha 0x00");
}

// ============================================================================================
// 2. GPU3D (R-24, R-33, R-43)
// ============================================================================================

void test_gpu3d_depth_equal_z_and_w_buffer() {
    reset_video_state();
    write_io32(0x350, 0x00000000u);
    write_io16(0x354, 0x7FFFu);
    write_io16(0x060, 0x0000u);

    auto draw_quad = [](uint16_t color, uint32_t attr, int16_t z) {
        gx_cmd(0x2A, 0);
        gx_cmd(0x29, attr);
        gx_cmd(0x40, 1);
        gx_cmd(0x20, color);
        vtx16(-2000, 2000, z);
        vtx16(2000, 2000, z);
        vtx16(2000, -2000, z);
        vtx16(-2000, -2000, z);
        gx_cmd(0x41);
    };
    auto set_proj_w = [](uint32_t w_scale) {
        gx_cmd(0x10, 0);  // PROJ
        uint32_t m[16] = {};
        m[0] = m[5] = m[10] = m[15] = w_scale;
        for (uint32_t word : m) gpu3d_write(0x04000400u + 0x16u * 4u, word);
    };

    // W-buffer DEPTH_TEST_EQUAL: tolerance is +/-0xFF (passes at 0xFF, fails at 0x100).
    set_identity_matrices();
    draw_quad(0x001Fu, 0x001F10C0u | (1u << 24), 0);  // base red at w = 0x1000
    set_proj_w(0x10FFu);                              // delta = +0xFF (exact max pass)
    draw_quad(0x03E0u, 0x001F50C0u | (2u << 24), 0);  // green, DEPTH_TEST_EQUAL (bit 14)
    gx_cmd(0x50, 2u);                                 // W-buffer
    gpu3d_frame_start();
    expect(gpu3d_line_color(96)[128] == 0x03E0u, "R-24: W-buffer DEPTH_TEST_EQUAL accepts exact delta 0xFF");

    set_identity_matrices();
    draw_quad(0x001Fu, 0x001F10C0u | (1u << 24), 0);  // base red at w = 0x1000
    set_proj_w(0x1100u);                              // delta = +0x100 (just past 0xFF)
    draw_quad(0x7C00u, 0x001F50C0u | (2u << 24), 0);  // blue, DEPTH_TEST_EQUAL
    gx_cmd(0x50, 2u);
    gpu3d_frame_start();
    expect(gpu3d_line_color(96)[128] == 0x001Fu, "R-24: W-buffer DEPTH_TEST_EQUAL rejects delta 0x100 (> 0xFF)");

    // Z-buffer DEPTH_TEST_EQUAL: tolerance is +/-0x200.
    // With identity matrices, w = 0x1000 (4096), z_ndc = z / 4096, depth = (z_ndc * 0x4000 + 0x3FFF) * 0x200
    // = (z * 4 + 0x3FFF) * 0x200. So z = 0 -> base, delta_depth = 0x200 needs z_ndc = 1/0x4000 -> use proj m[10].
    set_identity_matrices();
    draw_quad(0x001Fu, 0x001F10C0u | (1u << 24), 0);  // base red at z = 0
    // Load PROJ with m[14] = +1 (in 20.12: clip_z = +1, w = 0x1000 -> z_ndc = 1/4096 -> d_depth = 4*0x200 = 0x800).
    // For exact delta 0x200, set m[15] = 0x4000 (w = 16384), m[0]=m[5]=0x4000, m[14] = +1 -> z_ndc = 1/16384 -> delta = 0x200!
    {
        gx_cmd(0x10, 0);
        uint32_t m[16] = {};
        m[0] = m[5] = m[10] = m[15] = 0x4000u;
        m[14] = 1u;  // clip_z = 1, clip_w = 0x4000 -> z = 1/16384 -> depth delta = 0x200
        for (uint32_t word : m) gpu3d_write(0x04000400u + 0x16u * 4u, word);
    }
    draw_quad(0x03E0u, 0x001F50C0u | (2u << 24), 0);  // green, DEPTH_TEST_EQUAL
    gx_cmd(0x50, 0u);                                 // Z-buffer
    gpu3d_frame_start();
    expect(gpu3d_line_color(96)[128] == 0x03E0u, "R-24: Z-buffer DEPTH_TEST_EQUAL accepts delta 0x200");

    set_identity_matrices();
    draw_quad(0x001Fu, 0x001F10C0u | (1u << 24), 0);
    {
        gx_cmd(0x10, 0);
        uint32_t m[16] = {};
        m[0] = m[5] = m[10] = m[15] = 0x4000u;
        m[14] = 2u;  // z = 2/16384 -> depth delta = 0x400 (> 0x200)
        for (uint32_t word : m) gpu3d_write(0x04000400u + 0x16u * 4u, word);
    }
    draw_quad(0x7C00u, 0x001F50C0u | (2u << 24), 0);
    gx_cmd(0x50, 0u);
    gpu3d_frame_start();
    expect(gpu3d_line_color(96)[128] == 0x001Fu, "R-24: Z-buffer DEPTH_TEST_EQUAL rejects delta 0x400 (> 0x200)");
}

void test_gpu3d_box_test_and_clipping() {
    reset_video_state();
    write_io32(0x350, 0x00000000u);
    write_io16(0x354, 0x7FFFu);
    write_io16(0x060, 0x0000u);

    auto run_box = [](int16_t x, int16_t y, int16_t z, int16_t w, int16_t h, int16_t d) -> bool {
        gx_cmd(0x70, pack16(x, y), pack16(z, w), pack16(h, d));
        return (gpu3d_read(0x04000600u, 0) & 2u) != 0;
    };

    // 4:3 BOX_TEST.
    gpu3d_set_widescreen(0);
    set_identity_matrices();
    expect(run_box(-1000, -1000, -1000, 2000, 2000, 2000), "gpu3d BOX_TEST: centered box visible in 4:3");
    expect(!run_box(5000, -500, -500, 500, 1000, 1000), "gpu3d BOX_TEST: off-right box rejected in 4:3");

    // 16:9 widescreen BOX_TEST: x in [4400, 5000] (1.07..1.22, inside 340/256 = 1.328) kept on full viewport.
    gpu3d_set_widescreen(kWideMargin);
    set_identity_matrices();
    expect(run_box(4400, -500, -500, 600, 1000, 1000), "gpu3d BOX_TEST: side-margin box kept in 16:9 full viewport");
    expect(!run_box(6000, -500, -500, 600, 1000, 1000), "gpu3d BOX_TEST: far-outside box still rejected in 16:9");
    // Sub-viewport keeps exact 4:3 clip planes.
    gx_cmd(0x60, 16u | (0u << 8) | (240u << 16) | (191u << 24));
    expect(!run_box(4400, -500, -500, 600, 1000, 1000), "gpu3d BOX_TEST: sub-viewport keeps exact 4:3 bounds");

    // POS_TEST and VEC_TEST.
    set_identity_matrices();
    gx_cmd(0x71, pack16(0x0800, -0x0400), uint16_t(0x0200));
    expect(int32_t(gpu3d_read(0x04000620u, 0)) == 0x0800 && int32_t(gpu3d_read(0x04000624u, 0)) == -0x0400 &&
               int32_t(gpu3d_read(0x04000628u, 0)) == 0x0200 && int32_t(gpu3d_read(0x0400062Cu, 0)) == 0x1000,
           "gpu3d POS_TEST: returns clip coordinates");

    // Far-plane clipping bit 12: without bit 12, a polygon with z > w is dropped; with bit 12, it is clipped & drawn.
    gpu3d_set_widescreen(0);
    set_identity_matrices();
    gx_cmd(0x2A, 0);
    gx_cmd(0x29, 0x001F00C0u | (1u << 24));  // bit 12 = 0 -> drop far-crossing
    gx_cmd(0x40, 0);
    gx_cmd(0x20, 0x001Fu);
    vtx16(-3000, -3000, 0);
    vtx16(3000, -3000, 0);
    vtx16(0, 3000, 6000);  // z = 6000 > w = 4096
    gx_cmd(0x41);
    gx_cmd(0x50, 0);
    gpu3d_frame_start();
    expect(gpu3d_line_alpha(96)[128] == 0, "gpu3d clip: far-crossing polygon dropped when bit 12 is clear");

    set_identity_matrices();
    gx_cmd(0x29, 0x001F10C0u | (1u << 24));  // bit 12 = 1 -> clip far-crossing
    gx_cmd(0x40, 0);
    gx_cmd(0x20, 0x03E0u);
    vtx16(-3000, -3000, 0);
    vtx16(3000, -3000, 0);
    vtx16(0, 3000, 6000);
    gx_cmd(0x41);
    gx_cmd(0x50, 0);
    gpu3d_frame_start();
    expect(gpu3d_line_alpha(96)[128] == 31 && gpu3d_line_color(96)[128] == 0x03E0u,
           "gpu3d clip: far-crossing polygon clipped and rendered when bit 12 is set");
}

void test_gpu3d_streaming_clear_widescreen_tails() {
    // R-33: verify fill_span_streaming clears every pixel cleanly at scales 4, 5, 6 in 4:3,
    // 16:10 (308), and 16:9 (340) — including non-16-byte-multiple row widths for uint8_t planes.
    reset_video_state();
    const uint16_t clear_c = 0x294Au;
    const uint8_t clear_a = 19u;
    const uint16_t clear_d15 = 0x5432u;
    const uint32_t expected_depth = uint32_t(clear_d15) * 0x200u;
    write_io32(0x350, (uint32_t(clear_a) << 16) | clear_c);
    write_io16(0x354, clear_d15);
    write_io16(0x060, 0x0000u);

    for (int scale : {4, 5, 6}) {
        for (int margin : {0, kWide1610Margin, kWideMargin}) {
            gpu3d_set_scale(scale);
            gpu3d_set_widescreen(margin);
            set_identity_matrices();
            gx_cmd(0x50, 0);  // empty polygon list -> fill_span_streaming path
            gpu3d_frame_start();
            const int w = (kScreenWidth + 2 * margin) * scale;
            const int h = kScreenHeight * scale;
            bool ok = true;
            for (int y : {0, 1, h / 2, h - 2, h - 1}) {
                const uint16_t* cr = gpu3d_hi_row_color(uint32_t(y));
                const uint8_t* ar = gpu3d_hi_row_alpha(uint32_t(y));
                const uint8_t* sr = gpu3d_hi_row_sprite(uint32_t(y));
                const uint32_t* dr = gpu3d_depth_row(uint32_t(y));
                if (!sr || !dr) {
                    ok = false;
                    break;
                }
                for (int x = 0; x < w; ++x) {
                    if (cr[x] != clear_c || ar[x] != clear_a || sr[x] != 0 || dr[x] != expected_depth) {
                        ok = false;
                        break;
                    }
                }
            }
            expect(ok, "R-33: SSE2 streaming clear fills color/alpha/sprite/depth cleanly across scale/margin tails");
        }
    }
    gpu3d_set_scale(1);
    gpu3d_set_widescreen(0);
}

// ============================================================================================
// 3. Audio Stack (AUD-DS-12: AUD-DS-2, AUD-DS-4, AUD-DS-6, AUD-DS-8, AUD-DS-9)
// ============================================================================================

struct SndCmd {
    uint32_t id, a0, a1, a2, a3;
};

void snd_send(std::initializer_list<SndCmd> cmds) {
    const uint32_t base = 0x02001000u;
    uint32_t at = base;
    size_t n = 0;
    for (const SndCmd& c : cmds) {
        n++;
        const uint32_t next = n < cmds.size() ? at + 0x18u : 0u;
        wr32(at, next);
        wr32(at + 4, c.id);
        wr32(at + 8, c.a0);
        wr32(at + 12, c.a1);
        wr32(at + 16, c.a2);
        wr32(at + 20, c.a3);
        at += 0x18u;
    }
    g_snd_service(base, false);
}

SndCmd snd_setup_pcm(int ch, uint32_t format, uint32_t addr, uint32_t loop, uint32_t loop_words, uint32_t len_words,
                     uint32_t volume, uint32_t shift, uint32_t timer, uint32_t pan) {
    return {14, uint32_t(ch) | (timer << 16), addr, len_words | (shift << 22) | (volume << 24),
            loop_words | (pan << 16) | (format << 24) | (loop << 26)};
}

std::vector<int16_t> snd_mix_samples(uint32_t samples) {
    g_audio_out.clear();
    advance_time(uint64_t(samples) * kBusCyclesPerSample);
    sound_vblank();
    return g_audio_out;
}

std::vector<uint8_t> make_test_wav(int channels, int bits, uint32_t rate, const std::vector<double>& samples,
                                   int64_t loop_first = -1, int64_t loop_last = -1, bool is_float = false) {
    std::vector<uint8_t> w;
    auto put32 = [&](uint32_t x) {
        for (int k = 0; k < 4; ++k) w.push_back(uint8_t(x >> (8 * k)));
    };
    auto put16 = [&](uint32_t x) {
        for (int k = 0; k < 2; ++k) w.push_back(uint8_t(x >> (8 * k)));
    };
    auto tag = [&](const char* t) { w.insert(w.end(), t, t + 4); };
    const uint32_t bytes = uint32_t(samples.size()) * uint32_t(bits / 8);
    tag("RIFF");
    put32(0);
    tag("WAVE");
    tag("fmt ");
    put32(16);
    put16(is_float ? 3u : 1u);
    put16(uint32_t(channels));
    put32(rate);
    put32(rate * uint32_t(channels) * uint32_t(bits / 8));
    put16(uint32_t(channels * (bits / 8)));
    put16(uint32_t(bits));
    if (loop_last >= 0) {
        tag("smpl");
        put32(60);
        for (int k = 0; k < 7; ++k) put32(0);
        put32(1);
        put32(0);
        put32(0);
        put32(0);
        put32(uint32_t(loop_first));
        put32(uint32_t(loop_last));
        put32(0);
        put32(0);
    }
    tag("data");
    put32(bytes);
    for (double x : samples) {
        if (is_float) {
            float f = float(x);
            uint32_t raw = 0;
            std::memcpy(&raw, &f, 4);
            put32(raw);
        } else if (bits == 8) {
            w.push_back(uint8_t(std::lround(x * 127.0) + 128));
        } else {
            const int64_t v = std::llround(x * double(1ll << (bits - 1)) * 0.999);
            for (int k = 0; k < bits / 8; ++k) w.push_back(uint8_t(v >> (8 * k)));
        }
    }
    const uint32_t riff = uint32_t(w.size() - 8);
    std::memcpy(&w[4], &riff, 4);
    return w;
}

void test_audio_adpcm_loop_start_zero() {
    // AUD-DS-2: IMA-ADPCM with loop_start == 0 (0 words) and loop_start == 4 (1 word) must decode
    // and loop cleanly from the header state without underflow or OOB, including with interpolation.
    static constexpr int kIndexDelta[8] = {-1, -1, -1, -1, 2, 4, 6, 8};
    static constexpr int kStepTable[89] = {
        7,     8,     9,     10,    11,    12,    13,    14,    16,    17,    19,    21,    23,    25,    28,
        31,    34,    37,    41,    45,    50,    55,    60,    66,    73,    80,    88,    97,    107,   118,
        130,   143,   157,   173,   190,   209,   230,   253,   279,   307,   337,   371,   408,   449,   494,
        544,   598,   658,   724,   796,   876,   963,   1060,  1166,  1282,  1411,  1552,  1707,  1878,  2066,
        2272,  2499,  2749,  3024,  3327,  3660,  4026,  4428,  4871,  5358,  5894,  6484,  7132,  7845,  8630,
        9493,  10442, 11487, 12635, 13899, 15289, 16818, 18500, 20350, 22385, 24623, 27086, 29794, 32767};

    const uint32_t addr = 0x02030000u;
    wr32(addr, uint32_t(uint16_t(int16_t(-420))) | (18u << 16));
    for (int i = 0; i < 16; ++i) wr8(addr + 4u + uint32_t(i), uint8_t(0x5Cu ^ (i * 23)));

    std::vector<int16_t> ref;
    int pcm = -420, idx = 18;
    for (int k = 0; k < 32; ++k) {
        const int code = (rd8(addr + 4u + uint32_t(k / 2)) >> ((k & 1) * 4)) & 15;
        int diff = kStepTable[idx] / 8;
        if (code & 1) diff += kStepTable[idx] / 4;
        if (code & 2) diff += kStepTable[idx] / 2;
        if (code & 4) diff += kStepTable[idx];
        pcm = (code & 8) ? std::max(pcm - diff, -0x7FFF) : std::min(pcm + diff, 0x7FFF);
        idx = std::clamp(idx + kIndexDelta[code & 7], 0, 88);
        ref.push_back(int16_t(pcm));
    }

    for (uint32_t loop_words : {0u, 1u}) {
        sound_set_interpolation(kInterpolationOff);
        snd_send({snd_setup_pcm(0, 2, addr, 1, loop_words, 4, 127, 0, 0x200, 0), {12, 1, 0, 0, 0}});
        const std::vector<int16_t> out = snd_mix_samples(11 + 32 * 4);
        bool ok = out.size() >= (11u + 128u) * 2u;
        for (int k = 0; k < 11 && ok; ++k) ok &= (out[size_t(k) * 2] == 0);
        for (int k = 0; k < 128 && ok; ++k) ok &= (out[size_t(11 + k) * 2] == ref[size_t(k % 32)]);
        expect(ok, loop_words == 0 ? "AUD-DS-2: ADPCM loop_start == 0 loops from header state without underflow"
                                   : "AUD-DS-2: ADPCM loop_start == 4 (1 word) loops from header state cleanly");
        snd_send({{13, 1, 0, 0, 0}});
    }

    // Cubic interpolation across ADPCM loop_start == 0 boundary at timer 0x300 (exercises wave_sample wrap).
    sound_set_interpolation(kInterpolationCubic);
    snd_send({snd_setup_pcm(0, 2, addr, 1, 0, 4, 127, 0, 0x300, 0), {12, 1, 0, 0, 0}});
    const std::vector<int16_t> cubic_out = snd_mix_samples(128);
    expect(cubic_out.size() >= 256, "AUD-DS-2: ADPCM loop_start == 0 with cubic interpolation wraps safely");
    sound_set_interpolation(kInterpolationOff);
    snd_send({{13, 1, 0, 0, 0}});

    // Zero-length ADPCM stops immediately with silence.
    snd_send({snd_setup_pcm(0, 2, addr, 1, 0, 0, 127, 0, 0x200, 0), {12, 1, 0, 0, 0}});
    const std::vector<int16_t> zero_out = snd_mix_samples(32);
    expect(std::all_of(zero_out.begin(), zero_out.end(), [](int16_t s) { return s == 0; }),
           "AUD-DS-2: zero-length ADPCM voice terminates cleanly with silence");
    snd_send({{13, 0xFFFF, 0, 0, 0}});
}

// A stream follows the level of what its file is: a voice the effects', a jingle and a video the music's.
void test_audio_levels() {
    const uint32_t addr = 0x02002000u;
    for (uint32_t i = 0; i < 64; i++) wr16(addr + i * 2, uint16_t(int16_t(i % 2 ? 9000 : 3000)));
    sound_set_interpolation(kInterpolationOff);
    auto play = [&](const char* name, int music, int effects) {
        sound_stream_opened(name, false);
        sound_set_levels(music, effects);
        snd_send({snd_setup_pcm(0, 1, addr, 1, 0, 32, 127, 0, 0x200, 64), {12, 1, 0, 0, 0}});
        std::vector<int16_t> out = snd_mix_samples(64);
        snd_send({{13, 1, 0, 0, 0}});
        sound_set_levels(100, 100);
        return out;
    };
    const std::vector<int16_t> whole = play("V0101A01", 100, 100);
    std::vector<int16_t> half = whole;
    for (int16_t& x : half) x = int16_t(x / 2);
    auto near = [](const std::vector<int16_t>& a, const std::vector<int16_t>& b) {
        return std::ranges::equal(a, b, [](int x, int y) { return std::abs(x - y) <= 1; });
    };
    auto silent = [](const std::vector<int16_t>& a) { return std::ranges::all_of(a, [](int x) { return x == 0; }); };
    expect(!silent(whole), "levels: the stream is heard");
    expect(play("V0101A01", 0, 100) == whole, "levels: a voice does not follow the music's");
    expect(silent(play("V0101A01", 100, 0)), "levels: a voice follows the effects'");
    expect(near(play("V0101A01", 100, 50), half), "levels: 50 is half");
    expect(silent(play("J01", 0, 100)) && play("J01", 100, 0) == whole, "levels: a jingle is music");
    expect(silent(play("TITLE", 0, 100)), "levels: the title's song is music");
    expect(play("op00", 100, 0) == whole && silent(play("a2m02", 0, 100)), "levels: a video's sound goes with the music");
    // Changed while it plays: heard at once.
    sound_stream_opened("J01", false);
    snd_send({snd_setup_pcm(0, 1, addr, 1, 0, 32, 127, 0, 0x200, 64), {12, 1, 0, 0, 0}});
    expect(!silent(snd_mix_samples(64)), "levels: the jingle is heard");
    sound_set_levels(0, 100);
    expect(silent(snd_mix_samples(64)), "levels: silent at once");
    sound_set_levels(100, 100);
    expect(!silent(snd_mix_samples(64)), "levels: and back");
    snd_send({{13, 1, 0, 0, 0}});
}

void test_audio_fade_symmetry() {
    // AUD-DS-4: audio_fade is symmetric between fade-in and fade-out and handles short/extreme inputs.
    std::vector<int16_t> buf(200 * 2);
    for (int i = 0; i < 200; ++i) {
        buf[size_t(i) * 2] = 16000;
        buf[size_t(i) * 2 + 1] = -32768;  // INT16_MIN checks int64_t overflow safety
    }
    audio_fade(buf.data(), 200, true, true, 64);
    bool sym = (buf[0] == 0 && buf[1] == 0 && buf[199 * 2] == 0 && buf[199 * 2 + 1] == 0);
    for (int i = 0; i < 64 && sym; ++i) {
        const int j = 199 - i;
        sym &= (buf[size_t(i) * 2] == buf[size_t(j) * 2]);
        sym &= (buf[size_t(i) * 2 + 1] == buf[size_t(j) * 2 + 1]);
    }
    for (int i = 64; i < 136 && sym; ++i) {
        sym &= (buf[size_t(i) * 2] == 16000 && buf[size_t(i) * 2 + 1] == -32768);
    }
    expect(sym, "AUD-DS-4: audio_fade fade-in and fade-out are strictly symmetric and leave center untouched");

    // Short buffer (count = 20, len = 64 -> clamped to 10 each side, no overlap).
    std::vector<int16_t> short_buf(20 * 2, 10000);
    audio_fade(short_buf.data(), 20, true, true, 64);
    bool short_sym = (short_buf[0] == 0 && short_buf[19 * 2] == 0);
    for (int i = 0; i < 10 && short_sym; ++i) {
        short_sym &= (short_buf[size_t(i) * 2] == short_buf[size_t(19 - i) * 2]);
        short_sym &= (short_buf[size_t(i) * 2] == int16_t(10000LL * i / 10));
    }
    expect(short_sym, "AUD-DS-4: short buffer clamps len to count/2 with exact symmetry");

    // Odd short buffer (count = 3 -> limit = 1 -> endpoints 0, center untouched).
    std::vector<int16_t> odd_buf = {4000, -4000, 4000, -4000, 4000, -4000};
    audio_fade(odd_buf.data(), 3, true, true, 64);
    expect(odd_buf[0] == 0 && odd_buf[1] == 0 && odd_buf[2] == 4000 && odd_buf[3] == -4000 && odd_buf[4] == 0 &&
               odd_buf[5] == 0,
           "AUD-DS-4: odd count=3 buffer zeroes endpoints and keeps center intact");

    // Degenerate inputs are safe no-ops.
    int16_t one[2] = {1234, -5678};
    audio_fade(one, 1, true, true, 64);
    audio_fade(one, 0, true, true, 64);
    audio_fade(one, 1, true, false, 0);
    expect(one[0] == 1234 && one[1] == -5678, "AUD-DS-4: degenerate count/len inputs are safe no-ops");
}

void test_mod_music_empty_and_bounds() {
    // AUD-DS-6: empty WAV, length == 0, invalid headers/rates/channels, extreme floats, chunk overflow.
    MusicTrack t;
    std::string err;

    expect(!music_decode_wav({}, t, err), "AUD-DS-6: empty buffer rejected");
    expect(!music_decode_wav(std::vector<uint8_t>(8, 'R'), t, err), "AUD-DS-6: truncated RIFF header rejected");
    expect(!music_decode_wav(make_test_wav(1, 16, 32728, {}), t, err), "AUD-DS-6: 0-sample WAV rejected");
    expect(!music_decode_wav(make_test_wav(1, 16, 192000, {0.5}, 0, 0), t, err),
           "AUD-DS-6: 1-frame 192 kHz WAV resampling to length == 0 rejected");
    expect(!music_decode_wav(make_test_wav(0, 16, 44100, {0.1, 0.2}), t, err), "AUD-DS-6: 0 channels rejected");
    expect(!music_decode_wav(make_test_wav(9, 16, 44100, std::vector<double>(18, 0.1)), t, err),
           "AUD-DS-6: >8 channels rejected");
    expect(!music_decode_wav(make_test_wav(1, 16, 4000, {0.1, 0.2}), t, err), "AUD-DS-6: rate < 8000 Hz rejected");
    expect(!music_decode_wav(make_test_wav(1, 16, 200000, {0.1, 0.2}), t, err), "AUD-DS-6: rate > 192000 Hz rejected");
    expect(!music_decode_wav(make_test_wav(1, 16, 32728, {0.1, 0.2}, -1, -1, true), t, err),
           "AUD-DS-6: 16-bit float format rejected");

    // 1-byte data chunk with 16-bit mono -> frames == 0 -> rejected.
    {
        std::vector<uint8_t> one_byte = make_test_wav(1, 16, 32728, {0.25});
        one_byte.pop_back();
        const uint32_t data_sz = 1u;
        std::memcpy(&one_byte[one_byte.size() - 5], &data_sz, 4);
        expect(!music_decode_wav(one_byte, t, err), "AUD-DS-6: partial 1-byte PCM16 data chunk rejected");
    }

    // Extreme float values (+1e20, -1e20, NaN, +inf, -inf) clamp cleanly.
    {
        std::vector<double> vals(256, 0.0);
        vals[20] = 1e20;
        vals[80] = -1e20;
        vals[140] = std::numeric_limits<double>::quiet_NaN();
        vals[200] = std::numeric_limits<double>::infinity();
        vals[240] = -std::numeric_limits<double>::infinity();
        const auto wav = make_test_wav(1, 32, 32728, vals, -1, -1, true);
        expect(music_decode_wav(wav, t, err) && t.frames[20 * 2] == 32767 && t.frames[80 * 2] == -32768 &&
                   t.frames[140 * 2] == 0 && t.frames[200 * 2] == 0 && t.frames[240 * 2] == 0,
               "AUD-DS-6: NaN/inf/overflow floats clamp cleanly without UB");
    }

    // Trailing chunk with 0xFFFFFFFF size and smpl loop_last == 0xFFFFFFFF terminate and clamp safely.
    {
        std::vector<uint8_t> wav = make_test_wav(1, 16, 32728, std::vector<double>(64, 0.25), 8, 0xFFFFFFFFu);
        const char junk[4] = {'J', 'U', 'N', 'K'};
        wav.insert(wav.end(), junk, junk + 4);
        for (int k = 0; k < 4; ++k) wav.push_back(0xFFu);
        expect(music_decode_wav(wav, t, err) && t.loop_start < t.loop_end && t.loop_end == t.frames.size() / 2,
               "AUD-DS-6: 0xFFFFFFFF trailing chunk size and smpl loop_last clamp cleanly");
    }
}

void test_bank_at_bounds() {
    // AUD-DS-9: sound_bank_at enforces strict uint32 / [kRamStart, kRamEnd) bounds.
    std::fill(memory().main_ram.begin(), memory().main_ram.end(), 0);
    bool is_music = false;

    for (uint32_t oob : {0x00000000u, 0x01FFFFFFu, 0x02400000u, 0x02400004u, 0xFFFFFFFFu}) {
        expect(sound_bank_at(oob, is_music).empty() && !is_music, "AUD-DS-9: out-of-RAM address returns empty safely");
    }

    auto write_hdr = [](uint32_t p, const char* magic, uint32_t size, const char* name) {
        for (uint32_t k = 0; k < 4; ++k) wr8(p + k, uint8_t(magic[k]));
        wr32(p + 8, size);
        for (uint32_t k = 0; k < 16; ++k) wr8(p + 0x20 + k, name[k] ? uint8_t(name[k]) : 0u);
    };

    // Bank right at kRamStart (0x02000000): no underflow when searching backwards for smdl.
    write_hdr(0x02000000u, "swdl", 0x100u, "FIRST.SWD\0\0\0\0\0\0\0");
    expect(sound_bank_at(0x02000000u, is_music) == "first" && !is_music,
           "AUD-DS-9: swdl at kRamStart resolves without underflow");
    expect(sound_bank_at(0x02000100u, is_music).empty(), "AUD-DS-9: address past declared swdl size returns empty");

    // Sequence at kRamStart + swdl right after (kRamStart + 0x30): recognized as music track.
    std::fill(memory().main_ram.begin(), memory().main_ram.begin() + 0x200, 0);
    write_hdr(0x02000000u, "smdl", 0x30u, "BGM01.SMD\0\0\0\0\0\0\0");
    write_hdr(0x02000030u, "swdl", 0x100u, "BGM01.SWD\0\0\0\0\0\0\0");
    expect(sound_bank_at(0x02000060u, is_music) == "bgm01" && is_music,
           "AUD-DS-9: smdl + swdl at kRamStart resolves as music track");

    // Bank right at kRamEnd - 0x30 (0x023FFFD0), queried at kRamEnd - 1 (0x023FFFFF): zero OOB read.
    write_hdr(0x023FFFD0u, "swdl", 0x30u, "TAIL.SWD\0\0\0\0\0\0\0\0");
    expect(sound_bank_at(0x023FFFFFu, is_music) == "tail",
           "AUD-DS-9: swdl at kRamEnd - 0x30 queried at kRamEnd - 1 stays in bounds");

    // Non-printable character in bank name rejected.
    write_hdr(0x02010000u, "swdl", 0x100u, "BAD\x01NAME\0\0\0\0\0\0\0\0");
    expect(sound_bank_at(0x02010040u, is_music).empty(), "AUD-DS-9: non-printable swdl name rejected");
}

void test_music_load_state_atomic_handoff() {
    // AUD-DS-8: lock-free atomic MusicLoadState publishes decoded tracks and failures cleanly.
    std::vector<double> stereo(2 * 1024);
    for (size_t i = 0; i < stereo.size(); i += 2) {
        stereo[i] = 6000.0 / 32768.0 / 0.999;
        stereo[i + 1] = -6000.0 / 32768.0 / 0.999;
    }
    g_mod_music["wave12_ok"] = make_test_wav(2, 16, 32728, stereo);
    g_mod_music["wave12_bad"] = std::vector<uint8_t>(32, 0xAB);

    auto wait_slot = [](const std::shared_ptr<MusicLoadState>& slot) -> bool {
        for (int tries = 0; tries < 500; ++tries) {
            if (music_slot_ready(*slot)) return true;
            std::this_thread::sleep_for(std::chrono::milliseconds(2));
        }
        return false;
    };

    auto ok_slot = music_load_track_slot("wave12_ok");
    auto bad_slot = music_load_track_slot("wave12_bad");
    auto none_slot = music_load_track_slot("wave12_absent");
    expect(wait_slot(ok_slot), "AUD-DS-8: valid track atomic slot becomes ready");
    expect(wait_slot(bad_slot), "AUD-DS-8: unreadable track atomic slot becomes ready");
    expect(wait_slot(none_slot), "AUD-DS-8: absent track atomic slot becomes ready");

    auto ok_track = music_slot_take(*ok_slot);
    expect(ok_track != nullptr && ok_track->loop_end > 0 && std::abs(ok_track->frames[200] - 6000) <= 4 &&
               std::abs(ok_track->frames[201] + 6000) <= 4,
           "AUD-DS-8: music_slot_take returns decoded track after atomic acquire");
    expect(music_slot_take(*bad_slot) == nullptr, "AUD-DS-8: unreadable WAV publishes nullptr cleanly");
    expect(music_slot_take(*none_slot) == nullptr, "AUD-DS-8: absent track publishes nullptr cleanly");

    music_loader_shutdown();
    g_mod_music.clear();
}

// ============================================================================================
// 4. Kernel: Timing & Thread Fiber Recycling (DS-I11, DS-T01)
// ============================================================================================

void test_timing_clock_timers_and_overflow() {
    reset_video_state();
    // Save clean initial timing + sound state so we can restore after near-UINT64_MAX test.
    std::vector<uint8_t> clean_timing, clean_sound;
    {
        StateIo t_io(clean_timing, false);
        timing_state(t_io);
        StateIo s_io(clean_sound, false);
        sound_state(s_io);
        expect(t_io.ok() && s_io.ok(), "DS-I11 timing: save baseline timing & sound state");
    }

    // Restore a zeroed clock snapshot to test exact line/VBlank/VCount/HBlank timing.
    std::vector<uint8_t> zero_timing = clean_timing;
    uint64_t zero_clk = 0;
    std::memcpy(zero_timing.data() + 4, &zero_clk, sizeof zero_clk);  // right after "TIME"
    std::memset(zero_timing.data() + 12, 0, zero_timing.size() - 12);
    {
        StateIo io(zero_timing, true);
        timing_state(io);
        expect(io.ok() && now_cycles() == 0, "DS-I11 timing: reset clock to 0");
    }

    // Enable VBlank IRQ (bit 3), HBlank IRQ (bit 4), VCount IRQ (bit 5) at LYC = 260 (bit 7 = 1, high byte = 4).
    write_io16(0x004, uint16_t(0x08u | 0x10u | 0x20u | 0x80u | (4u << 8)));
    write_io32(0x214, 0u);  // clear IF

    constexpr uint64_t kLine = 355u * 6u;
    expect(current_vcount() == 0 && !in_hblank() && cycles_to_next_line() == kLine,
           "DS-I11 timing: initial vcount/hblank/cycles_to_next_line consistent");

    // Advance into HBlank of line 0.
    advance_time(256u * 6u);
    expect(in_hblank() && (io_read32(0x04000214u) & (1u << 1)) != 0,
           "DS-I11 timing: HBlank flag and HBlank IRQ fire at dot 256");

    // Advance one full frame (263 lines) and verify VBlank + VCount(260) IRQs fired.
    write_io32(0x214, 0u);
    advance_time(263u * kLine);
    const uint32_t if_frame = io_read32(0x04000214u);
    expect((if_frame & (1u << 0)) != 0 && (if_frame & (1u << 2)) != 0 && current_vcount() == 0,
           "DS-I11 timing: full frame raises VBlank + VCount(260) IRQs and wraps vcount to 0");

    // Hardware timer 0 at prescaler /64 (OS_GetTick clock), reload = 0xFFFC (period = 4 ticks = 256 cycles).
    write_io32(0x214, 0u);
    timer_write(0, 0xFFFCu, 0x00C1u);  // enable | IRQ | prescaler /64
    expect(timer_read_counter(0) == 0xFFFCu, "DS-I11 timing: timer loads reload value on start");
    advance_time(128u);  // +2 ticks -> 0xFFFE
    expect(timer_read_counter(0) == 0xFFFEu && (io_read32(0x04000214u) & (1u << 3)) == 0,
           "DS-I11 timing: timer counts at prescaler /64 before overflow");
    advance_time(128u);  // +2 ticks -> wraps to 0xFFFC and raises Timer 0 IRQ
    expect(timer_read_counter(0) == 0xFFFCu && (io_read32(0x04000214u) & (1u << 3)) != 0,
           "DS-I11 timing: timer overflow reloads and raises Timer 0 IRQ");
    // Stopping timer latches its current counter; out-of-range timer index is safely ignored.
    advance_time(64u);  // +1 tick -> 0xFFFD
    timer_write(0, 0x0000u, 0x0000u);
    expect(timer_read_counter(0) == 0xFFFDu, "DS-I11 timing: stopping timer latches counter");
    timer_write(-1, 0, 0x80u);
    timer_write(4, 0, 0x80u);
    expect(timer_read_counter(-1) == 0 && timer_read_counter(4) == 0,
           "DS-I11 timing: out-of-range timer indices are safely guarded");

    // Concurrent atomic reader thread (models diag.cpp watchdog calling now_cycles()) while advancing clock.
    std::atomic<bool> stop_reader{false};
    std::atomic<bool> monotonic_ok{true};
    std::thread reader([&] {
        uint64_t prev = now_cycles();
        while (!stop_reader.load(std::memory_order_relaxed)) {
            const uint64_t cur = now_cycles();
            if (cur < prev) monotonic_ok.store(false, std::memory_order_relaxed);
            prev = cur;
        }
    });
    for (int i = 0; i < 400; ++i) advance_time(512u);
    stop_reader.store(true, std::memory_order_relaxed);
    reader.join();
    expect(monotonic_ok.load(), "DS-I11 timing: concurrent atomic now_cycles() reads stay monotonic and race-free");

    // Near-UINT64_MAX saturation: load clock = UINT64_MAX - 1000 (with matching g_mixed_until) and
    // advance by 5000 cycles; must saturate at UINT64_MAX without infinite loop or timer overflow.
    {
        sound_vblank();  // flush g_frame_samples so sound_state ends with [g_mixed_until, 0]
        const uint64_t near_max = std::numeric_limits<uint64_t>::max() - 1000u;
        std::vector<uint8_t> max_timing = zero_timing;
        std::memcpy(max_timing.data() + 4, &near_max, sizeof near_max);
        StateIo t_io(max_timing, true);
        timing_state(t_io);

        // Also advance sound's g_mixed_until via sound_state (right before empty g_frame_samples).
        std::vector<uint8_t> max_sound;
        {
            StateIo s_save(max_sound, false);
            sound_state(s_save);
        }
        uint64_t vec_len = 1;
        if (max_sound.size() >= 16) std::memcpy(&vec_len, max_sound.data() + max_sound.size() - 8, 8);
        expect(max_sound.size() >= 16 && vec_len == 0,
               "DS-I11 timing: flushed sound_state ends with empty g_frame_samples");
        if (max_sound.size() >= 16 && vec_len == 0) {
            std::memcpy(max_sound.data() + max_sound.size() - 16, &near_max, sizeof near_max);
            StateIo s_load(max_sound, true);
            sound_state(s_load);
            expect(s_load.ok(), "DS-I11 timing: near-max sound_state loads cleanly");
        }

        timer_write(0, 0x0000u, 0x00C1u);
        advance_time(5000u);
        expect(now_cycles() == std::numeric_limits<uint64_t>::max(),
               "DS-I11 timing: advance_time near UINT64_MAX saturates cleanly without infinite loop");
        advance_time(5000u);
        expect(now_cycles() == std::numeric_limits<uint64_t>::max(),
               "DS-I11 timing: repeated advance_time at UINT64_MAX stays saturated cleanly");
    }

    // Restore clean baseline timing and sound state.
    {
        StateIo t_io(clean_timing, true);
        timing_state(t_io);
        StateIo s_io(clean_sound, true);
        sound_state(s_io);
    }
}

void test_thread_fiber_recycling_no_leak() {
    // DS-I11: repeated NitroSDK OS_CreateThread / OS_ExitThread lifecycles at distinct guest
    // OSThread addresses (300 > 2 * kFiberCount) must recycle host fibers with zero leaks.
    reset_video_state();
    Fiber* const main_fiber = fiber_init_main();
    expect(main_fiber != nullptr, "DS-I11 thread: fiber_init_main succeeds");

    auto count_active_pooled_fibers = []() -> int {
        int count = 0;
        for (int i = 0; i < 128; ++i) {
            if (fiber_at(i) != nullptr) ++count;
        }
        return count;
    };

    // NitroSDK OSThreadInfo at 0x02080000, pointed to by ITCM literal pool 0x01FF81AC.
    constexpr uint32_t kInfoAddr = 0x02080000u;
    constexpr uint32_t kMainCtx = 0x02080100u;
    constexpr uint32_t kGuestWorkerFn = 0x02040000u;
    constexpr uint32_t kGuestExitFn = 0x02040100u;
    constexpr uint32_t kGuestChainFn = 0x02040200u;
    constexpr uint32_t kGuestStandaloneFn = 0x02040300u;

    wr32(0x01FF81ACu, kInfoAddr);
    wr16(kInfoAddr + 0x0, 0);          // reschedule flag
    wr32(kInfoAddr + 0x4, kMainCtx);   // current = main
    wr32(kInfoAddr + 0x8, kMainCtx);   // list head = main
    wr32(kInfoAddr + 0xC, 0);          // switch callback = null
    wr32(kMainCtx + 0x64, 1);          // main state = READY
    wr32(kMainCtx + 0x68, 0);          // main next = null

    struct ThreadTestEnv {
        uint32_t workers_ran = 0;
        uint32_t active_worker = 0;
        uint32_t chain_next = 0;
        uint32_t standalone_ctx = 0;
        uint32_t standalone_runs = 0;
    };
    static ThreadTestEnv env{};
    env = ThreadTestEnv{};

    g_guest_dispatch = [](Cpu& c, uint32_t target) {
        if (target == kGuestWorkerFn) {
            env.workers_ran++;
            return;  // returns into on_return (kGuestExitFn) in fresh_thread_main
        }
        if (target == kGuestChainFn) {
            // Exit directly into a brand-new fresh thread (chain_next) without going via main!
            env.workers_ran++;
            const uint32_t self = env.active_worker;
            const uint32_t next = env.chain_next;
            env.active_worker = next;
            wr32(self + 0x64, 2);           // TERMINATED
            wr32(kInfoAddr + 0x8, next);    // list head = next -> main (self unlinked)
            wr32(next + 0x68, kMainCtx);
            wr32(kInfoAddr + 0x4, next);    // current = next
            c.r[0] = next;
            hle_os_load_context(c, nullptr);
            return;
        }
        if (target == kGuestExitFn) {
            // Simulates NitroSDK OS_ExitThread: mark TERMINATED, unlink from OSThreadInfo.list,
            // switch OSThreadInfo.current back to main, and OS_LoadContext(main).
            const uint32_t self = env.active_worker;
            wr32(self + 0x64, 2);             // TERMINATED
            wr32(kInfoAddr + 0x8, kMainCtx);  // list head = main (self unlinked)
            wr32(kInfoAddr + 0x4, kMainCtx);  // current = main
            c.r[0] = kMainCtx;
            hle_os_load_context(c, nullptr);
            return;
        }
        if (target == kGuestStandaloneFn) {
            // Standalone OSContext coroutine (never in OSThreadInfo): saves itself and yields back.
            for (;;) {
                env.standalone_runs++;
                c.r[0] = env.standalone_ctx;
                hle_os_save_context(c, nullptr);
                if (c.r[0] == 0) {
                    c.r[0] = kMainCtx;
                    hle_os_load_context(c, nullptr);
                }
            }
        }
    };

    auto init_guest_ctx = [](uint32_t ctx, uint32_t entry_pc, uint32_t exit_lr) {
        wr32(ctx + 0x00, 0x1Fu);           // CPSR: ARM System mode
        for (uint32_t r = 0; r < 13; ++r) wr32(ctx + 0x04 + r * 4, r);
        wr32(ctx + 0x38, 0x023F0000u);     // SP
        wr32(ctx + 0x3C, exit_lr);         // LR (OS_ExitThread)
        wr32(ctx + 0x40, entry_pc + 4u);   // PC + 4
    };

    auto noop_orig = [](Cpu&) {};

    // Also create one standalone OSContext NOT in OSThreadInfo to verify it is NOT auto-reaped.
    constexpr uint32_t kStandaloneCtx = 0x02090000u;
    env.standalone_ctx = kStandaloneCtx;
    init_guest_ctx(kStandaloneCtx, kGuestStandaloneFn, kGuestExitFn);
    {
        Cpu& c = cpu();
        c.r[0] = kMainCtx;
        hle_os_save_context(c, nullptr);
        if (c.r[0] == 0) {
            c.r[0] = kStandaloneCtx;
            hle_os_load_context(c, nullptr);
        }
    }
    expect(env.standalone_runs == 1 && count_active_pooled_fibers() == 1,
           "DS-I11 thread: standalone OSContext creates 1 pooled fiber and yields cleanly");

    // Run 300 distinct OS_CreateThread -> OS_LoadContext -> OS_ExitThread lifecycles (> 2 * 128 pool cap!).
    bool zero_leak = true;
    for (uint32_t i = 0; i < 300; ++i) {
        const uint32_t worker_ctx = 0x02100000u + i * 0x100u;
        env.active_worker = worker_ctx;
        wr32(worker_ctx + 0x64, 1);          // READY
        wr32(worker_ctx + 0x68, kMainCtx);   // worker -> main
        wr32(kInfoAddr + 0x8, worker_ctx);   // list head = worker
        init_guest_ctx(worker_ctx, kGuestWorkerFn, kGuestExitFn);

        Cpu& c = cpu();
        c.r[0] = worker_ctx;
        hle_os_init_context(c, noop_orig);

        c.r[0] = kMainCtx;
        hle_os_save_context(c, nullptr);
        if (c.r[0] == 0) {
            wr32(kInfoAddr + 0x4, worker_ctx);  // current = worker
            c.r[0] = worker_ctx;
            hle_os_load_context(c, nullptr);
        }
        // Only the standalone OSContext's 1 fiber should remain active (worker fiber was recycled!).
        if (count_active_pooled_fibers() != 1) {
            zero_leak = false;
            break;
        }
    }
    expect(zero_leak && env.workers_ran == 300,
           "DS-I11 thread: 300 distinct OS_CreateThread/OS_ExitThread lifecycles recycle fibers with zero leak");

    // Verify worker A exiting directly into a brand-new fresh worker B reclaims A on fresh_thread_main entry!
    {
        const uint32_t worker_a = 0x02180000u;
        const uint32_t worker_b = 0x02180100u;
        env.active_worker = worker_a;
        env.chain_next = worker_b;
        wr32(worker_a + 0x64, 1);
        wr32(worker_a + 0x68, worker_b);
        wr32(worker_b + 0x64, 1);
        wr32(worker_b + 0x68, kMainCtx);
        wr32(kInfoAddr + 0x8, worker_a);
        init_guest_ctx(worker_a, kGuestChainFn, kGuestExitFn);
        init_guest_ctx(worker_b, kGuestWorkerFn, kGuestExitFn);

        Cpu& c = cpu();
        c.r[0] = kMainCtx;
        hle_os_save_context(c, nullptr);
        if (c.r[0] == 0) {
            wr32(kInfoAddr + 0x4, worker_a);
            c.r[0] = worker_a;
            hle_os_load_context(c, nullptr);
        }
        expect(env.workers_ran == 302 && count_active_pooled_fibers() == 1,
               "DS-I11 thread: direct exit into fresh thread reclaims both worker fibers");
    }

    // Verify standalone OSContext was NEVER prematurely reaped and still resumes cleanly.
    {
        Cpu& c = cpu();
        c.r[0] = kMainCtx;
        hle_os_save_context(c, nullptr);
        if (c.r[0] == 0) {
            c.r[0] = kStandaloneCtx;
            hle_os_load_context(c, nullptr);
        }
        expect(env.standalone_runs == 2, "DS-I11 thread: standalone OSContext outside OSThreadInfo survives reaping");
        // Calling OS_InitContext on standalone context explicitly frees its fiber.
        c.r[0] = kStandaloneCtx;
        hle_os_init_context(c, noop_orig);
        expect(count_active_pooled_fibers() == 0,
               "DS-I11 thread: OS_InitContext frees standalone OSContext fiber cleanly");
    }

    // Verify thread_state() savestate round-trip preserves g_contexts cleanly.
    {
        std::vector<uint8_t> saved;
        StateIo save_io(saved, false);
        thread_state(save_io);
        expect(save_io.ok() && !saved.empty(), "DS-I11 thread: thread_state save succeeds");
        StateIo load_io(saved, true);
        thread_state(load_io);
        expect(load_io.ok(), "DS-I11 thread: thread_state reload succeeds");
    }

    g_guest_dispatch = nullptr;
}

void test_log_hygiene() {
    std::lock_guard lock(g_log_mutex);
    std::string lower = g_captured_logs;
    for (char& ch : lower) {
        if (ch >= 'A' && ch <= 'Z') ch = char(ch - 'A' + 'a');
    }
    const char* const forbidden[] = {"missing", "not found", "error", "failed"};
    bool clean = true;
    for (const char* word : forbidden) {
        if (lower.find(word) != std::string::npos) clean = false;
    }
    expect(clean, "log hygiene: zero RecompLauncher trigger words emitted during runtime tests");
}

}  // namespace

int main() {
    reset_video_state();
    arm7_sound_init();
    snd_send({{29, 0x02000100u, 0, 0, 0}});  // SNDSharedWork

    test_vram_mapping_and_generations();
    test_gpu2d_bgr555_lut_exhaustive_32768();
    test_gpu2d_composition_windows_effects_and_engine_b_bit22();
    test_gpu2d_build_big_line_no_reallocation();

    test_gpu3d_depth_equal_z_and_w_buffer();
    test_gpu3d_box_test_and_clipping();
    test_gpu3d_streaming_clear_widescreen_tails();

    test_audio_adpcm_loop_start_zero();
    test_audio_levels();
    test_audio_fade_symmetry();
    test_mod_music_empty_and_bounds();
    test_bank_at_bounds();
    test_music_load_state_atomic_handoff();

    test_timing_clock_timers_and_overflow();
    test_thread_fiber_recycling_no_leak();

    test_log_hygiene();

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
