// File access with UTF-8 paths (read-only mappings, fopen) and the housekeeping of the
// game's own files. Windows would read a narrow path in the ANSI code page, so the
// Windows code converts to UTF-16 first.
#include <cstring>

#ifdef _WIN32
#include <windows.h>
#else
#include <fcntl.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <unistd.h>
#endif

#include <ntr/common.h>

#include "known_dumps.h"  // NTR_FILE_STEM

namespace ntr {

namespace fs = std::filesystem;

#ifdef _WIN32

namespace {

std::wstring widen_utf8(const std::string& text) {
    const int units = MultiByteToWideChar(CP_UTF8, 0, text.c_str(), -1, nullptr, 0);
    std::wstring wide(units, L'\0');
    MultiByteToWideChar(CP_UTF8, 0, text.c_str(), -1, wide.data(), units);
    return wide;
}

}  // namespace

const uint8_t* map_file(const std::string& path, uint64_t& size) {
    const std::wstring wide = widen_utf8(path);
    HANDLE file = CreateFileW(wide.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING,
                              FILE_ATTRIBUTE_NORMAL, nullptr);
    if (file == INVALID_HANDLE_VALUE) return nullptr;
    LARGE_INTEGER length;
    const bool usable = GetFileSizeEx(file, &length) && length.QuadPart != 0;  // empty files cannot be mapped
    HANDLE section = usable ? CreateFileMappingW(file, nullptr, PAGE_READONLY, 0, 0, nullptr) : nullptr;
    CloseHandle(file);
    if (!section) return nullptr;
    void* view = MapViewOfFile(section, FILE_MAP_READ, 0, 0, 0);
    CloseHandle(section);  // the view holds its own reference
    size = uint64_t(length.QuadPart);
    return static_cast<const uint8_t*>(view);
}

void unmap_file(const uint8_t* data, uint64_t) { UnmapViewOfFile(data); }

FILE* open_file(const fs::path& path, const char* mode) {
    const std::wstring wide_mode(mode, mode + std::strlen(mode));
    return _wfopen(path.c_str(), wide_mode.c_str());
}

#else

const uint8_t* map_file(const std::string& path, uint64_t& size) {
    const int fd = open(path.c_str(), O_RDONLY);
    if (fd < 0) return nullptr;
    struct stat info;
    void* view = MAP_FAILED;
    if (fstat(fd, &info) == 0 && info.st_size != 0) {  // empty files cannot be mapped
        view = mmap(nullptr, size_t(info.st_size), PROT_READ, MAP_PRIVATE, fd, 0);
    }
    close(fd);  // the mapping stays valid without the descriptor
    if (view == MAP_FAILED) return nullptr;
    size = uint64_t(info.st_size);
    return static_cast<const uint8_t*>(view);
}

void unmap_file(const uint8_t* data, uint64_t size) { munmap(const_cast<uint8_t*>(data), size_t(size)); }

FILE* open_file(const fs::path& path, const char* mode) { return std::fopen(path.c_str(), mode); }

#endif

fs::path fs_path(const std::string& utf8) { return fs::path(std::u8string(utf8.begin(), utf8.end())); }

std::string utf8_string(const fs::path& path) {
    const std::u8string text = path.u8string();
    return std::string(text.begin(), text.end());
}

const char* file_stem() { return game_version().stem; }

const char* exe_stem() { return NTR_FILE_STEM; }

std::string version_file(const GameVersion& version, const std::string& dir, const std::string& suffix) {
    const std::string current = dir + version.stem + suffix;
    if (version.old_stem[0] == '\0') return current;
    const std::string old = dir + version.old_stem + suffix;
    std::error_code ec;
    if (fs::exists(fs_path(current), ec) || !fs::exists(fs_path(old), ec)) return current;
    return old;
}

std::string player_file(const std::string& dir, const std::string& suffix) {
    return version_file(game_version(), dir, suffix);
}

// Older builds used the "boej" file names (from the base project): the settings, the data
// package and the savestates are renamed to the executable's name (ie2.*, which
// version_file() still reads), and (on request) the old
// executable is deleted. Returns how many files changed.
int migrate_file_names(const std::string& root, bool old_exe) {
    const std::string stem = NTR_FILE_STEM;
    if (stem == "boej") return 0;
    const fs::path dir = fs_path(root.empty() ? "." : root);
    int changed = 0;

    auto move = [&changed](const fs::path& from, const fs::path& to) {
        std::error_code ec;
        if (!fs::exists(from, ec) || fs::exists(to, ec)) return;  // nothing to move, or never overwrite
        fs::rename(from, to, ec);
        if (ec) {
            NTR_LOG("[files] cannot rename %s to %s: %s\n", utf8_string(from).c_str(), utf8_string(to).c_str(),
                    ec.message().c_str());
            return;
        }
        NTR_LOG("[files] %s renamed %s\n", utf8_string(from.filename()).c_str(), utf8_string(to.filename()).c_str());
        changed++;
    };

    for (const char* ext : {".ini", ".pak"}) move(dir / (std::string("boej") + ext), dir / (stem + ext));
    const fs::path states = dir / "savestates";
    for (int slot = 1; slot <= 9; slot++) {
        const std::string suffix = "-slot" + std::to_string(slot) + ".state";
        move(states / ("boej" + suffix), states / (stem + suffix));
    }

    if (!old_exe) return changed;
    for (const char* name : {"boej.exe", "boej"}) {
        std::error_code ec;
        const fs::path exe = dir / name;
        if (!fs::is_regular_file(exe, ec) || !fs::remove(exe, ec)) continue;
        NTR_LOG("[files] %s removed (the game is now %s)\n", name, stem.c_str());
        changed++;
    }
    return changed;
}

// <root>/logs, created if needed. On the first call, logs that older builds wrote next
// to the executable are moved into it (replacing any of the same name there).
fs::path logs_dir(const std::string& root) {
    const fs::path dir = fs_path(root.empty() ? "." : root) / "logs";
    std::error_code ec;
    fs::create_directories(dir, ec);
    static bool legacy_moved = false;
    if (legacy_moved) return dir;
    legacy_moved = true;
    static const char* const kLegacyLogs[] = {"boej.log",           "boej.old.log",        "boej-replay.txt",
                                              "boej-replay.sav",    "boej-replay.old.txt", "boej-replay.old.sav",
                                              "launcher.log"};
    for (const char* name : kLegacyLogs) {
        const fs::path legacy = dir.parent_path() / name;
        if (!fs::exists(legacy, ec)) continue;
        fs::remove(dir / name, ec);
        fs::rename(legacy, dir / name, ec);
    }
    return dir;
}

}  // namespace ntr
