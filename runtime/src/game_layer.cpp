// The game layer (runtime/game) on the running game: its memory, and the check of the tables.
#include <algorithm>
#include <optional>
#include <string>

#include <ntr/guest.h>

#include "../game/save_file.h"
#include "../game/state.h"
#include "game.h"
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

bool game_shown(game::Shown& shown) {
#ifdef NTR_SHOWN_WINDOW
    const GuestMemory memory;
    shown.talk = game::State::dialogue_at(memory, NTR_SHOWN_WINDOW, NTR_SHOWN_WINDOW_PLACE, NTR_SHOWN_WINDOW_ANSWERS);
    shown.scene = rd32(NTR_SHOWN_EVENTS) && rd32(NTR_SHOWN_EVENTS_STATE);
    const uint32_t scenes = rd32(NTR_SHOWN_SCENES);
    shown.menu = scenes >= 0x02000000u && scenes < 0x023FFF00u && rd32(scenes + 0x30) == NTR_SHOWN_FIELD_MENU;
    return true;
#else
    const game::State* game = game_state();
    if (!game) return false;
    shown = {game->dialogue(), game->field_menu_open(), game->event_running()};
    return true;
#endif
}

game::State* game_state() {
    static GuestMemory memory;
    static std::optional<game::State> state;
    static std::string tried;  // the version it was looked for on
    static uint64_t since = 0;  // when it was first refused, in the game's cycles
    const std::string code = game_version().game_code;
    if (code == tried) return state ? &*state : nullptr;
    std::string problem;
    state = game::State::attach(code, memory, problem);
    // The game unpacks its own code in its first frames: the table cannot match before that. Ten seconds
    // of the game's time, not a number of calls: they come several times a picture, and smooth 3D or no
    // frame limit show many more pictures while the game starts.
    constexpr uint64_t kUnpacking = 10ull * 60 * 263 * 2130;
    const uint64_t now = now_cycles();
    if (!since || now < since) since = now ? now : 1;
    if (!state && now - since < kUnpacking) return nullptr;
    since = 0;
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
