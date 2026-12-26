// DS Wave 10 unit tests (roadmap 1.7.c, 1.8.b):
// - R-27: interpolate_3d short-circuits completely at x1 scale (0 commands logged, 0 built,
//   0 rasterized, 0 tween RAM bytes, 0 scaled work at SWAP_BUFFERS) while working at x2 and
//   releasing all tween buffers when returning to x1 or pausing on light / fast-forward frames.
// - R-10: lcd_grid_spec() computes independent horizontal and vertical DS texel pitches for
//   hybrid layout (768x648 column and 1536x1296 enlarged screen) and widescreen margins.
// - R-28: plan_vsync() & FramePacer::pre_present_sleep_ns() keep tear-free hw_vsync=1 with
//   exact cadence sync on 120/180/240 Hz displays under SDL_GPU (vsync = auto).
// - DS-M02: IniSaveDebounce coalesces PiP scroll-wheel resizes into a single deferred save
//   after 400 ms inactivity and flushes cleanly on pause / exit / explicit clear.
// - DS-I13: UTF-8 accented and CJK paths round-trip cleanly across fs_path / utf8_string /
//   open_file / config_save / arm7_card_init + backup write.
// - DS-M03: shared crc16_step/crc16_update & crc32_bytes/crc32 parity, touch_pad w <= 0 /
//   h <= 0 edge guards, and mod_settings CRLF trimming.
//
// Compiled directly against real runtime sources by tools/tests/test_wave10_polish.py.
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <string>
#include <vector>

#include <ntr/common.h>
#include <ntr/mod_settings.h>
#include <ntr/package.h>
#include <ntr/savedata.h>

#include "frame_pacer.h"
#include "host_helpers.h"
#include "pool.h"
#include "pxi.h"
#include "runtime.h"
#include "touch_pad.h"
#include "widescreen.h"

// The train between the games (station.h): nobody comes along here.
namespace ntr {
void station_guest_board(std::vector<uint8_t>& , const std::string&) {}
std::vector<uint8_t> station_guest_saved(const std::vector<uint8_t>& image) { return image; }
}  // namespace ntr

namespace ntr {

// --- Minimal runtime stubs for standalone gpu3d + arm7_card + common testing ----------------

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
bool gpu2d_captures() { return false; }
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

Config g_test_config;
std::string g_test_data_dir;
const Config& host_config() { return g_test_config; }
std::string host_data_path() { return g_test_data_dir; }

PxiService g_card_service;
void pxi_register_service(uint32_t tag, PxiService service) {
    if (tag == 11) g_card_service = std::move(service);
}
void pxi_reply(uint32_t, uint32_t, bool) {}

void session_info(const std::string&, const std::string&) {}
void game_layer_check_save(const std::vector<uint8_t>&) {}
void session_game_saved() {}
void replay_initial_save(const std::vector<uint8_t>&, bool) {}
void achievements_init(const std::string&) {}
void achievements_game_saved() {}
void achievements_save_complete() {}
const GameVersion& game_version() {
    static const GameVersion kVer = {"BEEF", "ie2firestorm", "Inazuma Eleven 2", "", "", "ie2", "en"};
    return kVer;
}

}  // namespace ntr

namespace {

using namespace ntr;
namespace fs = std::filesystem;

int g_failures = 0;

void expect(bool ok, const char* what) {
    if (!ok) {
        std::printf("FAIL: %s\n", what);
        g_failures++;
    }
}

void gx_cmd(uint32_t id) { gpu3d_write(0x04000400u + id * 4u, 0); }
void gx_cmd(uint32_t id, uint32_t a0) { gpu3d_write(0x04000400u + id * 4u, a0); }
void gx_cmd(uint32_t id, uint32_t a0, uint32_t a1) {
    gpu3d_write(0x04000400u + id * 4u, a0);
    gpu3d_write(0x04000400u + id * 4u, a1);
}
uint32_t pack16(int16_t lo, int16_t hi) { return uint32_t(uint16_t(lo)) | (uint32_t(uint16_t(hi)) << 16); }

void submit_triangle_frame(int16_t dx) {
    for (uint32_t mode = 0; mode < 4; mode++) {
        gx_cmd(0x10, mode);
        gx_cmd(0x15);
    }
    gx_cmd(0x60, 0u | (0u << 8) | (255u << 16) | (191u << 24));
    // Opaque red triangle (alpha = 31, front+back culled disabled = 0xC0).
    gx_cmd(0x29, 0x00C0u | (31u << 16));
    gx_cmd(0x2A, 0);  // no texture
    gx_cmd(0x20, 0x001Fu);  // red BGR555
    gx_cmd(0x40, 0);        // BEGIN_VTXS triangles
    gx_cmd(0x23, pack16(int16_t(-1024 + dx), 1024), uint16_t(0));
    gx_cmd(0x23, pack16(int16_t(1024 + dx), 1024), uint16_t(0));
    gx_cmd(0x23, pack16(int16_t(0 + dx), -1024), uint16_t(0));
    gx_cmd(0x41);           // END_VTXS
    gx_cmd(0x50, 0);        // SWAP_BUFFERS
}

// --- 1. R-27: interpolate_3d short-circuit at x1 scale --------------------------------------

void test_r27_interpolate_3d_x1_short_circuit() {
    g_test_ff = false;
    g_test_light = false;
    g_test_load = 0.0;
    std::fill(memory().io.begin(), memory().io.end(), uint8_t(0));
    // DISP3DCNT: basic shading enabled.
    memory().io[0x60] = 0x00;
    memory().io[0x61] = 0x00;

    gpu3d_set_scale(1);
    gpu3d_set_widescreen(0);
    gpu3d_set_interpolate(true);
    gpu3d_init();

    bool drew_3d = false;
    (void)gpu_take_scaled_work(drew_3d);

    // Submit 4 consecutive frames at x1 (both 4:3 and widescreen): interpolate_3d must do
    // ZERO command logging, ZERO tween building, ZERO tween rasterization, ZERO buffer allocation.
    for (int f = 0; f < 4; f++) {
        if (f == 2) gpu3d_set_widescreen(kWideMargin);
        submit_triangle_frame(int16_t(f * 64));
        const uint64_t swap_work = gpu_take_scaled_work(drew_3d);
        expect(swap_work == 0, "R-27 x1: SWAP_BUFFERS adds zero tween scaled work");
        const Gpu3dTweenStats st = gpu3d_tween_stats();
        expect(st.made == 0, "R-27 x1: zero tween lists built");
        expect(st.rendered == 0, "R-27 x1: zero tween frames rasterized");
        expect(st.log_words == 0, "R-27 x1: zero GX commands logged for interpolation");
        expect(st.frame_bytes == 0, "R-27 x1: zero tween framebuffer RAM allocated");
        gpu3d_frame_start();
        expect(!gpu3d_tween_stats().shown, "R-27 x1: tween is never shown at native scale");
    }

    // Switch to x2: two consecutive 3D frames, each shown for two DS frames as the games do, build,
    // rasterize, and display an in-between frame.
    gpu3d_set_widescreen(0);
    gpu3d_set_scale(2);
    submit_triangle_frame(0);
    gpu3d_frame_start();
    gpu3d_frame_start();
    expect(gpu3d_tween_stats().rendered == 0, "R-27 x2 frame 1: no prior frame yet, zero rendered");

    submit_triangle_frame(128);
    const Gpu3dTweenStats after_swap = gpu3d_tween_stats();
    expect(after_swap.made == 1, "R-27 x2 frame 2: one tween list built");
    expect(after_swap.rendered == 1, "R-27 x2 frame 2: one tween frame rasterized");
    expect(after_swap.frame_bytes > 0, "R-27 x2 frame 2: tween framebuffer allocated");
    gpu3d_frame_start();
    expect(gpu3d_tween_stats().shown && gpu3d_between_shown() == 0.5, "R-27 x2 frame 2: tween frame is shown, halfway");
    expect(gpu3d_tween_stats().rendered == 1, "R-27 x2 frame 2: not drawn again");
    gpu3d_frame_start();
    expect(!gpu3d_tween_stats().shown && gpu3d_between_shown() == 1, "R-27 x2 frame 2: then the frame itself");
    // A display twice as fast: a quarter, half, three quarters of the way, then the frame itself.
    gpu3d_set_between_step(0.5, 0, 0);
    submit_triangle_frame(256);
    gpu3d_frame_start();
    expect(gpu3d_between_shown() == 0.25, "120 Hz: a quarter of the way");
    expect(gpu3d_show_between(0.5) && gpu3d_between_shown() == 0.5, "120 Hz: halfway");
    gpu3d_frame_start();
    expect(gpu3d_between_shown() == 0.75, "120 Hz: three quarters of the way");
    expect(!gpu3d_show_between(0.5) && gpu3d_between_shown() == 1, "120 Hz: the frame itself");
    gpu3d_set_between_step(1, 0, 0);

    // Light frames and fast forward at x2 must never rasterize a tween.
    const uint64_t rendered_before_light = gpu3d_tween_stats().rendered;
    g_test_light = true;
    submit_triangle_frame(192);
    expect(gpu3d_tween_stats().rendered == rendered_before_light, "R-27 x2 light frame: zero tween rasterization");
    g_test_light = false;
    g_test_ff = true;
    submit_triangle_frame(256);
    expect(gpu3d_tween_stats().rendered == rendered_before_light, "R-27 x2 fast forward: zero tween rasterization");
    g_test_ff = false;

    // Return to x1: tween buffers are freed immediately and further frames do zero tween work.
    gpu3d_set_scale(1);
    const Gpu3dTweenStats after_drop = gpu3d_tween_stats();
    expect(after_drop.frame_bytes == 0, "R-27 x2->x1: tween framebuffer released immediately");
    expect(after_drop.log_words == 0, "R-27 x2->x1: tween command logs cleared");
    const uint64_t made_at_drop = after_drop.made;
    const uint64_t rendered_at_drop = after_drop.rendered;

    for (int f = 0; f < 3; f++) {
        submit_triangle_frame(int16_t(f * 32));
        gpu3d_frame_start();
    }
    const Gpu3dTweenStats final_st = gpu3d_tween_stats();
    expect(final_st.made == made_at_drop, "R-27 after x2->x1: no further tween builds");
    expect(final_st.rendered == rendered_at_drop, "R-27 after x2->x1: no further tween renders");
    expect(final_st.log_words == 0, "R-27 after x2->x1: zero further commands logged");
    expect(final_st.frame_bytes == 0, "R-27 after x2->x1: zero tween buffer bytes reallocated");
    expect(!final_st.shown, "R-27 after x2->x1: tween stays unshown");
}

// --- 2. R-10: LCD grid pitch on hybrid and widescreen layouts -------------------------------

void test_r10_lcd_grid_pitch() {
    auto near_f = [](float a, float b) { return std::fabs(a - b) < 1e-4f; };

    // Hybrid enlarged screen (1536 x 1296): pixels are 12.5% taller (6.0 x 6.75 logical units).
    const LcdGridSpec hybrid_big = lcd_grid_spec(1536.0f, 1296.0f, 0);
    expect(hybrid_big.valid, "R-10 hybrid big: valid");
    expect(hybrid_big.ds_cols == 256 && hybrid_big.ds_rows == 192, "R-10 hybrid big: 256x192 DS texels");
    expect(near_f(hybrid_big.pitch_x, 6.0f), "R-10 hybrid big: exact horizontal pitch 6.0");
    expect(near_f(hybrid_big.pitch_y, 6.75f), "R-10 hybrid big: exact vertical pitch 6.75");
    expect(near_f(hybrid_big.u_max, 256.0f) && near_f(hybrid_big.v_max, 192.0f),
           "R-10 hybrid big: exact 256x192 wrap UVs (no isotropic 227.55-column moire)");

    // Hybrid column screen (768 x 648): exact 3.0 x 3.375 DS texel pitch.
    const LcdGridSpec hybrid_col = lcd_grid_spec(768.0f, 648.0f, 0);
    expect(hybrid_col.valid && near_f(hybrid_col.pitch_x, 3.0f) && near_f(hybrid_col.pitch_y, 3.375f),
           "R-10 hybrid column: exact 3.0 x 3.375 texel pitch");

    // Widescreen 16:10 / 16:9 / 21:9 screens carry 256 + 2 * margin horizontal DS texels.
    const LcdGridSpec w1610 = lcd_grid_spec(1232.0f, 768.0f, kWide1610Margin);
    expect(w1610.ds_cols == 308 && near_f(w1610.pitch_x, 4.0f) && near_f(w1610.pitch_y, 4.0f),
           "R-10 widescreen 16:10: exact 308-column grid");
    const LcdGridSpec w169 = lcd_grid_spec(1360.0f, 768.0f, kWideMargin);
    expect(w169.ds_cols == 340 && near_f(w169.pitch_x, 4.0f) && near_f(w169.pitch_y, 4.0f),
           "R-10 widescreen 16:9: exact 340-column grid");
    const LcdGridSpec w219 = lcd_grid_spec(1792.0f, 768.0f, kUltrawideMargin);
    expect(w219.ds_cols == 448 && near_f(w219.pitch_x, 4.0f) && near_f(w219.pitch_y, 4.0f),
           "R-10 ultrawide 21:9: exact 448-column grid");

    // Non-positive dimensions rejected cleanly.
    expect(!lcd_grid_spec(0.0f, 192.0f, 0).valid, "R-10 zero width rejected");
    expect(!lcd_grid_spec(256.0f, -1.0f, 0).valid, "R-10 negative height rejected");
}

// --- 3. DS-M02: PiP scroll-wheel .ini save debouncer ----------------------------------------

void test_dsm02_ini_save_debounce() {
    IniSaveDebounce deb;  // default 400 ms
    expect(!deb.pending(), "DS-M02 debounce starts idle");
    expect(!deb.consume_if_due(0), "DS-M02 idle never flushes");

    // 10 rapid wheel notches spaced 50 ms apart: zero writes during scroll burst.
    constexpr uint64_t kMs = 1000000ull;
    uint64_t t = 1000 * kMs;
    int writes = 0;
    for (int i = 0; i < 10; i++) {
        deb.mark_dirty(t);
        t += 50 * kMs;
        if (deb.consume_if_due(t)) writes++;
    }
    expect(writes == 0 && deb.pending(), "DS-M02 rapid wheel burst produces zero intermediate writes");

    // 399 ms after last notch (last mark was at 1000 + 9*50 = 1450 ms -> deadline 1850 ms): not yet.
    expect(!deb.consume_if_due(1849 * kMs), "DS-M02 does not flush before 400 ms elapsed");
    expect(deb.pending(), "DS-M02 stays pending at 399 ms");

    // At 400 ms after last notch: single coalesced write.
    expect(deb.consume_if_due(1850 * kMs), "DS-M02 flushes once at 400 ms inactivity");
    expect(!deb.pending(), "DS-M02 clears pending after due flush");
    expect(!deb.consume_if_due(3000 * kMs), "DS-M02 does not flush a second time");

    // Explicit flush on pause / menu / exit flushes immediately before 400 ms.
    deb.mark_dirty(5000 * kMs);
    expect(!deb.consume_if_due(5100 * kMs), "DS-M02 not due after 100 ms");
    expect(deb.consume_pending(), "DS-M02 consume_pending flushes immediately on pause/exit");
    expect(!deb.pending() && !deb.consume_pending(), "DS-M02 consume_pending is idempotent");

    // Explicit clear (after immediate config_save) suppresses redundant deferred write.
    deb.mark_dirty(6000 * kMs);
    deb.clear();
    expect(!deb.pending() && !deb.consume_if_due(9000 * kMs), "DS-M02 clear cancels deferred save");
}

// --- 4. DS-I13: UTF-8 paths with accents & CJK ----------------------------------------------

void test_dsi13_utf8_paths(const std::string& work_dir) {
    const std::string utf8_dir = work_dir + "/données_été_日本語";
    std::error_code ec;
    fs::create_directories(fs_path(utf8_dir), ec);
    expect(!ec && fs::exists(fs_path(utf8_dir), ec), "DS-I13 create accented+CJK directory");

    // Round-trip fs_path <-> utf8_string and open_file.
    const std::string utf8_txt = utf8_dir + "/résumé_テスト.txt";
    expect(utf8_string(fs_path(utf8_txt)) == utf8_txt, "DS-I13 fs_path <-> utf8_string round-trip");
    if (FILE* out = open_file(fs_path(utf8_txt), "wb")) {
        const char msg[] = "ok-utf8";
        std::fwrite(msg, 1, sizeof(msg) - 1, out);
        std::fclose(out);
    } else {
        expect(false, "DS-I13 open_file write on accented+CJK path");
    }
    if (FILE* in = open_file(fs_path(utf8_txt), "rb")) {
        char buf[16] = {};
        const size_t n = std::fread(buf, 1, sizeof(buf) - 1, in);
        std::fclose(in);
        expect(n == 7 && std::string(buf, n) == "ok-utf8", "DS-I13 open_file read on accented+CJK path");
    } else {
        expect(false, "DS-I13 open_file read failed");
    }

    // Exercise arm7_card_init + backup save read on a UTF-8 accented+CJK .sav path.
    const std::string utf8_sav = utf8_dir + "/sauvegarde_イナズマ.sav";
    std::vector<uint8_t> save_bytes(0x10000, 0xA5);
    save_bytes[0] = 0x42;
    save_bytes[0xFFFF] = 0x99;
    if (FILE* sf = open_file(fs_path(utf8_sav), "wb")) {
        std::fwrite(save_bytes.data(), 1, save_bytes.size(), sf);
        std::fclose(sf);
    }
    g_test_data_dir = utf8_dir;
    arm7_card_init(utf8_sav);
    expect(card_save_data().size() == 0x10000 && card_save_data()[0] == 0x42 && card_save_data()[0xFFFF] == 0x99,
           "DS-I13 arm7_card_init loads 64 KiB save from accented+CJK UTF-8 path");

    // A save the disk refuses: the old file stays whole, the game is told, and the same save is written
    // once the disk takes it again. The refusal here: a file stands where the save's folder was.
    const fs::path folder = fs_path(utf8_dir + "/refused"), away = fs_path(utf8_dir + "/away");
    fs::create_directories(folder);
    const fs::path refused_sav = folder / "game.sav";
    fs::copy_file(fs_path(utf8_sav), refused_sav);
    arm7_card_init(utf8_string(refused_sav));
    fs::rename(folder, away);
    if (FILE* out = open_file(folder, "wb")) std::fclose(out);
    g_card_service(12, false);  // the chip's "erase all": a write of the whole save
    card_flush();
    expect(card_save_unwritten() && card_saves_failed() >= 2, "a refused save is known, and tried again at exit");
    fs::remove(folder);
    fs::rename(away, folder);
    const auto first_byte = [&refused_sav] {
        FILE* in = open_file(refused_sav, "rb");
        const int byte = in ? std::fgetc(in) : -1;
        if (in) std::fclose(in);
        return byte;
    };
    expect(first_byte() == 0x42, "a refused save leaves the old one whole");
    card_flush();
    expect(!card_save_unwritten() && first_byte() == 0xFF, "a refused save is written once the disk takes it");

    // Exercise config_save + config_load on a UTF-8 accented+CJK .ini path.
    const std::string utf8_ini = utf8_dir + "/réglages_設定.ini";
    Config cfg;
    config_load("", cfg);
    cfg.set("video", "pip_size", "42");
    expect(config_save(utf8_ini, cfg), "DS-I13 config_save to accented+CJK path");
    Config reloaded;
    expect(config_load(utf8_ini, reloaded) && reloaded.get("video", "pip_size") == "42",
           "DS-I13 config_load from accented+CJK path");
}

// --- 5. DS-M03: shared CRC-16/CRC-32, touch_pad non-positive guards, mod_settings CRLF ------

void test_dsm03_crc_touch_and_mod_settings() {
    // Standard check value "123456789":
    //   CRC-32 (IEEE 802.3): 0xCBF43926
    //   CRC-16 (MODBUS / DS BIOS SWI 0x0E, init 0xFFFF, poly 0xA001): 0x4B37
    const uint8_t check[] = {'1', '2', '3', '4', '5', '6', '7', '8', '9'};
    expect(crc32_bytes(check, sizeof check) == 0xCBF43926u, "DS-M03 crc32_bytes standard check vector");
    expect(crc32(check, sizeof check) == 0xCBF43926u, "DS-M03 package crc32 matches crc32_bytes");
    expect(crc32_bytes(nullptr, 0) == 0u && crc32_bytes(check, 0) == 0u, "DS-M03 crc32_bytes handles empty/null");

    const uint16_t c16 = crc16_update(0xFFFFu, check, sizeof check);
    expect(c16 == 0x4B37u, "DS-M03 crc16_update standard check vector");
    uint16_t step_c16 = 0xFFFFu;
    for (uint8_t b : check) step_c16 = crc16_step(step_c16, b);
    expect(step_c16 == c16, "DS-M03 crc16_step matches crc16_update");
    expect(crc16_update(0x1234u, nullptr, 5) == 0x1234u, "DS-M03 crc16_update handles null safely");

    // Verify savedata.cpp IE2 summary block uses the exact same CRC-32.
    std::vector<uint8_t> ie2_save(kSaveDataSize, 0x00);
    std::memcpy(ie2_save.data() + 4, "INAZUMA2_12_EU", 14);
    uint8_t* block = ie2_save.data() + 0x40;
    block[0x14] = 5;   // chapter 5
    block[0x15] = 42;  // level 42
    store32(block, crc32_bytes(block + 4, 0x80 - 4));
    const SaveSummary summary = read_save_data(ie2_save.data(), ie2_save.size());
    expect(summary.valid && !summary.unknown && !summary.empty && summary.chapter == 5 && summary.level == 42,
           "DS-M03 savedata read_save_data validates shared crc32_bytes");

    // Verify Japanese IE1 ("INAZUMA_ELEVEN\0" + "YEEJ") uses the same summary block and does not match IE3.
    std::vector<uint8_t> ie1jp_save(kSaveDataSize, 0x00);
    std::memcpy(ie1jp_save.data() + 4, "INAZUMA_ELEVEN", 15);
    std::memcpy(ie1jp_save.data() + 0x14, "YEEJ", 4);
    uint8_t* jp_block = ie1jp_save.data() + 0x40;
    jp_block[0x14] = 1;  // chapter 1
    jp_block[0x15] = 3;  // level 3
    jp_block[0x17] = 2;  // 2 members
    store32(jp_block, crc32_bytes(jp_block + 4, 0x80 - 4));
    const SaveSummary jp_summary = read_save_data(ie1jp_save.data(), ie1jp_save.size());
    expect(jp_summary.valid && !jp_summary.unknown && !jp_summary.empty && jp_summary.chapter == 1 &&
               jp_summary.level == 3 && jp_summary.members == 2,
           "savedata read_save_data reads Japanese IE1 (YEEJ) summary block");
    // Changing the NUL after INAZUMA_ELEVEN to '3' must take the IE3 path (empty here), not the IE1/IE2 path.
    ie1jp_save[4 + 14] = '3';
    const SaveSummary ie3_header = read_save_data(ie1jp_save.data(), ie1jp_save.size());
    expect(ie3_header.valid && ie3_header.empty, "savedata INAZUMA_ELEVEN3 stays on IE3 path");

    // touch_pad.h edge guards on w <= 0 or h <= 0 (no NaN/Inf from room / bh division).
    for (auto [w, h] : std::initializer_list<std::pair<float, float>>{{0.0f, 0.0f}, {0.0f, 800.0f}, {400.0f, 0.0f}, {-100.0f, 800.0f}}) {
        const touch::PhoneLayout pl = touch::phone_layout(w, h, touch::Arrangement::Auto, true);
        expect(std::isfinite(pl.first.w) && std::isfinite(pl.first.h) && pl.first.w == 0.0f && pl.first.h == 0.0f,
               "DS-M03 touch::phone_layout safe on non-positive w/h");
        touch::Pad pad;
        pad.place(pl, w, h, 1.0f);
        expect(pad.buttons().empty() && pad.unit() >= 1.0f, "DS-M03 touch::Pad::place safe on non-positive w/h");
    }

    // mod_settings.cpp CRLF trimming in mod_key.
    const ModKey mk = mod_key("TexteHD.zip", "HD Text\r\n", "Old Name 1\r\n | \r\nOld Name 2\r");
    expect(mk.id == "TexteHD", "DS-M03 mod_key strips .zip");
    expect(mk.former.size() == 3 && mk.former[0] == "HD Text" && mk.former[1] == "Old Name 1" && mk.former[2] == "Old Name 2",
           "DS-M03 mod_key trims CR/LF cleanly");
}

}  // namespace

int main(int argc, char** argv) {
    const std::string work_dir = argc > 1 ? argv[1] : ".";
    test_r27_interpolate_3d_x1_short_circuit();
    test_r10_lcd_grid_pitch();
    test_dsm02_ini_save_debounce();
    test_dsi13_utf8_paths(work_dir);
    test_dsm03_crc_touch_and_mod_settings();
    if (g_failures == 0) std::printf("ok\n");
    return g_failures ? 1 : 0;
}

namespace ntr {
double field_zoom_shown() { return 1; }  // the game's own view
}
