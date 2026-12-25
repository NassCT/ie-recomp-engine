// What the host program (main) calls into the runtime.
#pragma once

#include <string>
#include <vector>

#include <ntr/common.h>

namespace ntr {

// Opens the cartridge image the game reads its data from: the game data package that
// tools/extract.py produces (ie2firestorm.pak) or a .nds dump. The file stays mapped while the game runs.
bool rom_load(const std::string& path);

// Applies the mods enabled in <stem>.ini on top of the image. Call after rom_load and before boot.
void mods_apply();

// Online, the game opens straight in the world (src/online_start.cpp). Call after rom_load and
// before mods_apply: the engine's own hooks come before the native mods'. Solo: does nothing.
void online_start_install_hooks();
// The train between IE1 and IE2 (station.h), off by default: call it after online_start_install_hooks().
void station_install_hooks();

// <stem> --check-mods: opens the package and reports, for the launcher, what each folder in
// mods/ would change (output format in mods.cpp). Returns the process exit code.
int mods_check(const std::string& pak_path);

// <stem> --game-digest: prints the game code and the digest an online server knows the original
// data by (src/game_digest.h). Returns the process exit code.
int game_digest_print(const std::string& pak_path);

// Logging (log_printf in ntr/common.h) goes to the terminal and to the session log in the
// logs/ folder of the data directory (host_data_path, diag.cpp).

// Folder of the running executable, ending with a separator. It holds the game's own files:
// the .pak, the achievement definitions, sdk/. On Android: the app's own folder
// (Android/data/<app>/files/), the same as host_data_path().
std::string host_base_path();

// Android: unpacks the game's files that come inside the app (its data package and
// achievements, assets/game/ of the APK) into host_base_path(), on the first launch and after
// the app was rebuilt with other files. Does nothing elsewhere.
void host_unpack_bundle();

// Folder of the player's data, ending with a separator: the settings (.ini), saves/,
// savestates/, mods/ and logs/. The launcher passes it in NTR_DATA_DIR (%APPDATA%\IE Recomp
// on Windows, decision 0005) so that reinstalling leaves it alone; when it is not set, the
// executable's folder is used, as in earlier releases.
std::string host_data_path();

// Folder for screenshots, ending with a separator: NTR_SHOTS_DIR (Pictures\IE Recomp, set
// by the launcher), otherwise screenshots/ inside the data directory.
std::string host_shots_path();

// Overrides host_base_path() (module assets: .pak, achievements/) and host_data_path()
// (player settings, saves/, savestates/, mods/, logs/) when launched as a dynamic game module
// by the single host app (decision 0010).
void host_set_paths(const std::string& base_dir, const std::string& data_dir);

// Marks this run as hosted inside the single Android app's dynamic module loader, preserving
// mobile defaults (suspend_state and phone touch layout) and disabling legacy APK asset unpack.
void host_set_module_mode(bool enabled, bool preserve_suspend_state, bool preserve_phone_layout);

// Records the command line (UTF-8, argv[0] first) so the pause menu can restart the game.
void host_set_command_line(const std::vector<std::string>& args);

// Creates the window, unless NTR_HEADLESS is set. Must be called on the main thread before boot().
bool host_init();
// Once the ROM is loaded, uses the cartridge's 32x32 banner icon as the window icon.
void host_set_cartridge_icon();

// Needs a window. Builds the game data package in `dir`, showing progress; when `nds_path` is
// empty the dump is chosen with a file dialog. The package is named after the dump's version
// (ie2firestorm.pak, ie2blizzard.pak) and returned in `pak_path`; when that is not the version chosen so
// far, it becomes the one played and its settings are read. Returns false without a window,
// when the player cancels, or when the dump given in `nds_path` is unusable.
bool host_first_run(const std::string& nds_path, const std::string& dir, std::string& pak_path);
// With a window, tells the player that the game data `path` cannot be read (a damaged or wrong
// package) and how to make it again, before the game quits; nothing without a window.
void host_data_error(const std::string& path);

// Starts the cartridge the way the DS firmware does and runs the game; never returns.
[[noreturn]] void boot();

}  // namespace ntr
