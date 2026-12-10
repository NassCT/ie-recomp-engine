// Emulated time. The clock counts ARM9 bus cycles (33.514 MHz); the LCD position and
// the four hardware timers are derived from it. Translated code only moves time forward
// in poll() and in HLE waits, so the clock is coarse but never goes backwards. Each new
// scanline drives the 2D engines (gpu2d.cpp); line 192 (VBlank) presents the frame and
// runs the ARM7's per-frame work.
#include "pxi.h"
#include "runtime.h"

namespace ntr {

namespace {

// LCD timing: 355 dots per line, 256 of them visible, 6 cycles per dot, 263 lines.
constexpr uint32_t kDotCycles = 6;
constexpr uint32_t kLineCycles = 355 * kDotCycles;
constexpr uint32_t kVisibleCycles = 256 * kDotCycles;
constexpr uint32_t kLinesPerFrame = 263;
constexpr uint32_t kVisibleLines = 192;

// poll(): how many backward branches run between polls, and the time each poll adds.
constexpr int32_t kBranchesPerPoll = 64;
constexpr uint32_t kPollCycles = 512;

// IF bits.
constexpr uint32_t kIrqVBlank = 1u << 0;
constexpr uint32_t kIrqHBlank = 1u << 1;
constexpr uint32_t kIrqVCount = 1u << 2;
constexpr uint32_t kIrqTimer0 = 1u << 3;  // timers 1-3 follow

// DISPSTAT bits.
constexpr uint32_t kStatVBlankIrq = 0x08, kStatHBlankIrq = 0x10, kStatVCountIrq = 0x20;

// TMxCNT_H bits.
constexpr uint16_t kTmCascade = 0x04, kTmIrq = 0x40, kTmEnable = 0x80;

uint64_t g_clock = 0;

// Saved as raw bytes: the layout is part of the savestate format.
struct HwTimer {
    uint16_t reload = 0;
    uint16_t control = 0;
    uint64_t anchor = 0;  // cycle at which the counter held `count`
    uint32_t count = 0;
};
static_assert(sizeof(HwTimer) == 24);
HwTimer g_hw_timers[4];

uint32_t read_io16(uint32_t addr) {
    const uint8_t* reg = memory().io.data() + (addr - 0x04000000);
    return uint32_t(reg[0]) | uint32_t(reg[1]) << 8;
}

// log2 of the prescaler (1, 64, 256, 1024).
uint32_t prescaler_shift(uint16_t control) {
    switch (control & 3) {
        case 0: return 0;
        case 1: return 6;
        case 2: return 8;
        default: return 10;
    }
}

// Runs from the bus clock: enabled and not counting up from the previous timer.
bool free_running(const HwTimer& t) { return (t.control & kTmEnable) && !(t.control & kTmCascade); }

uint64_t elapsed_ticks(const HwTimer& t, uint64_t now) { return (now - t.anchor) >> prescaler_shift(t.control); }

// Folds overflows up to `now` into each free-running timer, raising its IRQ if enabled.
// Count-up timers are not emulated.
void catch_up_timers(uint64_t now) {
    for (int n = 0; n < 4; n++) {
        HwTimer& t = g_hw_timers[n];
        if (!free_running(t)) continue;
        const uint64_t value = t.count + elapsed_ticks(t, now);
        if (value <= 0xFFFF) continue;
        const uint32_t period = 0x10000u - t.reload;
        t.count = t.reload + uint32_t((value - 0x10000) % period);
        // Keep the part of a prescaler tick that has not elapsed yet.
        const uint64_t tick_mask = (uint64_t(1) << prescaler_shift(t.control)) - 1;
        t.anchor = now - ((now - t.anchor) & tick_mask);
        if (t.control & kTmIrq) raise_irq(kIrqTimer0 << n);
    }
}

// Work done when the beam reaches the start of line `vcount`.
void on_line_start(uint32_t vcount, uint32_t dispstat, uint32_t vmatch) {
    if (vcount == 0) gpu3d_frame_start();  // the 3D frame is drawn here, as on hardware
    if (vcount < kVisibleLines) gpu_render_line(vcount);
    gpu3d_irq_check();
    if (vcount == kVisibleLines) {
        gpu_vblank();
        arm7_vblank();
        sound_vblank();
        if (dispstat & kStatVBlankIrq) raise_irq(kIrqVBlank);
    }
    if (vcount == vmatch && (dispstat & kStatVCountIrq)) raise_irq(kIrqVCount);
}

}  // namespace

uint64_t now_cycles() { return g_clock; }

uint32_t current_vcount() { return uint32_t(g_clock / kLineCycles % kLinesPerFrame); }

bool in_hblank() { return g_clock % kLineCycles >= kVisibleCycles; }

void raise_irq(uint32_t bits) {
    uint8_t* if_reg = memory().io.data() + 0x214;
    store32(if_reg, load32(if_reg) | bits);
}

void advance_time(uint64_t cycles) {
    const uint64_t from = g_clock;
    const uint64_t to = from + cycles;
    const uint32_t dispstat = read_io16(0x04000004);
    // LYC: DISPSTAT bits 8-15, bit 7 is LYC bit 8.
    const uint32_t vmatch = ((dispstat >> 8) & 0xFF) | ((dispstat & 0x80) << 1);
    // Visit every line overlapping [from, to]; act on line starts and HBlank starts that
    // fall in (from, to].
    for (uint64_t line = from / kLineCycles; line * kLineCycles <= to; line++) {
        const uint64_t line_at = line * kLineCycles;
        if (line_at > from) on_line_start(uint32_t(line % kLinesPerFrame), dispstat, vmatch);
        const uint64_t hblank_at = line_at + kVisibleCycles;
        if (hblank_at > from && hblank_at <= to && (dispstat & kStatHBlankIrq)) raise_irq(kIrqHBlank);
    }
    g_clock = to;
    catch_up_timers(to);
    sound_advance();
}

uint64_t cycles_to_next_line() { return kLineCycles - g_clock % kLineCycles; }

uint16_t timer_read_counter(int i) {
    catch_up_timers(g_clock);
    const HwTimer& t = g_hw_timers[i];
    if (!free_running(t)) return uint16_t(t.count);
    return uint16_t(t.count + elapsed_ticks(t, g_clock));
}

void timer_write(int i, uint16_t reload, uint16_t ctrl) {
    HwTimer& t = g_hw_timers[i];
    catch_up_timers(g_clock);
    const bool running_before = (t.control & kTmEnable) != 0;
    if (running_before) {
        t.count = timer_read_counter(i);  // latch the current value
    } else if (ctrl & kTmEnable) {
        t.count = reload;  // a start loads the reload value
    }
    t.reload = reload;
    t.control = ctrl;
    t.anchor = g_clock;
}

void timing_state(StateIo& io) {
    io.section("TIME");
    io.value(g_clock);
    io.value(g_hw_timers);
}

void poll(Cpu& c) {
    c.budget = kBranchesPerPoll;
    advance_time(kPollCycles);
    check_interrupts(c);
    if (g_savestate_pending) savestate_poll();
}

}  // namespace ntr
