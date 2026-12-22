// Access to a cartridge image, either a .nds dump or the game data package (ie2.pak),
// addressed by ROM offset, and to the structures in it that mods deal with: the NitroFS file
// tables, the ARM9 overlay table, and BLZ, the compression used for overlays. Used by the
// game (rom.cpp, mods.cpp) and by the launcher (building mods from an edited dump).
#pragma once

#include <cstdint>
#include <string>
#include <vector>

namespace ntr {

class RomImage {
public:
    RomImage() = default;
    RomImage(const RomImage&) = delete;
    RomImage& operator=(const RomImage&) = delete;
    RomImage(RomImage&& other) noexcept { *this = std::move(other); }
    RomImage& operator=(RomImage&& other) noexcept;
    ~RomImage();

    // Maps the file into memory. Returns false, after logging why, if it is neither a
    // package nor a dump.
    bool open(const std::string& path);
    bool is_open() const { return base_ != nullptr; }
    bool is_pak() const { return pak_; }
    uint64_t size() const { return rom_size_; }  // size of the cartridge image, not of the file

    // Offsets the file does not cover (padding left out of a package) read as 0xFF.
    void read(uint32_t offset, void* dst, uint32_t size) const;
    uint32_t read32(uint32_t offset) const;
    std::vector<uint8_t> bytes(uint32_t offset, uint32_t size) const;

private:
    struct Range {
        uint64_t rom_offset, size, file_offset;
    };
    bool parse_pak();

    const uint8_t* base_ = nullptr;
    uint64_t file_size_ = 0, rom_size_ = 0;
    bool pak_ = false;
    std::vector<Range> ranges_;  // ordered by rom_offset
};

// --- NitroFS --------------------------------------------------------------------------

struct NitroFile {
    std::string path;  // e.g. "data_iz/logic/xxx.dat"
    uint16_t id;
    uint32_t start, end;  // ROM offsets from the FAT
};
// All named files, in file name table order; empty when the tables are corrupt.
std::vector<NitroFile> nitro_files(const RomImage& rom);

// --- ARM9 overlays ----------------------------------------------------------------------

struct NitroOverlay {
    uint32_t id, ram_address, ram_size, bss_size, sinit_start, sinit_end, file_id;
    uint32_t packed;  // compressed size in bits 0-23, "is compressed" flag in bit 24
    bool compressed() const { return packed & 0x01000000; }
};
constexpr uint32_t kOverlayEntrySize = 32;
std::vector<NitroOverlay> nitro_overlays(const RomImage& rom);
// The overlay's contents as they are in RAM once loaded (decompressed); empty on error.
std::vector<uint8_t> nitro_overlay_image(const RomImage& rom, const NitroOverlay& ov);

// --- ARM9 main program -------------------------------------------------------------------

// The main program as it is in RAM before the start code runs: decompressed, with the blocks it
// copies elsewhere (autoload: ITCM, DTCM) and their list behind it.
struct NitroProgram {
    std::vector<uint8_t> image;
    uint32_t ram_address = 0;
    uint32_t packed_end_at = 0;  // where the image keeps the end of the compressed part (0: nothing to decompress)
    uint32_t data_end = 0;       // where the program ends and the autoload blocks begin
};
// False when the program cannot be read (no module parameters, bad compression).
bool nitro_main_program(const RomImage& rom, NitroProgram& program);

// Decompresses backwards-LZ data in place. Returns false if the data is not valid BLZ.
bool blz_decompress(std::vector<uint8_t>& data);

}  // namespace ntr
