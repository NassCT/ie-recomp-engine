// Reads the code out of a DS cartridge image for the recompiler: the ARM9 program,
// its ITCM/DTCM blocks and every ARM9 overlay, decompressed, with the DS Protect
// functions listed in a dsprot.tsv decrypted. With a code_variants.tsv, another version of
// the game (by its game code) gives the canonical version's modules.
#pragma once

#include <filesystem>

#include "rom_file.h"

namespace xlat {

// Writes <out>/arm9/{arm9,itcm,dtcm}.bin and <out>/arm9_overlays/ovNNN.bin.
// dsprot and variants may be empty (no protected functions, a single version). Throws
// std::runtime_error.
void extract_cartridge(const std::filesystem::path& rom, const std::filesystem::path& out,
                       const std::filesystem::path& dsprot, const std::filesystem::path& variants = {});
void extract_cartridge(RomFile& rom, const std::filesystem::path& out, const std::filesystem::path& dsprot,
                       const std::filesystem::path& variants = {});

}  // namespace xlat
