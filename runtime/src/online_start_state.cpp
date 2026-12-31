// The pure part of the online start (ntr/online_start.h).
#include <ntr/online_start.h>

#include <cstring>
#include <iterator>

#include <ntr/ie2_online_hooks.h>

#include "../game/letters.h"

namespace ntr::online {

OnlineStartAddresses online_start_addresses(Cartridge cartridge) noexcept {
    OnlineStartAddresses a;
    const Ie1SaveAddresses save = ie1_save_addresses(cartridge);
    a.app_addr = online_boot_addresses(cartridge).app_addr;
    a.manager_addr = save.manager_addr;
    a.slot_addr = save.slot_addr;
    if (online_game_of(cartridge) == 2) {
        a.ie2 = true;
        const uint32_t shift = ie2_bss_shift(cartridge);
        a.main_init_fn = 0x0203F600;
        a.switch_mode_fn = 0x0203EBD0;
        a.menu_item_fn = 0x020FFD08 - shift;
        a.event_run_fn = 0x0214BA0C - shift;
        a.event_skip_fn = 0x0214D874 - shift;
        a.set_black_fn = 0x02133820 - shift;
        a.alloc_buffer_fn = 0x02039700;
        a.apply_fn = 0x020390F8;
        a.place_mode_fn = 0x0209DB04;
        a.place_reset_fn = 0x0209D9BC;
        a.characters_reset_fn = 0x02088110;
        a.objects_reset_fn = 0x02091060;
        a.field_reset_fn = 0x02131E34 - shift;
        a.match_setup_fn = 0x01FFC738;
        a.match_team_fn = 0x0206B704;
        a.text_fn = shift == 0x620 ? 0x020A0858 : 0x020A0854;  // 4 bytes further on the English cartridges
        a.team_name_fn = 0x0201739C;
        a.find_value_fn = 0x02033508;
        a.events_reset_fn = 0x02052548;
        a.events_start_fn = 0x02052890;
        a.scene_set_fn = 0x0203E150;
        a.next_map_fn = 0x0209DEFC;
        a.wait_vblank_fn = 0x02008434;
        a.save_data_addr = a.slot_addr - 0x4F8;
        a.fade_addr = 0x020C47C0 - shift;
        a.field_place_addr = 0x020D3B60 - shift;
        a.match_addr = 0x020E8720 - shift;
        a.save_count_offset = 0x119C8;
        a.name_buffer_addr = 0x020C4A28 - shift;
        a.characters_ptr_addr = 0x020C4614 - shift;
        a.objects_ptr_addr = 0x020C458C - shift;
        a.values_addr = 0x020C461C - shift;
        a.events_addr = 0x020D97B8 - shift;
        a.name_offset = 0x4B0;
        a.play_time_offset = 0x4CC;
        a.draw_id_offset = 0x9D0;
        a.team_text = 0x161;
        return a;
    }
    // YEEF's addresses; the other cartridges' distance is that of g_app.
    const uint32_t shift = a.app_addr - 0x020C4B00u;
    a.main_init_fn = 0x0203F500;
    a.switch_mode_fn = 0x0203EAD8;
    a.menu_item_fn = 0x020FFA78 + shift;
    a.event_run_fn = 0x0214A11C + shift;
    a.event_skip_fn = 0x0214BE80 + shift;
    a.set_black_fn = 0x02132994 + shift;
    a.alloc_buffer_fn = 0x02039674;
    a.apply_fn = 0x02039164;
    a.place_mode_fn = 0x0209AC74;
    a.place_reset_fn = 0x0209AB38;
    a.characters_reset_fn = 0x02085934;
    a.objects_reset_fn = 0x0208E870;
    a.field_reset_fn = 0x02131034 + shift;
    a.match_setup_fn = 0x01FFCB50;
    a.match_team_fn = 0x0206A964;
    a.text_fn = cartridge == Cartridge::Ie1En ? 0x0209D8B8 : 0x0209D8B4;
    a.team_name_fn = 0x02017278;
    a.find_value_fn = 0x02033394;
    a.events_reset_fn = 0x02052384;
    a.events_start_fn = 0x020526CC;
    a.scene_set_fn = 0x0203E04C;
    a.next_map_fn = 0x0209B06C;
    a.wait_vblank_fn = 0x0200846C;
    a.save_data_addr = a.slot_addr - 0x4F4;
    a.fade_addr = 0x020C4E00 + shift;
    a.field_place_addr = 0x020D4280 + shift;
    a.match_addr = 0x020E8E00 + shift;
    a.save_count_offset = 0x118FC;
    a.name_buffer_addr = 0x020C5028 + shift;
    a.characters_ptr_addr = 0x020C4C2C + shift;
    a.objects_ptr_addr = 0x020C4BD8 + shift;
    a.values_addr = 0x020C4C44 + shift;
    a.events_addr = 0x020D9ED8 + shift;
    a.name_offset = 0x4AC;
    a.play_time_offset = 0x4C8;
    a.draw_id_offset = 0x9C8;
    a.team_text = 0x186;
    return a;
}

std::vector<uint8_t> online_player_name(std::string_view utf8) {
    std::vector<uint8_t> out;
    for (size_t k = 0; k < utf8.size() && out.size() < kPlayerNameBytes;) {
        const uint8_t c = uint8_t(utf8[k]);
        if (c < 0x80) {
            if (c >= 0x20 && c < 0x7F && !(c == ' ' && out.empty())) out.push_back(c);
            k++;
            continue;
        }
        size_t length = 1;
        while (k + length < utf8.size() && (uint8_t(utf8[k + length]) & 0xC0) == 0x80) length++;
        for (size_t l = 0; l < std::size(game::kLetters); l++) {
            if (game::kLetters[l] && utf8.substr(k, length) == game::kLetters[l]) out.push_back(uint8_t(0xA1 + l));
        }
        k += length;
    }
    while (!out.empty() && out.back() == ' ') out.pop_back();
    return out;
}

void OnlineStart::begin() noexcept {
    phase_ = Phase::Loading;
    frames_ = 0;
    lit_ = 0;
    timed_out_ = false;
}

void OnlineStart::resumed() noexcept {
    begin();
    phase_ = Phase::InWorld;
}

void OnlineStart::tick(const Ie1AppState& st, int top, int bottom) noexcept {
    if (phase_ != Phase::Loading) return;
    frames_++;
    const bool story = st.valid && st.requested_mode == 0 && st.current_mode == kIe1AppModeStory;
    lit_ = story && (top > kFadeBlack || bottom > kFadeBlack) ? lit_ + 1 : 0;
    const bool there = (lit_ > 0 && top > kFadeBlack && bottom > kFadeBlack) || lit_ >= kOneScreenFrames;
    if (!there && frames_ <= kTimeoutFrames) return;
    timed_out_ = !there;
    phase_ = Phase::InWorld;
    entries_++;
}

uint16_t HeldBehindCard::buttons(bool loading, uint16_t held) noexcept {
    constexpr uint16_t kDirections = 0x00F0;
    if (loading) {
        buttons_ = uint16_t(held & ~kDirections);
        return 0;
    }
    buttons_ &= held;  // let go: the next press counts
    return uint16_t(held & ~buttons_);
}

bool HeldBehindCard::pen(bool loading, bool down) noexcept {
    if (loading) {
        pen_ = down;
        return false;
    }
    pen_ = pen_ && down;
    return down && !pen_;
}

const char* online_start_phase_name(OnlineStart::Phase phase) noexcept {
    switch (phase) {
        case OnlineStart::Phase::Off: return "off";
        case OnlineStart::Phase::Loading: return "loading";
        case OnlineStart::Phase::InWorld: return "in the world";
    }
    return "?";
}

}  // namespace ntr::online
