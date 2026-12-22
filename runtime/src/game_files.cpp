// The game's files as the engine serves them (game_files.h).
#include "game_files.h"

#include <cctype>
#include <cstdio>
#include <cstdlib>
#include <deque>
#include <map>
#include <optional>
#include <system_error>
#include <unordered_map>

#include <SDL3/SDL_stdinc.h>

#include "runtime.h"

namespace ntr {

namespace fs = std::filesystem;

namespace {

struct Replacement {
    uint16_t id;
    uint32_t size;
    GameFileLoader load;
    std::string origin;
};

std::vector<Replacement> g_replaced;  // in the order they were given (the last call for a file wins)
bool g_committed = false;
std::deque<std::vector<uint8_t>> g_owned;  // the FAT copy and the loose files' bytes
uint64_t g_loose_fingerprint = 0;

std::string lower(std::string_view text) {
    std::string out(text);
    for (char& c : out) c = char(std::tolower(uint8_t(c)));
    return out;
}

// "rom:/data_iz/x" and "/data_iz/x" are the game's ways of writing "data_iz/x".
std::string_view plain_path(std::string_view path) {
    if (path.substr(0, 4) == "rom:") path.remove_prefix(4);
    while (!path.empty() && (path.front() == '/' || path.front() == '\\')) path.remove_prefix(1);
    return path;
}

const std::unordered_map<std::string, size_t>& by_path() {
    static const std::unordered_map<std::string, size_t> map = [] {
        std::unordered_map<std::string, size_t> out;
        const std::vector<NitroFile>& files = game_files();
        for (size_t i = 0; i < files.size(); i++) out.emplace(lower(files[i].path), i);
        return out;
    }();
    return map;
}

uint64_t fnv(uint64_t hash, const void* data, size_t size) {
    const auto* bytes = static_cast<const uint8_t*>(data);
    for (size_t i = 0; i < size; ++i) hash = (hash ^ bytes[i]) * 0x100000001B3ull;
    return hash;
}

bool read_loose(const fs::path& path, std::vector<uint8_t>& out) {
    std::error_code ec;
    const uintmax_t size = fs::file_size(path, ec);
    if (ec || size > kGameFileMaxSize) return false;
    FILE* f = open_file(path, "rb");
    if (!f) return false;
    out.resize(size_t(size));
    const bool ok = out.empty() || std::fread(out.data(), 1, out.size(), f) == out.size();
    std::fclose(f);
    return ok;
}

}  // namespace

const std::vector<NitroFile>& game_files() {
    // The image itself, not rom_read: the table is the cartridge's whatever the replacements.
    static const std::vector<NitroFile> files = nitro_files(rom_image());
    return files;
}

const NitroFile* game_file_find(std::string_view path) {
    std::string key = lower(plain_path(path));
    for (char& c : key) {
        if (c == '\\') c = '/';
    }
    const auto found = by_path().find(key);
    return found == by_path().end() ? nullptr : &game_files()[found->second];
}

std::vector<uint8_t> game_file_original(const NitroFile& file) {
    if (file.end <= file.start) return {};
    return rom_image().bytes(file.start, file.end - file.start);
}

std::vector<uint8_t> game_file_read(uint16_t id) {
    const uint32_t entry = rom_read32(0x48) + uint32_t(id) * 8;
    if (uint64_t(id) * 8 + 8 > rom_read32(0x4C)) return {};
    const uint32_t start = rom_read32(entry), end = rom_read32(entry + 4);
    std::vector<uint8_t> out;
    if (end <= start || end - start > kGameFileMaxSize) return out;
    out.resize(end - start);
    rom_read(start, out.data(), uint32_t(out.size()));
    return out;
}

namespace {
const Replacement* pending(uint16_t id) {
    if (g_committed) return nullptr;
    for (auto it = g_replaced.rbegin(); it != g_replaced.rend(); ++it) {
        if (it->id == id) return &*it;
    }
    return nullptr;
}
}  // namespace

int64_t game_file_current_size(uint16_t id) {
    if (const Replacement* r = pending(id)) return r->size;
    if (uint64_t(id) * 8 + 8 > rom_read32(0x4C)) return -1;
    const uint32_t entry = rom_read32(0x48) + uint32_t(id) * 8;
    const uint32_t start = rom_read32(entry), end = rom_read32(entry + 4);
    return end >= start ? int64_t(end - start) : -1;
}

std::vector<uint8_t> game_file_current(uint16_t id) {
    if (const Replacement* r = pending(id)) {
        const uint8_t* bytes = r->load ? r->load() : nullptr;
        return bytes ? std::vector<uint8_t>(bytes, bytes + r->size) : std::vector<uint8_t>();
    }
    return game_file_read(id);
}

bool game_file_replace(uint16_t id, uint32_t size, GameFileLoader load, std::string origin) {
    if (g_committed || uint64_t(id) * 8 + 8 > rom_image().read32(0x4C) || size > kGameFileMaxSize) return false;
    for (auto it = g_replaced.begin(); it != g_replaced.end(); ++it) {
        if (it->id == id) {
            g_replaced.erase(it);
            break;
        }
    }
    g_replaced.push_back({id, size, std::move(load), std::move(origin)});
    return true;
}

std::string game_file_origin(uint16_t id) {
    for (auto it = g_replaced.rbegin(); it != g_replaced.rend(); ++it) {
        if (it->id == id) return it->origin;
    }
    return {};
}

size_t game_files_load_loose(std::vector<std::string>& warnings) {
    const char* env = SDL_getenv("NTR_GAME_FILES");  // UTF-8 on Windows as well
    if (!env || !*env) return 0;
    const fs::path root = fs_path(env);
    std::error_code ec;
    if (!fs::is_directory(root, ec)) {
        warnings.push_back(std::string(env) + " is not a folder");
        return 0;
    }
    // Sorted, so the fingerprint and the log do not depend on the file system's order.
    std::map<std::string, fs::path> found;
    for (fs::recursive_directory_iterator it(root, ec), end; !ec && it != end; it.increment(ec)) {
        if (!it->is_regular_file(ec)) continue;
        std::string rel = utf8_string(it->path().lexically_relative(root));
        for (char& c : rel) {
            if (c == '\\') c = '/';
        }
        if (rel.empty() || rel[0] == '.') continue;
        found.emplace(std::move(rel), it->path());
    }
    size_t replaced = 0;
    uint64_t fingerprint = 0xCBF29CE484222325ull;
    for (const auto& [rel, path] : found) {
        const NitroFile* file = game_file_find(rel);
        if (!file) {
            warnings.push_back(rel + " is not in the game (ignored)");
            continue;
        }
        std::vector<uint8_t> bytes;
        if (!read_loose(path, bytes)) {
            warnings.push_back(rel + " could not be read, or is over 256 MiB (ignored)");
            continue;
        }
        const std::vector<uint8_t>& kept = g_owned.emplace_back(std::move(bytes));
        const uint8_t* data = kept.data();
        if (!game_file_replace(file->id, uint32_t(kept.size()), [data] { return data; }, "files:" + file->path)) continue;
        fingerprint = fnv(fingerprint, &file->id, sizeof file->id);
        fingerprint = fnv(fingerprint, kept.data(), kept.size());
        replaced++;
    }
    if (replaced) g_loose_fingerprint = fingerprint == 0 ? 1 : fingerprint;
    return replaced;
}

uint64_t game_files_loose_fingerprint() { return g_loose_fingerprint; }

size_t game_files_commit() {
    if (g_committed) return 0;
    g_committed = true;
    if (g_replaced.empty()) return 0;
    const RomImage& rom = rom_image();
    const uint32_t fat_offset = rom.read32(0x48), fat_size = rom.read32(0x4C);
    FilePlacer placer(rom.bytes(fat_offset, fat_size), rom.size());
    size_t placed = 0;
    for (Replacement& r : g_replaced) {
        const std::optional<uint32_t> at = placer.place(r.id, r.size);
        if (!at) {
            NTR_LOG("[files] the replaced files do not fit in the 4 GiB a cartridge address reaches\n");
            break;
        }
        rom_override_lazy(*at, r.size, std::move(r.load));
        r.load = nullptr;
        placed++;
    }
    const std::vector<uint8_t>& fat = g_owned.emplace_back(placer.fat());
    rom_override(fat_offset, fat.data(), fat_size);
    return placed;
}

}  // namespace ntr
