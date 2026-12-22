// High-level ARM7 input: the touch screen service (PXI tag 6), the buttons only the ARM7
// can read, and the ARM7's per-frame bookkeeping.
//
// Touch screen. The ARM9 puts a command in bits 8-14 of the data (0 = take one sample,
// 1 = start automatic sampling, 2 = stop it). The ARM7 stores the sample in a shared word
// and answers 0x01000000 | command << 8 | result. A sample holds x in bits 0-11, y in bits
// 12-23, "pen down" in bit 24 and a validity code in bits 25-26 (0 = valid). x and y are
// raw ADC readings that the SDK turns into pixels with the calibration from the user
// settings; here host pixels are turned back into ADC readings with that same calibration.
//
// Buttons. X, Y, the debug button and the hinge sit in EXTKEYIN, which only the ARM7 sees.
// Its firmware mirrors them each frame into a halfword laid out for PAD_Read: X in bit 10,
// Y in bit 11, debug in bit 13 (1 = released, as in KEYINPUT) and "lid closed" in bit 15.
// PAD_Read ORs that halfword into KEYINPUT, so zeros there read as buttons held down.
//
// Native touch (roadmap 4.9, docs: the native port study). The game's SDK turns the raw sample
// back into a pixel in TP_GetCalibratedPoint (config/<game>/hle.tsv: native_touch). That hook
// lets the SDK run, then puts the host's own pixel in the point when the raw sample is the one
// this service stored: the stylus point comes from the PC, not from a sensor reading and its
// calibration. Measured on YEEF (NTR_NATIVE_TOUCH=check): the SDK's conversion of the stored
// reading gives 225 of 256 columns and 160 of 192 rows one pixel off the host's (never more), so
// the native point is not the same as before. Off by default until the owner has tried it (the
// bot's scripted touches were tuned on the old point): NTR_NATIVE_TOUCH=1 turns it on;
// NTR_NATIVE_TOUCH=check keeps the SDK's point and logs, once, that comparison ([tp]).
//
// Frame counter. The ARM7's VBlank handler increments HW_VBLANK_COUNT_BUF, which
// OS_GetVBlankCount returns and games use to time their frames.
#include <algorithm>
#include <cstdlib>
#include <cstring>

#include "pxi.h"
#include "runtime.h"

namespace ntr {

namespace {

constexpr uint32_t kTouchPxiTag = 6;
constexpr uint32_t kTouchSampleAddr = 0x027FFFAA;       // the literal at 0x02015EEC in TP's PXI callback
constexpr uint32_t kExtButtonsAddr = 0x027FFFA8;        // HW_BUTTON_XY_BUF
constexpr uint32_t kVBlankCounterAddr = 0x027FFC3C;     // HW_VBLANK_COUNT_BUF
constexpr uint32_t kCalibrationAddr = 0x027FFC80 + 0x58;  // in the user settings (boot.cpp)

constexpr uint32_t kAdcMax = 0xFFF;
constexpr uint32_t kPenDown = 1u << 24;
constexpr uint32_t kReplyBase = 0x01000000;
constexpr uint32_t kResultSuccess = 0;  // TP_RESULT_SUCCESS

// The line through the two calibration points (adc_a at pixel px_a, adc_b at pixel px_b),
// evaluated at `pixel` and clamped to the ADC's range.
uint32_t pixel_to_adc(uint32_t pixel, uint32_t adc_a, uint32_t px_a, uint32_t adc_b, uint32_t px_b) {
    if (px_a == px_b) return adc_a;
    const int32_t span_adc = int32_t(adc_b) - int32_t(adc_a);
    const int32_t span_px = int32_t(px_b) - int32_t(px_a);
    const int32_t value = int32_t(adc_a) + (int32_t(pixel) - int32_t(px_a)) * span_adc / span_px;
    if (value < 0) return 0;
    if (value > int32_t(kAdcMax)) return kAdcMax;
    return uint32_t(value);
}

// The last sample stored and the host pixel it came from (native_touch).
struct NativeSample {
    bool down = false;
    uint16_t adc_x = 0, adc_y = 0;
    int px = 0, py = 0;
} g_sample;

void store_touch_sample() {
    int px = 0, py = 0;
    uint32_t sample = 0;
    g_sample.down = false;
    if (host_touch(px, py)) {
        // Calibration block: adc x1, adc y1 (halfwords), pixel x1, y1 (bytes),
        // adc x2, adc y2 (halfwords), pixel x2, y2 (bytes).
        const uint32_t cal = kCalibrationAddr;
        const uint32_t adc_x = pixel_to_adc(uint32_t(px), rd16(cal + 0), rd8(cal + 4), rd16(cal + 6), rd8(cal + 10));
        const uint32_t adc_y = pixel_to_adc(uint32_t(py), rd16(cal + 2), rd8(cal + 5), rd16(cal + 8), rd8(cal + 11));
        sample = kPenDown | adc_y << 12 | adc_x;
        g_sample = NativeSample{true, uint16_t(adc_x), uint16_t(adc_y), px, py};
    }
    wr16(kTouchSampleAddr, uint16_t(sample & 0xFFFF));
    wr16(kTouchSampleAddr + 2, uint16_t(sample >> 16));
}

void touch_service(uint32_t data, bool /*err*/) {
    static const bool verbose = std::getenv("NTR_LOG_TP") != nullptr;
    const uint32_t command = (data >> 8) & 0x7F;
    if (verbose) NTR_LOG("[tp] command %08X\n", data);
    if (command != 0) {
        static LogCap cap;
        if (cap.allow("[tp]", "auto sampling")) {
            NTR_LOG("[tp] auto sampling command %u is not implemented\n", command);
        }
    } else {
        store_touch_sample();
    }
    pxi_reply(kTouchPxiTag, kReplyBase | command << 8 | kResultSuccess);
}

// EXTKEYIN has X in bit 0, Y in bit 1, debug in bit 3 and the hinge in bit 7.
uint16_t extra_buttons() {
    const uint32_t ext = host_extkeys();
    const uint32_t buttons = (ext & 0x0B) << 10;  // X, Y, debug -> bits 10, 11, 13
    const uint32_t hinge = (ext & 0x80) << 8;     // hinge -> bit 15
    return uint16_t(buttons | hinge);
}

enum class NativeTouch { Off, On, Check };

NativeTouch native_touch_mode() {
    static const NativeTouch mode = [] {
        const char* env = std::getenv("NTR_NATIVE_TOUCH");
        if (env && std::strcmp(env, "1") == 0) return NativeTouch::On;
        if (env && std::strcmp(env, "check") == 0) return NativeTouch::Check;
        return NativeTouch::Off;
    }();
    return mode;
}

// NTR_NATIVE_TOUCH=check: the SDK's conversion of every column (y fixed) and every row (x
// fixed) of the bottom screen, against the pixel the sample was made from. Run on the game's
// own calibration, in guest stack memory below the caller's frame.
void check_conversion(Cpu& c, GuestFn orig) {
    const uint32_t r0 = c.r[0], r1 = c.r[1], sp = c.r[13];
    const uint32_t disp = sp - 0x100, raw = sp - 0xF8;
    const uint32_t cal = kCalibrationAddr;
    int differ_x = 0, differ_y = 0, worst = 0;
    auto convert = [&](uint32_t px, uint32_t py, int& gx, int& gy) {
        const uint32_t ax = pixel_to_adc(px, rd16(cal + 0), rd8(cal + 4), rd16(cal + 6), rd8(cal + 10));
        const uint32_t ay = pixel_to_adc(py, rd16(cal + 2), rd8(cal + 5), rd16(cal + 8), rd8(cal + 11));
        wr16(raw + 0, uint16_t(ax));
        wr16(raw + 2, uint16_t(ay));
        wr16(raw + 4, 1);
        wr16(raw + 6, 0);
        c.r[0] = disp;
        c.r[1] = raw;
        orig(c);
        gx = int(rd16(disp + 0));
        gy = int(rd16(disp + 2));
    };
    for (int x = 0; x < 256; x++) {
        int gx = 0, gy = 0;
        convert(uint32_t(x), 96, gx, gy);
        if (gx != x) differ_x++, worst = std::max(worst, std::abs(gx - x));
    }
    for (int y = 0; y < 192; y++) {
        int gx = 0, gy = 0;
        convert(128, uint32_t(y), gx, gy);
        if (gy != y) differ_y++, worst = std::max(worst, std::abs(gy - y));
    }
    NTR_LOG("[tp] native touch check: %d of 256 columns and %d of 192 rows differ from the SDK's (at most %d px)\n",
            differ_x, differ_y, worst);
    c.r[0] = r0;
    c.r[1] = r1;
}

}  // namespace

// TP_GetCalibratedPoint(TPData* disp, const TPData* raw): TPData is x, y, touch, validity
// (halfwords). The SDK runs first (every field as before); the host pixel then replaces x and y
// when the raw sample is the one store_touch_sample made, down and valid.
void hle_native_touch(Cpu& c, GuestFn orig) {
    const NativeTouch mode = native_touch_mode();
    if (mode == NativeTouch::Check) {
        static bool checked = false;
        if (!checked) {
            checked = true;
            check_conversion(c, orig);
        }
    }
    const uint32_t disp = c.r[0], raw = c.r[1];
    const bool down = rd16(raw + 4) != 0 && rd16(raw + 6) == 0;
    const bool ours = g_sample.down && rd16(raw + 0) == g_sample.adc_x && rd16(raw + 2) == g_sample.adc_y;
    orig(c);
    static const bool verbose = std::getenv("NTR_LOG_TP") != nullptr;
    if (verbose && (down || g_sample.down)) {
        NTR_LOG("[tp] point %u,%u raw %u,%u touch %u valid %u ours %d host %d,%d\n", rd16(disp), rd16(disp + 2),
                rd16(raw), rd16(raw + 2), rd16(raw + 4), rd16(raw + 6), int(ours), g_sample.px, g_sample.py);
    }
    if (mode != NativeTouch::On || !down || !ours) return;
    wr16(disp + 0, uint16_t(std::clamp(g_sample.px, 0, 255)));
    wr16(disp + 2, uint16_t(std::clamp(g_sample.py, 0, 191)));
}

void arm7_input_init() {
    pxi_register_service(kTouchPxiTag, touch_service);
    wr16(kExtButtonsAddr, extra_buttons());
}

void arm7_vblank() {
    wr32(kVBlankCounterAddr, rd32(kVBlankCounterAddr) + 1);
    wr16(kExtButtonsAddr, extra_buttons());
    arm7_wm_vblank();
}

}  // namespace ntr
