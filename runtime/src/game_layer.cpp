// The game layer (runtime/game) on the running game: its memory, and the check of the tables.
#include <algorithm>
#include <optional>
#include <string>

#include <ntr/guest.h>

#include "../game/save_file.h"
#include "../game/state.h"
#include "runtime.h"

namespace ntr {

namespace {

class GuestMemory final : public game::Memory {
public:
    uint32_t read(uint32_t at, int bytes) const override {
        return bytes == 1 ? rd8(at) : bytes == 2 ? rd16(at) : rd32(at);
    }
    void write(uint32_t at, int bytes, uint32_t value) override {
        if (bytes == 1) wr8(at, uint8_t(value));
        else if (bytes == 2) wr16(at, uint16_t(value));
        else wr32(at, value);
    }
};

}  // namespace

game::State* game_state() {
    static GuestMemory memory;
    static std::optional<game::State> state;
    static std::string tried;  // the version it was looked for on
    static int refusals = 0;
    const std::string code = game_version().game_code;
    if (code == tried) return state ? &*state : nullptr;
    std::string problem;
    state = game::State::attach(code, memory, problem);
    // The game unpacks its own code in its first frames: the table cannot match before that.
    if (!state && ++refusals < 600) return nullptr;
    refusals = 0;
    tried = code;
    if (state) NTR_LOG("[game] %s: state found, table checked in the code\n", code.c_str());
    else NTR_LOG("[game] state not used: %s\n", problem.c_str());
    return state ? &*state : nullptr;
}

void game_layer_check_save(const std::vector<uint8_t>& save) {
    const game::State* state = game_state();
    const game::SaveLayout* layout = game::image_layout(save);
    if (!state || layout != state->cartridge().layout) return;
    uint32_t same = 0, other = 0;
    std::string blocks;
    for (size_t k = 0; k < layout->block_count; k++) {
        const game::Block& b = layout->blocks[k];
        const uint32_t at = b.copied ? game::memory_address(state->cartridge(), b.at) : 0;
        if (!at) continue;
        uint32_t wrong = 0;
        for (uint32_t i = 0; i < b.size; i++) wrong += rd8(at + i) != save[b.at + i];
        same += b.size - wrong;
        other += wrong;
        if (wrong) blocks += std::string(" ") + b.name + ":" + std::to_string(wrong);
    }
    static LogCap cap;
    if (cap.allow("[game]", "save compared with memory")) {
        NTR_LOG("[game] save compared with the game's memory: %u bytes the same, %u not%s\n", same, other, blocks.c_str());
    }
}

}  // namespace ntr
