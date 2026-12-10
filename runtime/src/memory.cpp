// ARM9 address space. RAM-like regions are reached through 4 KiB page tables; anything
// without a page (MMIO, unmapped areas) goes through the slow_* functions below.
#include <cstring>

#include "runtime.h"

namespace ntr {

uint8_t* g_read_pages[1u << 20];
uint8_t* g_write_pages[1u << 20];

namespace {

constexpr uint32_t kPageShift = 12;
constexpr uint32_t kPageSize = 1u << kPageShift;

Memory g_memory;

// Points every page of [first, last) at `backing`; a buffer smaller than the range is
// repeated (mirrored) across it.
void map_region(uint32_t first, uint32_t last, std::vector<uint8_t>& backing) {
    const size_t length = backing.size();
    for (uint32_t page = first; page < last; page += kPageSize) {
        uint8_t* host = backing.data() + (page - first) % length;
        g_read_pages[page >> kPageShift] = host;
        g_write_pages[page >> kPageShift] = host;
    }
}

}  // namespace

Memory& memory() { return g_memory; }

void memory_init() {
    std::memset(g_read_pages, 0, sizeof g_read_pages);
    std::memset(g_write_pages, 0, sizeof g_write_pages);
    // Order matters: DTCM sits inside the main RAM window and must win over it.
    map_region(0x00000000, 0x02000000, g_memory.itcm);  // ITCM, mirrored up to 32 MiB
    map_region(0x02000000, 0x03000000, g_memory.main_ram);
    map_region(kDtcmBase, kDtcmBase + kDtcmSize, g_memory.dtcm);
    map_region(0x03000000, 0x04000000, g_memory.shared_wram);
    map_region(0x05000000, 0x06000000, g_memory.palette);
    map_region(0x07000000, 0x08000000, g_memory.oam);
    vram_remap();  // no VRAM bank is enabled yet
}

// Saves the buffer contents only; the page tables are derived and rebuilt on load.
void memory_state(StateIo& io) {
    io.section("MEMO");
    std::vector<uint8_t>* const buffers[] = {
        &g_memory.main_ram, &g_memory.itcm, &g_memory.dtcm, &g_memory.shared_wram,
        &g_memory.palette,  &g_memory.vram, &g_memory.oam,  &g_memory.io,
    };
    for (std::vector<uint8_t>* buffer : buffers) io.bytes(buffer->data(), buffer->size());
    if (io.loading()) memory_init();
}

void guest_copy_in(uint32_t dst, const void* src, uint32_t size) {
    const uint8_t* from = static_cast<const uint8_t*>(src);
    for (uint32_t offset = 0; offset < size; ++offset) wr8(dst + offset, from[offset]);
}

void guest_copy_out(void* dst, uint32_t src, uint32_t size) {
    uint8_t* to = static_cast<uint8_t*>(dst);
    for (uint32_t offset = 0; offset < size; ++offset) to[offset] = rd8(src + offset);
}

// --- accesses without a page ---------------------------------------------------------

namespace {

uint32_t region_of(uint32_t addr) { return addr >> 24; }
bool in_io(uint32_t addr) { return region_of(addr) == 0x04; }
// Unbanked VRAM reads as zero and drops writes, silently: games do access it.
bool in_vram(uint32_t addr) { return region_of(addr) == 0x06; }
// GBA slot (slot-2) with no cartridge: open bus reads as all ones.
bool in_slot2(uint32_t addr) { return addr >= 0x08000000 && addr < 0x0A000000; }

// Bit position of byte lane (addr & 3) within a little-endian word.
uint32_t byte_lane_shift(uint32_t addr) { return (addr & 3u) * 8u; }

uint32_t read_unmapped(uint32_t addr) {
    if (in_slot2(addr)) return 0xFFFFFFFF;
    if (in_vram(addr)) return 0;
    static bool ring_dumped = false;
    if (!ring_dumped && trace_last()) {
        ring_dumped = true;
        trace_dump_ring();
    }
    NTR_LOG("[mem] read from unmapped %08X (function %08X, lr %08X)\n", addr, trace_last(), cpu().r[14]);
    return 0;
}

void write_unmapped(uint32_t addr, uint32_t value) {
    if (in_slot2(addr) || in_vram(addr)) return;
    NTR_LOG("[mem] write %08X to unmapped %08X\n", value, addr);
}

// Whole aligned word containing `addr`, from MMIO or the unmapped handler.
uint32_t read_word_slow(uint32_t addr) {
    const uint32_t aligned = addr & ~3u;
    return in_io(addr) ? io_read32(aligned) : read_unmapped(aligned);
}

}  // namespace

uint32_t slow_read32(uint32_t addr) {
    if (in_io(addr)) return io_read32(addr);
    return read_unmapped(addr);
}

uint16_t slow_read16(uint32_t addr) {
    return uint16_t(read_word_slow(addr) >> byte_lane_shift(addr & ~1u));
}

uint8_t slow_read8(uint32_t addr) {
    return uint8_t(read_word_slow(addr) >> byte_lane_shift(addr));
}

void slow_write32(uint32_t addr, uint32_t value) {
    if (!in_io(addr)) return write_unmapped(addr, value);
    io_write32(addr, value, 0xFFFFFFFFu);
}

void slow_write16(uint32_t addr, uint16_t value) {
    if (!in_io(addr)) return write_unmapped(addr, value);
    const uint32_t shift = byte_lane_shift(addr & ~1u);
    io_write32(addr & ~3u, uint32_t(value) << shift, 0xFFFFu << shift);
}

void slow_write8(uint32_t addr, uint8_t value) {
    if (!in_io(addr)) return write_unmapped(addr, value);
    const uint32_t shift = byte_lane_shift(addr);
    io_write32(addr & ~3u, uint32_t(value) << shift, 0xFFu << shift);
}

}  // namespace ntr
