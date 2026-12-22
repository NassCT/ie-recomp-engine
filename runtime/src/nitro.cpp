// Cartridge image access (ntr/nitro.h): raw .nds dumps and the game data package, the
// NitroFS name/allocation tables, the ARM9 overlay table and BLZ decompression. The
// package layout is documented in tools/ntr/pak.py, BLZ in tools/ntr/blz.py.
#include <algorithm>
#include <cstring>
#include <utility>

#include <ntr/common.h>
#include <ntr/nitro.h>

namespace ntr {

namespace {

uint16_t load16(const uint8_t* p) { return uint16_t(p[0] | (p[1] << 8)); }
uint64_t load64(const uint8_t* p) { return uint64_t(load32(p)) | (uint64_t(load32(p + 4)) << 32); }

// Package header: magic[8], u32 version, u32 reserved, sha1[20] of the source dump,
// u64 cartridge size at 0x28, u32 range count at 0x30; range table from 0x38.
constexpr char kPakMagic[8] = {'N', 'T', 'R', 'P', 'A', 'K', '\0', '\0'};
constexpr uint32_t kPakVersion = 1;
constexpr uint32_t kPakVersionAt = 0x08, kPakSha1At = 0x10, kPakRomSizeAt = 0x28, kPakCountAt = 0x30;
constexpr uint32_t kPakHeaderSize = 0x38;
constexpr uint32_t kPakRangeSize = 24;  // u64 rom offset, u64 size, u64 file offset

constexpr uint64_t kMinDumpSize = 0x200;  // the cartridge header

// Cartridge header fields used here.
constexpr uint32_t kHdrFntOffset = 0x40, kHdrFntSize = 0x44;
constexpr uint32_t kHdrFatOffset = 0x48, kHdrFatSize = 0x4C;
constexpr uint32_t kHdrOvt9Offset = 0x50, kHdrOvt9Size = 0x54;

constexpr uint16_t kRootDir = 0xF000;
constexpr int kMaxDirDepth = 64;

}  // namespace

// --- RomImage ---------------------------------------------------------------------------

RomImage& RomImage::operator=(RomImage&& other) noexcept {
    if (&other == this) return *this;
    if (base_ != nullptr) unmap_file(base_, file_size_);
    base_ = std::exchange(other.base_, nullptr);
    file_size_ = other.file_size_;
    rom_size_ = other.rom_size_;
    pak_ = other.pak_;
    ranges_ = std::move(other.ranges_);
    return *this;
}

RomImage::~RomImage() {
    if (base_ != nullptr) unmap_file(base_, file_size_);
}

bool RomImage::parse_pak() {
    const uint8_t* hdr = base_;
    const uint32_t version = load32(hdr + kPakVersionAt);
    if (version != kPakVersion) {
        NTR_LOG("[rom] package version %u is not supported; run tools/extract.py again\n", version);
        return false;
    }
    rom_size_ = load64(hdr + kPakRomSizeAt);
    const uint32_t count = load32(hdr + kPakCountAt);
    if (uint64_t(count) * kPakRangeSize > file_size_ - kPakHeaderSize) return false;

    ranges_.reserve(count);
    const uint8_t* entry = hdr + kPakHeaderSize;
    for (uint32_t n = 0; n < count; n++, entry += kPakRangeSize) {
        Range r;
        r.rom_offset = load64(entry);
        r.size = load64(entry + 8);
        r.file_offset = load64(entry + 16);
        if (r.file_offset > file_size_ || r.size > file_size_ - r.file_offset ||
            r.size > UINT64_MAX - r.rom_offset) return false;
        ranges_.push_back(r);
    }
    std::sort(ranges_.begin(), ranges_.end(),
              [](const Range& lhs, const Range& rhs) { return lhs.rom_offset < rhs.rom_offset; });
    for (size_t i = 1; i < ranges_.size(); ++i) {
        if (ranges_[i].rom_offset < ranges_[i - 1].rom_offset + ranges_[i - 1].size) return false;
    }

    static const char kHex[] = "0123456789abcdef";
    char dump_sha1[41];
    for (int b = 0; b < 20; b++) {
        dump_sha1[2 * b] = kHex[hdr[kPakSha1At + b] >> 4];
        dump_sha1[2 * b + 1] = kHex[hdr[kPakSha1At + b] & 0xF];
    }
    dump_sha1[40] = '\0';
    NTR_LOG("[rom] game data package, %u ranges, made from dump %s\n", count, dump_sha1);
    return true;
}

bool RomImage::open(const std::string& path) {
    *this = RomImage();
    base_ = map_file(path, file_size_);
    if (base_ == nullptr) return false;

    const bool has_magic = file_size_ >= kPakHeaderSize && std::memcmp(base_, kPakMagic, sizeof kPakMagic) == 0;
    if (has_magic) {
        pak_ = true;
        if (parse_pak()) return true;
    } else if (file_size_ >= kMinDumpSize) {
        // A plain dump: one range covering the whole file.
        rom_size_ = file_size_;
        ranges_.push_back(Range{0, file_size_, 0});
        return true;
    }
    *this = RomImage();
    return false;
}

void RomImage::read(uint32_t offset, void* dst, uint32_t size) const {
    if (size == 0) return;
    auto* out = static_cast<uint8_t*>(dst);
    std::memset(out, 0xFF, size);
    const uint64_t want_lo = offset;
    const uint64_t want_hi = want_lo + size;
    // Start at the first range whose end lies past `offset`; later ranges overwrite
    // earlier ones where they overlap.
    auto range = std::upper_bound(ranges_.begin(), ranges_.end(), want_lo,
                                  [](uint64_t pos, const Range& r) { return pos < r.rom_offset + r.size; });
    while (range != ranges_.end() && range->rom_offset < want_hi) {
        const uint64_t lo = std::max(want_lo, range->rom_offset);
        const uint64_t hi = std::min(want_hi, range->rom_offset + range->size);
        if (hi > lo) std::memcpy(out + (lo - want_lo), base_ + range->file_offset + (lo - range->rom_offset), size_t(hi - lo));
        ++range;
    }
}

uint32_t RomImage::read32(uint32_t offset) const {
    uint8_t word[4];
    read(offset, word, sizeof word);
    return load32(word);
}

std::vector<uint8_t> RomImage::bytes(uint32_t offset, uint32_t size) const {
    std::vector<uint8_t> buffer(size);
    read(offset, buffer.data(), size);
    return buffer;
}

// --- NitroFS --------------------------------------------------------------------------

namespace {

// Walks the FNT. Each main-table entry (8 bytes) holds the offset of the directory's
// name list and the id of its first file. Name-list entries: a length byte (bit 7 set
// for a subdirectory), the name, and for subdirectories a u16 directory id; a zero byte
// ends the list. Files take consecutive ids, looked up in the FAT (start, end pairs).
class FntWalker {
public:
    FntWalker(const std::vector<uint8_t>& fnt, const std::vector<uint8_t>& fat, std::vector<NitroFile>& files)
        : fnt_(fnt), fat_(fat), files_(files) {}

    bool walk(uint32_t dir_id, const std::string& prefix, int depth) {
        const uint32_t entry = (dir_id & 0xFFF) * 8;
        if (depth > kMaxDirDepth || entry + 8 > fnt_.size()) return false;
        uint32_t pos = load32(&fnt_[entry]);
        uint16_t file_id = load16(&fnt_[entry + 4]);
        for (;;) {
            if (pos >= fnt_.size()) return false;
            const uint8_t head = fnt_[pos++];
            if (head == 0) return true;
            const bool is_dir = (head & 0x80) != 0;
            const uint32_t name_len = head & 0x7F;
            if (pos + name_len + (is_dir ? 2u : 0u) > fnt_.size()) return false;
            std::string name(reinterpret_cast<const char*>(&fnt_[pos]), name_len);
            pos += name_len;
            if (is_dir) {
                const uint16_t child = load16(&fnt_[pos]);
                pos += 2;
                if (!walk(child, prefix + name + "/", depth + 1)) return false;
                continue;
            }
            const uint64_t fat_at = uint64_t(file_id) * 8;
            if (fat_at + 8 > fat_.size()) return false;
            files_.push_back({prefix + name, file_id, load32(&fat_[fat_at]), load32(&fat_[fat_at + 4])});
            file_id++;
        }
    }

private:
    const std::vector<uint8_t>& fnt_;
    const std::vector<uint8_t>& fat_;
    std::vector<NitroFile>& files_;
};

}  // namespace

std::vector<NitroFile> nitro_files(const RomImage& rom) {
    constexpr uint32_t kMaxTableSize = 32u << 20;
    const uint32_t fnt_off = rom.read32(kHdrFntOffset), fnt_size = rom.read32(kHdrFntSize);
    const uint32_t fat_off = rom.read32(kHdrFatOffset), fat_size = rom.read32(kHdrFatSize);
    if (fnt_size > kMaxTableSize || fat_size > kMaxTableSize ||
        uint64_t(fnt_off) + fnt_size > rom.size() || uint64_t(fat_off) + fat_size > rom.size()) {
        return {};
    }
    const std::vector<uint8_t> fnt = rom.bytes(fnt_off, fnt_size);
    const std::vector<uint8_t> fat = rom.bytes(fat_off, fat_size);
    std::vector<NitroFile> files;
    if (!FntWalker(fnt, fat, files).walk(kRootDir, "", 0)) files.clear();
    return files;
}

// --- overlays ---------------------------------------------------------------------------

std::vector<NitroOverlay> nitro_overlays(const RomImage& rom) {
    constexpr uint32_t kMaxTableSize = 32u << 20;
    const uint32_t ovt_off = rom.read32(kHdrOvt9Offset), ovt_size = rom.read32(kHdrOvt9Size);
    if (ovt_size > kMaxTableSize || uint64_t(ovt_off) + ovt_size > rom.size()) return {};
    const std::vector<uint8_t> table = rom.bytes(ovt_off, ovt_size);
    std::vector<NitroOverlay> list;
    const size_t count = table.size() / kOverlayEntrySize;
    list.reserve(count);
    for (size_t n = 0; n < count; n++) {
        const uint8_t* e = table.data() + n * kOverlayEntrySize;
        NitroOverlay ov;
        ov.id = load32(e + 0);
        ov.ram_address = load32(e + 4);
        ov.ram_size = load32(e + 8);
        ov.bss_size = load32(e + 12);
        ov.sinit_start = load32(e + 16);
        ov.sinit_end = load32(e + 20);
        ov.file_id = load32(e + 24);
        ov.packed = load32(e + 28);
        list.push_back(ov);
    }
    return list;
}

std::vector<uint8_t> nitro_overlay_image(const RomImage& rom, const NitroOverlay& ov) {
    const uint32_t fat_off = rom.read32(kHdrFatOffset), fat_size = rom.read32(kHdrFatSize);
    if (uint64_t(ov.file_id) * 8 + 8 > fat_size) return {};
    const uint32_t fat_entry = fat_off + ov.file_id * 8;
    const uint32_t start = rom.read32(fat_entry);
    const uint32_t end = rom.read32(fat_entry + 4);
    constexpr uint32_t kMaxOverlaySize = 16u << 20;
    if (start > end || end - start > kMaxOverlaySize || end > rom.size()) return {};
    std::vector<uint8_t> image = rom.bytes(start, end - start);
    if (!ov.compressed()) return image;
    // The file may carry padding after the compressed data; drop it.
    const uint32_t packed_size = ov.packed & 0xFFFFFF;
    if (packed_size != 0 && packed_size < image.size()) image.resize(packed_size);
    if (!blz_decompress(image)) return {};
    return image;
}

// NitroSDK's module parameters, just before the NitroCode marker: autoload list start and end,
// autoload start, bss start and end, compressed_static_end, SDK version (tools/ntr/rom.py).
bool nitro_main_program(const RomImage& rom, NitroProgram& program) {
    constexpr uint8_t kNitroCode[8] = {0x21, 0x06, 0xC0, 0xDE, 0xDE, 0xC0, 0x06, 0x21};
    constexpr uint32_t kParamsSize = 28, kMainRamSize = 4u << 20;
    program = {};
    const uint32_t ram = rom.read32(0x28), stored = rom.read32(0x2C);
    if (stored > kMainRamSize) return false;
    std::vector<uint8_t> image = rom.bytes(rom.read32(0x20), stored);
    const auto marker = std::search(image.begin(), image.end(), std::begin(kNitroCode), std::end(kNitroCode));
    if (marker == image.end() || marker - image.begin() < std::ptrdiff_t(kParamsSize)) return false;
    const size_t params = size_t(marker - image.begin()) - kParamsSize;
    const uint32_t autoload_start = load32(&image[params + 8]);
    const size_t packed_end_at = params + 20;
    if (const uint32_t packed_end = load32(&image[packed_end_at]); packed_end != 0) {
        if (packed_end < ram || packed_end - ram > image.size()) return false;
        const std::vector<uint8_t> rest(image.begin() + std::ptrdiff_t(packed_end - ram), image.end());
        image.resize(packed_end - ram);
        if (!blz_decompress(image) || packed_end_at + 4 > image.size()) return false;
        image.insert(image.end(), rest.begin(), rest.end());
    }
    if (image.size() > kMainRamSize || autoload_start < ram || autoload_start - ram > image.size()) return false;
    program.image = std::move(image);
    program.ram_address = ram;
    program.packed_end_at = uint32_t(packed_end_at);
    program.data_end = autoload_start - ram;
    return true;
}

// BLZ is decoded back to front, in place. The last 8 bytes are the footer:
// u32 at -8 = compressed span (bits 0-23) and footer length (bits 24-31),
// u32 at -4 = number of bytes the data grows by. Bytes before the compressed span are
// stored as is.
bool blz_decompress(std::vector<uint8_t>& data) {
    const size_t packed_len = data.size();
    if (packed_len < 8) return false;
    const uint32_t span_info = load32(&data[packed_len - 8]);
    const uint32_t growth = load32(&data[packed_len - 4]);
    const size_t footer_len = span_info >> 24;
    const size_t span_len = span_info & 0xFFFFFF;
    constexpr uint32_t kMaxBlzGrowth = 16u << 20;
    if (span_len > packed_len || footer_len > span_len || growth > kMaxBlzGrowth ||
        packed_len > SIZE_MAX - growth) return false;

    data.resize(packed_len + growth);
    const size_t total = data.size();
    uint8_t* buf = data.data();
    const size_t stop = packed_len - span_len;  // input is consumed down to here
    size_t in = packed_len - footer_len;
    size_t out = total;

    while (in > stop) {
        uint8_t control = buf[--in];
        for (int k = 0; k < 8 && in > stop; k++) {
            const bool is_copy = (control & 0x80) != 0;
            control = uint8_t(control << 1);
            if (!is_copy) {
                if (out == 0) return false;
                buf[--out] = buf[--in];
                continue;
            }
            // Back-reference: 4 bits length-3, 12 bits distance-3, little-endian.
            if (in < stop + 2) return false;
            in -= 2;
            const uint32_t token = load16(&buf[in]);
            const size_t count = (token >> 12) + 3;
            const size_t distance = (token & 0xFFF) + 3;
            if (out < count || out - count < in || out - 1 + distance >= total) return false;
            for (size_t c = 0; c < count; c++) {
                out--;
                buf[out] = buf[out + distance];
            }
        }
    }
    return true;
}

}  // namespace ntr
