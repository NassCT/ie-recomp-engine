// ARM9 interrupt entry. On hardware the BIOS IRQ vector stacks a few registers and calls the
// routine whose address the game keeps at DTCM+0x3FFC (OS_IrqHandler). Here that routine is
// called directly from the host, with the CPU put in the state the BIOS would leave it in.
#include <cstdlib>

#include "runtime.h"

namespace ntr {

namespace {

// I/O registers, as offsets in the I/O block.
constexpr uint32_t kRegIme = 0x208;
constexpr uint32_t kRegIe = 0x210;
constexpr uint32_t kRegIf = 0x214;

constexpr uint32_t kHandlerPointer = kDtcmBase + 0x3FFC;  // OS_IrqHandler's address
constexpr uint32_t kBiosIrqReturn = 0xFFFF0290;           // where the handler returns, in the BIOS vector
constexpr uint32_t kBiosSavedBytes = 6 * 4;               // r0-r3, r12 and lr

constexpr uint32_t kModeIrq = 0x12;
constexpr uint32_t kCpsrIrqDisable = 0x80;
constexpr uint32_t kCpsrModeAndThumb = 0x3F;

uint32_t read_io(uint32_t reg) { return load32(memory().io.data() + reg); }

uint32_t requested_and_enabled() { return read_io(kRegIe) & read_io(kRegIf); }

// True while the handler runs, so a nested check does not enter it again.
bool g_handler_active = false;

void log_dispatch() {
    const uint32_t enabled = read_io(kRegIe);
    const uint32_t requested = read_io(kRegIf);
    const uint32_t source = uint32_t(__builtin_ctz(enabled & requested));  // the lowest one
    NTR_LOG("[irq] IE %08X IF %08X -> bit %u, table entry %08X\n", enabled, requested, source,
            rd32(kDtcmBase + source * 4));
}

}  // namespace

bool irq_pending(const Cpu& c) {
    if (c.irq_off) return false;
    if ((read_io(kRegIme) & 1) == 0) return false;
    return requested_and_enabled() != 0;
}

void check_interrupts(Cpu& c) {
    if (g_handler_active) return;
    if (!irq_pending(c)) return;
    g_handler_active = true;
    static const bool log_irq = std::getenv("NTR_LOG_IRQ") != nullptr;
    if (log_irq) log_dispatch();

    const Cpu before = c;
    const uint32_t old_cpsr = cpsr_read(c);
    // Enter IRQ mode in ARM state with IRQs masked, the old CPSR in SPSR.
    cpsr_write(c, (old_cpsr & ~kCpsrModeAndThumb) | kCpsrIrqDisable | kModeIrq, 0xFFFFFFFF);
    c.spsr = old_cpsr;
    c.r[13] -= kBiosSavedBytes;  // room for what the BIOS pushes on the IRQ stack
    c.r[0] = 0x04000000;
    c.r[14] = kBiosIrqReturn;
    call_address(c, rd32(kHandlerPointer));
    c.r[13] += kBiosSavedBytes;

    // Return to the interrupted code: its mode first, then all of its registers and flags.
    cpsr_write(c, old_cpsr, 0xFFFFFFFF);
    for (int reg = 0; reg < 16; ++reg) c.r[reg] = before.r[reg];
    c.n = before.n;
    c.z = before.z;
    c.c = before.c;
    c.v = before.v;
    c.q = before.q;
    g_handler_active = false;
}

// When a thread switch happens inside the handler, the thread switched to must be able to
// take interrupts, so the handler counts as finished; the thread switched away from is
// still inside it and marks it active again when it resumes.
void irq_leave_for_switch() { g_handler_active = false; }
void irq_resume_after_switch() { g_handler_active = true; }

void irq_state(StateIo& io) {
    io.section("IRQ ");
    io.value(g_handler_active);
}

void wait_for_interrupt(Cpu& c) {
    // Skip time one scanline at a time until an enabled interrupt is requested, giving up
    // after 600 frames' worth of lines.
    constexpr int kMaxLines = 263 * 600;
    for (int line = 0; line < kMaxLines && requested_and_enabled() == 0; ++line) advance_time(cycles_to_next_line());
    check_interrupts(c);
}

}  // namespace ntr
