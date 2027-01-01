// Mods. Each mod is a folder or a .zip in mods/ next to the executable; the settings file
// enables them in order ([mods] enabled = name, name.zip), and when two mods replace the same
// thing the later one wins. Layout of a mod (ntr/package.h locates the root inside a zip;
// see docs/modding/MODS.md):
//
//   mod.ini              name, version, author, description, game = <game codes> (the
//                        versions it is made for, separated by commas: BEEF, BEBF; empty: any)
//   files/<path>         replaces the NitroFS file <path> (data_iz/...)
//   overlays/ovNNN.bin   replaces overlay NNN, given as loaded in RAM (decompressed); only
//                        bytes outside the recompiled code may differ from the original
//   arm9.bin.bps         a BPS patch over the main program (decompressed), for the texts that are
//                        only there; only its data may change (mod_program.h). Only as a patch: a
//                        whole arm9.bin is the game's own program, and a mod with one is refused
//   <either>.bps         a BPS patch over the original file (ntr/package.h), so a mod can ship
//                        its changes without the game's data
//   data.json            changes row by row, line by line, entry by entry inside the game's tables,
//                        texts and packs, which add up with the other mods' (mod_data.h)
//   data/                the files data.json names
//   letters.txt          the letters of the game it drew over in the fonts, and what they show now (game_text.h)
//   hd/fonts.json        TrueType fonts used to draw the game's letters above native
//                        resolution (text_hd.cpp), grouped in font sets:
//                        {"atkinson": {"name": "Atkinson", "fonts": {"FONT12": {"file":
//                        "hd/x.ttf", "codepoints": [character per glyph index, 0 for none]},
//                        ...}}, ...}
//   hd/textures/<name>.png  HD textures
//   settings.json        options the player can change (ntr/mod_settings.h); "hd_font"
//                        selects the font set ("default" keeps the game's letters). Without
//                        it, the first set is used.
//
// The game's package is never modified. Replacement files go through the game's file layer
// (game_files.h: mapped past the end of the image, a patched copy of the FAT points the game to
// them), and a patched copy of the overlay table gives the replaced overlays their size, so files
// may change size.
//
// Overlay code is recompiled ahead of time, so editing it in a mod would have no effect (or a
// partial one, through literal pools embedded in the generated code). Every replaced overlay
// is therefore compared with the original over the ranges the recompiler used
// (ModuleEntry::code), and any difference there rejects the mod.
#include <algorithm>
#include <atomic>
#include <cctype>
#include <cstdio>
#include <cstring>
#include <deque>
#include <functional>
#include <future>
#include <map>
#include <memory>
#include <mutex>
#include <set>
#include <system_error>
#include <thread>

#include <SDL3/SDL_stdinc.h>
#include <ntr/control_words.h>
#include <ntr/dialogue_box.h>
#include <ntr/field_menu.h>
#include <ntr/json.h>
#include <ntr/mod_settings.h>
#include <ntr/native_match.h>
#include <ntr/native_page.h>
#include <ntr/native_prematch.h>
#include <ntr/native_gains.h>
#include <ntr/native_order.h>
#include <ntr/native_stats.h>
#include <ntr/nitro.h>
#include <ntr/package.h>
#include <ntr/registry.h>
#include <ntr/runtime.h>

#include "closed_services.h"
#include "button_play.h"
#include "game.h"
#include "game_digest.h"
#include "game_files.h"
#include "game_text.h"
#include "known_dumps.h"
#include "match_chain.h"
#include "match_rules.h"
#include "mod_data.h"
#include "mod_program.h"
#include "mods_native.h"
#include "runtime.h"
#include "station.h"

namespace ntr {

namespace fs = std::filesystem;

namespace {

constexpr uint64_t kMaxFileSize = 0x10000000;  // 256 MiB
constexpr uint64_t kFnvOffset = 0xCBF29CE484222325ull;
// The DS Protect overlay (NTR_PROTECTED_OVERLAY, game_<game>.h) is stored encrypted and
// decrypted by the game at run time, so its original bytes cannot be compared (the recompiled
// code was made from the decrypted ones). Mods may not replace it. Builds without DS Protect
// leave NTR_PROTECTED_OVERLAY undefined (~0u never matches any overlay id).
#ifdef NTR_PROTECTED_OVERLAY
constexpr unsigned kProtectedOverlay = NTR_PROTECTED_OVERLAY;
#else
constexpr unsigned kProtectedOverlay = ~0u;
#endif
constexpr const char* kLettersFile = "letters.txt";

// A NitroFS file replaced by a mod.
struct ModFile {
    std::string path;  // NitroFS path
    uint16_t id;
    uint32_t size;
    const uint8_t* data;  // bytes in place (folder file or stored zip entry); null: built on read
    const ModPackage::Entry* entry;
    std::shared_ptr<const std::vector<uint8_t>> patch;  // a .bps applied over the original
    uint32_t base_start = 0, base_size = 0;             // file at these ROM offsets
};

// An overlay replaced by a mod.
struct ModOverlay {
    size_t index;  // into nitro_overlays()
    uint32_t id;
    std::vector<uint8_t> image;
    uint32_t ram_size;
};

struct Mod {
    std::string folder;  // name in mods/: a folder, or "name.zip"
    std::shared_ptr<ModPackage> package;
    std::vector<ModFile> files;
    std::vector<ModOverlay> overlays;
    Json data;                     // data.json; null: none
    std::vector<uint8_t> program;  // the main program with its data changed (arm9.bin.bps); empty: the game's
    std::vector<std::string> errors, warnings;
    std::string version;  // from mod.ini, for the log
    std::string description;  // from mod.ini, shown in the pause menu
    bool hd = false;       // has an hd/ folder (HD fonts or textures)
    bool music = false;    // has a music/ folder
    std::string name;      // [mod] name from mod.ini, else the folder
    ModKey key;            // keys its options: the folder, then the names they had before
    std::vector<ModSetting> settings;  // from settings.json
    ShownLetters letters;              // from letters.txt
    bool data_used = false;            // its data.json changed the game's files
    bool native = false;   // has a mod.json: a native mod (mods_native.h)
    NativeManifest manifest;
};

// A font set of hd/fonts.json, with the text_hd_load handle of each of its game fonts.
struct HdSet {
    std::string id;
    std::map<std::string, int> fonts;
};

// What stays known about each mod in use, in load order.
struct ActiveMod {
    std::string name, version, description;
    ModKey key;
    std::vector<ModSetting> settings;
    std::vector<HdSet> hd;
};
std::vector<ActiveMod> g_active_mods;
std::vector<std::string> g_left_out;  // mods_left_out_online
std::vector<std::string> g_refused;   // mods_refused

// A file of a mod in use that the runtime reads itself, when it needs it.
struct ModAsset {
    std::shared_ptr<ModPackage> package;
    const ModPackage::Entry* entry;
    std::string folder;
};
// HD textures of the mods in use (hd/textures/<name>.png), keyed by lower-case name; the
// last mod in load order providing a name wins.
std::map<std::string, ModAsset> g_hd_textures;

// Music tracks of the mods in use (music/<name>.wav), keyed by lower-case name; the last mod
// in load order providing a name wins.
std::map<std::string, ModAsset> g_music;

// Kept for the whole run at namespace scope so background workers (joined in ~ModsWorkers,
// constructed lazily during runtime) are always joined before g_mods is destroyed.
std::deque<Mod> g_mods;
const Mod* g_program_mod = nullptr;  // the mod whose main program is used, in g_mods
// Fingerprint of what the mods change (mods_fingerprint), worked out in the background from
// the start: reading every replaced file takes a moment and only savestates need it.
std::shared_future<uint64_t> g_fingerprint;
// The mods that change the game's files ("name v1.0"), in load order: the set a savestate
// slot folder belongs to.
std::vector<std::string> g_changing;
std::deque<std::vector<uint8_t>> g_owned;  // buffers the ROM overrides point into (FAT, overlay table)

// Owns all joinable background threads spawned by mods.cpp and joins them cleanly on shutdown
// (and automatically before namespace-scope statics such as g_mods and RomImage are destroyed).
struct ModsWorkers {
    std::mutex mutex;
    std::atomic<bool> stop{false};
    std::thread deferred_thread;
    std::thread fingerprint_thread;
    std::thread saved_texts_thread;
    bool saved_texts_started = false;

    ~ModsWorkers() { shutdown(); }

    void shutdown() {
        stop.store(true, std::memory_order_release);
        std::thread t_deferred;
        std::thread t_fingerprint;
        std::thread t_saved;
        {
            std::lock_guard lock(mutex);
            if (deferred_thread.joinable() && deferred_thread.get_id() != std::this_thread::get_id()) {
                t_deferred = std::move(deferred_thread);
            }
            if (fingerprint_thread.joinable() && fingerprint_thread.get_id() != std::this_thread::get_id()) {
                t_fingerprint = std::move(fingerprint_thread);
            }
            if (saved_texts_thread.joinable() && saved_texts_thread.get_id() != std::this_thread::get_id()) {
                t_saved = std::move(saved_texts_thread);
            }
        }
        if (t_deferred.joinable()) t_deferred.join();
        if (t_fingerprint.joinable()) t_fingerprint.join();
        if (t_saved.joinable()) t_saved.join();
    }
};

ModsWorkers& mods_workers() {
    static ModsWorkers workers;
    return workers;
}

// --- small helpers -------------------------------------------------------------------------

uint64_t fnv(uint64_t hash, const void* data, size_t size) {
    const auto* bytes = static_cast<const uint8_t*>(data);
    for (size_t i = 0; i < size; ++i) hash = (hash ^ bytes[i]) * 0x100000001B3ull;
    return hash;
}

std::string lower(std::string text) {
    for (char& c : text) c = char(std::tolower(uint8_t(c)));
    return text;
}

std::string trim(const std::string& text) {
    const size_t first = text.find_first_not_of(" \t");
    if (first == std::string::npos) return "";
    const size_t last = text.find_last_not_of(" \t");
    return text.substr(first, last - first + 1);
}

std::string hex32(uint32_t value) {
    char text[16];
    std::snprintf(text, sizeof text, "0x%08X", value);
    return text;
}

std::string mods_dir() { return host_data_path() + "mods/"; }

// Comma-separated list, trimmed, without empty items or repeats.
std::vector<std::string> split_list(const std::string& list) {
    std::vector<std::string> items;
    size_t start = 0;
    while (start <= list.size()) {
        size_t comma = list.find(',', start);
        if (comma == std::string::npos) comma = list.size();
        const std::string item = trim(list.substr(start, comma - start));
        if (!item.empty() && std::find(items.begin(), items.end(), item) == items.end()) items.push_back(item);
        start = comma + 1;
    }
    return items;
}

const ModuleEntry* recompiled_module(const std::string& name) {
    for (uint32_t i = 0; i < kRecompModuleCount; ++i) {
        if (name == kRecompModules[i].name) return &kRecompModules[i];
    }
    return nullptr;
}

// Case-insensitive suffix test; the name must be longer than the suffix.
bool has_suffix(const std::string& name, const char* suffix) {
    const size_t n = std::strlen(suffix);
    return name.size() > n && lower(name.substr(name.size() - n)) == suffix;
}

bool is_zip_name(const std::string& name) { return has_suffix(name, ".zip"); }

bool starts_with(const std::string& text, const char* prefix) { return text.rfind(prefix, 0) == 0; }

// mod.ini's "game": the game codes the mod is made for, separated by commas or spaces ("BEEF",
// "BEEF, BEBF"); empty fits every version. A mod made for one version may not fit the other:
// their data differ.
bool mod_fits_version(const std::string& games, const std::string& code) {
    if (trim(games).empty()) return true;
    std::string word;
    for (const char c : games + ",") {
        if (c == ',' || c == ' ' || c == '\t' || c == ';') {
            if (word == code) return true;
            word.clear();
        } else {
            word += c;
        }
    }
    return false;
}

// --- scanning a mod ------------------------------------------------------------------------

// State shared by the entry handlers of one scan. `error` is a single buffer reused by every
// package read and patch application of the scan.
struct Scan {
    Mod& mod;
    const ModPackage& pkg;
    const std::map<std::string, const NitroFile*>& by_path;
    const std::vector<NitroOverlay>& overlays;
    bool verify;
    std::string& error;
};

// files/<path> or files/<path>.bps.
void scan_file(Scan& s, const ModPackage::Entry& e, bool is_patch) {
    Mod& mod = s.mod;
    const std::string rel = e.path.substr(6, e.path.size() - 6 - (is_patch ? 4 : 0));
    const auto found = s.by_path.find(lower(rel));
    if (found == s.by_path.end()) {
        mod.warnings.push_back(e.path + L(" is not in the game (ignored)"));
        return;
    }
    const NitroFile& nf = *found->second;
    if (is_patch) {
        auto patch = std::make_shared<std::vector<uint8_t>>();
        uint64_t source_size = 0, target_size = 0;
        if (!s.pkg.read(e, *patch, s.error)) {
            mod.errors.push_back(s.error);
            return;
        }
        if (!bps_sizes(*patch, source_size, target_size) || target_size == 0 || target_size > kMaxFileSize) {
            mod.errors.push_back(e.path + L(" is not a valid BPS patch"));
            return;
        }
        if (nf.end < nf.start || source_size != nf.end - nf.start) {
            mod.errors.push_back(e.path + L(": the patch is for another version of that file"));
            return;
        }
        if (s.verify) {
            std::vector<uint8_t> original = rom_image().bytes(nf.start, nf.end - nf.start), result;
            if (!bps_apply(*patch, original.data(), original.size(), result, s.error)) {
                mod.errors.push_back(e.path + ": " + s.error);
                return;
            }
        }
        mod.files.push_back({nf.path, nf.id, uint32_t(target_size), nullptr, &e, patch, nf.start, nf.end - nf.start});
        return;
    }
    if (e.size == 0 || e.size > kMaxFileSize) {
        mod.errors.push_back(e.path + (e.size ? L(" is larger than 256 MiB")
                                              : L(" is empty")));
        return;
    }
    if (s.verify && s.pkg.is_zip()) {
        std::vector<uint8_t> bytes;
        if (!s.pkg.read(e, bytes, s.error)) {
            mod.errors.push_back(s.error);
            return;
        }
    }
    const uint8_t* in_place = s.pkg.direct(e);
    if (!in_place && !s.pkg.is_zip()) {
        mod.errors.push_back(L("could not read ") + e.path);
        return;
    }
    mod.files.push_back({nf.path, nf.id, uint32_t(e.size), in_place, &e, nullptr});
}

// overlays/ovNNN.bin or overlays/ovNNN.bin.bps.
void scan_overlay(Scan& s, const ModPackage::Entry& e, bool is_patch) {
    Mod& mod = s.mod;
    const std::string name = e.path.substr(9, e.path.size() - 9 - (is_patch ? 4 : 0));
    unsigned id = 0;
    char canonical[32] = {};
    if (std::sscanf(lower(name).c_str(), "ov%u", &id) == 1) std::snprintf(canonical, sizeof canonical, "ov%03u.bin", id);
    if (lower(name) != canonical) {
        mod.warnings.push_back(e.path + L(": expected overlays/ovNNN.bin (ignored)"));
        return;
    }
    const auto ov = std::find_if(s.overlays.begin(), s.overlays.end(), [&](const NitroOverlay& o) { return o.id == id; });
    char module_name[8];
    std::snprintf(module_name, sizeof module_name, "ov%03u", id);
    const ModuleEntry* module = recompiled_module(module_name);
    if (id == kProtectedOverlay) {
        mod.errors.push_back(e.path + L(": the copy protection overlay cannot be replaced"));
        return;
    }
    if (ov == s.overlays.end() || !module) {
        mod.errors.push_back(e.path + L(": the game has no overlay ") + std::to_string(id));
        return;
    }
    const std::vector<uint8_t> original = nitro_overlay_image(rom_image(), *ov);
    std::vector<uint8_t> image;
    if (!s.pkg.read(e, image, s.error) || image.empty() || original.empty()) {
        mod.errors.push_back(image.empty() && s.error.empty() ? L("could not read ") + e.path
                                                              : s.error);
        return;
    }
    if (is_patch) {
        const std::vector<uint8_t> patch = std::move(image);
        if (!bps_apply(patch, original.data(), original.size(), image, s.error) || image.empty()) {
            mod.errors.push_back(e.path + ": " +
                                 (s.error.empty() ? std::string(L("the patch is empty")) : s.error));
            return;
        }
    }
    if (image.size() > original.size() + 0x10000) {
        mod.errors.push_back(e.path + L(" is much larger than the original (") +
                             std::to_string(image.size()) + L(" bytes, the original has ") +
                             std::to_string(original.size()) + ")");
        return;
    }
    const uint32_t ram_size = uint32_t(std::max(image.size(), original.size()));
    // A shorter image keeps the original bytes for the rest of the slot.
    if (image.size() < original.size()) image.insert(image.end(), original.begin() + image.size(), original.end());
    // First byte inside the recompiled code ranges that differs, if any.
    std::string changed_at;
    for (uint32_t r = 0; r < module->code_count && changed_at.empty(); ++r) {
        const uint32_t begin = module->code[2 * r] - ov->ram_address;
        const uint32_t end = module->code[2 * r + 1] - ov->ram_address;
        for (uint32_t i = begin; i < end && i < original.size(); ++i) {
            if (image[i] != original[i]) {
                changed_at = hex32(ov->ram_address + i);
                break;
            }
        }
    }
    if (!changed_at.empty()) {
        mod.errors.push_back(e.path + L(" changes the game's code at ") + changed_at +
                             L(" (only the overlays' data can change)"));
        return;
    }
    mod.overlays.push_back({size_t(ov - s.overlays.begin()), id, std::move(image), ram_size});
}

// arm9.bin.bps, or a whole arm9.bin, which is refused.
void scan_program(Scan& s, const ModPackage::Entry& e, bool is_patch) {
    Mod& mod = s.mod;
    if (!is_patch) {
        mod.errors.push_back(e.path + L(" is the game's own program, which a mod cannot contain: ship arm9.bin.bps"));
        return;
    }
    if (e.size > kProgramPatchMaxSize) {
        mod.errors.push_back(e.path + L(" is not a valid BPS patch"));
        return;
    }
    std::vector<uint8_t> patch;
    if (!s.pkg.read(e, patch, s.error)) {
        mod.errors.push_back(s.error);
        return;
    }
    static const NitroProgram original = [] {
        NitroProgram program;
        nitro_main_program(rom_image(), program);
        return program;
    }();
    if (!mod_program_patch(original, patch, kRecompModules, kRecompModuleCount, mod.program, s.error)) {
        mod.errors.push_back(e.path + s.error);
    }
}

// The language folder of the game's data ("@" in data.json): that of its technique table, or of the interface.
const std::string& data_language() {
    static const std::string language = [] {
        for (const NitroFile& f : game_files()) {
            const std::string path = lower(f.path);
            constexpr std::string_view before = "data_iz/logic/", after = "/command.dat";
            if (path.size() > before.size() + after.size() && starts_with(path, before.data()) && has_suffix(path, after.data())) {
                return path.substr(before.size(), path.size() - before.size() - after.size());
            }
        }
        return std::string(game_version().ui_language);
    }();
    return language;
}

ModDataSource data_source(const Mod& mod) {
    ModDataSource source;
    source.language = data_language();
    source.original = [](const std::string& path) -> std::optional<ModBytes> {
        const NitroFile* f = game_file_find(path);
        return f ? std::optional(game_file_original(*f)) : std::nullopt;
    };
    source.current = [](const std::string& path) -> std::optional<ModBytes> {
        const NitroFile* f = game_file_find(path);
        return f ? std::optional(game_file_current(f->id)) : std::nullopt;
    };
    source.mod_file = [package = mod.package](const std::string& path, ModBytes& out, std::string& error) {
        const ModPackage::Entry* e = package->find(path);
        if (!e || e->size > kMaxFileSize) {
            error = path + (e ? L(" is larger than 256 MiB") : L(" is not in the mod"));
            return false;
        }
        return package->read(*e, out, error);
    };
    source.encode = game_text_encode;
    return source;
}

// data.json. The rows and entries are only looked at when the changes are put together (apply_data), or now with
// `verify`, over the cartridge's files alone.
void scan_data(Mod& mod, const ModPackage::Entry& e, bool verify, std::string& error) {
    std::vector<uint8_t> bytes;
    if (e.size > kModDataMaxSize) {
        mod.errors.push_back(e.path + L(" is larger than 16 MiB"));
        return;
    }
    if (!mod.package->read(e, bytes, error)) {
        mod.errors.push_back(error);
        return;
    }
    if (!json_parse(std::string(bytes.begin(), bytes.end()), mod.data, error)) {
        mod.errors.push_back(e.path + ": " + error);
        return;
    }
    if (mod.data.is_null()) mod.data = Json::object();
    if (!verify) return;
    ModDataSource source = data_source(mod);
    source.current = source.original;
    ModDataOwners owners;
    std::map<std::string, ModBytes> out;
    const ShownLetters others = std::exchange(shown_letters(), mod.letters);  // alone, as the rest here
    const bool applied = mod_data_apply(mod.data, mod.folder, source, owners, out, mod.warnings, error);
    shown_letters() = others;
    if (!applied) {
        mod.errors.push_back(e.path + ": " + error);
    }
}

// Reads a mod; problems are collected in its errors and warnings. With `verify` (the
// --check-mods report), every zipped file is inflated and every patch applied now; otherwise
// that happens when the game reads them.
Mod scan_mod(const std::string& folder, const std::map<std::string, const NitroFile*>& by_path,
             const std::vector<NitroOverlay>& overlays, bool verify) {
    Mod mod;
    mod.folder = folder;
    mod.package = std::make_shared<ModPackage>();
    const bool plain_name = !folder.empty() && folder != "." && folder != ".." &&
                            folder.find_first_of("/\\:") == std::string::npos;
    if (!plain_name) {
        mod.errors.push_back(L("not in mods/ (a folder or a .zip)"));
        return mod;
    }
    std::error_code ec;
    const fs::path location = fs_path(mods_dir() + folder);
    const bool is_folder = fs::is_directory(location, ec);
    if (!is_folder && !(is_zip_name(folder) && fs::is_regular_file(location, ec))) {
        mod.errors.push_back(L("not in mods/ (a folder or a .zip)"));
        return mod;
    }
    if (folder.find(',') != std::string::npos) {
        mod.errors.push_back(L("the name cannot have a comma"));
    }
    std::string error;
    if (!mod.package->open(mods_dir() + folder, error)) {
        mod.errors.push_back(error);
        return mod;
    }
    const ModPackage& pkg = *mod.package;

    // mod.ini
    std::vector<uint8_t> bytes;
    Config ini;
    const ModPackage::Entry* ini_entry = pkg.find("mod.ini");
    if (!ini_entry || !pkg.read(*ini_entry, bytes, error)) {
        mod.errors.push_back(L("mod.ini is missing"));
    } else {
        ini_parse(std::string(bytes.begin(), bytes.end()), folder + "/mod.ini", ini);
        const std::string game = ini.get("mod", "game");
        if (!mod_fits_version(game, game_version().game_code)) {
            mod.errors.push_back(L("the mod is for another game (") + game + ")");
        }
    }
    mod.version = ini.get("mod", "version");
    mod.description = ini.get("mod", "description");
    const std::string ini_name = ini.get("mod", "name");
    mod.name = ini_name.empty() ? folder : ini_name;
    mod.key = mod_key(folder, ini_name, ini.get("mod", "former_names"));

    // settings.json
    if (const ModPackage::Entry* e = pkg.find(kModSettingsFile); e && pkg.read(*e, bytes, error)) {
        std::string problem;
        if (!mod_settings_parse(std::string(bytes.begin(), bytes.end()), mod.settings, problem)) {
            mod.warnings.push_back(std::string(kModSettingsFile) + ": " + problem + L(" (options ignored)"));
        }
    }

    // letters.txt: what the letters it drew over in the game's fonts show
    if (const ModPackage::Entry* e = pkg.find(kLettersFile); e && pkg.read(*e, bytes, error)) {
        std::vector<int> bad = read_letters(std::string(bytes.begin(), bytes.end()), mod.letters);
        if (bad.size() > 8) bad.resize(8);  // another encoding: every line
        for (const int line : bad) mod.warnings.push_back(std::string(kLettersFile) + ": line " + std::to_string(line) + " is not \"\u00E0 = \u0105\"");
    }

    // mod.json: a native mod (code in a shared library, mods_native.h). It must be a folder:
    // the library is loaded from the disk, never from inside a .zip.
    if (const ModPackage::Entry* e = pkg.find(kNativeManifestFile); e && pkg.read(*e, bytes, error)) {
        mod.native = true;
        std::string problem;
        if (!is_folder) {
            mod.errors.push_back(L("a mod with code (mod.json) must be a folder, not a .zip"));
        } else if (!native_manifest_parse(std::string(bytes.begin(), bytes.end()), native_platform(), mod.manifest, problem)) {
            mod.errors.push_back(problem);
        } else {
            const auto& games = mod.manifest.games;
            if (!games.empty() && std::find(games.begin(), games.end(), game_version().game_code) == games.end()) {
                mod.errors.push_back(L("the mod is for another game (") + mod.manifest.games.front() + ")");
            } else if (!fs::is_regular_file(fs_path(mods_dir() + folder + "/" + mod.manifest.library), ec)) {
                mod.errors.push_back(L("the mod's library is missing: ") + mod.manifest.library);
            }
        }
    }

    if (const ModPackage::Entry* e = pkg.find(kModDataFile)) scan_data(mod, *e, verify, error);

    Scan scan{mod, pkg, by_path, overlays, verify, error};
    std::map<std::string, std::string> replaced_by;  // replaced target (lower case) -> entry path
    for (const ModPackage::Entry& e : pkg.entries()) {
        const std::string lpath = lower(e.path);
        const bool is_patch = has_suffix(lpath, ".bps");
        const std::string target = is_patch ? lpath.substr(0, lpath.size() - 4) : lpath;
        const auto [previous, inserted] = replaced_by.emplace(target, e.path);
        if (!inserted) {
            mod.errors.push_back(previous->second + L(" and ") + e.path +
                                 L(" replace the same file (keep only one)"));
            continue;
        }
        if (target == "arm9.bin" || (!is_patch && has_suffix(target, "/arm9.bin"))) {
            scan_program(scan, e, is_patch);
        } else if (starts_with(lpath, "files/")) {
            scan_file(scan, e, is_patch);
        } else if (starts_with(lpath, "overlays/")) {
            scan_overlay(scan, e, is_patch);
        } else if (starts_with(lpath, "hd/")) {
            mod.hd = true;  // fonts are loaded by load_hd_fonts, textures by apply_mods
        } else if (starts_with(lpath, "music/")) {
            mod.music = true;  // registered by apply_mods, read when the track plays
            if (!has_suffix(lpath, ".wav") || lpath.find('/', 6) != std::string::npos) {
                mod.warnings.push_back(e.path + L(" is not a music/<track>.wav file (ignored)"));
            }
        } else if (starts_with(lpath, "data/")) {
            // the files data.json names
        } else if (starts_with(lpath, "native/") || starts_with(lpath, "src/")) {
            // a native mod's libraries and their sources (mod.json)
        } else if (lpath.find('/') != std::string::npos) {
            mod.warnings.push_back(e.path + L(" is outside files/, data/, overlays/, hd/ and music/ (ignored)"));
        }
        // Files beside mod.ini (readme, pictures) are not for the game.
    }
    if (mod.files.empty() && mod.overlays.empty() && mod.program.empty() && mod.data.is_null() && !mod.hd && !mod.music && !mod.native && mod.errors.empty()) {
        mod.warnings.push_back(L("the mod changes nothing"));
    }
    return mod;
}

// File system calls throw on names that are not valid UTF-8 (a settings file saved in another
// encoding): the mod gets an error and the game starts without it.
Mod scan(const std::string& folder, const std::map<std::string, const NitroFile*>& by_path,
         const std::vector<NitroOverlay>& overlays, bool verify) {
    try {
        return scan_mod(folder, by_path, overlays, verify);
    } catch (const std::exception& e) {
        Mod mod;
        mod.folder = folder;
        mod.errors.push_back(L("could not read the mod (is the settings file in UTF-8?): ") +
                             std::string(e.what()));
        return mod;
    }
}

struct GameTables {
    std::vector<NitroFile> files;
    std::map<std::string, const NitroFile*> by_path;  // keyed by lower-case path
    std::vector<NitroOverlay> overlays;
};

GameTables read_game() {
    GameTables game;
    game.files = game_files();
    for (const NitroFile& f : game.files) game.by_path[lower(f.path)] = &f;
    game.overlays = nitro_overlays(rom_image());
    return game;
}

std::vector<std::string> enabled_list(const Config& config) {
    // SDL_getenv returns UTF-8 on Windows as well.
    if (const char* env = SDL_getenv("NTR_MODS")) return split_list(env);
    return split_list(config.get("mods", "enabled"));
}

// Decides which mod provides each file, each overlay and the main program (the later mod wins) and warns the mod
// that overrides an earlier one.
template <typename ModContainer>
void resolve(ModContainer& mods, std::map<uint16_t, const ModFile*>& files,
             std::map<size_t, const ModOverlay*>& overlays, const Mod*& program) {
    std::map<uint16_t, std::string> file_owner;
    std::map<size_t, std::string> overlay_owner;
    for (Mod& mod : mods) {
        if (!mod.errors.empty()) continue;
        for (const ModFile& f : mod.files) {
            const auto owner = file_owner.find(f.id);
            if (owner != file_owner.end()) {
                mod.warnings.push_back(f.path + L(" is also in ") + owner->second +
                                       L("; this mod's wins"));
            }
            file_owner[f.id] = mod.folder;
            files[f.id] = &f;
        }
        for (const ModOverlay& o : mod.overlays) {
            const auto owner = overlay_owner.find(o.index);
            if (owner != overlay_owner.end()) {
                mod.warnings.push_back(L("overlay ") + std::to_string(o.id) + L(" is also in ") +
                                       owner->second + L("; this mod's wins"));
            }
            overlay_owner[o.index] = mod.folder;
            overlays[o.index] = &o;
        }
        if (!mod.program.empty()) {
            if (program) mod.warnings.push_back(std::string("arm9.bin") + L(" is also in ") + program->folder + L("; this mod's wins"));
            program = &mod;
        }
    }
}

// --- texts stored in the save ---------------------------------------------------------------
// The save stores the top screen's place, label ("もくてき") and objective as text rather than
// as an index. A save made with a translation therefore shows "?" without it (the original
// font lacks those codes), and an older save shows Japanese with it. All of these texts come
// from event script instructions (data_iz/script/eve.pkb), so every version is known: the
// game's, and that of each mod in mods/, enabled or not. A stored text that matches none of
// the scripts in use is replaced by the text of the same instruction in the scripts in use
// (saved_text_fix, called where the top screen draws it).

constexpr const char* kEventIndex = "data_iz/script/eve.pkh";
constexpr const char* kEvents = "data_iz/script/eve.pkb";

struct SavedTexts {
    std::map<std::string, std::string> replace;  // text from another version -> text in use
    std::set<std::string> in_use;
};
std::shared_future<std::shared_ptr<const SavedTexts>> g_saved_texts;

#ifdef NTR_IE3_JP_TEXT_HOOKS
// Opcodes whose record 3 is an objective ("さあ　これが最終決戦だ！" belongs to a 0x201A).
constexpr uint16_t kObjectiveOps[] = {0x2019, 0x201A, 0x201C, 0x201D, 0x2024};

uint16_t le16(const std::vector<uint8_t>& d, size_t at) { return uint16_t(d[at] | d[at + 1] << 8); }

// The texts that can end up in a save, keyed by (event, instruction id, record): the place
// (record 3 of opcode 0x4037; record 2 is the map), the label (record 2 of 0x402F) and the
// objective (record 3 of the kObjectiveOps). Script code: [u16 id][u16 size][u16 opcode]...;
// records: [u16 id][u8 index][u8 size][text, NUL] (tools/ntr/text.py).
std::map<uint64_t, std::string> saved_strings(const std::vector<uint8_t>& pkh, const std::vector<uint8_t>& pkb,
                                              const std::atomic<bool>& stop) {
    std::map<uint64_t, std::string> texts;
    if (pkh.size() < 0x30 || std::memcmp(pkh.data(), "PackNum", 7) != 0) return texts;
    std::vector<uint8_t> script;
    for (size_t entry = 0x30; entry + 12 <= pkh.size(); entry += 12) {
        if (stop.load(std::memory_order_acquire)) return texts;
        const uint32_t key = load32(&pkh[entry]);
        const uint32_t offset = load32(&pkh[entry + 4]);
        const uint32_t size = load32(&pkh[entry + 8]);
        if (!lz10_decompress(pkb, offset, size, script) || script.size() < 0x20 ||
            std::memcmp(script.data(), "SSD\0", 4) != 0) {
            continue;
        }
        const size_t code_size = load32(&script[16]);
        const size_t data_size = load32(&script[20]);
        const size_t code_end = 0x20 + code_size;
        if (code_end > script.size()) continue;
        std::map<uint16_t, uint16_t> opcode_of;  // instruction id -> opcode
        for (size_t at = 0x20; at + 6 <= code_end;) {
            const uint16_t length = le16(script, at + 2);
            if (length < 4) break;
            opcode_of.emplace(le16(script, at), le16(script, at + 4));
            at += length;
        }
        const size_t data_end = std::min(script.size(), code_end + data_size);
        for (size_t at = code_end; at + 4 <= data_end;) {
            const uint16_t id = le16(script, at);
            const uint8_t index = script[at + 2];
            const uint8_t length = script[at + 3];
            if (length < 4) break;
            const auto op = opcode_of.find(id);
            const uint16_t opcode = op == opcode_of.end() ? 0 : op->second;
            const bool objective = index == 3 && std::find(std::begin(kObjectiveOps), std::end(kObjectiveOps), opcode) !=
                                                     std::end(kObjectiveOps);
            const bool place = opcode == 0x4037 && index == 3;
            const bool label = opcode == 0x402F && index == 2;
            if (place || label || objective) {
                const char* text = reinterpret_cast<const char*>(&script[at + 4]);
                const size_t limit = std::min<size_t>(length - 4, data_end - at - 4);
                texts[uint64_t(key) << 24 | uint64_t(id) << 8 | index] = std::string(text, strnlen(text, limit));
            }
            at += length;
        }
    }
    return texts;
}

// The file as a mod provides it (whole, or as a patch over the game's); false when the mod
// does not change it.
bool mod_file_bytes(const ModPackage& pkg, const NitroFile& nf, std::vector<uint8_t>& out) {
    std::string error;
    if (const ModPackage::Entry* whole = pkg.find("files/" + nf.path)) return pkg.read(*whole, out, error);
    const ModPackage::Entry* patch_entry = pkg.find("files/" + nf.path + ".bps");
    std::vector<uint8_t> patch;
    if (!patch_entry || !pkg.read(*patch_entry, patch, error)) return false;
    const std::vector<uint8_t> original = game_file_original(nf);
    return bps_apply(patch, original.data(), original.size(), out, error);
}

std::shared_ptr<const SavedTexts> build_saved_texts(const std::vector<std::string>& in_use,
                                                    const std::atomic<bool>& stop) {
    auto result = std::make_shared<SavedTexts>();
    const NitroFile* index_file = game_file_find(kEventIndex);
    const NitroFile* events_file = game_file_find(kEvents);
    if (!index_file || !events_file) return result;

    struct Scripts {
        std::vector<uint8_t> pkh, pkb;  // empty: the game's
    };
    const Scripts original{game_file_original(*index_file), game_file_original(*events_file)};
    std::map<std::string, Scripts> by_mod;  // every mod in mods/ that changes the scripts
    std::error_code ec;
    for (const auto& entry : fs::directory_iterator(fs_path(mods_dir()), ec)) {
        if (stop.load(std::memory_order_acquire)) return result;
        const std::string name = utf8_string(entry.path().filename());
        if (name[0] == '.') continue;
        if (!(entry.is_directory(ec) || (entry.is_regular_file(ec) && is_zip_name(name)))) continue;
        ModPackage pkg;
        std::string error;
        Scripts scripts;
        if (!pkg.open(mods_dir() + name, error)) continue;
        const bool has_index = mod_file_bytes(pkg, *index_file, scripts.pkh);
        const bool has_events = mod_file_bytes(pkg, *events_file, scripts.pkb);
        if (has_index || has_events) by_mod[name] = std::move(scripts);
    }
    if (stop.load(std::memory_order_acquire)) return result;
    auto strings_of = [&](const Scripts& v) {
        return saved_strings(v.pkh.empty() ? original.pkh : v.pkh, v.pkb.empty() ? original.pkb : v.pkb, stop);
    };
    // The scripts in use: file by file, the last enabled mod that has it, as in mods_apply.
    Scripts current;
    for (const std::string& folder : in_use) {
        const auto it = by_mod.find(folder);
        if (it == by_mod.end()) continue;
        if (!it->second.pkh.empty()) current.pkh = it->second.pkh;
        if (!it->second.pkb.empty()) current.pkb = it->second.pkb;
    }
    const std::map<uint64_t, std::string> now = strings_of(current);
    if (stop.load(std::memory_order_acquire)) return result;
    for (const auto& item : now) result->in_use.insert(item.second);
    std::vector<std::map<uint64_t, std::string>> versions{strings_of(original)};
    for (const auto& item : by_mod) {
        if (stop.load(std::memory_order_acquire)) return result;
        versions.push_back(strings_of(item.second));
    }
    for (const auto& version : versions) {
        for (const auto& [key, text] : version) {
            const auto current_text = now.find(key);
            if (current_text != now.end() && !result->in_use.count(text)) result->replace.emplace(text, current_text->second);
        }
    }
    return result;
}
#endif  // NTR_IE3_JP_TEXT_HOOKS

void saved_texts_start(std::vector<std::string> in_use, bool overrides_text) {
    if (!mods_saved_texts_should_start(overrides_text)) {
        (void)in_use;
        return;
    }
#ifdef NTR_IE3_JP_TEXT_HOOKS
    ModsWorkers& workers = mods_workers();
    workers.stop.store(false, std::memory_order_release);
    auto promise = std::make_shared<std::promise<std::shared_ptr<const SavedTexts>>>();
    g_saved_texts = promise->get_future().share();
    std::thread prev;
    {
        std::lock_guard lock(workers.mutex);
        workers.saved_texts_started = true;
        prev = std::move(workers.saved_texts_thread);
        workers.saved_texts_thread = std::thread([in_use = std::move(in_use), promise, &stop = workers.stop]() {
            try {
                auto texts = build_saved_texts(in_use, stop);
                if (!stop.load(std::memory_order_acquire)) {
                    NTR_LOG("[mods] texts kept in saves: %zu of other versions known\n", texts->replace.size());
                }
                promise->set_value(std::move(texts));
            } catch (const std::exception& e) {  // an invalid file name in mods/
                NTR_LOG("[mods] texts kept in saves: %s\n", e.what());
                promise->set_value(std::make_shared<SavedTexts>());
            }
        });
    }
    if (prev.joinable()) prev.join();
#endif
}

// --- applying the mods ---------------------------------------------------------------------

// Loads every font set of hd/fonts.json of a mod in use (the player can switch sets from the
// pause menu).
std::vector<HdSet> load_hd_fonts(const Mod& mod) {
    std::vector<HdSet> sets;
    if (!mod.hd || !mod.errors.empty()) return sets;
    const ModPackage& pkg = *mod.package;
    const ModPackage::Entry* fonts_json = pkg.find("hd/fonts.json");
    if (!fonts_json) return sets;  // HD textures only
    std::vector<uint8_t> bytes;
    std::string error;
    Json doc;
    const bool ok = pkg.read(*fonts_json, bytes, error) &&
                    json_parse(std::string(bytes.begin(), bytes.end()), doc, error) && doc.is_object();
    if (!ok) {
        NTR_LOG("[mods] %s: hd/fonts.json: %s\n", mod.folder.c_str(), error.c_str());
        return sets;
    }
    for (const auto& [set_id, set] : doc.members()) {
        HdSet& loaded = sets.emplace_back();
        loaded.id = set_id;
        for (const auto& [font_name, font] : set.get("fonts").members()) {
            const std::string& file = font.get("file").as_string();
            std::vector<uint32_t> codepoints;
            for (const Json& cp : font.get("codepoints").items()) codepoints.push_back(uint32_t(cp.as_number()));
            const ModPackage::Entry* ttf_entry = pkg.find(file);
            std::vector<uint8_t> ttf;
            if (!ttf_entry || !pkg.read(*ttf_entry, ttf, error)) {
                NTR_LOG("[mods] %s: hd/fonts.json: %s/%s: no file \"%s\"\n", mod.folder.c_str(), set_id.c_str(),
                        font_name.c_str(), file.c_str());
                continue;
            }
            const int handle = text_hd_load(font_name, std::move(ttf), std::move(codepoints));
            if (handle < 0) {
                NTR_LOG("[mods] %s: hd/fonts.json: %s/%s: not a font of the game, or not a TrueType font\n",
                        mod.folder.c_str(), set_id.c_str(), font_name.c_str());
                continue;
            }
            loaded.fonts[font_name] = handle;
        }
        NTR_LOG("[mods] %s: HD text \"%s\" (%s), %zu fonts\n", mod.folder.c_str(), set_id.c_str(),
                set.get("name").as_string().c_str(), loaded.fonts.size());
    }
    return sets;
}

// Registers the mod's hd/textures/<name>.png files; returns how many names it added.
size_t register_hd_textures(const Mod& mod) {
    static const std::string kDir = "hd/textures/";
    const size_t before = g_hd_textures.size();
    for (const ModPackage::Entry& e : mod.package->entries()) {
        const std::string lpath = lower(e.path);
        if (!starts_with(lpath, kDir.c_str()) || lpath.size() <= kDir.size() + 4) continue;
        if (lpath.compare(lpath.size() - 4, 4, ".png") != 0) continue;
        if (lpath.find('/', kDir.size()) != std::string::npos) continue;  // no subfolders
        g_hd_textures[lpath.substr(kDir.size(), lpath.size() - kDir.size() - 4)] = {mod.package, &e, mod.folder};
    }
    return g_hd_textures.size() - before;
}

// Registers the mod's music/<name>.wav files; returns how many names it added.
size_t register_music(const Mod& mod) {
    static const std::string kDir = "music/";
    const size_t before = g_music.size();
    for (const ModPackage::Entry& e : mod.package->entries()) {
        const std::string lpath = lower(e.path);
        if (!starts_with(lpath, kDir.c_str()) || lpath.size() <= kDir.size() + 4 || !has_suffix(lpath, ".wav")) continue;
        if (lpath.find('/', kDir.size()) != std::string::npos) continue;  // no subfolders
        g_music[lpath.substr(kDir.size(), lpath.size() - kDir.size() - 4)] = {mod.package, &e, mod.folder};
    }
    return g_music.size() - before;
}

// A replaced file whose bytes must be built (inflated from a zip, or patched) before the
// game can read them: by the background thread, or by the first read, whichever comes first.
struct DeferredFile {
    std::once_flag once;
    std::vector<uint8_t> data;
    std::shared_ptr<ModPackage> package;
    const ModFile* file;
    std::string folder;

    const uint8_t* get() {
        std::call_once(once, [this] {
            std::string error;
            bool ok;
            if (file->patch) {
                const std::vector<uint8_t> original = rom_image().bytes(file->base_start, file->base_size);
                ok = bps_apply(*file->patch, original.data(), original.size(), data, error);
                if (!ok) error = file->entry->path + ": " + error;
            } else {
                ok = package->read(*file->entry, data, error);
            }
            if (!ok || data.size() != file->size) {
                NTR_LOG("[mods] %s: error: %s\n", folder.c_str(), error.c_str());
                data.assign(file->size, 0);  // read as zeros rather than crash
            }
        });
        return data.data();
    }
};

// What a replaced file holds, whatever the folder of its mod is called and whenever it was
// copied or written again (the launcher's editor rewrites its patches, a kit copies its mods):
// the CRC-32 of its bytes, which a zip's directory already gives, or of its patch.
uint64_t content_key(const ModFile& f, const ModPackage& package) {
    uint32_t crc = 0;
    if (f.patch) crc = crc32(f.patch->data(), f.patch->size());
    else if (package.is_zip()) crc = f.entry->crc;
    else if (f.data) crc = crc32(f.data, f.size);
    return uint64_t(f.patch ? 1 : 0) << 63 | uint64_t(f.size) << 32 | crc;
}

// Starts working out mods_fingerprint: each replaced file and overlay and the main program with what they hold, so
// the same game files give the same fingerprint, whatever the order of the list, the names of
// the mods' folders or the dates of their files. Mods that only bring HD fonts, textures or
// music do not count. Also notes the mods that change the game's files (g_changing).
void start_fingerprint(const std::deque<Mod>& mods, const std::map<uint16_t, const ModFile*>& files,
                       const std::map<size_t, const ModOverlay*>& overlays, const Mod* program, uint64_t data) {
    std::vector<std::pair<const ModFile*, std::shared_ptr<ModPackage>>> winners;
    for (const Mod& mod : mods) {
        bool changes = &mod == program || mod.data_used;
        for (const ModFile& f : mod.files) {
            const auto w = files.find(f.id);
            if (w == files.end() || w->second != &f) continue;
            winners.emplace_back(&f, mod.package);
            changes = true;
        }
        for (const ModOverlay& o : mod.overlays) {
            const auto w = overlays.find(o.index);
            changes |= w != overlays.end() && w->second == &o;
        }
        if (changes) g_changing.push_back(mod.version.empty() ? mod.name : mod.name + " v" + mod.version);
    }
    std::sort(winners.begin(), winners.end(), [](const auto& a, const auto& b) { return a.first->id < b.first->id; });
    std::vector<std::pair<size_t, const ModOverlay*>> images(overlays.begin(), overlays.end());
    ModsWorkers& workers = mods_workers();
    workers.stop.store(false, std::memory_order_release);
    auto promise = std::make_shared<std::promise<uint64_t>>();
    g_fingerprint = promise->get_future().share();
    std::thread prev;
    {
        std::lock_guard lock(workers.mutex);
        prev = std::move(workers.fingerprint_thread);
        workers.fingerprint_thread = std::thread(
            [winners = std::move(winners), images = std::move(images), program, data, promise, &stop = workers.stop] {
                uint64_t fingerprint = kFnvOffset;
                for (const auto& [f, package] : winners) {
                    if (stop.load(std::memory_order_acquire)) {
                        promise->set_value(0);
                        return;
                    }
                    const uint64_t key = content_key(*f, *package);
                    fingerprint = fnv(fingerprint, &f->id, sizeof f->id);
                    fingerprint = fnv(fingerprint, &key, sizeof key);
                }
                for (const auto& [index, o] : images) {
                    if (stop.load(std::memory_order_acquire)) {
                        promise->set_value(0);
                        return;
                    }
                    const uint64_t at = index;
                    fingerprint = fnv(fingerprint, &at, sizeof at);
                    fingerprint = fnv(fingerprint, o->image.data(), o->image.size());
                }
                if (program) {
                    const uint32_t crc = crc32(program->program.data(), program->program.size());
                    fingerprint = fnv(fingerprint, "arm9", 4);
                    fingerprint = fnv(fingerprint, &crc, sizeof crc);
                }
                if (data) fingerprint = fnv(fingerprint, &data, sizeof data);
                promise->set_value(fingerprint == 0 ? 1 : fingerprint);  // 0 means the game's own files
            });
    }
    if (prev.joinable()) prev.join();
}

// Puts the data.json of every mod in use together, in the order of the list, over the files as the whole files and
// the patches left them. Returns what they wrote as a hash, 0 when nothing changed.
uint64_t apply_data(bool& overrides_text) {
    ModDataOwners owners;
    std::map<std::string, uint64_t> written;  // path -> hash of its last version
    for (Mod& mod : g_mods) {
        if (!mod.errors.empty() || mod.data.is_null()) continue;
        std::map<std::string, ModBytes> out;
        std::vector<std::string> warnings;
        std::string error;
        if (!mod_data_apply(mod.data, mod.folder, data_source(mod), owners, out, warnings, error)) {
            NTR_LOG("[mods] %s: error: %s: %s (its other files stay on)\n", mod.folder.c_str(), kModDataFile, error.c_str());
            g_refused.push_back(mod.name);
            continue;
        }
        for (const std::string& w : warnings) NTR_LOG("[mods] %s: %s: %s\n", mod.folder.c_str(), kModDataFile, w.c_str());
        for (auto& [path, bytes] : out) {
            const NitroFile* f = game_file_find(path);
            const std::string lpath = lower(f->path);
            if (lpath == kEventIndex || lpath == kEvents) overrides_text = true;
            written[lpath] = fnv(kFnvOffset, bytes.data(), bytes.size());
            const ModBytes& kept = g_owned.emplace_back(std::move(bytes));
            game_file_replace(f->id, uint32_t(kept.size()), [data = kept.data()] { return data; }, "mod:" + mod.folder);
            mod.data_used = true;
        }
        NTR_LOG("[mods] %s: data.json changes %zu files\n", mod.folder.c_str(), out.size());
    }
    if (written.empty()) return 0;
    uint64_t hash = kFnvOffset;
    for (const auto& [path, content] : written) {
        hash = fnv(hash, path.data(), path.size());
        hash = fnv(hash, &content, sizeof content);
    }
    return hash ? hash : 1;
}

struct AppliedMods {
    std::vector<std::string> in_use;
    bool overrides_text = false;
};

// Returns the folders of the mods in use (in load order) and whether any active mod replaces
// the event script files used by saved_text_fix().
AppliedMods apply_mods() {
    const std::vector<std::string> enabled = enabled_list(host_config());
    if (enabled.empty()) return {};
    GameTables game = read_game();
    if (game.files.empty()) {
        NTR_LOG("[mods] the file table of the game could not be read; mods are off\n");
        return {};
    }
    // Online, everyone plays the same game: a mod that replaces files or code of the game (the
    // randomizer, a translation) is left out. HD text, HD textures and music stay.
    const bool online = host_online_session();
    for (const std::string& folder : enabled) {
        Mod mod = scan(folder, game.by_path, game.overlays, false);
        if (online && (!mod.files.empty() || !mod.overlays.empty() || !mod.program.empty() || !mod.data.is_null())) {
            NTR_LOG("[mods] %s is off online (fair play): it changes the game's files\n", mod.folder.c_str());
            g_left_out.push_back(mod.name);
            continue;
        }
        g_mods.push_back(std::move(mod));
    }
    std::map<uint16_t, const ModFile*> files;
    std::map<size_t, const ModOverlay*> overlays;
    resolve(g_mods, files, overlays, g_program_mod);

    std::string summary;
    AppliedMods applied;
    for (const Mod& mod : g_mods) {
        for (const std::string& w : mod.warnings) NTR_LOG("[mods] %s: %s\n", mod.folder.c_str(), w.c_str());
        for (const std::string& e : mod.errors) NTR_LOG("[mods] %s: error: %s\n", mod.folder.c_str(), e.c_str());
        if (!mod.errors.empty()) {
            NTR_LOG("[mods] %s is off because of the errors above\n", mod.folder.c_str());
            g_refused.push_back(mod.name.empty() ? mod.folder : mod.name);
            continue;
        }
        const bool versioned = !mod.version.empty();
        NTR_LOG("[mods] %s%s%s: %zu files, %zu overlays\n", mod.folder.c_str(), versioned ? " v" : "",
                mod.version.c_str(), mod.files.size(), mod.overlays.size());
        applied.in_use.push_back(mod.folder);
        if (!summary.empty()) summary += ", ";
        summary += mod.folder;
        if (versioned) summary += " v" + mod.version;
    }
    session_info("mods", summary.empty() ? "none" : summary);
    for (const Mod& mod : g_mods) {
        if (!mod.errors.empty()) continue;
        for (const auto& [letter, shown] : mod.letters) shown_letters()[letter] = shown;
        g_active_mods.push_back({mod.name, mod.version, mod.description, mod.key, mod.settings, load_hd_fonts(mod)});
        if (const size_t added = register_hd_textures(mod)) {
            NTR_LOG("[mods] %s: %zu HD textures\n", mod.folder.c_str(), added);
        }
        if (const size_t added = register_music(mod)) {
            NTR_LOG("[mods] %s: %zu music tracks\n", mod.folder.c_str(), added);
        }
    }
    // Choices stored by older versions under the mod's name move under its id.
    host_config_edit([](Config& config) {
        bool changed = false;
        for (const ActiveMod& mod : g_active_mods) changed = mod_settings_migrate(config, mod.key, mod.settings) || changed;
        return changed;
    });
    mods_apply_settings(host_config());
    std::vector<NativeModSpec> native;
    for (const Mod& mod : g_mods) {
        if (!mod.errors.empty() || !mod.native) continue;
        if (online) g_left_out.push_back(mod.name);
        native.push_back({mod.folder, mods_dir() + mod.folder + "/", mod.manifest, mod.key, mod.settings});
    }
    if (mods_native_load(native, online) > 0) {
        // Their code changes the game: the savestates' folder lists them too (savestate.cpp).
        const std::vector<std::string> loaded = mods_native_loaded();
        for (const NativeModSpec& n : native) {
            const std::string id = n.manifest.id + " " + n.manifest.version;
            if (std::find(loaded.begin(), loaded.end(), id) == loaded.end()) continue;
            for (const Mod& mod : g_mods) {
                if (mod.folder == n.folder) g_changing.push_back(mod.version.empty() ? mod.name : mod.name + " v" + mod.version);
            }
        }
    }
    const bool any_data = std::any_of(g_mods.begin(), g_mods.end(), [](const Mod& m) { return m.errors.empty() && !m.data.is_null(); });
    if (files.empty() && overlays.empty() && !g_program_mod && !any_data) return applied;
    if (g_program_mod) NTR_LOG("[mods] the main program's data comes from %s\n", g_program_mod->folder.c_str());

    for (const auto& [id, f] : files) {
        (void)id;
        const std::string lpath = lower(f->path);
        if (lpath == kEventIndex || lpath == kEvents) {
            applied.overrides_text = true;
            break;
        }
    }

    // The files go through the game's file layer (game_files.h), which points a copy of the FAT
    // at them; the overlays also need a copy of the overlay table (their size in RAM, stored
    // uncompressed).
    const RomImage& rom = rom_image();
    const uint32_t ovt_offset = rom.read32(0x50), ovt_size = rom.read32(0x54);
    std::vector<uint8_t>& ovt = g_owned.emplace_back(rom.bytes(ovt_offset, ovt_size));
    auto map_file = [&](uint16_t id, uint32_t size, std::function<const uint8_t*()> load, const std::string& origin) {
        return game_file_replace(id, size, std::move(load), "mod:" + origin);
    };
    std::vector<std::shared_ptr<DeferredFile>> deferred;
    for (const Mod& mod : g_mods) {
        for (const ModFile& f : mod.files) {
            const auto winner = files.find(f.id);
            if (winner == files.end() || winner->second != &f) continue;  // mod off, or overridden later
            std::function<const uint8_t*()> load = [data = f.data] { return data; };
            if (!f.data) {
                auto d = std::make_shared<DeferredFile>();
                d->package = mod.package;
                d->file = &f;
                d->folder = mod.folder;
                deferred.push_back(d);
                load = [d] { return d->get(); };
            }
            if (!map_file(f.id, f.size, std::move(load), mod.folder)) break;
        }
    }
    const uint64_t data = any_data ? apply_data(applied.overrides_text) : 0;
    if (!deferred.empty()) {
        // Build them all in the background on a joinable worker thread.
        ModsWorkers& workers = mods_workers();
        workers.stop.store(false, std::memory_order_release);
        std::thread prev;
        {
            std::lock_guard lock(workers.mutex);
            prev = std::move(workers.deferred_thread);
            workers.deferred_thread = std::thread([deferred = std::move(deferred), &stop = workers.stop] {
                for (const auto& d : deferred) {
                    if (stop.load(std::memory_order_acquire)) break;
                    d->get();
                }
            });
        }
        if (prev.joinable()) prev.join();
    }
    for (const auto& [index, o] : overlays) {
        const NitroOverlay& ov = game.overlays[index];
        const uint8_t* image = o->image.data();
        std::string origin;
        for (const Mod& mod : g_mods) {
            for (const ModOverlay& mine : mod.overlays) {
                if (&mine == o) origin = mod.folder;
            }
        }
        if (!map_file(uint16_t(ov.file_id), uint32_t(o->image.size()), [image] { return image; }, origin)) break;
        uint8_t* entry = &ovt[index * kOverlayEntrySize];
        store32(entry + 8, o->ram_size);
        store32(entry + 28, 0);  // stored uncompressed
    }
    rom_override(ovt_offset, ovt.data(), ovt_size);
    start_fingerprint(g_mods, files, overlays, g_program_mod, data);
    NTR_LOG("[mods] %zu files and %zu overlays replaced\n", files.size(), overlays.size());
    return applied;
}

}  // namespace

void mods_apply() {
    match_ai_install_hooks();  // the runtime's own hooks come before the native mods'
    match_rules_install_hooks();
    match_chain_install_hooks();
    closed_services_install_hooks();
    button_play_install_hooks();
    native_pages_install_hooks();
    native_prematch_install_hooks();
    native_stats_install_hooks();
    native_order_install_hooks();
    native_gains_install_hooks();
    native_match_install_hooks();
    control_words_install_hooks();
    dialogue_view_install_hooks();
    field_menu_install_hooks();
    const AppliedMods applied = apply_mods();
    // Loose files (NTR_GAME_FILES, game_files.h) come after the mods, then the file layer maps
    // every replaced file at once.
    std::vector<std::string> warnings;
    const size_t loose = host_online_session() ? 0 : game_files_load_loose(warnings);  // never online
    if (loose) {
        NTR_LOG("[files] %zu loose files replace the game's (NTR_GAME_FILES)\n", loose);
        g_changing.push_back("files");
    }
    for (const std::string& w : warnings) NTR_LOG("[files] %s\n", w.c_str());
    station_put_agent();  // last: in the scripts as the mods leave them
    game_files_commit();
    saved_texts_start(applied.in_use, applied.overrides_text);
    text_hd_names_load();  // the technique names, as the mods leave them
    if (host_online_session()) game_digest_start();
}

const std::vector<std::string>& mods_left_out_online() { return g_left_out; }
const std::vector<std::string>& mods_refused() { return g_refused; }

void mods_shutdown() {
    mods_native_shutdown();
    mods_workers().shutdown();
}

bool mods_saved_texts_should_start(bool overrides_text) {
#ifdef NTR_IE3_JP_TEXT_HOOKS
    return overrides_text;
#else
    (void)overrides_text;
    return false;
#endif
}

bool mods_saved_texts_started() {
    ModsWorkers& workers = mods_workers();
    std::lock_guard lock(workers.mutex);
    return workers.saved_texts_started;
}

void mods_apply_settings(const Config& config) {
    // For each game font, the last mod in use that has it in the set the player picked wins
    // ("default" in a mod's hd_font option defers to the mods before it).
    std::map<std::string, int> chosen_handle = {{"FONT8", -1}, {"RUBI8", -1}, {"FONT12", -1}, {"FONT12T", -1}};
    for (const ActiveMod& mod : g_active_mods) {
        if (mod.hd.empty()) continue;
        const HdSet* chosen = &mod.hd.front();
        for (const ModSetting& setting : mod.settings) {
            if (setting.id != "hd_font") continue;
            const std::string choice = mod_setting_get(config, mod.key, setting);
            chosen = nullptr;
            for (const HdSet& set : mod.hd) {
                if (set.id == choice) chosen = &set;
            }
        }
        if (!chosen) continue;
        for (const auto& [font, handle] : chosen->fonts) chosen_handle[font] = handle;
    }
    for (const auto& [font, handle] : chosen_handle) text_hd_use(font, handle);
}

bool mods_have_hd_textures() { return !g_hd_textures.empty(); }

bool mods_hd_texture_exists(const std::string& name) { return g_hd_textures.count(name) != 0; }

bool mods_hd_texture(const std::string& name, std::vector<uint8_t>& png) {
    const auto it = g_hd_textures.find(name);
    if (it == g_hd_textures.end()) return false;
    const ModAsset& texture = it->second;
    std::string error;
    if (texture.package->read(*texture.entry, png, error)) return true;
    NTR_LOG("[mods] %s: %s: %s\n", texture.folder.c_str(), texture.entry->path.c_str(), error.c_str());
    return false;
}

bool mods_have_music() { return !g_music.empty(); }

bool mods_music_exists(const std::string& name) { return g_music.count(name) != 0; }

bool mods_music(const std::string& name, std::vector<uint8_t>& wav) {
    const auto it = g_music.find(name);
    if (it == g_music.end()) return false;
    const ModAsset& track = it->second;
    std::string error;
    if (track.package->read(*track.entry, wav, error)) return true;
    NTR_LOG("[mods] %s: %s: %s\n", track.folder.c_str(), track.entry->path.c_str(), error.c_str());
    return false;
}

std::vector<ModSettings> mods_settings() {
    std::vector<ModSettings> result;
    for (const ActiveMod& mod : g_active_mods) result.push_back({mod.name, mod.key, mod.version, mod.description, true, mod.settings});
    return result;
}

void saved_text_fix(uint32_t text, uint32_t copy, uint32_t size) {
    if (!g_saved_texts.valid()) return;
    // Built in the background since boot; waits for it if needed.
    const std::shared_ptr<const SavedTexts> texts = g_saved_texts.get();
    std::string stored;
    for (uint32_t i = 0; i < size; ++i) {
        const char c = char(rd8(text + i));
        if (c == '\0') break;
        stored.push_back(c);
    }
    if (stored.empty() || texts->in_use.count(stored)) return;
    const auto it = texts->replace.find(stored);
    if (it == texts->replace.end() || it->second.size() >= size) return;
    const std::string& replacement = it->second;
    // Replace the text in each of the two copies that still holds the stored text (with its NUL).
    for (uint32_t at : {text, copy}) {
        bool matches = true;
        for (uint32_t i = 0; i <= stored.size() && matches; ++i) matches = rd8(at + i) == uint8_t(stored.c_str()[i]);
        if (!matches) continue;
        for (uint32_t i = 0; i <= replacement.size(); ++i) wr8(at + i, uint8_t(replacement.c_str()[i]));
    }
    log_detail("[mods] a text kept in the save (%zu bytes) is now the one of the scripts in use (%zu bytes)\n",
               stored.size(), replacement.size());
}

const std::vector<uint8_t>* mods_main_program() { return g_program_mod ? &g_program_mod->program : nullptr; }

uint64_t mods_fingerprint() {
    uint64_t files = g_fingerprint.valid() ? g_fingerprint.get() : 0;
    // Loose files (NTR_GAME_FILES, game_files.h) change what the game reads too.
    if (const uint64_t loose = game_files_loose_fingerprint(); loose != 0) {
        files = fnv(files == 0 ? kFnvOffset : files, &loose, sizeof loose);
        if (files == 0) files = 1;
    }
    if (station_on()) {  // the chapters' scripts have one more character, and he does not say the same everywhere
        const char open = station_other().open ? 1 : 0;
        files = fnv(files == 0 ? kFnvOffset : files, "station", 7);
        files = fnv(files, &open, 1);
        if (files == 0) files = 1;
    }
    if (const uint64_t guest = station_guest_memory()) {  // a quick save with him, or what he left, is not for a game without him
        files = fnv(files == 0 ? kFnvOffset : files, &guest, sizeof guest);
        if (files == 0) files = 1;
    }
    const uint64_t native = mods_native_fingerprint();  // savestates hold return addresses into their code
    return native ? fnv(files ^ 0x6E6174697665ull, &native, sizeof native) : files;
}

const std::vector<std::string>& mods_changing_files() { return g_changing; }

// --check-mods: reports every folder and .zip of mods/ for the launcher, one tab-separated
// line per mod and per problem:
//   mod <folder> <enabled 0|1> <files> <overlays> <errors> <warnings>
//   error <folder> <message>
//   warning <folder> <message>
int mods_check(const std::string& pak_path) {
    log_disable_file();
    Config config;
    const char* config_env = SDL_getenv("NTR_CONFIG");
    config_load(config_env ? config_env : player_file(host_data_path(), ".ini"), config);
    set_language(config);  // the launcher displays these messages
    if (!rom_load(pak_path)) {
        std::printf("fatal\t\t%s %s\n", L("could not open"), pak_path.c_str());
        return 1;
    }
    const std::vector<std::string> enabled = enabled_list(config);
    GameTables game = read_game();

    std::vector<std::string> present;
    std::error_code ec;
    for (const auto& entry : fs::directory_iterator(fs_path(mods_dir()), ec)) {
        const std::string name = utf8_string(entry.path().filename());
        if (name[0] == '.') continue;
        if (entry.is_directory(ec) || (entry.is_regular_file(ec) && is_zip_name(name))) present.push_back(name);
    }
    std::sort(present.begin(), present.end());

    // Enabled mods first, in load order, so conflicts are reported as the game sees them.
    std::vector<Mod> mods;
    for (const std::string& folder : enabled) mods.push_back(scan(folder, game.by_path, game.overlays, true));
    for (const std::string& folder : present) {
        if (std::find(enabled.begin(), enabled.end(), folder) != enabled.end()) continue;
        mods.push_back(scan(folder, game.by_path, game.overlays, true));
    }
    std::vector<Mod> enabled_mods(mods.begin(), mods.begin() + std::ptrdiff_t(enabled.size()));
    std::map<uint16_t, const ModFile*> files;
    std::map<size_t, const ModOverlay*> overlays;
    const Mod* program = nullptr;
    resolve(enabled_mods, files, overlays, program);
    // Two data.json that change the same thing: each over the ones before it, as in the game.
    std::map<std::string, ModBytes> now;
    ModDataOwners owners;
    for (const Mod& mod : enabled_mods) {
        if (!mod.errors.empty()) continue;
        for (const auto& [letter, shown] : mod.letters) shown_letters()[letter] = shown;
    }
    for (Mod& mod : enabled_mods) {
        if (!mod.errors.empty() || mod.data.is_null()) continue;
        ModDataSource source = data_source(mod);
        source.current = [&now, original = source.original](const std::string& path) {
            const auto changed = now.find(lower(path));
            return changed == now.end() ? original(path) : std::optional(changed->second);
        };
        std::map<std::string, ModBytes> out;
        std::vector<std::string> warnings;
        std::string error;
        if (!mod_data_apply(mod.data, mod.folder, source, owners, out, warnings, error)) {
            mod.errors.push_back(std::string(kModDataFile) + ": " + error);
            continue;
        }
        for (const std::string& w : warnings) {
            if (std::find(mod.warnings.begin(), mod.warnings.end(), w) == mod.warnings.end()) mod.warnings.push_back(w);
        }
        for (auto& [path, bytes] : out) now[lower(path)] = std::move(bytes);
    }
    std::copy(enabled_mods.begin(), enabled_mods.end(), mods.begin());

    for (size_t i = 0; i < mods.size(); ++i) {
        const Mod& m = mods[i];
        std::printf("mod\t%s\t%d\t%zu\t%zu\t%zu\t%zu\n", m.folder.c_str(), i < enabled.size() ? 1 : 0, m.files.size(),
                    m.overlays.size(), m.errors.size(), m.warnings.size());
        for (const std::string& e : m.errors) std::printf("error\t%s\t%s\n", m.folder.c_str(), e.c_str());
        for (const std::string& w : m.warnings) std::printf("warning\t%s\t%s\n", m.folder.c_str(), w.c_str());
    }
    std::fflush(stdout);
    return 0;
}

}  // namespace ntr
