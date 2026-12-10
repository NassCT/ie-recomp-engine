// High-level ARM7 firmware flash (NVRAM), reached through PXI tag 4.
//
// The ARM9 speaks the NitroSDK SPI protocol: a command is a run of PXI words, each with
// a packet index in bits 16-19 and 16 bits of data, the first one flagged by bit 25 and
// the last one by bit 24. The first word holds the flash opcode in bits 8-15. The ARM7
// answers each finished command with one word whose low byte is the result (0 = success).
// Commands and their packets (data fields, 16 bits each unless noted):
//   0x20 WREN, 0x21 WRDI, 0x2D SOFTRESET, 0x29 DP, 0x2A RDP   no argument
//   0x22 RDSR    buffer bits 31-24 (low byte of packet 0), 23-8, 7-0 (high byte of packet 2)
//   0x23 READ, 0x24 FAST_READ
//                address bits 23-16 (low byte of packet 0), 15-0, size high, size low,
//                buffer high, buffer low
//   0x25 PW, 0x26 PP
//                address bits 23-16 (low byte of packet 0), 15-0, size, buffer high, low
//   0x27 PE (page), 0x28 SE (sector)
//                address bits 23-16 (low byte of packet 0), 15-0
// Games use it for the Nintendo Wi-Fi Connection settings (the DWC library reads, checks
// and if needed rewrites them before any connection attempt), so without this service the
// Nintendo WFC menus wait forever for the tag to come up.
//
// The flash is a 256 KB image built at the first command, as on a console whose user never
// set up a connection: erased (0xFF) except for the header word that locates the user
// settings and the two copies of those settings, taken from the ones boot puts in RAM.
// The access point slots at 0x3FA00-0x3FDFF are erased, so the game formats them itself.
// Writes change the image for the rest of the session only; nothing goes to disk.
#include <algorithm>
#include <array>
#include <vector>

#include "pxi.h"
#include "runtime.h"

namespace ntr {

namespace {

constexpr uint32_t kNvramTag = 4;

constexpr uint32_t kStartBit = 0x02000000;
constexpr uint32_t kEndBit = 0x01000000;
constexpr uint32_t kIndexShift = 16;
constexpr uint32_t kIndexMask = 0xF;
constexpr uint32_t kDataMask = 0xFFFF;
constexpr size_t kMaxPackets = 16;

constexpr uint32_t kReplyBit = 0x8000;  // marks a result word, with the opcode in bits 8-14
constexpr uint32_t kResultSuccess = 0;
constexpr uint32_t kResultInvalidCommand = 1;
constexpr uint32_t kResultInvalidParameter = 2;

enum Opcode : uint32_t {
    kWren = 0x20, kWrdi = 0x21, kRdsr = 0x22, kRead = 0x23, kFastRead = 0x24, kPageWrite = 0x25,
    kPageProgram = 0x26, kPageErase = 0x27, kSectorErase = 0x28, kDeepPowerDown = 0x29,
    kReleasePowerDown = 0x2A, kSoftReset = 0x2D,
};

constexpr uint32_t kFlashSize = 0x40000;
constexpr uint32_t kPageSize = 0x100;
constexpr uint32_t kSectorSize = 0x10000;
constexpr uint32_t kStatusWel = 0x02;  // write enable latch; WIP (bit 0) never shows, writes are instant

// Firmware layout (GBATEK "DS Firmware User Settings").
constexpr uint32_t kUserSettingsOffsetField = 0x20;  // u16, offset of the user settings / 8
constexpr uint32_t kUserSettingsAt = 0x3FE00;        // two copies, 0x100 apart
constexpr uint32_t kUserSettingsRam = 0x027FFC80;
constexpr uint32_t kUserSettingsSize = 0x70;
constexpr uint32_t kUserSettingsCrcAt = 0x72;        // CRC16 of the 0x70 bytes, initial 0xFFFF

std::vector<uint8_t> g_flash;
uint32_t g_status = 0;
std::array<uint32_t, kMaxPackets> g_packets{};
uint32_t g_received = 0;  // bitmap of the packet indices of the command being received
bool g_receiving = false;

uint16_t crc16(const uint8_t* data, size_t size, uint16_t crc) {
    for (size_t i = 0; i < size; i++) {
        crc ^= data[i];
        for (int bit = 0; bit < 8; bit++) crc = (crc & 1) ? (crc >> 1) ^ 0xA001 : crc >> 1;
    }
    return crc;
}

void build_image() {
    g_flash.assign(kFlashSize, 0xFF);
    const uint16_t field = uint16_t(kUserSettingsAt / 8);
    g_flash[kUserSettingsOffsetField] = uint8_t(field);
    g_flash[kUserSettingsOffsetField + 1] = uint8_t(field >> 8);
    for (uint32_t copy = 0; copy < 2; copy++) {
        uint8_t* settings = g_flash.data() + kUserSettingsAt + copy * kPageSize;
        for (uint32_t i = 0; i < kUserSettingsSize; i++) settings[i] = rd8(kUserSettingsRam + i);
        settings[0x70] = uint8_t(copy);  // update counter: the second copy is the newer one
        settings[0x71] = 0;
        const uint16_t crc = crc16(settings, kUserSettingsSize, 0xFFFF);
        settings[kUserSettingsCrcAt] = uint8_t(crc);
        settings[kUserSettingsCrcAt + 1] = uint8_t(crc >> 8);
    }
}

uint32_t packet(uint32_t index) { return g_packets[index] & kDataMask; }

// Flash address from packets 0 (bits 23-16) and 1 (bits 15-0).
uint32_t flash_address() { return (packet(0) & 0xFF) << 16 | packet(1); }

bool in_flash(uint32_t address, uint32_t size) { return address <= kFlashSize && size <= kFlashSize - address; }

uint32_t run_command(uint32_t opcode, uint32_t count) {
    auto need = [&](uint32_t packets) { return count >= packets; };
    switch (opcode) {
    case kWren: g_status |= kStatusWel; return kResultSuccess;
    case kWrdi: g_status &= ~kStatusWel; return kResultSuccess;
    case kSoftReset: case kDeepPowerDown: case kReleasePowerDown: return kResultSuccess;
    case kRdsr: {
        if (!need(3)) return kResultInvalidParameter;
        const uint32_t buffer = (packet(0) & 0xFF) << 24 | packet(1) << 8 | packet(2) >> 8;
        wr8(buffer, uint8_t(g_status));
        return kResultSuccess;
    }
    case kRead: case kFastRead: {
        if (!need(6)) return kResultInvalidParameter;
        const uint32_t address = flash_address();
        const uint32_t size = packet(2) << 16 | packet(3);
        const uint32_t buffer = packet(4) << 16 | packet(5);
        if (!in_flash(address, size)) return kResultInvalidParameter;
        guest_copy_in(buffer, g_flash.data() + address, size);
        return kResultSuccess;
    }
    case kPageWrite: case kPageProgram: {
        if (!need(5)) return kResultInvalidParameter;
        const uint32_t address = flash_address();
        const uint32_t size = packet(2);
        const uint32_t buffer = packet(3) << 16 | packet(4);
        if (!in_flash(address, size)) return kResultInvalidParameter;
        if (!(g_status & kStatusWel)) return kResultSuccess;  // the chip ignores it
        for (uint32_t i = 0; i < size; i++) {
            // Page write erases then programs; page program can only clear bits.
            const uint8_t value = rd8(buffer + i);
            uint8_t& cell = g_flash[address + i];
            cell = opcode == kPageWrite ? value : uint8_t(cell & value);
        }
        g_status &= ~kStatusWel;
        return kResultSuccess;
    }
    case kPageErase: case kSectorErase: {
        if (!need(2)) return kResultInvalidParameter;
        const uint32_t unit = opcode == kPageErase ? kPageSize : kSectorSize;
        const uint32_t address = flash_address() & ~(unit - 1);
        if (!in_flash(address, unit)) return kResultInvalidParameter;
        if (g_status & kStatusWel) std::fill_n(g_flash.begin() + address, unit, uint8_t(0xFF));
        g_status &= ~kStatusWel;
        return kResultSuccess;
    }
    default: return kResultInvalidCommand;
    }
}

void on_nvram_word(uint32_t data, bool err) {
    (void)err;
    if (data & kStartBit) {
        g_receiving = true;
        g_received = 0;
    }
    if (!g_receiving) return;
    const uint32_t index = (data >> kIndexShift) & kIndexMask;
    g_packets[index] = data;
    g_received |= 1u << index;
    if (!(data & kEndBit)) return;
    g_receiving = false;
    // The packets must be 0..n-1 with none missing.
    const uint32_t count = index + 1;
    const uint32_t opcode = (packet(0) >> 8) & 0xFF;
    uint32_t result = kResultInvalidParameter;
    if (g_received == (1u << count) - 1) {
        if (g_flash.empty()) build_image();
        result = run_command(opcode, count);
    }
    if (result != kResultSuccess) NTR_LOG("[nvram] command %02X failed (%u)\n", opcode, result);
    pxi_reply(kNvramTag, kReplyBit | (opcode & 0x7F) << 8 | result);
}

}  // namespace

void arm7_nvram_init() { pxi_register_service(kNvramTag, on_nvram_word); }

}  // namespace ntr
