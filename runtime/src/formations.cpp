// The cartridge's formations (formations.h).
#include "formations.h"

#include <vector>

#include "game_files.h"

namespace ntr {

namespace {
using team::kFormationRecord, team::kFormationDrawing;
}  // namespace

std::optional<team::Formation> formation(uint32_t number) {
    static const auto read = [](const char* path) {
        const NitroFile* const file = game_file_find(path);
        return file ? game_file_read(file->id) : std::vector<uint8_t>();
    };
    static const std::vector<uint8_t> records = read("/data_iz/logic/fmt.pkb"), drawings = read("/data_iz/logic/fmtsm.dat");
    if (number < 1 || number * kFormationRecord > records.size() || (number + 1) * kFormationDrawing > drawings.size()) return std::nullopt;
    return team::read_formation(&records[(number - 1) * kFormationRecord], kFormationRecord, &drawings[number * kFormationDrawing], kFormationDrawing);
}

}  // namespace ntr
