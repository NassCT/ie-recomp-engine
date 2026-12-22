// Starts the game the way the DS firmware boots a cartridge: the ARM9 binary (left
// compressed; the game's crt0 unpacks it, or already unpacked when a mod changes its data) and the ROM header go to main RAM, the system
// area the firmware fills in is set up, and execution begins at the ARM9 entry point.
#include <cstdlib>
#include <vector>

#include "fiber.h"
#include "pxi.h"
#include "online_start.h"
#include "runtime.h"

namespace ntr {

namespace {

constexpr uint32_t kHeaderCopyAddr = 0x027FFE00;
constexpr uint32_t kHeaderCopySize = 0x170;
constexpr uint32_t kUserSettingsAddr = 0x027FFC80;
constexpr uint32_t kUserSettingsSize = 0x70;
constexpr uint32_t kMacAddressAddr = 0x027FFCF4;
constexpr uint32_t kResetParameterAddr = 0x027FFC20;  // OS_GetResetParameter

// Copies `size` bytes of the cartridge starting at `rom_offset` to guest `dst`.
void load_from_rom(uint32_t rom_offset, uint32_t dst, uint32_t size) {
    std::vector<uint8_t> staging(size);
    rom_read(rom_offset, staging.data(), size);
    guest_copy_in(dst, staging.data(), size);
}

// Firmware user settings: profile, touch-screen calibration and language.
void write_user_settings() {
    const uint32_t s = kUserSettingsAddr;
    for (uint32_t off = 0; off < kUserSettingsSize; off++) wr8(s + off, 0);
    wr16(s + 0x00, 5);  // settings version
    wr8(s + 0x02, 0);   // favourite colour
    wr8(s + 0x03, 1);   // birthday: month
    wr8(s + 0x04, 1);   // birthday: day
    const char16_t nickname[] = u"IE3";
    const uint16_t nickname_length = 3;
    for (uint16_t k = 0; k < nickname_length; k++) wr16(s + 0x06 + k * 2u, nickname[k]);
    wr16(s + 0x1A, nickname_length);
    // Calibration: two reference points, each as raw ADC x/y then screen pixel x/y.
    wr16(s + 0x58, 0x02DF);
    wr16(s + 0x5A, 0x032C);
    wr8(s + 0x5C, 0x20);
    wr8(s + 0x5D, 0x20);
    wr16(s + 0x5E, 0x0D3B);
    wr16(s + 0x60, 0x0CE7);
    wr8(s + 0x62, 0xE0);
    wr8(s + 0x63, 0xA0);
    wr16(s + 0x64, 0x0000);  // language 0 = Japanese
}

// Values the firmware leaves in the shared work area before handing over.
void write_firmware_leftovers() {
    // Cartridge chip ID (two copies of each pair) and boot flags.
    wr32(0x027FF800, 0x00001FC2);
    wr32(0x027FF804, 0x00001FC2);
    wr32(0x027FFC00, 0x00001FC2);
    wr32(0x027FFC04, 0x00001FC2);
    wr16(0x027FFC10, 0x5835);
    wr16(0x027FFC40, 0x0001);  // boot source: cartridge
    // HW_MMEMCHECKER_SUB, the ARM7's main memory size probe: 1 means 4 MiB (retail unit).
    // IE2's NitroSDK 5 OS_GetConsoleType spins until it is set; IE3's SDK ignores it.
    wr16(0x02FFFFFA, 0x0001);
    // Wireless MAC address for OS_GetMacAddress. DS Protect (overlay 129) flags an
    // all-zero address, or the common emulator default 00:09:BF:00:00:31, as an emulator.
    const uint8_t mac[6] = {0x00, 0x09, 0xBF, 0x4E, 0x54, 0x52};
    for (uint32_t k = 0; k < 6; k++) wr8(kMacAddressAddr + k, mac[k]);
    write_user_settings();
    // After OS_ResetSystem (host_request_reset), the parameter the game left for itself.
    // Never mutate the process environment here: background threads (watchdog, Discord, mods,
    // SDL) are already running and concurrent environment modification with getenv() is UB.
    static bool reset_param_consumed = false;
    if (!reset_param_consumed) {
        reset_param_consumed = true;
        // Online (IE1), the host also takes the game from its title menu into the world; a
        // parameter the game left for itself (its own restart) is kept.
        const uint32_t online = host_boot_reset_parameter();
        if (const char* reset = std::getenv("NTR_RESET_PARAMETER"); reset && *reset) {
            wr32(kResetParameterAddr, uint32_t(std::strtoul(reset, nullptr, 0)));
        } else if (online) {
            wr32(kResetParameterAddr, online);  // straight to the title menu
        }
    }
}

// Body of the game's first fiber. It is a regular fiber like every other guest thread,
// so savestates capture its stack while the host thread's own stack stays out of them.
void arm9_main(void* arg) {
    const uint32_t entry = uint32_t(reinterpret_cast<uintptr_t>(arg));
    Cpu& c = cpu();
    call_address(c, entry);
    unhandled(c, entry, "ARM9 entry returned");
}

}  // namespace

[[noreturn]] void boot() {
    // ARM9 binary description from the cartridge header.
    const uint32_t arm9_rom_offset = rom_read32(0x20);
    const uint32_t arm9_entry = rom_read32(0x24);
    const uint32_t arm9_load_addr = rom_read32(0x28);
    uint32_t arm9_size = rom_read32(0x2C);

    memory_init();
    gpu_init();
    gpu3d_init();
    if (const std::vector<uint8_t>* program = mods_main_program()) {
        arm9_size = uint32_t(program->size());
        guest_copy_in(arm9_load_addr, program->data(), arm9_size);
    } else {
        load_from_rom(arm9_rom_offset, arm9_load_addr, arm9_size);
    }
    load_from_rom(0, kHeaderCopyAddr, kHeaderCopySize);
    write_firmware_leftovers();

    trace_install();
    arm7_boot();
    host_online_check_save();
    fiber_init_main();

    cpu_reset(0x1F);  // System mode with IRQ and FIQ masked
    cpu().budget = 64;
    NTR_LOG("[boot] ARM9 %08X..%08X, entry %08X\n", arm9_load_addr, arm9_load_addr + arm9_size, arm9_entry);
    Fiber* const game = fiber_create(arm9_main, reinterpret_cast<void*>(uintptr_t(arm9_entry)), kFiberStackSize);
    savestate_run(game);
}

}  // namespace ntr
