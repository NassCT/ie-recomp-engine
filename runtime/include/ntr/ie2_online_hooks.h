// IE2 online hooks (Roadmap 5.2, private test): the IE1 online layer (ie1_online_hooks.h) on
// Inazuma Eleven 2, French Tempête de Feu (BEEF) and Tempête de Glace (BEBF).
//
// IE2 runs on IE1's engine: the same CharacterManager / FieldEntity, EventScriptManager,
// SceneManager, g_app and NNS_G3dGlb code, moved in the binary and with a few struct offsets
// changed. So the IE1 reader, projection, billboards, boot autopilot and START filter are used
// as they are, with IE2's address table. Every address below was found by matching IE1's
// functions in IE2's ARM9 binary and reading their literal pools, then checked live on BEEF
// (docs/online/IE2-HOOKS.md).
//
// Behind NTR_ONLINE_IE2=1 (development only): without it every IE2 cartridge is refused as
// before, so nothing changes for players. The server does not issue IE2 tickets yet.
#pragma once

#include <ntr/ie1_online_hooks.h>

#include <string_view>

namespace ntr::online {

// The game an online cartridge belongs to (1 or 2): players of another game are never drawn
// (their map IDs are hashed from the same kind of map names, "mr01b04").
int online_game_of(Cartridge cartridge) noexcept;

// NTR_ONLINE_IE2=1 (read once): IE2 cartridges may start an online session or the test modes.
bool online_ie2_enabled() noexcept;

// French IE2 game codes ("BEEF", "BEBF") or the build ID "ie2fr" (Tempête de Feu). Other IE2
// versions (BEEP/BEBP, BEEI/BEBI, BEES/BEBS) are not mapped yet. Ignores the flag.
bool is_ie2_online_cartridge(std::string_view game_code_or_id, Cartridge& out) noexcept;

// What the online layer accepts: a European IE1 cartridge, or a French IE2 one when
// online_ie2_enabled() (allow_ie2 for tests).
bool is_online_cartridge(std::string_view game_code_or_id, Cartridge& out, bool allow_ie2) noexcept;
bool is_online_cartridge(std::string_view game_code_or_id, Cartridge& out) noexcept;

// IE2's tables (BEEF and BEBF share the code and the BSS: one table).
Ie1OverworldAddresses ie2_overworld_addresses(Cartridge cartridge) noexcept;
Ie1BootAddresses ie2_boot_addresses(Cartridge cartridge) noexcept;

// The table of any online cartridge (IE1 or IE2).
Ie1OverworldAddresses online_overworld_addresses(Cartridge cartridge) noexcept;
Ie1BootAddresses online_boot_addresses(Cartridge cartridge) noexcept;

}  // namespace ntr::online
