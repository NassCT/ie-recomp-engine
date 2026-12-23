// One SHA-256 over everything the game reads from the cartridge, mods included: what the game
// tells an online server about its data (docs/online/FAIR-PLAY.md).
#pragma once

#include <string>

namespace ntr {

// Header, programs (without the secure area), file and overlay tables, then every file in the order of the file table, all
// through rom_read. The same for a .nds dump and for the package made from it. "" when stopped.
std::string game_digest_compute();

// Online, after mods_apply: works it out in the background, or at once when something replaces
// the game's data (its bytes may be produced by the first read, which belongs to the game's thread).
void game_digest_start();
// The digest once known; false before. From any thread.
bool game_digest_ready(std::string& digest);
void game_digest_shutdown();

}  // namespace ntr
