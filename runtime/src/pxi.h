// Communication between the ARM9 and the ARM7, which is emulated at a high level: the
// IPCSYNC register and the IPC FIFO, as used by NitroSDK's PXI layer.
#pragma once

#include <cstdint>
#include <functional>
#include <string>

namespace ntr {

// --- ARM9 side, called from the I/O register handlers -------------------------------------
uint32_t pxi_sync_from_arm7();                        // what IPCSYNC reads
void pxi_sync_from_arm9(uint32_t value, bool irq);    // a write to IPCSYNC
uint32_t pxi_fifo_status();                           // IPCFIFOCNT bits 0-1 and 8-9
void pxi_send_word(uint32_t word);                    // a write to IPCFIFOSEND
uint32_t pxi_recv_word();                             // a read of IPCFIFORECV
void pxi_clear_send_fifo();

// --- ARM7 side ------------------------------------------------------------------------------
void arm7_boot();
void arm7_rtc_init();
void arm7_sound_init();
void arm7_input_init();
void arm7_nvram_init();  // firmware flash: Wi-Fi connection settings
void arm7_pm_init();     // power management: LEDs, backlights, power switch
void arm7_wm_init();     // wireless manager, answering as a console with nobody around
void arm7_wm_vblank();   // once per frame: sends the wireless answers that are due
void arm7_wm_line(uint32_t line);  // at each scanline: what the other console sent, if there is one
void arm7_wm_forget();   // another game's memory has replaced this one: its buffers are not ours any more
void arm7_vblank();  // once per frame: refreshes the buttons and touch state in shared memory
void arm7_card_init(const std::string& save_path);
// OS_ResetSystem: at the end of this frame the host restarts the game as a new process (as "Restart"
// does), with `parameter` back in place for OS_GetResetParameter.
void host_request_reset(uint32_t parameter);
// Queues a word for the ARM9 on PXI tag `tag`.
void pxi_reply(uint32_t tag, uint32_t data, bool err = false);

// The ARM7 handler of one PXI tag: it gets the data and the error flag of each word the
// ARM9 sends with that tag.
using PxiService = std::function<void(uint32_t data, bool err)>;
void pxi_register_service(uint32_t tag, PxiService service);

}  // namespace ntr
