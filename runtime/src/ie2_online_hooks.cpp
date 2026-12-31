// IE2 online hooks (Roadmap 5.2, private test): see ntr/ie2_online_hooks.h and
// docs/online/IE2-HOOKS.md.
#include <ntr/ie2_online_hooks.h>

#include <cstdlib>

namespace ntr::online {

namespace {

// BEEF / BEBF (one executable, the same BSS; the other languages: ie2_bss_shift). Main-module code addresses of IE2 are those of
// IE1 FR moved by the code that differs; each BSS root comes from the literal pool of the IE2
// function that matches the IE1 one named in the comment (docs/online/IE2-HOOKS.md, section 2).
constexpr uint32_t kBeefPresenceOverlayArea = 0x020FCE40u;  // game_ie2fr.h NTR_PRESENCE_AREA
constexpr uint32_t kBeefMovieOverlayArea = 0x02178740u;     // game_ie2fr.h NTR_PRESENCE_MOVIE_AREA
constexpr int kIe2StoryOverlay = 0;
constexpr int kIe2TitleOverlay = 3;
constexpr int kIe2MovieOverlay = 95;                         // NTR_PRESENCE_MOVIE_OVERLAY
constexpr uint32_t kBeefPlaceMapStrAddr = 0x020D44B8u;      // FieldPlace (0x020D3B60) + 0x958, NTR_PLACE_MAP
constexpr uint32_t kBeefCharMgrPtrAddr = 0x020C4614u;       // IE1 0x020C4C2C (25 literals)
constexpr uint32_t kBeefEventScriptMgr = 0x020D97B8u;       // IE1 0x020D9ED8
constexpr uint32_t kIe2EventRunningOffset = 0x6A88u;        // IsRunning 0x02052798 (IE1 +0x6A64)
constexpr uint32_t kIe2EventStateOffset = 0x6A9Cu;          // (IE1 +0x6A78)
constexpr uint32_t kBeefAppAddr = 0x020C44C0u;              // g_app, IE1 0x020C4B00 (0x0203E400)
constexpr uint32_t kBeefSceneMgrPtrAddr = kBeefAppAddr + 0x30u;
constexpr uint32_t kBeefG3dGlbAddr = 0x020BF338u;           // NNS_G3dGlb, IE1 0x020BF978 (0x0202BC70)
// CharacterManager: GetEntity 0x020883A4 reads the count at +0x38 and the handles at +0x28,
// GetSlot 0x02087AE8 the entities at +0x40 (IE1: +0x28, +0x18, +0x30); stride 0xD4 and the
// FieldEntity offsets are IE1's (Spawn 0x020881A4).
constexpr uint32_t kIe2CharMgrPartyHandlesOffset = 0x28u;
constexpr uint32_t kIe2CharMgrPartyCountOffset = 0x38u;
constexpr uint32_t kIe2CharMgrEntitiesOffset = 0x40u;
// The field's other scene (ov000 0x020FCF44 registers it with 0x0203E150, IE1's 0x0203E04C): seen
// at SceneManager + 0x30 on the free overworld after some loads, instead of 0x83.
constexpr uint32_t kIe2FieldAltSceneId = 0x82u;

}  // namespace

int online_game_of(Cartridge cartridge) noexcept {
    switch (cartridge) {
        case Cartridge::Ie1Fr:
        case Cartridge::Ie1En:
        case Cartridge::Ie1It:
        case Cartridge::Ie1Es: return 1;
        case Cartridge::Ie2FrFire:
        case Cartridge::Ie2FrBlizzard:
        case Cartridge::Ie2EnFire:
        case Cartridge::Ie2EnBlizzard:
        case Cartridge::Ie2ItFire:
        case Cartridge::Ie2ItBlizzard:
        case Cartridge::Ie2EsFire:
        case Cartridge::Ie2EsBlizzard: return 2;
    }
    return 0;
}

uint32_t ie2_bss_shift(Cartridge cartridge) noexcept {
    switch (cartridge) {
        case Cartridge::Ie2EnFire:
        case Cartridge::Ie2EnBlizzard: return 0x620;
        case Cartridge::Ie2ItFire:
        case Cartridge::Ie2ItBlizzard: return 0x3C0;
        case Cartridge::Ie2EsFire:
        case Cartridge::Ie2EsBlizzard: return 0x1E0;
        default: return 0;
    }
}

bool online_ie2_enabled() noexcept {
    static const bool on = [] {
        const char* v = std::getenv("NTR_ONLINE_IE2");
        return v && v[0] == '1' && v[1] == 0;
    }();
    return on;
}

bool is_ie2_online_cartridge(std::string_view game_code_or_id, Cartridge& out) noexcept {
    if (game_code_or_id == "ie2fr") game_code_or_id = "BEEF";
    if (game_code_or_id == "ie2en") game_code_or_id = "BEEP";
    if (game_code_or_id == "ie2it") game_code_or_id = "BEEI";
    if (game_code_or_id == "ie2es") game_code_or_id = "BEES";
    Cartridge c{};
    if (!parse_cartridge(game_code_or_id, c) || online_game_of(c) != 2) return false;
    out = c;
    return true;
}

bool is_online_cartridge(std::string_view game_code_or_id, Cartridge& out, bool allow_ie2) noexcept {
    if (is_ie1_online_cartridge(game_code_or_id, out)) return true;
    return allow_ie2 && is_ie2_online_cartridge(game_code_or_id, out);
}

bool is_online_cartridge(std::string_view game_code_or_id, Cartridge& out) noexcept {
    if (is_ie1_online_cartridge(game_code_or_id, out)) return true;
    // The flag is read only for an IE2 code: an IE1 session never looks at it.
    Cartridge ie2{};
    if (!is_ie2_online_cartridge(game_code_or_id, ie2) || !online_ie2_enabled()) return false;
    out = ie2;
    return true;
}

Ie1OverworldAddresses ie2_overworld_addresses(Cartridge cartridge) noexcept {
    Ie1OverworldAddresses a;
    const uint32_t shift = ie2_bss_shift(cartridge);
    a.cartridge = cartridge;
    a.bss_shift = -int32_t(shift);
    a.presence_overlay_area = kBeefPresenceOverlayArea - shift;
    a.movie_overlay_area = kBeefMovieOverlayArea - shift;
    a.story_overlay_id = kIe2StoryOverlay;
    a.title_overlay_id = kIe2TitleOverlay;
    a.movie_overlay_id = kIe2MovieOverlay;
    // IE2's save mirror is not mapped here: the map comes from its name, never from an area byte.
    a.save_ram_base = a.player_name_addr = a.area_id_addr = a.chapter_addr = 0;
    a.place_map_str_addr = kBeefPlaceMapStrAddr - shift;
    a.char_mgr_ptr_addr = kBeefCharMgrPtrAddr - shift;
    a.event_running_addr = kBeefEventScriptMgr + kIe2EventRunningOffset - shift;
    a.event_state_addr = kBeefEventScriptMgr + kIe2EventStateOffset - shift;
    a.scene_mgr_ptr_addr = kBeefSceneMgrPtrAddr - shift;
    a.field_hud_scene_id = kIe1FieldHudSceneId;  // the same scene ID on IE2's free overworld
    a.field_alt_scene_id = kIe2FieldAltSceneId;
    a.g3d_glb_addr = kBeefG3dGlbAddr - shift;
    a.char_mgr_party_handles_offset = kIe2CharMgrPartyHandlesOffset;
    a.char_mgr_party_count_offset = kIe2CharMgrPartyCountOffset;
    a.char_mgr_entities_offset = kIe2CharMgrEntitiesOffset;
    a.coord_scale = 1.0f / 4096.0f;
    return a;
}

Ie1BootAddresses ie2_boot_addresses(Cartridge cartridge) noexcept {
    Ie1BootAddresses a;
    a.app_addr = kBeefAppAddr - ie2_bss_shift(cartridge);
    return a;
}

Ie1OverworldAddresses online_overworld_addresses(Cartridge cartridge) noexcept {
    return online_game_of(cartridge) == 2 ? ie2_overworld_addresses(cartridge) : ie1_overworld_addresses(cartridge);
}

Ie1BootAddresses online_boot_addresses(Cartridge cartridge) noexcept {
    return online_game_of(cartridge) == 2 ? ie2_boot_addresses(cartridge) : ie1_boot_addresses(cartridge);
}

}  // namespace ntr::online
