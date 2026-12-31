// ARM9 address space. RAM-like regions are reached through 4 KiB page tables; anything
// without a page (MMIO, 2 KiB palette/OAM, unmapped areas) goes through the slow_* functions below.
#include <cassert>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <map>
#include <tuple>
#include <unordered_map>

#include "kept_2d.h"
#include "runtime.h"

namespace ntr {

uint8_t* g_read_pages[1u << 20];
uint8_t* g_write_pages[1u << 20];

namespace {

constexpr uint32_t kPageShift = 12;
constexpr uint32_t kPageSize = 1u << kPageShift;
constexpr uint32_t kSmallRegionMask = 0x7FFu;  // palette RAM and OAM are 2 KiB each

Memory g_memory;

// Points every page of [first, last) at `backing`; a buffer smaller than the range is
// repeated (mirrored) across it. Regions smaller than a 4 KiB page (palette, OAM) cannot
// use the page table and go through the slow_* path instead.
void map_region(uint32_t first, uint32_t last, std::vector<uint8_t>& backing) {
    const size_t length = backing.size();
    assert(length >= kPageSize && (length % kPageSize) == 0);
    if (length < kPageSize || (length % kPageSize) != 0) return;
    for (uint32_t page = first; page < last; page += kPageSize) {
        uint8_t* host = backing.data() + (page - first) % length;
        g_read_pages[page >> kPageShift] = host;
        g_write_pages[page >> kPageShift] = host;
    }
}

// --- NTR_WATCH: logs the guest accesses to a range of RAM (modding research) ----------
//
// NTR_WATCH=hexaddr:size (several separated by commas) takes the 4 KiB pages holding the range out
// of the page tables, so every access to them goes through the slow_* functions below, which
// do the access on the page's memory and log the ones inside a range: "[watch] R16 020E8954 = 0384
// lr 021043A8". Each (access, address, lr) is logged once, with how many times it happened at the
// end (memory_log_summary). lr is the return address of the guest function doing the access,
// which names the function and its caller in the generated code (build/recomp-<game>/gen). A
// developer tool: off unless set, and it slows the watched pages only.
struct WatchRange {
    uint32_t first, end;
};
std::vector<WatchRange> g_watch_ranges;
std::unordered_map<uint32_t, uint8_t*> g_watch_pages;  // page number -> its host memory
std::map<std::tuple<char, uint32_t, uint32_t>, uint64_t> g_watch_seen;

void watch_parse() {
    static bool parsed = false;
    if (parsed) return;
    parsed = true;
    const char* text = std::getenv("NTR_WATCH");
    if (!text) return;
    for (const char* p = text; *p;) {
        unsigned addr = 0, size = 0;
        if (std::sscanf(p, "%x:%u", &addr, &size) == 2 && size > 0) g_watch_ranges.push_back({addr, addr + size});
        const char* comma = std::strchr(p, ',');
        if (!comma) break;
        p = comma + 1;
    }
    for (const WatchRange& r : g_watch_ranges) NTR_LOG("[watch] %08X, %u bytes\n", r.first, r.end - r.first);
}

// Takes the watched pages out of the tables (after every memory_init and vram_remap).
void watch_unmap() {
    watch_parse();
    for (const WatchRange& r : g_watch_ranges) {
        for (uint32_t page = r.first >> kPageShift; page <= (r.end - 1) >> kPageShift; ++page) {
            if (uint8_t* host = g_read_pages[page]) g_watch_pages[page] = host;
            g_read_pages[page] = g_write_pages[page] = nullptr;
        }
    }
}

uint8_t* watched(uint32_t addr) {
    if (g_watch_pages.empty()) return nullptr;
    const auto it = g_watch_pages.find(addr >> kPageShift);
    return it == g_watch_pages.end() ? nullptr : it->second + (addr & (kPageSize - 1));
}

void watch_note(char kind, int bits, uint32_t addr, uint32_t value) {
    for (const WatchRange& r : g_watch_ranges) {
        if (addr + bits / 8 <= r.first || addr >= r.end) continue;
        const uint32_t lr = cpu().r[14];
        if (g_watch_seen[{char(kind + bits), addr, lr}]++ == 0) {
            NTR_LOG("[watch] %c%d %08X = %0*X lr %08X\n", kind, bits, addr, bits / 4, value, lr);
        }
        return;
    }
}

}  // namespace

Memory& memory() { return g_memory; }

void memory_init() {
    std::memset(g_read_pages, 0, sizeof g_read_pages);
    std::memset(g_write_pages, 0, sizeof g_write_pages);
    assert(g_memory.palette.size() == kSmallRegionMask + 1);
    assert(g_memory.oam.size() == kSmallRegionMask + 1);
    // Order matters: DTCM sits inside the main RAM window and must win over it.
    map_region(0x00000000, 0x02000000, g_memory.itcm);  // ITCM, mirrored up to 32 MiB
    map_region(0x02000000, 0x03000000, g_memory.main_ram);
    map_region(kDtcmBase, kDtcmBase + kDtcmSize, g_memory.dtcm);
    map_region(0x03000000, 0x04000000, g_memory.shared_wram);
    // Palette RAM (0x05xxxxxx, 2 KiB) and OAM (0x07xxxxxx, 2 KiB) are smaller than a 4 KiB
    // page, so their pages stay null and accesses mirror through the slow_* helpers below.
    vram_remap();  // no VRAM bank is enabled yet
    watch_unmap();
    kept2d::changes.all();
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

uint8_t* small_region_data(uint32_t addr) {
    switch (region_of(addr)) {
        case 0x05: return g_memory.palette.data();
        case 0x07: return g_memory.oam.data();
        default: return nullptr;
    }
}

// Bit position of byte lane (addr & 3) within a little-endian word.
uint32_t byte_lane_shift(uint32_t addr) { return (addr & 3u) * 8u; }

LogCap g_unmapped_reads;
LogCap g_unmapped_writes;
bool g_ring_dumped = false;

uint32_t read_unmapped(uint32_t addr) {
    if (in_slot2(addr)) return 0xFFFFFFFF;
    if (in_vram(addr)) return 0;
    if (!g_ring_dumped && trace_last()) {
        g_ring_dumped = true;
        trace_dump_ring();
    }
    if (g_unmapped_reads.allow("[mem]", "unmapped read")) {
        NTR_LOG("[mem] read from unmapped %08X (function %08X, lr %08X)\n", addr, trace_last(), cpu().r[14]);
    }
    return 0;
}

void write_unmapped(uint32_t addr, uint32_t value) {
    if (in_slot2(addr) || in_vram(addr)) return;
    if (g_unmapped_writes.allow("[mem]", "unmapped write")) {
        NTR_LOG("[mem] write %08X to unmapped %08X\n", value, addr);
    }
}

// Whole aligned word containing `addr`, from MMIO or the unmapped handler.
uint32_t read_word_slow(uint32_t addr) {
    const uint32_t aligned = addr & ~3u;
    return in_io(addr) ? io_read32(aligned) : read_unmapped(aligned);
}

}  // namespace

void memory_log_summary() {
    for (const auto& [key, count] : g_watch_seen) {
        const auto& [kind, addr, lr] = key;
        const bool read = kind == 'R' + 8 || kind == 'R' + 16 || kind == 'R' + 32;
        NTR_LOG("[watch] %s %08X lr %08X: %llu times\n", read ? "read" : "write", addr, lr, (unsigned long long)count);
    }
    if (g_unmapped_reads.suppressed || g_unmapped_writes.suppressed) {
        NTR_LOG("[mem] unmapped accesses this session: %llu reads (%llu suppressed), %llu writes (%llu suppressed)\n",
                (unsigned long long)g_unmapped_reads.total, (unsigned long long)g_unmapped_reads.suppressed,
                (unsigned long long)g_unmapped_writes.total, (unsigned long long)g_unmapped_writes.suppressed);
    }
}

uint32_t slow_read32(uint32_t addr) {
    if (uint8_t* host = watched(addr & ~3u)) {
        const uint32_t value = load32(host);
        watch_note('R', 32, addr & ~3u, value);
        return value;
    }
    if (uint8_t* mem = small_region_data(addr)) return load32(mem + ((addr & ~3u) & kSmallRegionMask));
    if (in_io(addr)) return io_read32(addr);
    return read_unmapped(addr);
}

uint16_t slow_read16(uint32_t addr) {
    if (uint8_t* host = watched(addr & ~1u)) {
        const uint16_t value = uint16_t(host[0] | (host[1] << 8));
        watch_note('R', 16, addr & ~1u, value);
        return value;
    }
    if (uint8_t* mem = small_region_data(addr)) {
        const uint32_t off = (addr & ~1u) & kSmallRegionMask;
        return uint16_t(mem[off] | (uint16_t(mem[off + 1]) << 8));
    }
    return uint16_t(read_word_slow(addr) >> byte_lane_shift(addr & ~1u));
}

uint8_t slow_read8(uint32_t addr) {
    if (uint8_t* host = watched(addr)) {
        watch_note('R', 8, addr, *host);
        return *host;
    }
    if (uint8_t* mem = small_region_data(addr)) return mem[addr & kSmallRegionMask];
    return uint8_t(read_word_slow(addr) >> byte_lane_shift(addr));
}

void slow_write32(uint32_t addr, uint32_t value) {
    if (uint8_t* host = watched(addr & ~3u)) {
        watch_note('W', 32, addr & ~3u, value);
        store32(host, value);
        return;
    }
    if (uint8_t* host = kept2d::changes.opened(addr & ~3u)) {
        store32(host, value);
        return;
    }
    if (uint8_t* mem = small_region_data(addr)) {
        kept2d::changes.small_written();
        store32(mem + ((addr & ~3u) & kSmallRegionMask), value);
        return;
    }
    if (!in_io(addr)) return write_unmapped(addr, value);
    io_write32(addr, value, 0xFFFFFFFFu);
}

void slow_write16(uint32_t addr, uint16_t value) {
    if (uint8_t* host = watched(addr & ~1u)) {
        watch_note('W', 16, addr & ~1u, value);
        host[0] = uint8_t(value);
        host[1] = uint8_t(value >> 8);
        return;
    }
    if (uint8_t* host = kept2d::changes.opened(addr & ~1u)) {
        host[0] = uint8_t(value);
        host[1] = uint8_t(value >> 8);
        return;
    }
    if (uint8_t* mem = small_region_data(addr)) {
        kept2d::changes.small_written();
        const uint32_t off = (addr & ~1u) & kSmallRegionMask;
        mem[off] = uint8_t(value);
        mem[off + 1] = uint8_t(value >> 8);
        return;
    }
    if (!in_io(addr)) return write_unmapped(addr, value);
    const uint32_t shift = byte_lane_shift(addr & ~1u);
    io_write32(addr & ~3u, uint32_t(value) << shift, 0xFFFFu << shift);
}

void slow_write8(uint32_t addr, uint8_t value) {
    if (uint8_t* host = watched(addr)) {
        watch_note('W', 8, addr, value);
        *host = value;
        return;
    }
    if (uint8_t* host = kept2d::changes.opened(addr)) {
        *host = value;
        return;
    }
    if (uint8_t* mem = small_region_data(addr)) {
        kept2d::changes.small_written();
        mem[addr & kSmallRegionMask] = value;
        return;
    }
    if (!in_io(addr)) return write_unmapped(addr, value);
    const uint32_t shift = byte_lane_shift(addr);
    io_write32(addr & ~3u, uint32_t(value) << shift, 0xFFu << shift);
}

}  // namespace ntr
