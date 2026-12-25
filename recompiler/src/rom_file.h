// A cartridge image, read piece by piece: the code is a few MB of an image of 64 to 256 MB, which
// must not all be in memory on a phone.
#pragma once

#include <cstdint>
#include <cstdio>
#include <filesystem>
#include <string>

namespace xlat {

class RomFile {
public:
    // Both throw std::runtime_error.
    explicit RomFile(const std::filesystem::path& path);
#ifndef _WIN32
    // An open file, which stays the caller's: Android gives the player's file this way, without a
    // path.
    explicit RomFile(int fd);
#endif
    ~RomFile();
    RomFile(const RomFile&) = delete;
    RomFile& operator=(const RomFile&) = delete;

    uint64_t size() const { return size_; }
    const std::string& name() const { return name_; }
    void read(uint64_t at, uint8_t* data, size_t size);

private:
    void measure();
    std::string name_;
    std::FILE* file_ = nullptr;
    uint64_t size_ = 0;
};

}  // namespace xlat
