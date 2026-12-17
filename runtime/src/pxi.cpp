#include "pxi.h"

#include <cstdlib>
#include <deque>
#include <map>

#if __has_include(<SDL3/SDL_stdinc.h>)
#include <SDL3/SDL_stdinc.h>
#define NTR_PXI_GETENV(name) SDL_getenv(name)
#else
#define NTR_PXI_GETENV(name) std::getenv(name)
#endif

#include "runtime.h"

namespace ntr {

namespace {

// IPC FIFO word: bits 0-4 tag, bit 5 error flag, bits 6-31 payload.
constexpr uint32_t kTagMask = 0x1F;
constexpr uint32_t kErrBit = 0x20;
constexpr uint32_t kDataShift = 6;

// IPCFIFOCNT bits.
constexpr uint32_t kSendEmpty = 0x0001;
constexpr uint32_t kRecvEmpty = 0x0100;
constexpr uint32_t kRecvFull = 0x0200;
constexpr uint32_t kRecvIrqEnable = 0x0400;
constexpr size_t kFifoDepth = 16;

constexpr uint32_t kIrqIpcRecv = 1u << 18;

constexpr uint32_t kOsTag = 12;
constexpr uint32_t kOsCommandReset = 0x10;
constexpr uint32_t kResetParameterAddr = 0x027FFC20;  // set by OS_ResetSystem before the command

// The SDK keeps, in shared main RAM, one bitmap per CPU of the tags that have a receive
// callback (ARM9 at +0x388, ARM7 at +0x38C).
constexpr uint32_t kArm7ReadyTagsAddr = 0x02FFFC00 + 0x38C;

// NitroSDK PXI tag names, for logs. Unused tags stay null.
constexpr const char* kTagNames[32] = {
    "EX",   "USER0", "USER1", "SYSTEM", "NVRAM", "RTC", "TOUCHPANEL", "SOUND",    "PM",
    "MIC",  "WMW",   "FS",    "OS",     "CTRDG", "CARD", "WVR",       "CTRDG_Ex", "CTRDG_PHI",
};

uint32_t g_arm7_sync = 0;                  // what the ARM9 reads in IPCSYNC
std::deque<uint32_t> g_to_arm9;            // words queued by the ARM7 side
std::map<uint32_t, PxiService> g_handlers;  // ARM7 services by tag
uint32_t g_ready_mask = 0;                 // mirrored into kArm7ReadyTagsAddr

const char* tag_name(uint32_t tag) { return tag < 32 && kTagNames[tag] ? kTagNames[tag] : "?"; }

}  // namespace

uint32_t pxi_sync_from_arm7() { return g_arm7_sync; }

// Boot handshake: the ARM7 answers each value the ARM9 writes with that value plus one.
// The IRQ request is not modelled.
void pxi_sync_from_arm9(uint32_t value, bool irq) {
    (void)irq;
    g_arm7_sync = (value + 1) & 0xF;
}

uint32_t pxi_fifo_status() {
    // Words sent by the ARM9 are handled at once, so the send FIFO always reads empty.
    uint32_t status = kSendEmpty;
    if (g_to_arm9.empty()) status |= kRecvEmpty;
    if (g_to_arm9.size() >= kFifoDepth) status |= kRecvFull;
    return status;
}

void pxi_clear_send_fifo() {}

void pxi_send_word(uint32_t word) {
    const uint32_t tag = word & kTagMask;
    const uint32_t payload = word >> kDataShift;
    const auto handler = g_handlers.find(tag);
    if (handler == g_handlers.end()) {
        static LogCap cap;
        if (cap.allow("[pxi]", "unhandled message")) {
            NTR_LOG("[pxi] ARM9 -> %s: %08X (no service)\n", tag_name(tag), payload);
        }
        return;
    }
    handler->second(payload, (word & kErrBit) != 0);
}

uint32_t pxi_recv_word() {
    if (g_to_arm9.empty()) return 0;
    const uint32_t word = g_to_arm9.front();
    g_to_arm9.pop_front();
    return word;
}

void pxi_reply(uint32_t tag, uint32_t data, bool err) {
    g_to_arm9.push_back(tag | (err ? kErrBit : 0) | (data << kDataShift));
    const uint32_t fifocnt = load32(memory().io.data() + 0x184);
    if (!g_to_arm9.empty() && (fifocnt & kRecvIrqEnable)) raise_irq(kIrqIpcRecv);
}

void pxi_register_service(uint32_t tag, PxiService service) {
    if (tag >= 32) return;
    g_handlers[tag] = std::move(service);
    g_ready_mask |= 1u << tag;
    wr32(kArm7ReadyTagsAddr, g_ready_mask);
}

// Handlers are not saved: they are registered at boot and never change.
void pxi_state(StateIo& io) {
    io.section("PXI ");
    io.value(g_arm7_sync);
    io.deque(g_to_arm9);
    io.value(g_ready_mask);
    if (io.loading()) {
        // States saved by older builds lack the services added since: advertise the current set.
        for (const auto& [tag, service] : g_handlers) g_ready_mask |= 1u << tag;
        wr32(kArm7ReadyTagsAddr, g_ready_mask);
    }
}

void arm7_boot() {
    // ARM7 services that are stubs: they only log what the ARM9 sends.
    static constexpr uint32_t kLoggedTags[] = {13, 14, 17};
    for (const uint32_t tag : kLoggedTags) {
        pxi_register_service(tag, [tag](uint32_t data, bool err) {
            static LogCap cap;
            if (cap.allow("[pxi]", "stub message")) {
                NTR_LOG("[pxi] ARM9 -> %s: %08X%s\n", kTagNames[tag], data, err ? " (flag)" : "");
            }
        });
    }
    // OS: the only command is OS_ResetSystem's (0x10 in bits 8-14). The ARM9 then waits in
    // ITCM for the ARM7 to restart the console; the host restarts the game instead.
    pxi_register_service(kOsTag, [](uint32_t data, bool err) {
        if (((data >> 8) & 0x7F) == kOsCommandReset) host_request_reset(rd32(kResetParameterAddr));
        else {
            static LogCap cap;
            if (cap.allow("[pxi]", "OS command")) {
                NTR_LOG("[pxi] ARM9 -> OS: %08X%s\n", data, err ? " (flag)" : "");
            }
        }
    });
    arm7_nvram_init();
    arm7_pm_init();
    arm7_wm_init();
    arm7_rtc_init();
    arm7_sound_init();
    arm7_input_init();
    const char* save_path = NTR_PXI_GETENV("NTR_SAVE");
    arm7_card_init(save_path != nullptr ? save_path : "");
}

}  // namespace ntr
