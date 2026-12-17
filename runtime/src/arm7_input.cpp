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
// Frame counter. The ARM7's VBlank handler increments HW_VBLANK_COUNT_BUF, which
// OS_GetVBlankCount returns and games use to time their frames.
#include <cstdlib>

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

void store_touch_sample() {
    int px = 0, py = 0;
    uint32_t sample = 0;
    if (host_touch(px, py)) {
        // Calibration block: adc x1, adc y1 (halfwords), pixel x1, y1 (bytes),
        // adc x2, adc y2 (halfwords), pixel x2, y2 (bytes).
        const uint32_t cal = kCalibrationAddr;
        const uint32_t adc_x = pixel_to_adc(uint32_t(px), rd16(cal + 0), rd8(cal + 4), rd16(cal + 6), rd8(cal + 10));
        const uint32_t adc_y = pixel_to_adc(uint32_t(py), rd16(cal + 2), rd8(cal + 5), rd16(cal + 8), rd8(cal + 11));
        sample = kPenDown | adc_y << 12 | adc_x;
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

}  // namespace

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
