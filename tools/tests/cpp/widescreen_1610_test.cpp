// runtime/src/widescreen.h on its own: compiled and run by tools/tests/test_widescreen.py.
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <vector>

#include "widescreen.h"

namespace {

int g_failed = 0;

void check(bool cond, const char* what) {
    if (cond) return;
    std::fprintf(stderr, "FAIL: %s\n", what);
    g_failed++;
}

void check_auto(int w, int h, const char* expected, const char* label) {
    const char* got = ntr::auto_widescreen_for_size(w, h);
    if (std::strcmp(got, expected) == 0) return;
    std::fprintf(stderr, "FAIL: %s (%dx%d): got \"%s\", expected \"%s\"\n", label, w, h, got, expected);
    g_failed++;
}

struct TestLine {
    bool with_3d = true;
    uint8_t bg0_key = 7;  // BG0 at priority 1 (prio * 6 + 1)
    ntr::BigPixel px[256] = {};
};

ntr::BigPixel make_px(uint16_t c0, uint8_t l0, uint8_t k0, uint16_t c1, uint8_t l1, uint8_t k1, uint8_t win = 0x3F,
                      uint8_t obj_blend = 0) {
    ntr::BigPixel p{};
    p.color[0] = c0;
    p.color[1] = c1;
    p.layer[0] = l0;
    p.layer[1] = l1;
    p.key[0] = k0;
    p.key[1] = k1;
    p.window = win;
    p.obj_blend = obj_blend;
    return p;
}

void test_side_pixel_rules() {
    constexpr uint8_t kBg0Key = 7;        // BG0 priority 1
    constexpr uint8_t kBg1AboveKey = 2;   // BG1 priority 0 (in front of 3D)
    constexpr uint8_t kBg2AboveKey = 3;   // BG2 priority 0 (in front of 3D)
    constexpr uint8_t kBg2BelowKey = 9;   // BG2 priority 1 (behind 3D)
    constexpr uint8_t kSpriteKey = 0;     // Sprite priority 0 (in front of 3D)
    constexpr uint16_t kBoxBorder = 0x0421;
    constexpr uint16_t kSky = 0x7E00;
    constexpr uint16_t kBackdropCol = 0x001F;
    constexpr uint16_t kSpriteCol = 0x03E0;

    // 1. Dialogue box border on BG1 above 3D over backdrop: dropped when keep_overlay is false.
    {
        const ntr::BigPixel edge = make_px(kBoxBorder, 1, kBg1AboveKey, kBackdropCol, ntr::kSideBackdrop, ntr::kBackdropKey);
        const ntr::BigPixel s = ntr::side_pixel(edge, kBg0Key, kBackdropCol, false);
        check(s.layer[0] == ntr::kSideBackdrop && s.key[0] == ntr::kBackdropKey && s.color[0] == kBackdropCol,
              "dialogue BG1 above 3D dropped from slot 0");
        check(s.layer[1] == ntr::kSideBackdrop && s.key[1] == ntr::kBackdropKey && s.color[1] == kBackdropCol,
              "dialogue BG1 above 3D leaves backdrop in slot 1");
    }

    // 2. Dialogue box on BG1 above 3D over a 2D sky (BG2 behind 3D): sky is promoted, slot 1 gets true backdrop.
    {
        const ntr::BigPixel edge = make_px(kBoxBorder, 1, kBg1AboveKey, kSky, 2, kBg2BelowKey);
        const ntr::BigPixel s = ntr::side_pixel(edge, kBg0Key, kBackdropCol, false);
        check(s.layer[0] == 2 && s.key[0] == kBg2BelowKey && s.color[0] == kSky,
              "sky behind 3D promoted when dialogue BG above 3D is dropped");
        check(s.layer[1] == ntr::kSideBackdrop && s.key[1] == ntr::kBackdropKey && s.color[1] == kBackdropCol,
              "vacated slot 1 gets true backdrop color, not stale sky color");
    }

    // 3. Two 2D BG overlays above 3D: both dropped, replaced by backdrop.
    {
        const ntr::BigPixel edge = make_px(kBoxBorder, 1, kBg1AboveKey, 0x1234, 2, kBg2AboveKey);
        const ntr::BigPixel s = ntr::side_pixel(edge, kBg0Key, kBackdropCol, false);
        check(s.layer[0] == ntr::kSideBackdrop && s.layer[1] == ntr::kSideBackdrop && s.color[0] == kBackdropCol &&
                  s.color[1] == kBackdropCol,
              "both above-3D BG layers dropped");
    }

    // 4. Sprite over dialogue box BG above 3D: both dropped, obj_blend cleared.
    {
        const ntr::BigPixel edge =
            make_px(kSpriteCol, ntr::kSideSprites, kSpriteKey, kBoxBorder, 1, kBg1AboveKey, 0x3F, 0xFF);
        const ntr::BigPixel s = ntr::side_pixel(edge, kBg0Key, kBackdropCol, false);
        check(s.layer[0] == ntr::kSideBackdrop && s.layer[1] == ntr::kSideBackdrop && s.obj_blend == 0,
              "sprite over dialogue BG drops both and clears obj_blend");
    }

    // 5. Sky BG behind 3D over a sprite in slot 1: sky kept, sprite in slot 1 dropped.
    {
        const ntr::BigPixel edge = make_px(kSky, 2, kBg2BelowKey, kSpriteCol, ntr::kSideSprites, 12);
        const ntr::BigPixel s = ntr::side_pixel(edge, kBg0Key, kBackdropCol, false);
        check(s.layer[0] == 2 && s.color[0] == kSky && s.layer[1] == ntr::kSideBackdrop && s.color[1] == kBackdropCol,
              "sprite in slot 1 is dropped while sky in slot 0 stays");
    }

    // 6. Full-screen uniform fade / letterbox (keep_overlay = true): BG above 3D stays.
    {
        const ntr::BigPixel edge = make_px(0x0000, 1, kBg1AboveKey, kSky, 2, kBg2BelowKey);
        const ntr::BigPixel s = ntr::side_pixel(edge, kBg0Key, kBackdropCol, true);
        check(s.layer[0] == 1 && s.key[0] == kBg1AboveKey && s.color[0] == 0x0000 && s.layer[1] == 2,
              "keep_overlay keeps uniform BG overlay above 3D");
    }

    // 7. Even with keep_overlay = true, sprites are still dropped.
    {
        const ntr::BigPixel edge = make_px(kSpriteCol, ntr::kSideSprites, kSpriteKey, 0x0000, 1, kBg1AboveKey);
        const ntr::BigPixel s = ntr::side_pixel(edge, kBg0Key, kBackdropCol, true);
        check(s.layer[0] == 1 && s.color[0] == 0x0000 && s.layer[1] == ntr::kSideBackdrop && s.color[1] == kBackdropCol,
              "sprite is still dropped even with keep_overlay");
    }
}

void test_keep_overlay_classification() {
    constexpr int kH = 192, kW = 256;
    constexpr uint8_t kBg1AboveKey = 2;
    const ntr::BigPixel clear_px = make_px(0, ntr::kSideBackdrop, ntr::kBackdropKey, 0, ntr::kSideBackdrop, ntr::kBackdropKey);
    const ntr::BigPixel black_overlay = make_px(0, 1, kBg1AboveKey, 0, ntr::kSideBackdrop, ntr::kBackdropKey);
    const ntr::BigPixel blue_overlay = make_px(0x4108, 1, kBg1AboveKey, 0, ntr::kSideBackdrop, ntr::kBackdropKey);
    const ntr::BigPixel text_px = make_px(0x7FFF, 1, kBg1AboveKey, 0, ntr::kSideBackdrop, ntr::kBackdropKey);

    // A. Dialogue box with top/bottom dark-blue padding rows and text rows: NEVER extended.
    {
        std::vector<TestLine> lines(kH);
        for (int y = 0; y < kH; y++) {
            for (int x = 0; x < kW; x++) lines[y].px[x] = clear_px;
        }
        // Dialogue box on rows 140..187, touching x=0 and x=255, with 6 uniform blue padding
        // rows above and below the text rows.
        for (int y = 140; y <= 187; y++) {
            for (int x = 0; x < kW; x++) lines[y].px[x] = blue_overlay;
            if (y >= 146 && y <= 181) lines[y].px[40] = text_px;
        }
        bool keep[kH] = {};
        ntr::compute_keep_overlay(lines.data(), kH, kW, keep);
        bool any = false;
        for (int y = 0; y < kH; y++) any |= keep[y];
        check(!any, "dialogue box with uniform blue padding rows is never extended");
    }

    // B. Dialogue box touching y=191 with a 1-2px solid black border at the bottom: NOT a letterbox bar.
    {
        std::vector<TestLine> lines(kH);
        for (int y = 0; y < kH; y++) {
            for (int x = 0; x < kW; x++) lines[y].px[x] = clear_px;
        }
        for (int y = 150; y <= 189; y++) {
            for (int x = 0; x < kW; x++) lines[y].px[x] = blue_overlay;
            lines[y].px[0] = black_overlay;
            lines[y].px[kW - 1] = black_overlay;
        }
        for (int y = 190; y <= 191; y++) {
            for (int x = 0; x < kW; x++) lines[y].px[x] = black_overlay;
        }
        bool keep[kH] = {};
        ntr::compute_keep_overlay(lines.data(), kH, kW, keep);
        check(!keep[190] && !keep[191], "2px black bottom border of a dialogue box is not extended");
    }

    // C. Cutscene with 24px top and bottom black letterbox bars + a dialogue box in the middle.
    {
        std::vector<TestLine> lines(kH);
        for (int y = 0; y < kH; y++) {
            for (int x = 0; x < kW; x++) lines[y].px[x] = (y < 24 || y >= 168) ? black_overlay : clear_px;
        }
        for (int y = 120; y <= 160; y++) {
            for (int x = 0; x < kW; x++) lines[y].px[x] = blue_overlay;
            lines[y].px[20] = text_px;
        }
        bool keep[kH] = {};
        ntr::compute_keep_overlay(lines.data(), kH, kW, keep);
        bool bars_ok = true;
        for (int y = 0; y < kH; y++) {
            const bool want = y < 24 || y >= 168;
            if (keep[y] != want) bars_ok = false;
        }
        check(bars_ok, "top/bottom black cutscene bars extend while dialogue rows stay 4:3");
    }

    // D. Full-screen uniform 2D fade over 3D: extended on every 3D row.
    {
        std::vector<TestLine> lines(kH);
        for (int y = 0; y < kH; y++) {
            for (int x = 0; x < kW; x++) lines[y].px[x] = blue_overlay;
        }
        bool keep[kH] = {};
        ntr::compute_keep_overlay(lines.data(), kH, kW, keep);
        bool all_kept = true;
        for (int y = 0; y < kH; y++) all_kept &= keep[y];
        check(all_kept, "full-screen uniform 2D fade extends on all 3D rows");
    }

    // E. line_backdrop finds the scanline's backdrop color or uses fallback.
    {
        TestLine line;
        for (int x = 0; x < kW; x++) line.px[x] = make_px(0x1111, 1, 2, 0x2222, 2, 9);
        check(ntr::line_backdrop(line, kW, 0x3333) == 0x3333, "line_backdrop falls back when no pixel has backdrop");
        line.px[120] = make_px(0x1111, 1, 2, 0x4444, ntr::kSideBackdrop, ntr::kBackdropKey);
        check(ntr::line_backdrop(line, kW, 0x3333) == 0x4444, "line_backdrop reads stored scanline backdrop");
    }

    // F. non_3d_side_pixel: keeps solid uniform bars, blacks out non-uniform 2D lines.
    {
        uint32_t row[kW];
        for (int x = 0; x < kW; x++) row[x] = 0x00102030u;
        check(ntr::non_3d_side_pixel(row, kW) == 0x00102030u, "uniform non-3D line extends its color");
        row[100] = 0x00FFFFFFu;
        check(ntr::non_3d_side_pixel(row, kW) == 0u, "non-uniform non-3D line leaves black side margins");
    }
}

}  // namespace

int main() {
    // Native DS width is 256x192; widened widths must be multiples of 4 (16-byte aligned at 4x+).
    check((256 + 2 * ntr::kWide1610Margin) == 308, "16:10 native width is 308");
    check((256 + 2 * ntr::kWideMargin) == 340, "16:9 native width is 340");
    check((256 + 2 * ntr::kUltrawideMargin) == 448, "21:9 native width is 448");
    check((256 + 2 * ntr::kWide1610Margin) % 4 == 0, "16:10 width divisible by 4");
    check(ntr::kWide1610Margin < ntr::kWideMargin && ntr::kWideMargin < ntr::kUltrawideMargin, "margins ascend");

    // auto_widescreen_for_size: 21:9 (>= 2.05), 16:9 (>= 1.68), 16:10 (>= 1.50), off (< 1.50).
    check_auto(3440, 1440, "21:9", "3440x1440 ultrawide");
    check_auto(2560, 1080, "21:9", "2560x1080 ultrawide");
    check_auto(2050, 1000, "21:9", "exact 2.05 threshold");
    check_auto(2049, 1000, "16:9", "just below 2.05");
    check_auto(1920, 1080, "16:9", "1920x1080 16:9");
    check_auto(2560, 1440, "16:9", "2560x1440 16:9");
    check_auto(1366, 768, "16:9", "1366x768 16:9");
    check_auto(1680, 1000, "16:9", "exact 1.68 threshold");
    check_auto(1679, 1000, "16:10", "just below 1.68");
    check_auto(1280, 800, "16:10", "1280x800 Steam Deck");
    check_auto(2560, 1600, "16:10", "2560x1600 Legion Go / MacBook");
    check_auto(1920, 1200, "16:10", "1920x1200 16:10");
    check_auto(1440, 900, "16:10", "1440x900 16:10");
    check_auto(3024, 1964, "16:10", "MacBook Pro 14");
    check_auto(2160, 1440, "16:10", "3:2 Surface (1.50)");
    check_auto(1500, 1000, "16:10", "exact 1.50 threshold");
    check_auto(1499, 1000, "off", "just below 1.50");
    check_auto(1024, 768, "off", "1024x768 4:3");
    check_auto(1280, 1024, "off", "1280x1024 5:4");
    check_auto(0, 0, "off", "invalid 0x0");
    check_auto(1920, 0, "off", "invalid height 0");

    test_side_pixel_rules();
    test_keep_overlay_classification();

    if (g_failed) return 1;
    std::printf("ok\n");
    return 0;
}
