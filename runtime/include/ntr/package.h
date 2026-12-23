// A mod as installed in mods/, either a folder or a .zip (docs/modding/MODS.md). Both are
// presented the same way: a list of files relative to the mod's root, with '/' separators.
// For a folder the root is the folder; for a zip it is the top level of the archive or its
// single top-level folder, whichever contains mod.ini. Used by the game
// (runtime/src/mods.cpp) and the launcher (its Mods tab).
//
// Zip archives are read directly from the mapped file without extracting anything: stored
// entries are used in place, deflated entries are inflated on demand and CRC-32 checked.
#pragma once

#include <cstdint>
#include <string>
#include <vector>

namespace ntr {

class ModPackage {
public:
    struct Entry {
        std::string path;  // relative to the root, e.g. "files/data_iz/font/FONT8.NFTR"
        uint64_t size = 0;
        uint64_t stamp = 0;  // changes whenever the file does: the CRC-32 in a zip, the mtime in a folder
        // Location of the data:
        std::string file;  // folder: path of the file on disk
        uint64_t offset = 0, packed = 0;
        uint16_t method = 0;  // zip: 0 = stored, 8 = deflated
        uint32_t crc = 0;
        bool is_symlink = false;  // zip unix mode 0120000 or filesystem symlink
    };

    ModPackage() = default;
    ModPackage(const ModPackage&) = delete;
    ModPackage& operator=(const ModPackage&) = delete;
    ~ModPackage();

    // Opens a folder or a .zip. Returns false with a player-facing message.
    bool open(const std::string& path, std::string& error);
    bool is_zip() const { return zip_ != nullptr; }
    const std::vector<Entry>& entries() const { return entries_; }
    const Entry* find(const std::string& path) const;  // case-insensitive lookup

    // Reads a whole entry. Returns false with a message (corrupt zip, unsupported
    // compression method...).
    bool read(const Entry& e, std::vector<uint8_t>& out, std::string& error) const;
    // The entry's bytes without copying, when no inflating is needed (a mapped file from a
    // folder, or a stored zip entry); nullptr otherwise. Valid for the package's lifetime.
    const uint8_t* direct(const Entry& e) const;

private:
    bool open_zip(const std::string& path, std::string& error);

    const uint8_t* zip_ = nullptr;
    uint64_t zip_size_ = 0;
    std::vector<Entry> entries_;
    mutable std::vector<std::pair<const uint8_t*, uint64_t>> mapped_;
};

// BPS patches, found in a mod as files/<path>.bps (format described in tools/ntr/bps.py).
// bps_sizes reads the source and target sizes from the header; bps_apply applies the patch to
// `source`, writing `out`, and verifies the CRC-32 of the source, the result and the patch.
// Both return false on failure, bps_apply with a player-facing message.
bool bps_sizes(const std::vector<uint8_t>& patch, uint64_t& source_size, uint64_t& target_size);
bool bps_apply(const std::vector<uint8_t>& patch, const uint8_t* source, size_t source_size,
               std::vector<uint8_t>& out, std::string& error);

// The most a mod's .zip may hold once unpacked.
inline constexpr uint64_t kMaxZipContents = uint64_t(2) << 30;

// Decodes a raw DEFLATE stream (RFC 1951), appending up to `max_size` bytes to `out`.
// Returns false on corrupt data or if output would exceed `max_size`.
bool inflate(const uint8_t* data, size_t size, std::vector<uint8_t>& out, size_t max_size = size_t(512) << 20);
uint32_t crc32(const uint8_t* data, size_t size);

}  // namespace ntr
