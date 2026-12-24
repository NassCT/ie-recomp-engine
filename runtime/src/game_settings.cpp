// The cartridge's own two settings (ntr/game_settings.h): two bytes of its save data, and the routine its screen calls
// for the sound, also called after a save is loaded.
#include <ntr/game_settings.h>

#include "game_address.h"

#ifdef NTR_EUROPEAN

#include <ntr/native_page.h>

#include "native_game.h"
#include "runtime.h"

namespace ntr {

namespace {

constexpr uint32_t kHeadphones = native::per_game(0x9B6u, 0x9BEu), kWalk = kHeadphones + 1;  // from save_data
constexpr uint32_t kSoundFor = native::per_game(0x020412F0u, 0x02041564u);  // 2 the speakers, 7 headphones

}  // namespace

GameSettings game_settings() {
    const game::State* const game = game_state();
    if (!game || game->lineup().empty()) return {};  // no team: the title screen
    const uint32_t save = native::save_data();
    return {true, (rd8(save + kHeadphones) & 1) != 0, (rd8(save + kWalk) & 1) != 0};
}

void game_settings_press(const GameSettings& wanted) {
    native_page_press(native::kSettingsArea + int(wanted.headphones) + 2 * int(wanted.b_walks));
}

void native::take_settings(const Game& game, int area) {
    const bool headphones = (area & 1) != 0, walks = (area & 2) != 0;
    const uint32_t save = save_data();
    if (game_settings().headphones != headphones) game(kSoundFor, {headphones ? 7u : 2u});
    wr8(save + kHeadphones, headphones);
    wr8(save + kWalk, walks);
}

}  // namespace ntr

#else

namespace ntr {
GameSettings game_settings() { return {}; }
void game_settings_press(const GameSettings&) {}
}  // namespace ntr

#endif
