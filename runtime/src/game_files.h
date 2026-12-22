// The game's files (NitroFS), as the engine serves them: one layer between the game and the
// cartridge image, used by the mods, the randomizer's mods, the HD text, the sound streams and
// the online player looks (roadmap 4.9, step 3 of the native port study).
//
// The game opens a file by path or by id (FS_OpenFileEx / FS_OpenFileFast) and reads it from the
// cartridge through the FAT, the table of where each file starts and ends. A replaced file is
// mapped past the end of the image and a copy of the FAT points the game to it (rom_override,
// rom.cpp): the game's code is unchanged, a file may change size, the game's package is never
// written. Before this layer, each user did that on its own (mods.cpp rewrote the FAT, text_hd.cpp
// and hle.cpp walked the tables again).
//
//   game_files()          the cartridge's table (path, id, place), read once
//   game_file_find(path)  a file by its path, any case, with or without "rom:/" or "/"
//   game_file_original()  the cartridge's bytes of a file
//   game_file_read(id)    the bytes the game reads now (replacements included)
//   game_file_replace()   gives a file new bytes; the last call for a file wins; only before
//                         game_files_commit(), which runs once, before the game starts
//   game_file_origin(id)  who replaced it ("" for the cartridge's)
//   game_file_current()   the bytes the game will read, even before the commit
//
// Native mods reach it through ie_mod_api.h (file_size, file_read, file_replace).
//
// Loose files: with NTR_GAME_FILES=<folder>, every file of the folder (data_iz/..., the same paths
// as files/ in a mod) replaces the game's, after the mods: for modders, a file dropped there is in
// the game at the next start, with no mod.ini, no patch and no package to rebuild.
//
// FilePlacer is free of the rest of the runtime, so it is tested on its own
// (tools/tests/cpp/game_files_test.cpp).
#pragma once

#include <cstdint>
#include <functional>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include <ntr/common.h>
#include <ntr/nitro.h>

namespace ntr {

// Where replaced files go: each one at the next free offset past the cartridge image, aligned as
// the cartridge's own, with its FAT entry (start, end) pointed at it.
class FilePlacer {
public:
    static constexpr uint32_t kAlign = 0x200;

    FilePlacer(std::vector<uint8_t> fat, uint64_t rom_size)
        : fat_(std::move(fat)), next_((rom_size + kAlign - 1) / kAlign * kAlign) {}

    // Points FAT entry `id` at `size` new bytes and returns their ROM offset; nothing when the id
    // is not in the table or the 4 GiB a cartridge address reaches are full.
    std::optional<uint32_t> place(uint16_t id, uint32_t size) {
        if (size_t(id) >= entries() || next_ + size > 0xFFFFFFFFull) return std::nullopt;
        const uint32_t at = uint32_t(next_);
        store32(&fat_[size_t(id) * 8], at);
        store32(&fat_[size_t(id) * 8 + 4], uint32_t(next_ + size));
        next_ = (next_ + size + kAlign - 1) / kAlign * kAlign;
        return at;
    }

    const std::vector<uint8_t>& fat() const { return fat_; }
    size_t entries() const { return fat_.size() / 8; }

private:
    std::vector<uint8_t> fat_;
    uint64_t next_;
};

// Produces a replaced file's bytes, on the first read that needs them (they must stay valid).
using GameFileLoader = std::function<const uint8_t*()>;

// The largest file a replacement may have.
constexpr uint64_t kGameFileMaxSize = 0x10000000;  // 256 MiB

const std::vector<NitroFile>& game_files();
const NitroFile* game_file_find(std::string_view path);
std::vector<uint8_t> game_file_original(const NitroFile& file);
std::vector<uint8_t> game_file_read(uint16_t id);
// The bytes the game will read: before game_files_commit(), the last replacement given so far
// (produced now) or the cartridge's; after it, game_file_read(). -1 / empty for an unknown id.
int64_t game_file_current_size(uint16_t id);
std::vector<uint8_t> game_file_current(uint16_t id);

// `id` is a FAT entry: a named file or an overlay's file. False when the table is already
// committed or the id is not in the FAT.
bool game_file_replace(uint16_t id, uint32_t size, GameFileLoader load, std::string origin);
std::string game_file_origin(uint16_t id);

// The loose files of NTR_GAME_FILES (see above): returns how many replace a game file; the files
// the game does not have go to `warnings`.
size_t game_files_load_loose(std::vector<std::string>& warnings);
// What the loose files hold (for savestates, which must not mix files), 0 when there are none.
uint64_t game_files_loose_fingerprint();

// Writes the FAT copy and maps the replacements, once; returns how many files are replaced.
size_t game_files_commit();

}  // namespace ntr
