// The game data package, written from the cartridge read piece by piece: the same file, byte for
// byte, as tools/ntr/pak.py's, where the format is described.
#pragma once

#include <cstdint>
#include <filesystem>
#include <functional>
#include <string>

#include "rom_file.h"

namespace phone {

// Reads the whole cartridge once and returns its SHA-1. When `out` is not empty the package is
// written there meanwhile, whole or not at all. When supplied, sha256 receives the full
// cartridge's SHA-256 from the same read. `progress` gets bytes read and returns false to
// stop: the answer is then "". A cartridge whose file
// table is damaged gets its SHA-1 but no package. Throws std::runtime_error.
std::string read_cartridge(xlat::RomFile& rom, const std::filesystem::path& out,
                           const std::function<bool(uint64_t)>& progress, std::string* sha256 = nullptr);

// The SHA-1 a package says it was made from; "" when it is not one.
std::string sha1_of_pak(const std::filesystem::path& path);

}  // namespace phone
