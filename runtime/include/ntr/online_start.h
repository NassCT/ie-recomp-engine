// The online start (Roadmap 5.2, docs/online/IE1-ONLINE-BOOT.md): the player's world is opened
// from our own save state, with none of the game's title, file or save screens.
//
// The pure part: the addresses of the game's own steps, the character's name in the game's
// letters, and the loading card's life. The guest side is runtime/src/online_start.cpp, the
// host side runtime/src/host.cpp. Solo never comes here.
#pragma once

#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

#include <ntr/ie1_online_hooks.h>

namespace ntr::online {

// What « Continue » and « New game » do once their screens are done, routine by routine. The code
// of the main program is at the same place in the four European IE1 cartridges; the data and the
// always loaded overlay 15 move with the BSS shift. IE2: Feu and Glace share one executable.
struct OnlineStartAddresses {
    bool ie2 = false;
    // Hooked: the start of the application, and its mode switch.
    uint32_t main_init_fn = 0;
    uint32_t switch_mode_fn = 0;
    uint32_t menu_item_fn = 0;   // overlay 0: the field menu's item under the stylus, 0 for none
    uint32_t event_run_fn = 0;   // overlay 15, IE1: runs one command of an event script (vm, step, result), 0 for none
    // Called.
    uint32_t event_skip_fn = 0;  // overlay 15, IE1: what a command it does not know does: nothing, done
    uint32_t set_black_fn = 0;  // overlay 15: (screen)
    uint32_t alloc_buffer_fn = 0, apply_fn = 0;
    uint32_t place_mode_fn = 0;    // how the field places the player: 8, where the save says
    uint32_t place_reset_fn = 0;   // a new game's first place
    uint32_t characters_reset_fn = 0, objects_reset_fn = 0, field_reset_fn = 0;
    uint32_t match_setup_fn = 0, match_team_fn = 0;
    uint32_t text_fn = 0, team_name_fn = 0;
    uint32_t find_value_fn = 0, events_reset_fn = 0, events_start_fn = 0, scene_set_fn = 0, next_map_fn = 0;
    uint32_t wait_vblank_fn = 0;
    // Data.
    uint32_t app_addr = 0, fade_addr = 0, manager_addr = 0, slot_addr = 0, save_data_addr = 0;
    uint32_t field_place_addr = 0, match_addr = 0, name_buffer_addr = 0;
    uint32_t save_count_offset = 0;  // from match_addr: how many times the game was saved, which only the file screen sets
    uint32_t characters_ptr_addr = 0, objects_ptr_addr = 0, values_addr = 0, events_addr = 0;
    // A new game's details.
    uint32_t name_offset = 0, play_time_offset = 0, draw_id_offset = 0;  // in the save data
    uint32_t team_text = 0;  // the text number of the team's first name

    bool mapped() const noexcept { return main_init_fn != 0; }
};

OnlineStartAddresses online_start_addresses(Cartridge cartridge) noexcept;

inline constexpr uint32_t kFieldPlaceFromSave = 8;
inline constexpr uint32_t kSceneField = 130;            // the top screen's scene while the player walks
inline constexpr uint32_t kFieldPlaceTravelTo = 1;     // in the FieldPlace: the place the travel map goes to
inline constexpr uint32_t kFieldMenuSaveItem = 6;      // in both games
inline constexpr uint32_t kSaveBlockOffset = 0x40;     // the state in the 64 KiB image, after the header
inline constexpr uint32_t kSaveBlockSize = 0xFFC0;
inline constexpr uint32_t kSaveCountOffset = 0x54;     // in that block: the number of saves
inline constexpr size_t kPlayerNameBytes = 20;         // the save's name, without its closing 0
inline constexpr int kFadeBlack = -0x100;

// A character's name in the game's one-byte letters: at most kPlayerNameBytes, a letter the
// cartridge's font does not have is left out (é, ñ, ü... are there). Empty when nothing is left.
std::vector<uint8_t> online_player_name(std::string_view utf8);

// The event script commands of the cartridge's notices, which the opening of a new game (IE1's
// script 92010100, IE2's 21010000) shows before its movie: pictures (IE1) or small scenes with one
// sprite (IE2), waits for a button, then the movie.
inline constexpr uint16_t kEventShowPicture = 0x2001, kEventHidePicture = 0x2002, kEventWait = 0x3002, kEventMovie = 0x3010;
inline constexpr uint16_t kEventShowScene = 0x202C, kEventHideScene = 0x202D;  // IE2
inline constexpr bool event_shows(uint16_t op) { return op == kEventShowPicture || op == kEventShowScene; }
inline constexpr bool event_hides(uint16_t op) { return op == kEventHidePicture || op == kEventHideScene; }

// True when the command `at` and those after it are only pictures and waits up to a movie: the
// notices. `opcode(k)`: the opcode k commands further, 0 when there is none.
template <class Opcode>
bool online_start_notice(Opcode&& opcode) {
    constexpr int kMost = 16;  // IE1 has 7, IE2 8
    const uint16_t first = opcode(0);
    if (!event_shows(first) && !event_hides(first) && first != kEventWait) return false;
    bool hidden = false;  // a wait alone before a movie is not a notice
    for (int k = 0; k < kMost; k++) {
        const uint16_t op = opcode(k);
        if (op == kEventMovie) return hidden;
        if (event_hides(op)) hidden = true;
        else if (!event_shows(op) && op != kEventWait) return false;
    }
    return false;
}

// The loading card: from the moment the world is asked for until the story mode lights the
// screens again. Pure, one step a frame.
class OnlineStart {
public:
    enum class Phase : uint8_t {
        Off,      // Solo
        Loading,  // the card is shown, the inputs wait
        InWorld,  // the player plays
    };
    static constexpr uint64_t kTimeoutFrames = 60 * 40;  // never a card for ever
    static constexpr uint64_t kOneScreenFrames = 60;     // one screen lit, the other still black

    // The world is being opened: the first start, then each time the game leaves for its title.
    void begin() noexcept;
    // The exact moment the player left is back: no world to wait for.
    void resumed() noexcept;
    // `top`, `bottom`: the screens' fade levels (kFadeBlack: black). The game lights the top one
    // first: both are waited for, but not for ever (a scene can leave one black).
    void tick(const Ie1AppState& st, int top, int bottom) noexcept;
    bool loading() const noexcept { return phase_ == Phase::Loading; }
    Phase phase() const noexcept { return phase_; }
    uint64_t frames() const noexcept { return frames_; }
    uint32_t entries() const noexcept { return entries_; }  // times the world was entered
    bool timed_out() const noexcept { return timed_out_; }

private:
    Phase phase_ = Phase::Off;
    uint64_t frames_ = 0;
    uint64_t lit_ = 0;  // frames with one screen lit
    uint32_t entries_ = 0;
    bool timed_out_ = false;
};

// A press that answered or passed the loading card is not one for the game: what is held behind
// the card reaches it only after a release (« Yes » turned the page of the dialogue it came back
// to). The directions go through at once: a player may walk on.
class HeldBehindCard {
public:
    uint16_t buttons(bool loading, uint16_t held) noexcept;
    bool pen(bool loading, bool down) noexcept;

private:
    uint16_t buttons_ = 0;
    bool pen_ = false;
};

const char* online_start_phase_name(OnlineStart::Phase phase) noexcept;

}  // namespace ntr::online
