// Native mods (docs/mods/NATIVE-MODS.md): a mod folder whose mod.json names a shared library
// built against ie_mod_api.h. mods.cpp checks the manifest while it scans the mods and loads
// the libraries of the enabled ones; host.cpp calls the frame, input and drawing parts.
#pragma once

#include <cstdint>
#include <string>
#include <vector>

#include <ntr/mod_settings.h>

namespace ntr {

constexpr const char* kNativeManifestFile = "mod.json";

struct NativeDependency {
    std::string id;
    std::string min_version;  // "" for any
};

// mod.json:
//   {"id": "sans-tactile", "version": "1.0.0", "api_version": 1,
//    "games": ["YEEF", "YEEP"],                       // empty or missing: any version
//    "library": {"windows": "native/sans_tactile.dll", "linux": "native/libsans_tactile.so",
//                "macos": "native/libsans_tactile.dylib"},
//    "hooks": ["FieldMenu_OnTouch", "ov000:0x021058ec"],  // what the library may hook
//    (or by cartridge: "hooks": {"*": ["FieldMenu_OnTouch"], "YEEF": ["ov066:0x02167230"]}
//    "dependencies": [{"id": "other-mod", "version": "1.2"}]}
struct NativeManifest {
    std::string id, version;
    uint32_t api_version = 0;
    std::vector<std::string> games;
    std::string library;  // for this platform, relative to the mod's folder
    std::vector<std::string> hooks;  // for every cartridge ("*")
    std::vector<std::pair<std::string, std::vector<std::string>>> hooks_by_game;  // game code -> more
    std::vector<NativeDependency> dependencies;
    // What the library may hook on the cartridge `game_code`.
    std::vector<std::string> hooks_for(const std::string& game_code) const;
};

// The key of "library" for the platform the game runs on ("windows", "linux", "macos",
// "android").
const char* native_platform();
// Parses mod.json for `platform`. False with a message for the mod's author.
bool native_manifest_parse(const std::string& text, const char* platform, NativeManifest& out, std::string& error);
// Compares dotted versions ("1.10" > "1.9"); true when `have` >= `want`.
bool native_version_at_least(const std::string& have, const std::string& want);

// An enabled mod with a valid manifest, in load order.
struct NativeModSpec {
    std::string folder;  // name in mods/
    std::string dir;     // absolute path of the folder, with a trailing '/'
    NativeManifest manifest;
    ModKey key;
    std::vector<ModSetting> settings;
};

// Loads the libraries and runs their ie_mod_init (once, before the game runs). Refused while
// an online session is on (fair play). Returns how many mods were loaded.
size_t mods_native_load(const std::vector<NativeModSpec>& mods, bool online);
bool mods_native_active();
// Mixed into mods_fingerprint(): savestates keep return addresses of the mods' code.
uint64_t mods_native_fingerprint();
std::vector<std::string> mods_native_loaded();  // "id version", for the log and the menu

// Once a frame, from host_present.
void mods_native_frame(uint64_t frame);
// Once a frame, before the game reads them: the mods' input callbacks may change the buttons
// (DS bits, set = held) and the touch point. Returns true when a mod changed something.
bool mods_native_input(uint16_t& buttons, bool& touching, int& x, int& y);

struct NativeDraw {
    bool rect = false;
    float x = 0, y = 0, w = 0, h = 0;
    uint32_t rgba = 0;
    std::string text;
};
// What the mods asked to draw over the game this frame.
const std::vector<NativeDraw>& mods_native_draws();

void mods_native_shutdown();

}  // namespace ntr
