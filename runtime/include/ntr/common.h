// The ntr-common library, linked by both the game runtime and the launcher: file helpers
// working with UTF-8 paths, the settings file, the interface language, hashing, dump
// identification and creation of the game data package.
#pragma once

#include <array>
#include <cstdint>
#include <cstdio>
#include <filesystem>
#include <functional>
#include <map>
#include <string>
#include <vector>

// Format string checking for printf-like functions. MinGW's plain "printf" archetype means
// the old MSVCRT dialect, so gnu_printf is requested there instead.
#ifndef NTR_PRINTF_FORMAT
#ifdef __MINGW32__
#define NTR_PRINTF_FORMAT __attribute__((format(gnu_printf, 1, 2)))
#else
#define NTR_PRINTF_FORMAT __attribute__((format(printf, 1, 2)))
#endif
#endif

namespace ntr {

// Implemented by each program: the game writes to the terminal and to its session log under
// logs/ (diag.cpp), the launcher to logs/launcher.log.
void log_printf(const char* fmt, ...) NTR_PRINTF_FORMAT;
#define NTR_LOG(...) ::ntr::log_printf(__VA_ARGS__)

// Little-endian 32-bit load and store on host memory.
inline uint32_t load32(const uint8_t* p) { return p[0] | p[1] << 8 | p[2] << 16 | uint32_t(p[3]) << 24; }
inline void store32(uint8_t* p, uint32_t v) { p[0] = uint8_t(v); p[1] = uint8_t(v >> 8); p[2] = uint8_t(v >> 16); p[3] = uint8_t(v >> 24); }

// --- files (files.cpp) ----------------------------------------------------------------
// Every path is UTF-8, as SDL and the command line give them; on Windows a path held in a
// std::string would otherwise be interpreted in the ANSI code page.

const uint8_t* map_file(const std::string& path, uint64_t& size);  // read-only mapping, nullptr on failure
void unmap_file(const uint8_t* data, uint64_t size);
std::filesystem::path fs_path(const std::string& utf8);
std::string utf8_string(const std::filesystem::path& path);
FILE* open_file(const std::filesystem::path& path, const char* mode);
// <root>/logs/, created if needed: logs and session recordings of the game and the launcher.
// On the first call, log files that older releases left directly in <root> are moved there.
std::filesystem::path logs_dir(const std::string& root);
// The oldest releases called the player's files boej.* for every game: such files in <root>
// are renamed once to the executable's name (NTR_FILE_STEM: ie2.pak, ie2.ini,
// savestates/ie2-slot1.state), if the new name is not taken; version_file() reads those, and
// the launcher renames them to the version's stem (ie2firestorm.*). With old_exe,
// the executable those releases produced (boej.exe / boej) is deleted too. Returns the
// number of files renamed or deleted (roadmap 2.1.b).
int migrate_file_names(const std::string& root, bool old_exe);
// The stem of the player's files of the version being played (game_version():
// ie2firestorm for Tempête de Feu, ie2blizzard for Tempête de Glace): <stem>.pak,
// <stem>.ini, saves/<stem>.sav, savestates/<stem>-slot1.state, screenshots/<stem>-<date>.png.
const char* file_stem();
// The executable's name (NTR_FILE_STEM: ie2), the same for every version.
const char* exe_stem();
struct GameVersion;
// <dir><stem><suffix> for a version's file ("ie2firestorm.ini"), or the name older releases
// gave it (<dir><old_stem><suffix>, "ie2.ini") when only that one exists. The launcher renames
// the old files; the game, which may be started without it, reads them where they are.
std::string version_file(const GameVersion& version, const std::string& dir, const std::string& suffix);
// version_file() of the version being played.
std::string player_file(const std::string& dir, const std::string& suffix);

// --- settings (config.cpp) ------------------------------------------------------------

// The settings file (<stem>.ini, ie2firestorm.ini) layered over the built-in defaults. Keys ignore case.
struct Config {
    struct Entry {
        std::string value;
        int line = 0;  // line in the player's file; 0 for a built-in default
    };
    std::string path;
    std::map<std::string, Entry> entries;  // keyed "section.key"

    const Entry* find(const std::string& section, const std::string& key) const;
    std::string get(const std::string& section, const std::string& key) const;
    // An invalid value is logged and the default is used instead.
    int get_int(const std::string& section, const std::string& key, int min, int max) const;
    bool get_bool(const std::string& section, const std::string& key) const;
    void set(const std::string& section, const std::string& key, const std::string& value);
    void warn(const Entry& e, const std::string& message) const;  // logs "[config] file:line: ..."
};
enum class ConfigFile { Whole, Repaired, Lost };  // as found; damaged: the last good copy is used, or the defaults
// The settings the game goes on to write: a good copy is kept beside the file (safe_file.h). False as config_load.
bool config_load_kept(const std::string& path, Config& out, ConfigFile& found);
void config_keep_copy(const std::string& path);  // after the changes: that copy is the file as it is now
bool config_load(const std::string& path, Config& out);  // false, with only the defaults, when the file is missing
// Reads some other INI file (such as a mod's mod.ini) with no defaults underneath.
bool ini_load(const std::string& path, Config& out);
bool ini_parse(const std::string& text, const std::string& name, Config& out);  // `name` is used in messages
bool config_write_default(const std::string& path);
// Writes the default settings file, keeping its comments and order, with this config's
// values in place of the defaults.
bool config_save(const std::string& path, const Config& config);
// The built-in default of a setting, for the version being played ("" if it has none).
std::string config_default(const std::string& section, const std::string& key);
// video.resolution_3d: 0 for "auto" (any case), else a scale from 1 to `max_scale`; an invalid
// value is logged and the default (x2 on desktop, x1 on phones) is used instead.
int config_3d_scale(const Config& cfg, int max_scale);
// Mobile host defaults (decision 0010): enables layout=phone, resolution_3d=1 and
// suspend_state=true in freshly generated config files (already default on __ANDROID__).
void config_set_mobile_defaults(bool phone_layout, bool suspend_state);

// Interface language of the launcher and the in-game pause menu ([ui] language). The project's own
// languages are named here; the community's follow by number (lang.cpp, tools/ui_lang.py), and
// languages() has them all. The game's own text is unaffected.
enum class Language { English, French, Italian, Japanese, Spanish, German };
std::vector<Language> languages();
void set_language(Language language);
void set_language(const Config& config);  // reads [ui] language
Language language();
// The [ui] language value for a language: en, fr, it, ja, es, de, or a community language's (pt-BR).
const char* language_code(Language language);
// The language's own name, for the menu that picks it: English, Français, Italiano, 日本語, Español, Deutsch.
const char* language_name(Language language);
// Translated by players, perhaps in part: what it lacks shows in English.
bool language_is_community(Language language);
// A community language's translators (GitHub names), for its credits; empty for the project's own.
const char* language_authors(Language language);
// The language of a [ui] language value ("it", "it-IT", "pt" for pt-BR); false when none.
bool language_from_code(const std::string& code, Language& out);
// Picks the string for the current language: L("Play"). The other languages are looked up
// in a catalogue indexed by the English text (runtime/ui/lang/<lang>.tsv, tools/ui_lang.py),
// falling back to English.
const char* L(const char* en);
// A language's text for an English catalogue entry, nullptr if there is none.
const char* translate(Language language, const char* en);
// French for an English catalogue entry, nullptr if there is none.
const char* translate_fr(const char* en);
// The English of a text L() returned in the current language (itself when it has none): for
// places that can only draw Latin letters (SDL's debug font).
const char* english_of(const char* text);
// Strips accents from UTF-8 text for SDL's ASCII-only debug font: "Écran" -> "Ecran".
std::string ascii_fold(const std::string& text);

// --- hashes (hash.cpp) ----------------------------------------------------------------

class Sha1 {
public:
    void update(const uint8_t* p, size_t n);
    std::string hex();  // completes the digest and returns it in hex

private:
    void compress(const uint8_t* p);
    uint32_t h_[5] = {0x67452301, 0xEFCDAB89, 0x98BADCFE, 0x10325476, 0xC3D2E1F0};
    uint8_t block_[64];
    size_t used_ = 0;
    uint64_t total_ = 0;
};

class Sha256 {
public:
    void update(const uint8_t* p, size_t n);
    std::string hex();  // completes the digest and returns it in hex

private:
    void compress(const uint8_t* p);
    uint32_t h_[8] = {0x6a09e667, 0xbb67ae85, 0x3c6ef372, 0xa54ff53a, 0x510e527f, 0x9b05688c, 0x1f83d9ab, 0x5be0cd19};
    uint8_t block_[64];
    size_t used_ = 0;
    uint64_t total_ = 0;
};

// SHA-256 of a file's contents, or "" when it cannot be read.
std::string sha256_file(const std::string& path);

// Shared reflected CRC-16 (polynomial 0xA001, DS BIOS SWI 0x0E / firmware NVRAM).
inline constexpr uint16_t crc16_step(uint16_t crc, uint8_t byte) {
    crc = uint16_t(crc ^ byte);
    for (int bit = 0; bit < 8; bit++) crc = uint16_t((crc >> 1) ^ ((crc & 1u) ? 0xA001u : 0u));
    return crc;
}

inline uint16_t crc16_update(uint16_t crc, const uint8_t* data, size_t size) {
    if (!data) return crc;
    for (size_t i = 0; i < size; i++) crc = crc16_step(crc, data[i]);
    return crc;
}

// Shared reflected IEEE 802.3 CRC-32 (polynomial 0xEDB88320, ZIP / BPS / save summary).
namespace detail {
constexpr std::array<uint32_t, 256> make_crc32_table() {
    std::array<uint32_t, 256> table{};
    for (uint32_t n = 0; n < 256; n++) {
        uint32_t value = n;
        for (int k = 0; k < 8; k++) value = (value >> 1) ^ ((value & 1u) ? 0xEDB88320u : 0u);
        table[n] = value;
    }
    return table;
}
inline constexpr std::array<uint32_t, 256> kCrc32Table = make_crc32_table();
}  // namespace detail

inline uint32_t crc32_bytes(const uint8_t* data, size_t size) {
    if (!data || size == 0) return 0u;
    uint32_t crc = ~0u;
    for (size_t k = 0; k < size; k++) crc = (crc >> 8) ^ detail::kCrc32Table[(crc ^ data[k]) & 0xFFu];
    return ~crc;
}

// --- dumps and the game data package (setup.cpp) --------------------------------------

struct KnownDump {
    const char* sha1;
    const char* variant;
    bool supported;         // a package is made from it (the code is the same for every version)
    const char* game_code;  // its version
};
const KnownDump* find_dump(const std::string& sha1);
const KnownDump& supported_dump();

// A version of the game (config/<game>/dumps.json): its own data and player files, the same
// code. IE2 has two: Tempête de Feu (BEEF, the canonical one) and Tempête de Glace (BEBF).
struct GameVersion {
    const char* game_code;
    const char* stem;           // file_stem()
    const char* title;          // the window's, "Inazuma Eleven 2 - Tempête de Glace"
    const char* subtitle;       // "Tempête de Glace"
    const char* discord_image;  // the presence's badge (empty: none)
    const char* old_stem;       // the stem of older releases (ie2, ie2glace); empty: none
    const char* ui_language;    // the pause menu's language until the player picks one ("en", "fr")
};
// The version being played: the first one until select_game_version() chooses another. The
// player's files depend on it, so the game chooses it before reading them (game/main.cpp).
const GameVersion& game_version();
const GameVersion* find_game_version(const std::string& game_code);
// Every version, the canonical one first.
const GameVersion* game_versions(size_t& count);
// False (and nothing changes) for a game code that is not one of this game's versions.
bool select_game_version(const std::string& game_code);
// The game code (bytes 0x0C-0x0F) of a .nds dump or a .pak package; "" if unreadable.
std::string peek_game_code(const std::string& path);
// SHA-1 of a file, reporting progress from 0 to 1; "" when it cannot be read.
std::string sha1_file(const std::string& path, const std::function<void(double)>& progress);
// A message for the player explaining why a dump cannot be used, or "" when it can.
std::string dump_problem(const std::string& sha1);

// Verifies a .nds dump by its SHA-1 and, for a supported dump, builds the game data package
// from it: <dir><stem>.pak, the stem of the dump's version, returned in `pak_path`. Progress
// goes from 0 to 1; on failure `error` holds a message for the player.
bool pak_create(const std::string& nds_path, const std::string& dir, std::string& pak_path, std::string& error,
                const std::function<void(double)>& progress);

}  // namespace ntr
