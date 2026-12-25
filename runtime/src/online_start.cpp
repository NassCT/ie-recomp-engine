// The online start, guest side (ntr/online_start.h, docs/online/IE1-ONLINE-BOOT.md).
//
// Four of the game's routines are hooked (mod_hooks.h), online only, before any mod:
//  - the application's start: it sets everything up as usual, but the mode it would open (the
//    title) is not opened. The game is kept as it is then (savestate.cpp, fresh_state), our save
//    state is put in the game's variables and the story mode is opened: no title code has run.
//  - the mode switch: when the game itself goes back to its title (end credits, « Quit »), it is
//    put back to that kept moment instead, and the world is opened again from the last save. A
//    console reset (a lost match) does the same (host_request_reset): the window and the
//    connection stay, and nothing of the match is left in memory.
//  - the field menu's choice: « Save » asks for our own automatic save.
//  - the event scripts' commands (IE1): the cartridge's notices (« This game is a work of
//    fiction »), which the opening of a new game shows before its movie, are passed over.
// The save is read from our own copy in memory (card_save_data): the game's file screens, its
// « load » routine and the backup chip have no part in it.
#include "online_start.h"

#include <cstring>
#include <string>

#include <ntr/guest.h>
#include <ntr/online_start.h>

#include "../game/save_file.h"
#include "mod_hooks.h"
#include "online_session.h"
#include "pxi.h"
#include "runtime.h"
#include "versus.h"

namespace ntr {

namespace {

using online::OnlineStartAddresses;

int kOwner;  // the address names these hooks in the registry
OnlineStartAddresses g_at;
bool g_deferred = false;        // the application starts: its first mode waits
bool g_name_missing = false;    // a new character plays under kFallbackName until the server's name comes
constexpr char kFallbackName[] = "Player";
constexpr int kNameWaitFrames = 60 * 15;     // for the server's welcome

uint32_t call(Cpu& c, uint32_t fn, uint32_t r0 = 0, uint32_t r1 = 0, uint32_t r2 = 0, uint32_t r3 = 0) {
    const uint32_t sp = c.r[13];
    c.r[13] = sp - 8;
    wr32(c.r[13], 0);  // IE2's Match_Setup has a fifth argument, 0
    c.r[0] = r0;
    c.r[1] = r1;
    c.r[2] = r2;
    c.r[3] = r3;
    call_address(c, fn);
    c.r[13] = sp;
    return c.r[0];
}

void black_screens(Cpu& c) {
    call(c, g_at.set_black_fn, 0);
    call(c, g_at.set_black_fn, 1);
}

void write_name(const std::vector<uint8_t>& name) {
    for (const uint32_t to : {g_at.save_data_addr + g_at.name_offset, g_at.name_buffer_addr}) {
        for (size_t k = 0; k <= online::kPlayerNameBytes; k++) wr8(to + uint32_t(k), k < name.size() ? name[k] : 0);
    }
}

// What the game's file screen does with a good save, from our image.
bool load_state(Cpu& c) {
    const std::vector<uint8_t>& image = card_save_data();
    const uint32_t buffer = call(c, g_at.alloc_buffer_fn, g_at.manager_addr, online::kSaveBlockSize);
    if (buffer == 0) {
        NTR_LOG("[online] start: no memory for the save\n");
        return false;
    }
    for (uint32_t k = 0; k < online::kSaveBlockSize; k += 4) {
        uint32_t word;
        std::memcpy(&word, &image[online::kSaveBlockOffset + k], 4);
        wr32(buffer + k, word);
    }
    wr32(g_at.manager_addr + online::kIe1SaveMgrBufferOffset, buffer);
    wr32(g_at.manager_addr + 0x48, 0);  // take everything, then give the buffer back
    const int32_t result = int32_t(call(c, g_at.apply_fn, g_at.manager_addr, 0));
    if (result != 0) {
        NTR_LOG("[online] start: the game refused the save (%d)\n", int(result));
        return false;
    }
    wr8(g_at.slot_addr, 0);
    uint32_t saves;  // the next save counts on from here
    std::memcpy(&saves, &image[online::kSaveBlockOffset + online::kSaveCountOffset], 4);
    wr32(g_at.match_addr + g_at.save_count_offset, saves);
    call(c, g_at.place_mode_fn, g_at.field_place_addr, online::kFieldPlaceFromSave);
    return true;
}

// What the game does after the name entry of « New game », with the character's name.
void new_character(Cpu& c) {
    std::vector<uint8_t> name = online::online_player_name(host_online_name());
    if (name.empty() && host_online_name_expected()) {
        for (int k = 0; k < kNameWaitFrames && name.empty(); k++) {
            call(c, g_at.wait_vblank_fn);
            name = online::online_player_name(host_online_name());
        }
    }
    g_name_missing = name.empty();
    if (g_name_missing) name.assign(kFallbackName, kFallbackName + sizeof kFallbackName - 1);
    write_name(name);

    wr32(g_at.save_data_addr + g_at.play_time_offset, 0);
    wr32(g_at.save_data_addr + g_at.draw_id_offset, rd32(g_at.manager_addr + 0x20));
    call(c, g_at.characters_reset_fn, rd32(g_at.characters_ptr_addr));
    call(c, g_at.objects_reset_fn, rd32(g_at.objects_ptr_addr));
    call(c, g_at.field_reset_fn);
    call(c, g_at.match_setup_fn, g_at.match_addr, 0, 1, 1);
    const uint32_t team = call(c, g_at.match_team_fn, g_at.match_addr, 0);
    const uint32_t text = call(c, g_at.text_fn, g_at.team_text);
    call(c, g_at.team_name_fn, team, 0x1F, text);

    // The opening's script, by the name of its value in the game's settings.
    static constexpr char kScript[] = "RPG_SCRIPT_NO";
    const uint32_t sp = c.r[13];
    c.r[13] = sp - 16;
    for (uint32_t k = 0; k < sizeof kScript; k++) wr8(c.r[13] + k, uint8_t(kScript[k]));
    const uint32_t script = call(c, g_at.find_value_fn, g_at.values_addr, c.r[13]);
    c.r[13] = sp;
    call(c, g_at.events_reset_fn, g_at.events_addr);
    call(c, g_at.events_start_fn, g_at.events_addr, script);
    wr32(g_at.manager_addr + 0x28, 1);
    wr32(g_at.manager_addr + 0x2C, 0);
    wr8(g_at.manager_addr + 0x40, 1);
    call(c, g_at.place_reset_fn, g_at.field_place_addr);
}

// The game's variables from our save state, then the story mode asked for.
void open_world(Cpu& c) {
    if (versus_opening()) {  // a match between players: the lobby, from the same save (versus.h)
        black_screens(c);
        if (!load_state(c)) return versus_leave("the save cannot be read");
        versus_open_lobby(c);
        return;
    }
    if (versus_away()) {  // the match was called off since this game was put back: the player's own moment comes, not a new start
        black_screens(c);
        for (;;) call(c, g_at.wait_vblank_fn);
    }
    // The server's state when it holds the game, else the save the launcher brought.
    const OnlineSessionStart how = online_session_start([&] { call(c, g_at.wait_vblank_fn); });
    const std::vector<uint8_t>& image = card_save_data();
    if (!online_save_readable(image)) host_online_refuse_save();  // does not come back
    black_screens(c);
    if (online_save_blank(image)) {
        NTR_LOG("[online] start: a new character\n");
        new_character(c);
    } else {
        if (!load_state(c)) host_online_refuse_save();
        NTR_LOG("[online] start: the save state is in place\n");
    }
    online_session_started(how);
    black_screens(c);
    wr32(g_at.app_addr + 0x08, online::kIe1AppModeStory);
}

int on_main_init(IeHookCall* hook, void*) {
    Cpu& c = *reinterpret_cast<Cpu*>(hook->cpu);
    g_deferred = true;
    modhooks::call_original(hook);  // asks for the title mode, opens nothing
    g_deferred = false;
    black_screens(c);
    // The started game is kept here: each return to the world comes out of this same wait.
    fresh_state_request_keep();
    while (fresh_state() == FreshState::None) call(c, g_at.wait_vblank_fn);
    open_world(c);
    call(c, g_at.switch_mode_fn);
    return IE_HOOK_CONTINUE;
}

// The game asks for its title (the credits, a return to the menu): the world is opened again. The
// console reset (a lost match) comes through host_request_reset, after the game's own fade.
int on_switch_mode(IeHookCall* hook, void*) {
    if (g_deferred) return IE_HOOK_CONTINUE;
    Cpu& c = *reinterpret_cast<Cpu*>(hook->cpu);
    const uint32_t asked = rd32(g_at.app_addr + 0x08);
    if (asked != 0 && versus_on()) {
        if (!versus_takes_exit(asked)) {
            modhooks::call_original(hook);
            return IE_HOOK_CONTINUE;
        }
        black_screens(c);
        for (;;) call(c, g_at.wait_vblank_fn);  // replaced by the kept world
    }
    const bool fading = rd32(g_at.fade_addr) != 0 || rd32(g_at.fade_addr + 0x0C) != 0;
    if ((asked == online::kIe1AppModeTitle || asked == online::kIe1AppModeStartup) && !fading) {
        NTR_LOG("[online] start: the game goes back to its title: the world is opened again\n");
        black_screens(c);
        host_request_reset(online::kIe1OnlineBootResetParameter);
        for (;;) call(c, g_at.wait_vblank_fn);  // replaced by the started game
    }
    modhooks::call_original(hook);
    return IE_HOOK_CONTINUE;
}

// « Save » in the field menu: the game saves by itself online, so the item opens nothing. It asks
// for our own save and a notice says so; the menu closes, as with « Back ».
int on_menu_item(IeHookCall* hook, void*) {
    Cpu& c = *reinterpret_cast<Cpu*>(hook->cpu);
    modhooks::call_original(hook);
    if (c.r[0] == online::kFieldMenuSaveItem && host_online_menu_save()) c.r[0] = 0;
    return IE_HOOK_CONTINUE;
}

// One command of an event script. The notices' commands do nothing: the card stays until the movie.
int on_event_command(IeHookCall* hook, void*) {
    Cpu& c = *reinterpret_cast<Cpu*>(hook->cpu);
    const uint32_t vm = c.r[0], step = c.r[1], result = c.r[2];
    uint32_t record = rd32(step);
    int at = 0;
    const bool notice = online::online_start_notice([&](int k) -> uint16_t {
        for (; at < k; at++) {
            const uint32_t size = rd16(record + 2);
            if (size < 8 || size > 0x100) return 0;
            record += size;
        }
        return rd16(record + 4);
    });
    if (notice) c.r[0] = call(c, g_at.event_skip_fn, vm, step, result);
    else modhooks::call_original(hook);
    return IE_HOOK_CONTINUE;
}

bool hook(uint32_t address, const char* module, IeHookFn fn) {
    char where[32];
    std::snprintf(where, sizeof where, "%s0x%08x", module, address);
    modhooks::Target target;
    std::string error;
    if (modhooks::resolve(where, target, error) && modhooks::add(&kOwner, target, IE_HOOK_REPLACE, fn, nullptr) >= 0) {
        return true;
    }
    NTR_LOG("[online] start: no hook on %s: %s\n", where, error.c_str());
    return false;
}

}  // namespace

bool online_save_blank(const std::vector<uint8_t>& image) { return game::image_blank(image); }

bool online_save_readable(const std::vector<uint8_t>& image) {
    // As the launcher and the vault judge it: a match replay with a wrong sum is no reason to refuse.
    return !card_save_lost() && game::image_usable(image) && game::image_health(image) != game::Health::Unknown;
}

void online_start_install_hooks() {
    static bool done = false;
    online::Cartridge cart{};
    if (done || modhooks::locked() || !host_online_start(cart)) return;
    done = true;
    g_at = online::online_start_addresses(cart);
    if (hook(g_at.main_init_fn, "", on_main_init) && hook(g_at.switch_mode_fn, "", on_switch_mode) &&
        hook(g_at.menu_item_fn, "ov000:", on_menu_item)) {
        versus_install_hooks();
        if (g_at.event_run_fn != 0) hook(g_at.event_run_fn, "ov015:", on_event_command);
        return;
    }
    NTR_LOG("[online] start: this version of the game cannot open straight in the world\n");
    modhooks::remove_owner(&kOwner);
    g_at = {};
}

bool online_start_open_save(Cpu& c, const OnlineStartAddresses& at) {
    g_at = at;
    black_screens(c);
    const std::vector<uint8_t>& image = card_save_data();
    return !online_save_blank(image) && online_save_readable(image) && load_state(c);
}

void online_start_travel(Cpu& c, const OnlineStartAddresses& at, const char* map, uint8_t place, uint32_t script) {
    // As the travel map's page does when a place is chosen: the next map, the place, whose number the chapter's script
    // takes for where to stand, then the field's scene again.
    const uint32_t sp = c.r[13], size = uint32_t(std::strlen(map)) + 1;
    c.r[13] = sp - 32;
    for (uint32_t k = 0; k < size && k < 32; k++) wr8(c.r[13] + k, k + 1 < size ? uint8_t(map[k]) : 0);
    call(c, at.next_map_fn, at.field_place_addr, c.r[13], uint32_t(-1));
    c.r[13] = sp;
    wr8(at.field_place_addr + online::kFieldPlaceTravelTo, place);
    call(c, at.events_start_fn, at.events_addr, script);
    const uint32_t scenes = rd32(at.app_addr + 0x30);
    call(c, at.scene_set_fn, scenes, 0, online::kSceneField);
    wr8(scenes + 4, 1);  // it is the scene shown already: opened again all the same
}

bool online_start_ready() { return g_at.mapped(); }

int online_start_fade(int screen) {
    return g_at.mapped() ? int16_t(rd16(g_at.fade_addr + 4 + uint32_t(screen) * 0x0C)) : online::kFadeBlack;
}

void online_start_name_tick() {
    if (!g_name_missing) return;
    const std::vector<uint8_t> name = online::online_player_name(host_online_name());
    if (name.empty()) return;
    g_name_missing = false;
    write_name(name);
}

}  // namespace ntr
