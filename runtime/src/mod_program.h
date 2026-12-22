// arm9.bin.bps: a mod's changes to the data of the main program (mods.cpp, docs/modding/MODS.md).
//
// Some texts are only in the main program: the main menu, the status screen, many messages. A mod
// changes them with a BPS patch over the program as nitro_main_program gives it. The program was
// recompiled, so the patch may change its data and nothing else. Refused:
//   - a patch made for another cartridge (its CRC-32 of the original), or damaged;
//   - another size;
//   - the first 4 KiB (secure area, start code and the parameters it reads), which also differ
//     between the versions of one game;
//   - the bytes the recompiled code was made from (ModuleEntry::code);
//   - an address of a recompiled function: the tables the game calls through;
//   - what follows the program: the ITCM's code, the DTCM and the list that says where the start
//     code copies them.
//
// Free of the rest of the runtime, so it is tested on its own (tools/tests/cpp/mod_program_test.cpp).
#pragma once

#include <cstdint>
#include <string>
#include <vector>

#include <ntr/nitro.h>
#include <ntr/registry.h>

namespace ntr {

// The largest arm9.bin.bps read: a patch holds at most the whole program and its actions.
constexpr uint64_t kProgramPatchMaxSize = 8u << 20;

// `image` becomes the program with the patch applied, ready to be put in RAM: marked as already
// decompressed. False with a player-facing message in `error`, to put after the file's name;
// `image` is then empty.
bool mod_program_patch(const NitroProgram& original, const std::vector<uint8_t>& patch, const ModuleEntry* modules,
                       uint32_t module_count, std::vector<uint8_t>& image, std::string& error);

}  // namespace ntr
