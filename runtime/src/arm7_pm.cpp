// High-level ARM7 power management (PM), reached through PXI tag 8.
//
// Same framing as the other SPI devices: a command is a run of words with a packet index
// in bits 16-19 and 16 bits of data, the first flagged by bit 25 (it holds the command in
// bits 8-15), the last by bit 24. PMi_CommonCallback reads the command back from bits 8-14
// of the answer and the result or the value read from bits 0-7:
//   0x60 sync, 0x62 register write    result, 0 = success
//   0x61 utility (LED, backlight, sound amplifier, power switch, status queries)
//                                     value stored for queries, success otherwise
//   0x63 register read                value read
// Every command succeeds and changes nothing; queries read 0. Without an answer the ARM9
// waits forever: the Nintendo WFC setup utility sets the wireless LED this way.
#include <cstdint>

#include "pxi.h"
#include "runtime.h"

namespace ntr {

namespace {

constexpr uint32_t kPmTag = 8;
constexpr uint32_t kStartBit = 0x02000000;
constexpr uint32_t kEndBit = 0x01000000;

uint32_t g_command = 0;
bool g_receiving = false;

void on_pm_word(uint32_t data, bool err) {
    (void)err;
    if (data & kStartBit) {
        g_command = (data >> 8) & 0xFF;
        g_receiving = true;
    }
    if (!g_receiving || !(data & kEndBit)) return;
    g_receiving = false;
    pxi_reply(kPmTag, (g_command & 0x7F) << 8);
}

}  // namespace

void arm7_pm_init() { pxi_register_service(kPmTag, on_pm_word); }

}  // namespace ntr
