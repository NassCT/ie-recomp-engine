// IE1 field character sprites from the cartridge's files (see ie1_sprite_sheet.h).
#include "ntr/ie1_sprite_sheet.h"

#include <algorithm>
#include <cstring>
#include <string>

namespace ntr::online {
namespace {

uint32_t rd32(const std::vector<uint8_t>& d, size_t at) {
    if (at + 4 > d.size()) return 0;
    return uint32_t(d[at]) | uint32_t(d[at + 1]) << 8 | uint32_t(d[at + 2]) << 16 | uint32_t(d[at + 3]) << 24;
}
uint16_t rd16(const std::vector<uint8_t>& d, size_t at) {
    if (at + 2 > d.size()) return 0;
    return uint16_t(d[at] | d[at + 1] << 8);
}

constexpr size_t kPackHeader = 0x30;        // "PackNum 20080626", sizes, count at +0x16
constexpr size_t kRecordSize = 0x60;        // unitbase.dat
constexpr size_t kWearsetEntry = 12;        // wearset.dat
constexpr uint32_t kMirrored = 0x10000000;  // animation flag: drawn flipped horizontally
constexpr size_t kMaxAnims = 512, kMaxCells = 1024, kMaxFrames = 64, kMaxPieces = 16;

}  // namespace

bool ie1_lz10_decompress(const uint8_t* src, size_t size, std::vector<uint8_t>& out) {
    out.clear();
    if (!src || size < 4 || src[0] != 0x10) return false;
    const size_t n = size_t(src[1]) | size_t(src[2]) << 8 | size_t(src[3]) << 16;
    if (n > (8u << 20)) return false;
    out.reserve(n);
    size_t i = 4;
    while (out.size() < n) {
        if (i >= size) return false;
        const uint8_t flags = src[i++];
        for (int b = 0; b < 8 && out.size() < n; b++) {
            if (flags & (0x80 >> b)) {
                if (i + 1 >= size) return false;
                const unsigned x = unsigned(src[i]) << 8 | src[i + 1];
                i += 2;
                const size_t len = (x >> 12) + 3, dist = (x & 0xFFF) + 1;
                if (dist > out.size()) return false;
                for (size_t k = 0; k < len && out.size() < n; k++) out.push_back(out[out.size() - dist]);
            } else {
                if (i >= size) return false;
                out.push_back(src[i++]);
            }
        }
    }
    return true;
}

// A sprite file: a table of sections (offset, size); section 0 starts with the offsets of the
// animation table and of the cell table, section 1 holds the pixels.
bool Ie1SpriteSheet::parse(const std::vector<uint8_t>& d) {
    anims.clear();
    cells.clear();
    pixels.clear();
    if (rd32(d, 0) < 2) return false;
    const uint32_t a_off = rd32(d, 4), a_size = rd32(d, 8), p_off = rd32(d, 12), p_size = rd32(d, 16);
    if (uint64_t(a_off) + a_size > d.size() || uint64_t(p_off) + p_size > d.size()) return false;
    const size_t base = a_off;
    const uint32_t anim_table = rd32(d, base), cell_table = rd32(d, base + 4);
    if (anim_table >= a_size || cell_table >= a_size) return false;

    const uint32_t nanim = rd32(d, base + anim_table);
    if (nanim == 0 || nanim > kMaxAnims || anim_table + 4 + 4ull * nanim > a_size) return false;
    for (uint32_t i = 0; i < nanim; i++) {
        const uint32_t p = rd32(d, base + anim_table + 4 + 4 * i);
        if (uint64_t(p) + 8 > a_size) return false;
        const size_t at = base + p;
        const uint32_t nframes = rd32(d, at);
        if (nframes == 0 || nframes > kMaxFrames || uint64_t(p) + 8 + 8ull * nframes > a_size) return false;
        Anim a;
        a.mirrored = rd32(d, at + 4) & kMirrored;
        for (uint32_t f = 0; f < nframes; f++) {
            Frame fr;
            fr.cell = rd16(d, at + 8 + 8 * f);  // the high half is the next frame's index (a loop)
            fr.length = uint16_t(std::clamp<uint32_t>(rd32(d, at + 12 + 8 * f), 1, 600));
            a.frames.push_back(fr);
        }
        anims.push_back(std::move(a));
    }

    const uint16_t ncells = rd16(d, base + cell_table);
    if (ncells == 0 || ncells > kMaxCells || cell_table + 4 + 4ull * ncells > a_size) return false;
    for (uint32_t i = 0; i < ncells; i++) {
        const uint32_t p = rd32(d, base + cell_table + 4 + 4 * i);
        if (uint64_t(p) + 12 > a_size) return false;
        const size_t at = base + p;
        const uint32_t npieces = rd32(d, at + 8);
        if (npieces > kMaxPieces || uint64_t(p) + 12 + 16ull * npieces > a_size) return false;
        std::vector<Piece> pieces;
        for (uint32_t k = 0; k < npieces; k++) {
            const size_t q = at + 12 + 16 * k;
            Piece pc;
            pc.x = int16_t(rd16(d, q));
            pc.y = int16_t(rd16(d, q + 2));
            // OAM attributes 0 (shape, bits 14-15) and 1 (size, bits 30-31 here) give the size.
            static constexpr uint8_t kDims[3][4][2] = {
                {{8, 8}, {16, 16}, {32, 32}, {64, 64}},   // square
                {{16, 8}, {32, 8}, {32, 16}, {64, 32}},   // wide
                {{8, 16}, {8, 32}, {16, 32}, {32, 64}}};  // tall
            const uint32_t attr = rd32(d, q + 4);
            const uint32_t shape = (attr >> 14) & 3, size = attr >> 30;
            if (shape == 3) return false;
            pc.width = kDims[shape][size][0];
            pc.height = kDims[shape][size][1];
            pc.offset = rd32(d, q + 12);
            if (uint64_t(pc.offset) + uint64_t(pc.width) * pc.height / 2 > p_size) return false;
            pieces.push_back(pc);
        }
        cells.push_back(std::move(pieces));
    }
    for (const Anim& a : anims) {
        for (const Frame& f : a.frames) {
            if (f.cell >= cells.size()) return false;
        }
    }
    pixels.assign(d.begin() + p_off, d.begin() + p_off + p_size);
    return true;
}

bool Ie1SpritePack::parse(const std::vector<uint8_t>& pkh, std::vector<uint8_t> pkb, bool palettes) {
    entries_.clear();
    data_.clear();
    palettes_ = palettes;
    if (pkh.size() < kPackHeader || std::memcmp(pkh.data(), "PackNum ", 8) != 0) return false;
    const size_t count = rd16(pkh, 0x16);
    const size_t stride = palettes ? 4 : 12;
    if (count == 0 || kPackHeader + count * stride > pkh.size()) return false;
    for (size_t i = 0; i < count; i++) {
        const size_t at = kPackHeader + i * stride;
        Entry e;
        e.key = rd32(pkh, at);
        if (palettes) {
            e.offset = uint32_t(i * 32);
            e.size = 32;
        } else {
            e.offset = rd32(pkh, at + 4);
            e.size = rd32(pkh, at + 8);
        }
        if (uint64_t(e.offset) + e.size > pkb.size()) return false;
        entries_.push_back(e);
    }
    std::sort(entries_.begin(), entries_.end(), [](const Entry& a, const Entry& b) { return a.key < b.key; });
    data_ = std::move(pkb);
    return true;
}

bool Ie1SpritePack::sprite(uint32_t key, Ie1SpriteSheet& out) const {
    if (palettes_) return false;
    const auto it = std::lower_bound(entries_.begin(), entries_.end(), key,
                                     [](const Entry& e, uint32_t k) { return e.key < k; });
    if (it == entries_.end() || it->key != key) return false;
    std::vector<uint8_t> raw;
    if (!ie1_lz10_decompress(data_.data() + it->offset, it->size, raw)) return false;
    return out.parse(raw);
}

bool Ie1SpritePack::palette(uint32_t key, std::array<uint16_t, 16>& out) const {
    if (!palettes_) return false;
    const auto it = std::lower_bound(entries_.begin(), entries_.end(), key,
                                     [](const Entry& e, uint32_t k) { return e.key < k; });
    if (it == entries_.end() || it->key != key) return false;
    for (size_t i = 0; i < 16; i++) out[i] = rd16(data_, it->offset + 2 * i);
    return true;
}

bool ie1_look_keys(const std::vector<uint8_t>& unitbase, const std::vector<uint8_t>& wearset, uint16_t character_id,
                   Ie1LookKeys& out, uint32_t variant) {
    if (character_id == 0) return false;
    for (size_t at = 0; at + kRecordSize <= unitbase.size(); at += kRecordSize) {
        if ((rd16(unitbase, at + 0x42) & 0xFFF) != (character_id & 0xFFF)) continue;
        const uint32_t outfit = rd16(unitbase, at + 0x50);
        const size_t w = size_t(outfit) * kWearsetEntry;
        if (w + kWearsetEntry > wearset.size()) return false;
        uint32_t type = unitbase[at + 0x54];
        if (type == 2) type = 0;  // as the game does (0x02134F24)
        out.head = uint32_t(rd16(unitbase, at + 0x48)) * 100 + variant;
        out.head_palette = rd16(unitbase, at + 0x4A);
        out.body = type * 10000 + uint32_t(wearset[w + 4]) * 100 + variant;
        out.body_palette = rd16(wearset, w + 6);
        return true;
    }
    return false;
}

int ie1_sprite_anim_index(uint8_t facing, uint8_t anim) noexcept {
    return (anim == 0 ? 0 : 8) + (facing & 7);
}

bool Ie1CharacterSprite::load_from(const std::vector<uint8_t>& unitbase, const std::vector<uint8_t>& wearset,
                                   const Ie1SpritePack& heads, const Ie1SpritePack& head_palettes,
                                   const Ie1SpritePack& bodies, const Ie1SpritePack& body_palettes,
                                   uint16_t character_id) {
    head_ = {};
    body_ = {};
    Ie1LookKeys k;
    Ie1SpriteSheet head, body;
    std::array<uint16_t, 16> hp{}, bp{};
    if (!ie1_look_keys(unitbase, wearset, character_id, k) || !heads.sprite(k.head, head) ||
        !bodies.sprite(k.body, body) || !head_palettes.palette(k.head_palette, hp) ||
        !body_palettes.palette(k.body_palette, bp)) {
        return false;
    }
    // The field's idle and walk animations (8 facings each) must be in both.
    if (head.anims.size() < 16 || body.anims.size() < 16) return false;
    head_ = std::move(head);
    body_ = std::move(body);
    head_palette_ = hp;
    body_palette_ = bp;
    return true;
}

bool Ie1CharacterSprite::load(const Ie1FileFinder& files, uint16_t character_id) {
    std::vector<uint8_t> unitbase, wearset, pkh, pkb;
    if (!files("/unitbase.dat", unitbase) || !files("data_iz/logic/wearset.dat", wearset)) return false;
    Ie1SpritePack packs[4];
    const char* names[4] = {"pch", "pph", "pcb", "ppb"};
    for (int i = 0; i < 4; i++) {
        const std::string base = std::string("data_iz/spr/char/") + names[i];
        if (!files(base + ".pkh", pkh) || !files(base + ".pkb", pkb)) return false;
        if (!packs[i].parse(pkh, std::move(pkb), i & 1)) return false;
        pkb.clear();
    }
    return load_from(unitbase, wearset, packs[0], packs[1], packs[2], packs[3], character_id);
}

namespace {

// The frame index of an animation at t60, or -1.
int frame_index(const Ie1SpriteSheet& s, int anim, uint64_t t60) {
    if (anim < 0 || size_t(anim) >= s.anims.size()) return -1;
    const auto& frames = s.anims[size_t(anim)].frames;
    uint64_t total = 0;
    for (const auto& f : frames) total += f.length;
    if (total == 0) return -1;
    uint64_t t = t60 % total;
    for (size_t i = 0; i < frames.size(); i++) {
        if (t < frames[i].length) return int(i);
        t -= frames[i].length;
    }
    return int(frames.size()) - 1;
}

void draw_cell(const Ie1SpriteSheet& s, int anim, int frame, const std::array<uint16_t, 16>& pal,
               std::vector<uint8_t>& rgba5) {
    const auto& a = s.anims[size_t(anim)];
    const auto& pieces = s.cells[a.frames[size_t(frame)].cell];
    constexpr int n = Ie1CharacterSprite::kSize;
    for (const auto& pc : pieces) {
        for (int y = 0; y < pc.height; y++) {
            for (int x = 0; x < pc.width; x++) {
                const size_t i = size_t(y) * pc.width + size_t(x);
                const uint8_t byte = s.pixels[pc.offset + i / 2];
                const unsigned c = (i & 1) ? byte >> 4 : byte & 15;
                if (c == 0) continue;  // colour 0 is transparent
                int px = pc.x + x;
                const int py = pc.y + y;
                if (a.mirrored) px = n - 1 - px;
                if (px < 0 || py < 0 || px >= n || py >= n) continue;
                const uint16_t col = pal[c];
                uint8_t* t = &rgba5[(size_t(py) * n + size_t(px)) * 4];
                t[0] = col & 31;
                t[1] = (col >> 5) & 31;
                t[2] = (col >> 10) & 31;
                t[3] = 31;
            }
        }
    }
}

}  // namespace

// Head and body usually share their timing; each plays its own frames, so a sheet with other
// lengths stays right. The picture's ID combines both frame indices.
int Ie1CharacterSprite::frame_id(int anim, uint64_t t60) const noexcept {
    const int b = frame_index(body_, anim, t60), h = frame_index(head_, anim, t60);
    return b < 0 || h < 0 ? -1 : (anim * 64 + b) * 64 + h;
}

bool Ie1CharacterSprite::render(int anim, uint64_t t60, std::vector<uint8_t>& rgba5) const {
    const int b = frame_index(body_, anim, t60), h = frame_index(head_, anim, t60);
    if (b < 0 || h < 0) return false;
    rgba5.assign(size_t(kSize) * kSize * 4, 0);
    draw_cell(body_, anim, b, body_palette_, rgba5);
    draw_cell(head_, anim, h, head_palette_, rgba5);
    return true;
}

}  // namespace ntr::online
