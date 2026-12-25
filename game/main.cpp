// The game's entry point: finds the game data, opens the window, applies the mods and boots.
//
//   ie2 [<stem>.pak | cartridge.nds]   (ie2: the executable, NTR_FILE_STEM)
//   ie2 --check-mods [<stem>.pak]      what the folders in mods/ would do (for the launcher)
//
// One executable plays every version of the game (IE2: Tempête de Feu and Tempête de Glace):
// the version is the one of the package or cartridge played, read from its header before
// anything else, since the player's files depend on it (ie2firestorm.pak, ie2firestorm.ini,
// saves/ie2firestorm.sav for Feu; ie2blizzard.pak, ie2blizzard.ini, saves/ie2blizzard.sav for
// Glace; older releases named them ie2.* and ie2glace.*, still read when the new file is missing).
//
// Without an argument, the data package of each version (<stem>.pak, the canonical version
// first) is looked for next to the executable, then in the current folder. Without any, the
// game asks for the player's cartridge (or takes the .nds given on the command line, as when
// it is dropped on the executable) and makes the package of its version next to the
// executable. When that package exists, a .nds on the command line runs directly.
//
// On Android (roadmap 2.7.e, decision 0010), each game is compiled as a dynamic module
// (libie1.so, libie2.so, ...) exporting ntr_module_describe() and ntr_module_run() and loaded
// exclusively by the single IE Recomp host app (io.github.nassct.ierecomp). Transitional legacy
// builds without NTR_ANDROID_MODULE keep SDL_main for compatibility.
#include <cctype>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <string>
#include <vector>

#ifdef _WIN32
#include <windows.h>
#include <shellapi.h>
#endif

#include <ntr/module_abi.h>
#include <ntr/module_loader.h>
#include <ntr/runtime.h>

#if defined(__ANDROID__) && !defined(NTR_ANDROID_MODULE)
#include <SDL3/SDL_main.h>  // Legacy transitional fallback: main() becomes SDL_main
#endif

namespace {

namespace fs = std::filesystem;

// The command line in UTF-8. Windows hands argv over in the ANSI code page, which cannot hold
// every file name, so it is read again as UTF-16 there.
std::vector<std::string> utf8_arguments(int argc, char** argv) {
#ifdef _WIN32
    (void)argv;
    std::vector<std::string> out;
    LPWSTR* wide = CommandLineToArgvW(GetCommandLineW(), &argc);
    if (wide) {
        for (int i = 0; i < argc; i++) {
            const int bytes = WideCharToMultiByte(CP_UTF8, 0, wide[i], -1, nullptr, 0, nullptr, nullptr);
            std::string arg(bytes > 0 ? size_t(bytes - 1) : 0, '\0');
            WideCharToMultiByte(CP_UTF8, 0, wide[i], -1, arg.data(), bytes, nullptr, nullptr);
            out.push_back(std::move(arg));
        }
    }
    LocalFree(wide);
    return out;
#else
    if (argc <= 0 || !argv) return {};
    return std::vector<std::string>(argv, argv + argc);
#endif
}

bool is_cartridge(const std::string& path) {
    std::string extension = ntr::utf8_string(ntr::fs_path(path).extension());
    for (char& c : extension) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return extension == ".nds";
}

// The package of a version next to the executable (or inside game/ of a module folder), else in
// the current folder (under its old name too, ie2.pak, until the launcher renames it).
std::string existing_pak(const ntr::GameVersion& version) {
    const std::string base = ntr::host_base_path();
    const std::string places[] = {ntr::version_file(version, base, ".pak"),
                                  ntr::version_file(version, base + "game/", ".pak"),
                                  ntr::version_file(version, "", ".pak")};
    for (const std::string& place : places) {
        std::error_code ec;
        if (fs::is_regular_file(ntr::fs_path(place), ec)) return place;
    }
    return {};
}

// The first version's package found, in the order of the versions; "" if none.
std::string existing_pak() {
    size_t count = 0;
    const ntr::GameVersion* versions = ntr::game_versions(count);
    for (size_t i = 0; i < count; i++) {
        if (std::string pak = existing_pak(versions[i]); !pak.empty()) return pak;
    }
    return {};
}

// Plays the version of a package or cartridge (a file of another game is refused later).
void choose_version(const std::string& data) {
    if (!data.empty()) ntr::select_game_version(ntr::peek_game_code(data));
}

int run_game_main(const std::vector<std::string>& args, const std::string& explicit_pak,
                  const std::string& explicit_game_code, bool module_mode) {
    std::string positional_data;
    if (!module_mode) {
        if (args.size() >= 2 && args.size() <= 3 && args[1] == "--check-mods") {
            std::string pak = args.size() == 3 ? args[2] : existing_pak();
            if (pak.empty()) pak = ntr::host_base_path() + ntr::file_stem() + ".pak";
            choose_version(pak);
            return ntr::mods_check(pak);
        }
        if (args.size() >= 2 && args.size() <= 3 && args[1] == "--game-digest") {
            const std::string pak = args.size() == 3 ? args[2] : existing_pak();
            choose_version(pak);
            return ntr::game_digest_print(pak);
        }
        for (size_t i = 1; i < args.size(); ++i) {
            if (args[i] == "--benchmark") continue;
            if (!positional_data.empty()) {
                std::fprintf(stderr, "usage: %s [--benchmark] [%s.pak | rom.nds]\n", ntr::exe_stem(), ntr::exe_stem());
                return 2;
            }
            positional_data = args[i];
        }
    }

    ntr::host_set_command_line(args);
    if (!module_mode) {
        ntr::host_unpack_bundle();  // Legacy Android APK fallback: unpack assets/game/
    }
    if (!explicit_game_code.empty()) {
        ntr::select_game_version(explicit_game_code);
    }
    std::string data = !explicit_pak.empty() ? explicit_pak : (!positional_data.empty() ? positional_data : existing_pak());
    choose_version(data);
    // The window opens first: the first run uses it to ask for the cartridge.
    if (!ntr::host_init()) {
        ntr::log_printf("error: cannot open the window (set NTR_HEADLESS=1 to run without one)\n");
        return 1;
    }

    const bool needs_pak = data.empty() || (is_cartridge(data) && existing_pak(ntr::game_version()).empty());
    if (needs_pak) {
        std::string pak;
        if (ntr::host_first_run(data, ntr::host_base_path(), pak)) {
            data = pak;
        } else if (data.empty()) {
            ntr::log_printf(
                "error: %s.pak not found next to the executable.\n"
                "Run the game with a window to create it from your dump, or use: python3 tools/extract.py <rom.nds>\n",
                ntr::file_stem());
            return 1;
        }
    }
    if (!ntr::rom_load(data)) {
        ntr::log_printf("error: cannot read %s\n", data.c_str());
        ntr::host_data_error(data);
        return 1;
    }
    ntr::host_set_cartridge_icon();
    ntr::online_start_install_hooks();
    ntr::station_install_hooks();
    ntr::mods_apply();
    ntr::boot();
}

}  // namespace

extern "C" {

NTR_MODULE_EXPORT const NtrModuleInfo* ntr_module_describe(void) {
    static const std::string kGameCodes = [] {
        std::string out;
        size_t count = 0;
        const ntr::GameVersion* versions = ntr::game_versions(count);
        for (size_t i = 0; i < count; ++i) {
            if (!out.empty()) out += ',';
            out += versions[i].game_code;
        }
        return out;
    }();
#ifdef NTR_GAME_ID
    static const char* const kGameId = NTR_GAME_ID;
#else
    static const char* const kGameId = ntr::exe_stem();
#endif
    static const NtrModuleInfo kInfo = {
        NTR_MODULE_MAGIC,
        uint32_t(sizeof(NtrModuleInfo)),
        NTR_MODULE_ABI_VERSION,
        NTR_MODULE_FLAG_HOST_ONLY,
        NTR_ENGINE_VERSION,
        NTR_SDL3_VERSION,
        kGameId,
        ntr::exe_stem(),
        ntr::game_version().title,
        kGameCodes.c_str(),
    };
    return &kInfo;
}

NTR_MODULE_EXPORT int ntr_module_run(const NtrHostContext* host) {
    if (!host) return 10;
    std::string err;
    if (!ntr::validate_host_context(*host, NTR_HOST_APP_ID, NTR_ENGINE_VERSION, err)) {
        if (host->struct_size >= sizeof(NtrHostContext) && host->on_log) host->on_log(err.c_str(), host->user_data);
        return 11;
    }
    const bool preserve_suspend = (host->flags & NTR_HOST_FLAG_SUSPEND_STATE) != 0;
    const bool preserve_phone_layout = (host->flags & NTR_HOST_FLAG_PHONE_LAYOUT) != 0;
    ntr::host_set_module_mode(true, preserve_suspend, preserve_phone_layout);
    ntr::host_set_paths(host->module_dir, host->data_dir);

    std::vector<std::string> args;
    if (host->argc > 0 && host->argv) {
        args.reserve(size_t(host->argc));
        for (int i = 0; i < host->argc; ++i) {
            if (host->argv[i]) args.emplace_back(host->argv[i]);
        }
    }
    if (args.empty()) args.push_back(ntr::exe_stem());
    const std::string pak = host->pak_path ? host->pak_path : "";
    const std::string code = host->game_code ? host->game_code : "";
    return run_game_main(args, pak, code, true);
}

}  // extern "C"

#if !(defined(__ANDROID__) && defined(NTR_ANDROID_MODULE))
int main(int argc, char** argv) {
#ifdef _WIN32
    // A console that belongs to this process alone was opened by Explorer: hide it (the log
    // also goes to logs/). A console shared with a terminal stays. NTR_CONSOLE keeps it always.
    DWORD owners[2];
    if (GetConsoleProcessList(owners, 2) == 1 && !std::getenv("NTR_CONSOLE")) FreeConsole();
#endif
    const std::vector<std::string> args = utf8_arguments(argc, argv);
    return run_game_main(args, "", "", false);
}
#endif
