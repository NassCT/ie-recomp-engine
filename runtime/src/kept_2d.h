// What the 2D of the last frame was made of, so that what did not change is not drawn again (NTR_NATIVE_2D=1; on
// by default on Android only). gpu2d.cpp draws a line of a screen from the registers, the palettes, the sprite table and the video
// memory. Most of the time none of them changed since that line was last drawn: its pixels are still right.
//
// Knowing that a register is the same is a comparison. The video memory is too large for one, and the game writes it
// through pointers (g_write_pages). While this is on, its pages are not in the table of written pages until they are
// written: the first write to one goes through slow_write*, which puts it back (Changes::opened) and writes it down.
// Before a line is drawn, look() takes the pages written since the last one out again and compares them with what
// they held, so a game that writes the same bytes at every frame changes nothing. The answer is exact at every line,
// whenever the game writes.
//
// Here only: what changed, and what a drawn line depends on. The drawing, and what is kept, are gpu2d.cpp's.
#pragma once

#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <vector>

#include "runtime.h"

namespace ntr::kept2d {

// The memory of the 2D engines in pieces, each with the moment it last changed: the 4 KiB pages of the video
// memory, then the palettes (A's backgrounds, A's sprites, B's, B's), then the sprite tables (A's, B's).
constexpr uint32_t kPage = 0x1000, kPages = 0xA4, kPalettes = kPages, kTables = kPalettes + 4, kPieces = kTables + 2;
constexpr uint32_t kPaletteBytes = 0x200, kTableBytes = 0x400;

struct Pieces {
    uint64_t bits[3] = {};
    void add(uint32_t piece) { bits[piece / 64] |= uint64_t(1) << (piece % 64); }
    void add(const Pieces& other) {
        for (int i = 0; i < 3; i++) bits[i] |= other.bits[i];
    }
    // The pages `bytes` of an area lie in, from `offset` on.
    void add(const VramView& area, uint32_t offset, uint32_t bytes) {
        const uint8_t* vram = memory().vram.data();
        for (uint32_t at = offset & ~(kPage - 1); at < offset + bytes; at += kPage)
            if (const uint8_t* host = area.ptr(at)) add(uint32_t(host - vram) / kPage);
    }
};
static_assert(kPieces <= 64 * 3);

struct Changes {
#ifdef __ANDROID__
    static constexpr int kUsual = 1;  // a phone's processor draws everything
#else
    static constexpr int kUsual = 0;
#endif
    int asked = std::getenv("NTR_WATCH") ? 0 : std::getenv("NTR_NATIVE_2D") ? std::atoi(std::getenv("NTR_NATIVE_2D")) : kUsual;
    bool on = asked > 0;
    bool check = asked == 2;  // for tests: all is drawn, and what would not have been is compared
    uint64_t now = 1;             // grows with every change
    uint64_t when[kPieces] = {};  // `now` at the last change of each piece

    // --- the writes ---

    // A write to `addr` that has no page to go to: the page of video memory it is in, from now on writable, or null.
    uint8_t* opened(uint32_t addr) {
        if (!on || addr >> 24 != 6) return nullptr;
        uint8_t* host = g_read_pages[addr >> 12];
        if (!host) return nullptr;
        g_write_pages[addr >> 12] = host;
        open_.push_back({addr >> 12, uint32_t(host - memory().vram.data()) / kPage});
        return host + (addr & (kPage - 1));
    }
    void small_written() { small_ = true; }  // a palette or a sprite table
    // Written through another pointer (a display capture), or shown otherwise with the same bytes (the letters' tags).
    void written(uint32_t vram_offset, uint32_t bytes) {
        if (!on || !bytes) return;
        now++;
        for (uint32_t p = vram_offset / kPage; p <= (vram_offset + bytes - 1) / kPage && p < kPages; p++) {
            when[p] = now;
            unknown_[p] = true;
        }
    }
    void all() {  // another memory altogether: at startup, after a savestate
        if (!on) return;
        const Memory& m = memory();
        held_ = m.vram;
        held_small_ = m.palette;
        held_small_.insert(held_small_.end(), m.oam.begin(), m.oam.end());
        std::memset(unknown_, 0, sizeof unknown_);
        now++;
        for (uint64_t& w : when) w = now;
    }

    // --- before a line is drawn ---

    void look() {
        if (open_.empty() && !small_) return;
        if (held_.empty()) all();
        const Memory& m = memory();
        const uint64_t next = now + 1;
        const auto compare = [&](uint32_t piece, const uint8_t* is, uint8_t* was, uint32_t bytes) {
            if (piece < kPages && unknown_[piece]) unknown_[piece] = false;
            else if (std::memcmp(is, was, bytes) == 0) return;
            std::memcpy(was, is, bytes);
            when[piece] = now = next;
        };
        for (const Open& o : open_) {
            g_write_pages[o.guest] = nullptr;
            compare(o.page, m.vram.data() + o.page * kPage, held_.data() + o.page * kPage, kPage);
        }
        open_.clear();
        if (!small_) return;
        small_ = false;
        for (uint32_t i = 0; i < 4; i++)
            compare(kPalettes + i, m.palette.data() + i * kPaletteBytes, held_small_.data() + i * kPaletteBytes, kPaletteBytes);
        for (uint32_t i = 0; i < 2; i++)
            compare(kTables + i, m.oam.data() + i * kTableBytes, held_small_.data() + 4 * kPaletteBytes + i * kTableBytes, kTableBytes);
    }

    // Whether none of the pieces changed after `since`, a former `now`.
    bool none(const Pieces& pieces, uint64_t since) const {
        if (now == since) return true;
        for (uint32_t i = 0; i < 3; i++)
            for (uint64_t left = pieces.bits[i]; left; left &= left - 1)
                if (when[i * 64 + uint32_t(__builtin_ctzll(left))] > since) return false;
        return true;
    }

private:
    struct Open {
        uint32_t guest, page;  // the page of guest addresses, and the page of video memory behind it
    };
    std::vector<Open> open_;
    std::vector<uint8_t> held_, held_small_;  // what they held at the last look
    bool unknown_[kPages] = {};  // held_ is not what the page held last (written)
    bool small_ = false;
};
inline Changes changes;

// What something was drawn from: the values it read (`words`, whatever they are), the memory, and how the banks
// were laid out for the areas it read.
template <size_t N>
struct Source {
    uint32_t words[N] = {};
    uint64_t areas[4] = {};
    Pieces pieces;
    uint64_t since = 0;

    void reads(int slot, VramArea area) { areas[slot] = vram_view(area).generation; }
    bool same(const Source& other) const {
        return std::memcmp(words, other.words, sizeof words) == 0 && std::memcmp(areas, other.areas, sizeof areas) == 0 &&
               changes.none(other.pieces, other.since);
    }
};

}  // namespace ntr::kept2d
