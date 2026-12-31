// VRAM banks A-I and where VRAMCNT (0x04000240-0x04000249) puts them.
//
// An enabled bank lands in one area chosen by its MST and OFS fields. BG/OBJ areas are
// CPU-visible at 0x06000000-0x067FFFFF; banks in LCDC mode appear at 0x06800000. Texture
// and extended-palette areas are seen only by the graphics engines. If two banks claim
// the same granule, the bank with the higher letter is used (hardware would OR them).
#include "kept_2d.h"
#include "runtime.h"

namespace ntr {

namespace {

constexpr int kBankCount = 9;

// Where each bank sits in Memory::vram (the LCDC layout) and its size.
struct BankInfo {
    uint32_t base;
    uint32_t bytes;
    uint32_t cnt_reg;  // offset of its VRAMCNT byte in the I/O block
    uint32_t mst_mask;
};
constexpr BankInfo kBankInfo[kBankCount] = {
    {0x00000, 0x20000, 0x240, 3},  // A
    {0x20000, 0x20000, 0x241, 3},  // B
    {0x40000, 0x20000, 0x242, 7},  // C
    {0x60000, 0x20000, 0x243, 7},  // D
    {0x80000, 0x10000, 0x244, 7},  // E
    {0x90000, 0x04000, 0x245, 7},  // F
    {0x94000, 0x04000, 0x246, 7},  // G
    {0x98000, 0x08000, 0x248, 3},  // H (0x247 is WRAMCNT)
    {0xA0000, 0x04000, 0x249, 3},  // I
};
enum : int { kA, kB, kC, kD, kE, kF, kG, kH, kI };

constexpr uint32_t kAreaBytes[size_t(VramArea::Count)] = {
    0x80000,  // engine A BG
    0x20000,  // engine B BG
    0x40000,  // engine A OBJ
    0x20000,  // engine B OBJ
    0x80000,  // texture slots 0-3
    0x18000,  // texture palette slots 0-5
    0x8000,   // engine A BG extended palettes
    0x8000,   // engine B BG extended palettes
    0x2000,   // engine A OBJ extended palette
    0x2000,   // engine B OBJ extended palette
};

constexpr uint32_t kGranuleBytes = 0x4000;
constexpr uint32_t kGranulesPerArea = 32;
constexpr uint32_t kPageBytes = 0x1000;

VramView g_area_views[size_t(VramArea::Count)];
bool g_bank_in_lcdc[kBankCount];
uint64_t g_vram_gen = 1;  // monotonic counter; > 0 for every area initialized by vram_remap()

uint8_t* bank_memory(int bank) { return memory().vram.data() + kBankInfo[bank].base; }

// One placement decision: `bytes` of the bank (0 = all of it) at `offset` in `area`.
struct Placement {
    bool valid = false;
    VramArea area = VramArea::ABg;
    uint32_t offset = 0;
    uint32_t bytes = 0;
};

Placement at(VramArea area, uint32_t offset, uint32_t bytes = 0) { return {true, area, offset, bytes}; }

// Decodes MST (non-zero) and OFS for one bank.
Placement decode(int bank, uint32_t mst, uint32_t ofs) {
    switch (bank) {
        case kA:
        case kB:
            if (mst == 1) return at(VramArea::ABg, ofs * 0x20000);
            if (mst == 2) return at(VramArea::AObj, (ofs & 1) * 0x20000);
            if (mst == 3) return at(VramArea::Texture, ofs * 0x20000);
            return {};
        case kC:
        case kD:
            if (mst == 1) return at(VramArea::ABg, ofs * 0x20000);
            if (mst == 3) return at(VramArea::Texture, ofs * 0x20000);
            if (mst == 4) return at(bank == kC ? VramArea::BBg : VramArea::BObj, 0);
            return {};  // MST 2 maps C/D to the ARM7, which is not modelled
        case kE:
            if (mst == 1) return at(VramArea::ABg, 0);
            if (mst == 2) return at(VramArea::AObj, 0);
            if (mst == 3) return at(VramArea::TexPalette, 0);
            if (mst == 4) return at(VramArea::ABgExtPal, 0, 0x8000);  // only the first 32 KiB
            return {};
        case kF:
        case kG: {
            const uint32_t low = ofs & 1, high = ofs >> 1;
            if (mst == 1) return at(VramArea::ABg, low * 0x4000 + high * 0x10000);
            if (mst == 2) return at(VramArea::AObj, low * 0x4000 + high * 0x10000);
            if (mst == 3) return at(VramArea::TexPalette, (low + high * 4) * kGranuleBytes);
            if (mst == 4) return at(VramArea::ABgExtPal, low * kGranuleBytes);
            if (mst == 5) return at(VramArea::AObjExtPal, 0);
            return {};
        }
        case kH:
            if (mst == 1) return at(VramArea::BBg, 0);
            if (mst == 2) return at(VramArea::BBgExtPal, 0);
            return {};
        case kI:
            if (mst == 1) return at(VramArea::BBg, 0x8000);
            if (mst == 2) return at(VramArea::BObj, 0);
            if (mst == 3) return at(VramArea::BObjExtPal, 0);
            return {};
    }
    return {};
}

// Points the area's granules at the bank's memory. Granules past the area's 32 slots are
// dropped.
void attach(int bank, const Placement& where) {
    VramView& view = g_area_views[size_t(where.area)];
    uint8_t* src = bank_memory(bank);
    const uint32_t bytes = where.bytes ? where.bytes : kBankInfo[bank].bytes;
    for (uint32_t done = 0; done < bytes; done += kGranuleBytes) {
        const uint32_t slot = (where.offset + done) / kGranuleBytes;
        if (slot < kGranulesPerArea) view.granule[slot] = src + done;
    }
}

void configure_bank(int bank, uint8_t cnt) {
    const uint32_t mst = cnt & kBankInfo[bank].mst_mask;
    const uint32_t ofs = (cnt >> 3) & 3;
    if (mst == 0) {
        g_bank_in_lcdc[bank] = true;
        return;
    }
    const Placement where = decode(bank, mst, ofs);
    if (where.valid) attach(bank, where);
}

void map_cpu_page(uint32_t addr, uint8_t* host) {
    const uint32_t page = addr >> 12;
    g_read_pages[page] = host;
    g_write_pages[page] = kept2d::changes.on ? nullptr : host;  // on: put there by the first write (kept_2d.h)
}

}  // namespace

const VramView& vram_view(VramArea area) { return g_area_views[size_t(area)]; }

void vram_mark_dirty(VramArea area) {
    VramView& view = g_area_views[size_t(area)];
    const uint64_t next = ++g_vram_gen;
    view.generation = next;
    for (uint32_t s = 0; s < kGranulesPerArea; s++) view.granule_gen[s] = next;
}

uint8_t* vram_lcdc_bank(int bank) { return g_bank_in_lcdc[bank] ? bank_memory(bank) : nullptr; }

void vram_remap() {
    uint8_t* prev_granules[size_t(VramArea::Count)][kGranulesPerArea];
    uint64_t prev_gen[size_t(VramArea::Count)];
    uint64_t prev_granule_gen[size_t(VramArea::Count)][kGranulesPerArea];
    for (size_t a = 0; a < size_t(VramArea::Count); a++) {
        std::memcpy(prev_granules[a], g_area_views[a].granule, sizeof prev_granules[a]);
        prev_gen[a] = g_area_views[a].generation;
        std::memcpy(prev_granule_gen[a], g_area_views[a].granule_gen, sizeof prev_granule_gen[a]);
        VramView fresh;
        fresh.size = kAreaBytes[a];
        g_area_views[a] = fresh;
    }
    for (int bank = 0; bank < kBankCount; bank++) {
        g_bank_in_lcdc[bank] = false;
        const uint8_t cnt = memory().io[kBankInfo[bank].cnt_reg];
        if (cnt & 0x80) configure_bank(bank, cnt);
    }
    // Banks in Texture/TexPalette are not CPU-writable; a game must switch them out via VRAMCNT
    // (e.g. to LCDC) before writing and switch them back afterwards, changing granule[s].
    for (size_t a = 0; a < size_t(VramArea::Count); a++) {
        VramView& view = g_area_views[a];
        const bool first = (prev_gen[a] == 0);
        uint64_t area_gen = first ? ++g_vram_gen : prev_gen[a];
        bool changed = first;
        for (uint32_t s = 0; s < kGranulesPerArea; s++) {
            if (first || view.granule[s] != prev_granules[a][s]) {
                view.granule_gen[s] = ++g_vram_gen;
                changed = true;
            } else {
                view.granule_gen[s] = prev_granule_gen[a][s];
            }
        }
        view.generation = changed ? g_vram_gen : area_gen;
    }

    // CPU pages 0x06000000-0x067FFFFF: four 2 MiB windows (A BG, B BG, A OBJ, B OBJ),
    // each repeating its area.
    static constexpr VramArea kWindows[4] = {VramArea::ABg, VramArea::BBg, VramArea::AObj, VramArea::BObj};
    for (uint32_t addr = 0x06000000; addr < 0x06800000; addr += kPageBytes) {
        const VramView& view = g_area_views[size_t(kWindows[(addr >> 21) & 3])];
        map_cpu_page(addr, view.ptr(addr & 0x1FFFFF));
    }
    // LCDC pages from 0x06800000: a bank is reachable only while it is in LCDC mode.
    for (int bank = 0; bank < kBankCount; bank++) {
        const BankInfo& info = kBankInfo[bank];
        uint8_t* src = g_bank_in_lcdc[bank] ? bank_memory(bank) : nullptr;
        for (uint32_t off = 0; off < info.bytes; off += kPageBytes) {
            map_cpu_page(0x06800000 + info.base + off, src ? src + off : nullptr);
        }
    }
}

}  // namespace ntr
