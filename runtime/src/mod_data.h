// data.json: a mod's changes inside the game's tables, texts and packs, row by row (docs/modding/MODS.md,
// "data.json").
//
// A mod that replaces a whole file (files/) undoes what every mod before it did to that file, and the game
// keeps all its techniques, players or maps in a few files. With data.json a mod only says which rows, lines
// and entries are its own, new ones included; the game puts the changes of every mod together when it starts,
// after the whole files and the patches, in the order of the list. Two mods only clash over the same field of
// the same row, the same line or the same entry: then the later wins, with a warning.
//
//   {
//     "tables": {"data_iz/logic/@/command.dat": {"size": 28, "rows": {
//         "344": {"copy": 143, "set": {"0x18:u32": 191000}}}}},
//     "texts":  {"data_iz/logic/@/command.STR": {"1004": "Tornade de givre"}},
//     "packs":  {"data_iz/script/act": {"191000": {"copy": 100020, "patch": "data/act.bps"}}}
//   }
//
// "@" is the language folder of the cartridge played (fr, en...). A "copy" always reads the cartridge's own
// row or entry, never another mod's.
//
// Free of the rest of the runtime, so it is tested on its own (tools/tests/cpp/mod_data_test.cpp).
#pragma once

#include <cstdint>
#include <functional>
#include <map>
#include <optional>
#include <string>
#include <vector>

#include <ntr/json.h>

namespace ntr {

constexpr const char* kModDataFile = "data.json";
constexpr uint64_t kModDataMaxSize = 16u << 20;

using ModBytes = std::vector<uint8_t>;

// Where the changes read from. A path is one of the game's ("data_iz/logic/fr/command.dat"), any case.
struct ModDataSource {
    std::string language;  // replaces "@"
    std::function<std::optional<ModBytes>(const std::string& path)> original;  // the cartridge's file
    std::function<std::optional<ModBytes>(const std::string& path)> current;   // as the mods before left it
    std::function<bool(const std::string& path, ModBytes& out, std::string& error)> mod_file;  // a file of the mod
    std::function<std::optional<std::string>(const std::string& utf8)> encode;  // to the game's letters
};

// What mods changed so far, to tell two mods that change the same thing: "path row 344 0x18" -> the mod.
using ModDataOwners = std::map<std::string, std::string>;

// Applies `data` (the parsed data.json of the mod `name`): `out` gets every changed file, whole, by its path
// ("@" replaced). All or nothing: on a problem returns false with it in `error`, and `out` is empty. Things that
// deserve a word (another mod changed the same field) go to `warnings`, once per table or pack.
bool mod_data_apply(const Json& data, const std::string& name, const ModDataSource& source, ModDataOwners& owners,
                    std::map<std::string, ModBytes>& out, std::vector<std::string>& warnings, std::string& error);

// LZ10, the compression of the packs' entries. The decoder is lz10_decompress (runtime.h).
ModBytes lz10_compress(const ModBytes& in);

}  // namespace ntr
