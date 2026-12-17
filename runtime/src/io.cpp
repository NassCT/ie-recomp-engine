// ARM9 I/O registers. Every register lives in a plain register file (memory().io); the
// handful whose reads or writes do something are special-cased here. The 2D and 3D
// engines take their settings straight from the register file (gpu2d.cpp, gpu3d.cpp);
// the sound registers are not emulated and simply hold what was written.
#include <algorithm>
#include <cmath>
#include <deque>
#include <unordered_set>

#include "pxi.h"
#include "runtime.h"

namespace ntr {

namespace {

constexpr uint32_t kIoBase = 0x04000000;

constexpr uint32_t REG_DISPSTAT = 0x04000004;
constexpr uint32_t REG_DMA0SAD = 0x040000B0;   // DMA channel n at +12 * n: SAD, DAD, CNT
constexpr uint32_t REG_DMA0CNT = 0x040000B8;
constexpr uint32_t REG_TM0CNT = 0x04000100;    // timer n at +4 * n: reload (low), control (high)
constexpr uint32_t REG_KEYINPUT = 0x04000130;
constexpr uint32_t REG_IPCSYNC = 0x04000180;
constexpr uint32_t REG_IPCFIFOCNT = 0x04000184;
constexpr uint32_t REG_IPCFIFOSEND = 0x04000188;
constexpr uint32_t REG_ROMCTRL = 0x040001A4;
constexpr uint32_t REG_CARDCMD = 0x040001A8;   // 8 command bytes
constexpr uint32_t REG_IF = 0x04000214;
constexpr uint32_t REG_VRAMCNT = 0x04000240;
constexpr uint32_t REG_DIVCNT = 0x04000280;
constexpr uint32_t REG_DIV_NUMER = 0x04000290;
constexpr uint32_t REG_DIV_DENOM = 0x04000298;
constexpr uint32_t REG_DIV_RESULT = 0x040002A0;
constexpr uint32_t REG_DIVREM_RESULT = 0x040002A8;
constexpr uint32_t REG_SQRTCNT = 0x040002B0;
constexpr uint32_t REG_SQRT_RESULT = 0x040002B4;
constexpr uint32_t REG_SQRT_PARAM = 0x040002B8;
constexpr uint32_t REG_GXSTAT = 0x04000600;
constexpr uint32_t REG_IPCFIFORECV = 0x04100000;
constexpr uint32_t REG_ROMDATA = 0x04100010;

uint32_t reg(uint32_t addr) { return load32(memory().io.data() + (addr - kIoBase)); }
void set_reg(uint32_t addr, uint32_t v) { store32(memory().io.data() + (addr - kIoBase), v); }
uint64_t reg64(uint32_t addr) { return uint64_t(reg(addr + 4)) << 32 | reg(addr); }

// Addresses outside the register file are reported the first time only: the SDK polls
// the DSi-only SCFG register (0x04004000, which reads 0 on a DS) very often.
// Cap the total distinct addresses too so a runaway loop across 0x04xxxxxx stays bounded.
constexpr size_t kMaxUnmodeledLogged = 32;

bool report_unmodeled(uint32_t key) {
    static std::unordered_set<uint32_t> reported;
    static bool capped = false;
    if (reported.count(key)) return false;
    if (reported.size() >= kMaxUnmodeledLogged) {
        if (!capped) {
            capped = true;
            NTR_LOG("[io] unmodeled register log limit (%zu) reached; further notices suppressed\n",
                    kMaxUnmodeledLogged);
        }
        return false;
    }
    reported.insert(key);
    return true;
}

// --- game card bus ----------------------------------------------------------------------
// Bulk ROM reads go through HLE. These registers only serve the few commands the SDK
// still issues itself (chip ID, and some direct data reads by protection code).

constexpr uint32_t kCardChipId = 0x00001FC2;

std::deque<uint32_t> g_card_words;  // reply words not yet read from ROMDATA

uint32_t card_reply_word(const uint8_t* cmd, uint32_t offset, uint32_t capacity_mask) {
    switch (cmd[0]) {
        case 0xB8:  // chip ID
            return kCardChipId;
        case 0xB7: {  // data read
            uint32_t addr = uint32_t(cmd[1]) << 24 | cmd[2] << 16 | cmd[3] << 8 | cmd[4];
            // The chip only decodes the address bits of its size, so reads wrap. IE2's
            // anti-piracy check (ov097, 0x0217A19C) reads at size + 0x1000 and compares
            // with a read at 0x8000.
            addr = (addr + offset) & capacity_mask;
            // The first 32 KiB cannot be read this way: a real card returns the data at
            // 0x8000-0x81FF instead, and DS Protect (ov129) relies on it to spot flashcarts.
            if (addr < 0x8000) return rom_read32(0x8000 + (addr & 0x1FF));
            return rom_read32(addr);
        }
        default:
            return 0;
    }
}

// A ROMCTRL write with the start bit: queues the whole reply of the command.
void card_begin(uint32_t ctrl) {
    g_card_words.clear();
    const uint32_t size_code = (ctrl >> 24) & 7;
    uint32_t length = 0;
    if (size_code == 7) length = 4;
    else if (size_code != 0) length = 0x100u << size_code;
    uint8_t cmd[8];
    for (uint32_t i = 0; i < 8; i++) cmd[i] = memory().io[REG_CARDCMD - kIoBase + i];
    // Header byte 0x14 gives the chip size as 128 KiB << n.
    const uint32_t capacity_mask = (0x20000u << (rom_read32(0x14) & 0xF)) - 1;
    for (uint32_t offset = 0; offset < length; offset += 4) {
        g_card_words.push_back(card_reply_word(cmd, offset, capacity_mask));
    }
}

uint32_t card_pop_word() {
    if (g_card_words.empty()) return 0;
    uint32_t word = g_card_words.front();
    g_card_words.pop_front();
    return word;
}

// ROMCTRL as read: bit 31 (busy) and bit 23 (word ready) while reply words remain.
uint32_t card_control(uint32_t stored) {
    constexpr uint32_t kBusyReady = 0x80800000u;
    return g_card_words.empty() ? stored & ~kBusyReady : stored | kBusyReady;
}

// --- DMA --------------------------------------------------------------------------------
// A transfer runs whole as soon as it is enabled, whatever its start timing (VBlank,
// HBlank, GX FIFO, ...).

int32_t dma_address_step(uint32_t mode, uint32_t unit) {
    switch (mode) {
        case 1: return -int32_t(unit);  // decrement
        case 2: return 0;               // fixed
        default: return int32_t(unit);  // increment (3: increment and reload)
    }
}

void dma_run(int n) {
    const uint32_t sad_reg = REG_DMA0SAD + 12 * n;
    const uint32_t dad_reg = sad_reg + 4, cnt_reg = sad_reg + 8;
    uint32_t cnt = reg(cnt_reg);
    uint32_t units = cnt & 0x1FFFFF;
    if (units == 0) units = 0x200000;
    const bool words = (cnt >> 26) & 1;
    const uint32_t unit = words ? 4 : 2;
    const int32_t dst_step = dma_address_step((cnt >> 21) & 3, unit);
    const int32_t src_step = dma_address_step((cnt >> 23) & 3, unit);
    uint32_t src = reg(sad_reg), dst = reg(dad_reg);
    for (uint32_t k = 0; k < units; k++, src += src_step, dst += dst_step) {
        if (words) wr32(dst, rd32(src));
        else wr16(dst, rd16(src));
    }
    // HD text tags follow the bytes (text_hd.cpp): copies carry them, fills drop them.
    const uint32_t first_src = reg(sad_reg), first_dst = reg(dad_reg), length = units * unit;
    if (dst_step > 0) {
        if (src_step > 0) text_tags_copy(first_dst, first_src, length);
        else text_tags_clear(first_dst, length);
    }
    // Enable clears at the end unless the transfer repeats on a timed start.
    const bool repeats = (cnt >> 25) & 1;
    const uint32_t start_timing = (cnt >> 27) & 7;
    if (!repeats || start_timing == 0) cnt &= ~0x80000000u;
    set_reg(cnt_reg, cnt);
    if ((cnt >> 30) & 1) raise_irq(1u << (8 + n));
}

// --- maths unit -------------------------------------------------------------------------

void divider_compute() {
    uint32_t cnt = reg(REG_DIVCNT);
    const uint32_t mode = cnt & 3;  // 0: 32/32, 1: 64/32, 2: 64/64, 3: as 1
    const int64_t numer = mode == 0 ? int64_t(int32_t(reg(REG_DIV_NUMER))) : int64_t(reg64(REG_DIV_NUMER));
    const int64_t denom = mode == 2 ? int64_t(reg64(REG_DIV_DENOM)) : int64_t(int32_t(reg(REG_DIV_DENOM)));
    int64_t quot = 0, rem = 0;
    if (denom == 0) {
        cnt |= 0x4000;  // division by zero flag
        quot = numer < 0 ? 1 : -1;
        rem = numer;
    } else {
        cnt &= ~0x4000u;
        if (numer == INT64_MIN && denom == -1) {
            quot = numer;
            rem = 0;
        } else {
            quot = numer / denom;
            rem = numer % denom;
        }
    }
    if (mode == 0) {  // 32-bit results, sign-extended
        quot = int32_t(quot);
        rem = int32_t(rem);
    }
    set_reg(REG_DIVCNT, cnt & ~0x8000u);  // never busy
    set_reg(REG_DIV_RESULT, uint32_t(quot));
    set_reg(REG_DIV_RESULT + 4, uint32_t(uint64_t(quot) >> 32));
    set_reg(REG_DIVREM_RESULT, uint32_t(rem));
    set_reg(REG_DIVREM_RESULT + 4, uint32_t(uint64_t(rem) >> 32));
}

void sqrt_compute() {
    const uint32_t cnt = reg(REG_SQRTCNT);
    const uint64_t x = (cnt & 1) ? reg64(REG_SQRT_PARAM) : uint64_t(reg(REG_SQRT_PARAM));
    // Integer square root: the double estimate, then corrected to floor(sqrt(x)).
    uint64_t y = std::min<uint64_t>(uint64_t(std::sqrt(double(x))), 0xFFFFFFFFULL);
    while (y * y > x) y--;
    while (y < 0xFFFFFFFFULL && (y + 1) * (y + 1) <= x) y++;
    set_reg(REG_SQRTCNT, cnt & ~0x8000u);
    set_reg(REG_SQRT_RESULT, uint32_t(y));
}

// --- reads ------------------------------------------------------------------------------

uint32_t read_dispstat() {
    advance_time(64);  // so that loops polling DISPSTAT / VCOUNT see time move
    const uint32_t line = current_vcount();
    const uint32_t stored = reg(REG_DISPSTAT);
    const uint32_t match_line = ((stored >> 8) & 0xFF) | ((stored & 0x80) << 1);
    uint32_t value = stored & 0xFFB8;
    if (line >= 192 && line < 262) value |= 1;  // vblank
    if (in_hblank()) value |= 2;
    if (line == match_line) value |= 4;           // vcount match
    return value | line << 16;
}

}  // namespace

void io_state(StateIo& io) {
    io.section("IO  ");
    io.deque(g_card_words);
}

uint32_t io_read32(uint32_t addr) {
    if (addr == REG_IPCFIFORECV) return pxi_recv_word();
    if (addr == REG_ROMDATA) return card_pop_word();
    if (addr - kIoBase >= kIoSize) {
        if (report_unmodeled(addr)) NTR_LOG("[io] read from unmodeled %08X (said once)\n", addr);
        return 0;
    }
    if (addr >= 0x04000620 && addr < 0x040006A4) return gpu3d_read(addr, reg(addr));
    if (addr >= REG_TM0CNT && addr < REG_TM0CNT + 16 && (addr & 3) == 0) {
        // Live counter in the low half, control in the high half.
        return timer_read_counter(int((addr - REG_TM0CNT) / 4)) | (reg(addr) & 0xFFFF0000);
    }
    switch (addr) {
        case REG_DISPSTAT: return read_dispstat();
        case REG_KEYINPUT: return host_keyinput() | (reg(addr) & 0xFFFF0000);
        case REG_IPCSYNC: return (reg(addr) & 0x6F00) | pxi_sync_from_arm7();
        case REG_IPCFIFOCNT: return (reg(addr) & 0x8404) | pxi_fifo_status();
        case REG_ROMCTRL: return card_control(reg(addr));
        case REG_GXSTAT:
        case REG_GXSTAT + 4: return gpu3d_read(addr, reg(addr));
        default: return reg(addr);
    }
}

void io_write32(uint32_t addr, uint32_t value, uint32_t mask) {
    if (addr - kIoBase >= kIoSize) {
        // Writes are reported apart from reads: their key has bit 0 set.
        if (report_unmodeled(addr | 1)) {
            NTR_LOG("[io] write %08X (mask %08X) to unmodeled %08X (said once)\n", value, mask, addr);
        }
        return;
    }
    const uint32_t before = reg(addr);
    const uint32_t ones = value & mask;  // bits written as 1
    switch (addr) {
        case REG_IF:  // write 1 to acknowledge
            set_reg(addr, before & ~ones);
            return;
        case REG_IPCFIFOSEND:
            pxi_send_word(value);
            return;
        case REG_GXSTAT:
            gpu3d_write_gxstat(ones);
            value &= ~0x8000u;  // the error flag is acknowledged, not stored
            break;
        case REG_IPCFIFOCNT:
            if (ones & 0x4000) value &= ~0x4000u;  // write 1 to clear the error flag
            if (ones & 0x0008) pxi_clear_send_fifo();
            break;
    }
    set_reg(addr, (before & ~mask) | (value & mask));

    // Side effects of the stored value, in a fixed order.
    if (addr == REG_ROMCTRL && (value & mask & 0x80000000)) card_begin(reg(addr));
    if (addr >= REG_VRAMCNT && addr < REG_VRAMCNT + 12) vram_remap();
    if (addr >= 0x04000400 && addr < 0x04000600) gpu3d_write(addr, value & mask);
    if ((addr & ~0x1000u) < 0x04000070) gpu_io_written(addr);  // engine A or B display registers
    if (addr >= REG_DMA0CNT && addr < REG_DMA0CNT + 48 && (addr - REG_DMA0CNT) % 12 == 0) {
        const bool enabling = (value & mask & 0x80000000) && !(before & 0x80000000);
        if (enabling) dma_run(int((addr - REG_DMA0CNT) / 12));
    }
    if (addr >= REG_TM0CNT && addr < REG_TM0CNT + 16) {
        const uint32_t now = reg(addr);
        timer_write(int((addr - REG_TM0CNT) / 4), uint16_t(now), uint16_t(now >> 16));
    }
    if (addr == REG_IPCSYNC) pxi_sync_from_arm9((reg(addr) >> 8) & 0xF, (value & mask & 0x2000) != 0);
    if (addr == REG_DIVCNT || (addr >= REG_DIV_NUMER && addr < REG_DIV_NUMER + 16)) divider_compute();
    if (addr == REG_SQRTCNT || (addr >= REG_SQRT_PARAM && addr < REG_SQRT_PARAM + 8)) sqrt_compute();
}

}  // namespace ntr
