// Reads from the cartridge image by ROM offset. The image is a .nds dump or the game data
// package tools/extract.py builds from one (see ntr/nitro.h); either way it is mapped into
// memory, so opening a large file costs nothing up front.
//
// On top of the image sit patches registered by the mods (mods.cpp): replacement byte
// ranges, such as the mods' own files placed past the end of the image and rewritten copies
// of the FAT and of the overlay table. A patch may be lazy: its bytes are produced on the
// first read that touches it.
#include <algorithm>
#include <cstring>
#include <functional>
#include <vector>

#include <ntr/nitro.h>

#include "known_dumps.h"
#include "runtime.h"

namespace ntr {

namespace {

struct Patch {
    uint32_t begin;
    uint32_t length;
    const uint8_t* bytes;                      // null until produced
    std::function<const uint8_t*()> produce;  // called once, on the first read

    uint64_t end() const { return uint64_t(begin) + length; }
};

RomImage g_cartridge;
std::vector<Patch> g_patches;  // ordered by `begin`; ranges are disjoint

}  // namespace

bool rom_load(const std::string& path) {
    if (!g_cartridge.open(path)) return false;
    // The game code in the header must be one of this game's versions: the recompiled code only
    // fits this game, and running another game's data through it would crash. The version is
    // the one played (game/main.cpp has chosen it already, from the same header). The caller
    // reports the path.
    char game_code[5] = {0, 0, 0, 0, 0};
    rom_read(0x0C, game_code, 4);
    if (select_game_version(game_code)) return true;
    for (char& c : game_code) {
        if (c && (c < 0x20 || c > 0x7E)) c = '?';  // a damaged or foreign file: no header
    }
    std::string versions;
    size_t count = 0;
    const GameVersion* all = game_versions(count);
    for (size_t i = 0; i < count; i++) {
        versions += (i ? ", " : "") + std::string(all[i].title) + " (" + all[i].game_code + ")";
    }
    log_printf("error: %s is a package or dump of game %s; this executable runs %s\n", path.c_str(), game_code,
               versions.c_str());
    return false;
}

const RomImage& rom_image() { return g_cartridge; }

void rom_override(uint32_t offset, const uint8_t* data, uint32_t size) {
    rom_override_lazy(offset, size, [data]() { return data; });
}

void rom_override_lazy(uint32_t offset, uint32_t size, std::function<const uint8_t*()> load) {
    if (size == 0) return;
    // Before any patch starting at the same offset, like std::lower_bound.
    auto where = std::partition_point(g_patches.begin(), g_patches.end(),
                                      [offset](const Patch& p) { return p.begin < offset; });
    g_patches.insert(where, Patch{offset, size, nullptr, std::move(load)});
}

bool rom_overridden() { return !g_patches.empty(); }

void rom_read(uint32_t offset, void* dst, uint32_t size) {
    g_cartridge.read(offset, dst, size);
    if (g_patches.empty()) return;
    const uint64_t first = offset;
    const uint64_t last = first + size;  // exclusive
    // Skip the patches that end at or before the start of the read.
    auto patch = std::partition_point(g_patches.begin(), g_patches.end(),
                                      [first](const Patch& p) { return p.end() <= first; });
    for (; patch != g_patches.end() && patch->begin < last; ++patch) {
        const uint64_t from = std::max<uint64_t>(first, patch->begin);
        const uint64_t to = std::min<uint64_t>(last, patch->end());
        if (from >= to) continue;
        if (patch->bytes == nullptr && patch->produce) patch->bytes = patch->produce();
        if (patch->bytes == nullptr) continue;
        std::memcpy(static_cast<uint8_t*>(dst) + (from - first), patch->bytes + (from - patch->begin), to - from);
    }
}

uint32_t rom_read32(uint32_t offset) {
    uint8_t word[4];
    rom_read(offset, word, sizeof word);
    return load32(word);
}

}  // namespace ntr
