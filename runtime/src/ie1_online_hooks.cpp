// IE1 online overworld state reader, throttled movement publisher, sanitized HUD state,
// and session controller (Roadmap 5.2, Decisions 0007 and 0012).
//
// Strictly dormant in Solo mode: when NTR_ONLINE_SERVER or NTR_ONLINE_TICKET is unset or
// empty, no heap allocations, threads, sockets, RAM polls, or HUD overlays occur.
#include <ntr/common.h>
#include <ntr/ie1_online_hooks.h>
#include <ntr/ie2_online_hooks.h>

#include <algorithm>
#include <cctype>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <limits>
#include <optional>
#include <utility>

namespace ntr::online {

namespace {

// Verified YEEF (French IE1) base addresses from runtime/src/game_ie1.h,
// docs/modding/IE1-SAVE.md (save 0x0C0 -> RAM 0x020CACEC, delta 0x020CAC2C), live RAM probing
// on YEEF, and cross-ROM ARM9/ov000 verification across YEEF/YEEP/YEEI (docs/online/IE1-HOOKS.md).
constexpr uint32_t kYeefPresenceOverlayArea = 0x020FCD40u;
constexpr uint32_t kYeefMovieOverlayArea = 0x021747A0u;
constexpr uint32_t kYeefSaveRamBase = 0x020CACECu;      // Save offset 0x0C0
constexpr uint32_t kYeefPlayerNameAddr = 0x020CB0ECu;   // Save offset 0x4C0
constexpr uint32_t kYeefAreaIdAddr = 0x020CB118u;       // Save offset 0x4EC
constexpr uint32_t kYeefChapterAddr = 0x020CB136u;      // Save offset 0x50A

// Live-verified overworld BSS symbols on YEEF (identical -0x560 YEEP / -0x200 YEEI shift):
//   - FieldPlace (0x020D4280) + 0x588 = 0x020D4808 (NUL-terminated ASCII map ID e.g. "mr01b04")
//   - CharacterManager* static pointer = 0x020C4C2C (heap singleton, leader via GetEntity(0))
//   - EventScriptManager (0x020D9ED8) + 0x6A64 / + 0x6A78 = 0x020E093C / 0x020E0950 (IsRunning)
//   - g_app (0x020C4B00) + 0x30 = 0x020C4B30 (SceneManager* static pointer, menus & subscreens)
constexpr uint32_t kYeefPlaceMapStrAddr = 0x020D4808u;
constexpr uint32_t kYeefCharMgrPtrAddr = 0x020C4C2Cu;
constexpr uint32_t kYeefEventRunningAddr = 0x020E093Cu;
constexpr uint32_t kYeefEventStateAddr = 0x020E0950u;
constexpr uint32_t kYeefSceneMgrPtrAddr = 0x020C4B30u;
// NNS_G3dGlb (literal pool of NNS_G3dWorldPosToScrPos 0x0202BAFC and of its viewport getter
// 0x02028898): 0x020BF978 on YEEF, 0x020BF418 YEEP, 0x020BF778 YEEI, 0x020BF858 YEES (checked in
// the decompressed arm9.bin of YEEF/YEEP/YEEI and in config/ie1es/dsd relocations for YEES).
constexpr uint32_t kYeefG3dGlbAddr = 0x020BF978u;

constexpr int32_t kYeepBssShift = -0x560;
constexpr int32_t kYeeiBssShift = -0x200;
constexpr int32_t kYeesBssShift = -0x120;

constexpr bool is_valid_arm9_aligned_ptr(uint32_t ptr) noexcept {
    return ptr >= kArm9MainRamBase && ptr < kArm9MainRamEnd && (ptr & 3u) == 0u;
}

constexpr uint32_t apply_shift(uint32_t addr, int32_t shift) noexcept {
    return static_cast<uint32_t>(static_cast<int64_t>(addr) + static_cast<int64_t>(shift));
}

size_t effective_ram_size(const Arm9RamView& ram) noexcept {
    if (!ram.main_ram || ram.main_ram_size == 0) return 0;
    return std::min<size_t>(ram.main_ram_size, kArm9MainRamSize);
}

bool ram_offset_checked(const Arm9RamView& ram, uint32_t addr, size_t width, size_t& out_off) noexcept {
    const size_t limit = effective_ram_size(ram);
    if (limit == 0 || width == 0 || width > limit) return false;
    if (addr < kArm9MainRamBase) return false;
    const uint32_t off = addr - kArm9MainRamBase;
    if (off > limit - width) return false;
    out_off = static_cast<size_t>(off);
    return true;
}

bool decode_utf8_step(std::string_view input, size_t& pos, uint32_t& out_cp) noexcept {
    if (pos >= input.size()) return false;
    const uint8_t b0 = static_cast<uint8_t>(input[pos]);
    if (b0 < 0x80u) {
        out_cp = b0;
        ++pos;
        return true;
    }
    if ((b0 & 0xE0u) == 0xC0u) {
        if (pos + 1 >= input.size()) {
            ++pos;
            return false;
        }
        const uint8_t b1 = static_cast<uint8_t>(input[pos + 1]);
        if ((b1 & 0xC0u) != 0x80u) {
            ++pos;
            return false;
        }
        const uint32_t cp = (static_cast<uint32_t>(b0 & 0x1Fu) << 6) | static_cast<uint32_t>(b1 & 0x3Fu);
        if (cp < 0x80u) {
            pos += 2;
            return false;
        }
        out_cp = cp;
        pos += 2;
        return true;
    }
    if ((b0 & 0xF0u) == 0xE0u) {
        if (pos + 2 >= input.size()) {
            ++pos;
            return false;
        }
        const uint8_t b1 = static_cast<uint8_t>(input[pos + 1]);
        const uint8_t b2 = static_cast<uint8_t>(input[pos + 2]);
        if ((b1 & 0xC0u) != 0x80u || (b2 & 0xC0u) != 0x80u) {
            ++pos;
            return false;
        }
        const uint32_t cp = (static_cast<uint32_t>(b0 & 0x0Fu) << 12) |
                            (static_cast<uint32_t>(b1 & 0x3Fu) << 6) |
                            static_cast<uint32_t>(b2 & 0x3Fu);
        if (cp < 0x800u || (cp >= 0xD800u && cp <= 0xDFFFu)) {
            pos += 3;
            return false;
        }
        out_cp = cp;
        pos += 3;
        return true;
    }
    if ((b0 & 0xF8u) == 0xF0u) {
        if (pos + 3 >= input.size()) {
            ++pos;
            return false;
        }
        const uint8_t b1 = static_cast<uint8_t>(input[pos + 1]);
        const uint8_t b2 = static_cast<uint8_t>(input[pos + 2]);
        const uint8_t b3 = static_cast<uint8_t>(input[pos + 3]);
        if ((b1 & 0xC0u) != 0x80u || (b2 & 0xC0u) != 0x80u || (b3 & 0xC0u) != 0x80u) {
            ++pos;
            return false;
        }
        const uint32_t cp = (static_cast<uint32_t>(b0 & 0x07u) << 18) |
                            (static_cast<uint32_t>(b1 & 0x3Fu) << 12) |
                            (static_cast<uint32_t>(b2 & 0x3Fu) << 6) |
                            static_cast<uint32_t>(b3 & 0x3Fu);
        if (cp < 0x10000u || cp > 0x10FFFFu) {
            pos += 4;
            return false;
        }
        out_cp = cp;
        pos += 4;
        return true;
    }
    ++pos;
    return false;
}

void skip_ansi_escape(std::string_view input, size_t& pos) noexcept {
    // Assumes input[pos] == 0x1B (ESC).
    ++pos;
    if (pos >= input.size()) return;
    const uint8_t next = static_cast<uint8_t>(input[pos]);
    if (next == '[') {
        // CSI sequence: ESC '[' <params 0x30..0x3F>* <interm 0x20..0x2F>* <final 0x40..0x7E>
        ++pos;
        while (pos < input.size()) {
            const uint8_t b = static_cast<uint8_t>(input[pos]);
            ++pos;
            if (b >= 0x40u && b <= 0x7Eu) break;
        }
        return;
    }
    if (next == ']') {
        // OSC sequence: ESC ']' ... terminated by BEL (0x07) or ST (ESC '\')
        ++pos;
        while (pos < input.size()) {
            const uint8_t b = static_cast<uint8_t>(input[pos]);
            ++pos;
            if (b == 0x07u) break;
            if (b == 0x1Bu && pos < input.size() && input[pos] == '\\') {
                ++pos;
                break;
            }
        }
        return;
    }
    if (next >= 0x40u && next <= 0x5Fu) {
        ++pos;
    }
}

bool is_invisible_format_cp(uint32_t cp) noexcept {
    if (cp >= 0x80u && cp <= 0x9Fu) return true;      // C1 controls
    if (cp >= 0x200Bu && cp <= 0x200Fu) return true;  // Zero-width space / joiners / LRM / RLM
    if (cp >= 0x202Au && cp <= 0x202Eu) return true;  // Bidi embedding / override
    if (cp >= 0x2066u && cp <= 0x2069u) return true;  // Bidi isolates
    if (cp == 0xFEFFu || cp == 0x00ADu) return true;  // BOM / soft hyphen
    return false;
}

const char* fold_unicode_to_ascii(uint32_t cp) noexcept {
    switch (cp) {
        case 0x00A0u: return " ";
        case 0x00A1u: return "!";
        case 0x00ABu:
        case 0x00BBu:
        case 0x201Cu:
        case 0x201Du:
        case 0x201Eu: return "\"";
        case 0x00B7u: return "-";
        case 0x00BFu: return "?";
        case 0x00C0u: case 0x00C1u: case 0x00C2u: case 0x00C3u: case 0x00C4u: case 0x00C5u: return "A";
        case 0x00C6u: return "AE";
        case 0x00C7u: return "C";
        case 0x00C8u: case 0x00C9u: case 0x00CAu: case 0x00CBu: return "E";
        case 0x00CCu: case 0x00CDu: case 0x00CEu: case 0x00CFu: return "I";
        case 0x00D1u: return "N";
        case 0x00D2u: case 0x00D3u: case 0x00D4u: case 0x00D5u: case 0x00D6u: case 0x00D8u: return "O";
        case 0x00D9u: case 0x00DAu: case 0x00DBu: case 0x00DCu: return "U";
        case 0x00DDu: case 0x0178u: return "Y";
        case 0x00DFu: return "ss";
        case 0x00E0u: case 0x00E1u: case 0x00E2u: case 0x00E3u: case 0x00E4u: case 0x00E5u: return "a";
        case 0x00E6u: return "ae";
        case 0x00E7u: return "c";
        case 0x00E8u: case 0x00E9u: case 0x00EAu: case 0x00EBu: return "e";
        case 0x00ECu: case 0x00EDu: case 0x00EEu: case 0x00EFu: return "i";
        case 0x00F1u: return "n";
        case 0x00F2u: case 0x00F3u: case 0x00F4u: case 0x00F5u: case 0x00F6u: case 0x00F8u: return "o";
        case 0x00F9u: case 0x00FAu: case 0x00FBu: case 0x00FCu: return "u";
        case 0x00FDu: case 0x00FFu: return "y";
        case 0x0152u: return "OE";
        case 0x0153u: return "oe";
        case 0x2013u: case 0x2014u: return "-";
        case 0x2018u: case 0x2019u: return "'";
        case 0x2026u: return "...";
        case 0x20ACu: return "EUR";
        default: return nullptr;
    }
}

std::string chat_channel_tag(const ChatChannel& ch) {
    if (std::holds_alternative<ChatChannelLocal>(ch)) return "[L]";
    if (const auto* lang = std::get_if<ChatChannelLanguage>(&ch)) {
        std::string tag = "[";
        for (size_t i = 0; i < lang->lang.size() && i < 3; ++i) {
            const unsigned char c = static_cast<unsigned char>(lang->lang[i]);
            if (std::isalnum(c)) tag.push_back(static_cast<char>(std::toupper(c)));
        }
        if (tag.size() == 1) tag += "LANG";
        tag.push_back(']');
        return tag;
    }
    if (std::holds_alternative<ChatChannelGlobal>(ch)) return "[G]";
    if (std::holds_alternative<ChatChannelPrivate>(ch)) return "[PM]";
    if (std::holds_alternative<ChatChannelRoom>(ch)) return "[R]";
    if (std::holds_alternative<ChatChannelParty>(ch)) return "[P]";
    if (std::holds_alternative<ChatChannelClub>(ch)) return "[C]";
    return "[?]";
}

// Overwrites a secret (a ticket, the launcher key) before its memory is released.
void secure_zero_string(std::string& s) noexcept {
    volatile char* p = s.data();
    for (size_t i = 0; i < s.size(); ++i) p[i] = 0;
    s.clear();
}

uint64_t saturating_add_u64(uint64_t a, uint64_t b) noexcept {
    if (std::numeric_limits<uint64_t>::max() - a < b) {
        return std::numeric_limits<uint64_t>::max();
    }
    return a + b;
}

}  // namespace

// --- Clock -----------------------------------------------------------------------

uint64_t steady_clock_ms() noexcept {
    using namespace std::chrono;
    return static_cast<uint64_t>(
        duration_cast<milliseconds>(steady_clock::now().time_since_epoch()).count());
}

// --- Cartridge scope validation --------------------------------------------------

bool is_ie1_online_cartridge(std::string_view game_code_or_id, Cartridge& out) noexcept {
    if (game_code_or_id == "YEEF" || game_code_or_id == "ie1") {
        out = Cartridge::Ie1Fr;
        return true;
    }
    if (game_code_or_id == "YEEP" || game_code_or_id == "ie1en") {
        out = Cartridge::Ie1En;
        return true;
    }
    if (game_code_or_id == "YEEI" || game_code_or_id == "ie1it") {
        out = Cartridge::Ie1It;
        return true;
    }
    if (game_code_or_id == "YEES" || game_code_or_id == "ie1es") {
        out = Cartridge::Ie1Es;
        return true;
    }
    return false;
}

// --- Version-aware IE1 ARM9 RAM address table ------------------------------------

Ie1OverworldAddresses ie1_overworld_addresses(Cartridge cartridge) noexcept {
    int32_t shift = 0;
    switch (cartridge) {
        case Cartridge::Ie1Fr:
            shift = 0;
            break;
        case Cartridge::Ie1En:
            shift = kYeepBssShift;
            break;
        case Cartridge::Ie1It:
            shift = kYeeiBssShift;
            break;
        case Cartridge::Ie1Es:
            shift = kYeesBssShift;
            break;
        default:
            break;  // not IE1: ie2_overworld_addresses (ie2_online_hooks.cpp)
    }

    Ie1OverworldAddresses a;
    a.cartridge = cartridge;
    a.bss_shift = shift;

    a.presence_overlay_area = apply_shift(kYeefPresenceOverlayArea, shift);
    a.movie_overlay_area = apply_shift(kYeefMovieOverlayArea, shift);
    a.story_overlay_id = 0;
    a.title_overlay_id = 3;
    a.movie_overlay_id = 88;

    a.save_ram_base = apply_shift(kYeefSaveRamBase, shift);
    a.player_name_addr = apply_shift(kYeefPlayerNameAddr, shift);
    a.area_id_addr = apply_shift(kYeefAreaIdAddr, shift);
    a.chapter_addr = apply_shift(kYeefChapterAddr, shift);

    // Live-verified overworld BSS addresses & pointer roots (docs/online/IE1-HOOKS.md).
    a.place_map_str_addr = apply_shift(kYeefPlaceMapStrAddr, shift);
    a.char_mgr_ptr_addr = apply_shift(kYeefCharMgrPtrAddr, shift);
    a.event_running_addr = apply_shift(kYeefEventRunningAddr, shift);
    a.event_state_addr = apply_shift(kYeefEventStateAddr, shift);
    a.scene_mgr_ptr_addr = apply_shift(kYeefSceneMgrPtrAddr, shift);
    a.field_hud_scene_id = kIe1FieldHudSceneId;
    a.g3d_glb_addr = apply_shift(kYeefG3dGlbAddr, shift);

    // Flat-address overrides remain 0 by default (live entity is resolved via char_mgr_ptr_addr).
    a.player_pos_x_addr = 0;
    a.player_pos_y_addr = 0;
    a.player_pos_z_addr = 0;
    a.player_facing_addr = 0;
    a.player_anim_addr = 0;
    a.player_busy_addr = 0;
    a.coord_scale = 1.0f / 4096.0f;
    return a;
}

// --- Bounds-checked ARM9 main RAM reads ------------------------------------------

bool ram_read_u8(const Arm9RamView& ram, uint32_t addr, uint8_t& out) noexcept {
    size_t off = 0;
    if (!ram_offset_checked(ram, addr, 1, off)) return false;
    out = ram.main_ram[off];
    return true;
}

bool ram_read_u16(const Arm9RamView& ram, uint32_t addr, uint16_t& out) noexcept {
    size_t off = 0;
    if (!ram_offset_checked(ram, addr, 2, off)) return false;
    out = static_cast<uint16_t>(static_cast<uint16_t>(ram.main_ram[off]) |
                                (static_cast<uint16_t>(ram.main_ram[off + 1]) << 8));
    return true;
}

bool ram_read_u32(const Arm9RamView& ram, uint32_t addr, uint32_t& out) noexcept {
    size_t off = 0;
    if (!ram_offset_checked(ram, addr, 4, off)) return false;
    out = static_cast<uint32_t>(ram.main_ram[off]) |
          (static_cast<uint32_t>(ram.main_ram[off + 1]) << 8) |
          (static_cast<uint32_t>(ram.main_ram[off + 2]) << 16) |
          (static_cast<uint32_t>(ram.main_ram[off + 3]) << 24);
    return true;
}

bool ram_read_i32(const Arm9RamView& ram, uint32_t addr, int32_t& out) noexcept {
    uint32_t raw = 0;
    if (!ram_read_u32(ram, addr, raw)) return false;
    out = static_cast<int32_t>(raw);
    return true;
}

bool ram_read_ascii(const Arm9RamView& ram, uint32_t addr, size_t max_len, std::string& out) {
    out.clear();
    if (max_len == 0) return false;
    size_t start_off = 0;
    if (!ram_offset_checked(ram, addr, 1, start_off)) return false;

    const size_t limit = effective_ram_size(ram);
    const size_t avail = std::min(max_len, limit - start_off);
    out.reserve(std::min<size_t>(avail, 32));
    for (size_t i = 0; i < avail; ++i) {
        const uint8_t b = ram.main_ram[start_off + i];
        if (b == 0) break;
        if (b < 0x20u || b > 0x7Eu) {
            out.clear();
            return false;
        }
        out.push_back(static_cast<char>(b));
    }
    return !out.empty();
}

bool resolve_ie1_player_entity(const Arm9RamView& ram,
                               uint32_t char_mgr_ptr_addr,
                               uint32_t& out_entity_addr) noexcept {
    Ie1OverworldAddresses addrs;
    addrs.char_mgr_ptr_addr = char_mgr_ptr_addr;
    return resolve_ie1_player_entity(ram, addrs, out_entity_addr);
}

bool resolve_ie1_player_entity(const Arm9RamView& ram,
                               const Ie1OverworldAddresses& addrs,
                               uint32_t& out_entity_addr) noexcept {
    out_entity_addr = 0;
    const uint32_t char_mgr_ptr_addr = addrs.char_mgr_ptr_addr;
    if (char_mgr_ptr_addr == 0) return false;

    uint32_t mgr = 0;
    if (!ram_read_u32(ram, char_mgr_ptr_addr, mgr) || !is_valid_arm9_aligned_ptr(mgr)) {
        return false;
    }

    int32_t party_count = 0;
    if (!ram_read_i32(ram, mgr + addrs.char_mgr_party_count_offset, party_count) || party_count <= 0) {
        return false;
    }

    uint32_t leader_handle = 0;
    if (!ram_read_u32(ram, mgr + addrs.char_mgr_party_handles_offset, leader_handle) || leader_handle == 0) {
        return false;
    }

    for (uint32_t slot = 0; slot < kIe1CharMgrMaxSlots; ++slot) {
        const uint32_t slot_offset = addrs.char_mgr_entities_offset + slot * kIe1CharEntityStride;
        if (slot_offset > kArm9MainRamEnd - mgr ||
            kIe1CharEntityStride > kArm9MainRamEnd - mgr - slot_offset) {
            break;
        }
        const uint32_t entity = mgr + slot_offset;
        uint32_t handle = 0;
        if (ram_read_u32(ram, entity + kIe1EntityHandleOffset, handle) && handle == leader_handle) {
            out_entity_addr = entity;
            return true;
        }
    }
    return false;
}

// --- Map ID mapping & RAM overworld snapshot reader ------------------------------

uint32_t map_code_to_id(std::string_view map_code, uint8_t fallback_area_id) noexcept {
    while (!map_code.empty() && (map_code.front() == ' ' || map_code.front() == '\t')) {
        map_code.remove_prefix(1);
    }
    while (!map_code.empty() && (map_code.back() == ' ' || map_code.back() == '\t')) {
        map_code.remove_suffix(1);
    }

    if (!map_code.empty() && map_code.size() <= 32) {
        bool valid_code = true;
        uint32_t hash = 2166136261u;  // 32-bit FNV-1a offset basis
        for (char ch : map_code) {
            const unsigned char u = static_cast<unsigned char>(ch);
            if (!(std::isalnum(u) || ch == '_' || ch == '-')) {
                valid_code = false;
                break;
            }
            const uint8_t lower = static_cast<uint8_t>(std::tolower(u));
            hash ^= lower;
            hash *= 16777619u;
        }
        if (valid_code) {
            // Reserve 1..255 for raw u8 area_id fallback; map ASCII map codes deterministically
            // into [256, kMaxMapId] identically across YEEF/YEEP/YEEI.
            constexpr uint32_t kMinHashedId = 256u;
            constexpr uint32_t kHashedSpan = kMaxMapId - kMinHashedId + 1u;  // 3841
            return kMinHashedId + (hash % kHashedSpan);
        }
    }

    if (fallback_area_id != 0) {
        return static_cast<uint32_t>(fallback_area_id);
    }
    return 0;
}

bool read_ie1_overworld_from_ram(const Arm9RamView& ram,
                                 const Ie1OverworldAddresses& addrs,
                                 Ie1OverworldSnapshot& out) {
    out = Ie1OverworldSnapshot{};
    if (!ram.main_ram || ram.main_ram_size == 0) return false;

    // Cutscene / movie overlay overrides story overlay (game may keep ov0 loaded underneath).
    if (addrs.movie_overlay_id >= 0 && ram.active_movie_overlay == addrs.movie_overlay_id) {
        return false;
    }
    if (addrs.title_overlay_id >= 0 && ram.active_main_overlay == addrs.title_overlay_id) {
        return false;
    }
    if (ram.active_main_overlay != addrs.story_overlay_id) {
        return false;
    }

    if (addrs.area_id_addr != 0) {
        uint8_t area = 0;
        if (ram_read_u8(ram, addrs.area_id_addr, area)) {
            out.area_id = area;
        }
    }
    if (addrs.chapter_addr != 0) {
        uint8_t chap = 0;
        if (ram_read_u8(ram, addrs.chapter_addr, chap)) {
            out.chapter = chap;
        }
    }
    if (addrs.place_map_str_addr != 0) {
        std::string map_str;
        if (ram_read_ascii(ram, addrs.place_map_str_addr, 16, map_str)) {
            out.map_code = std::move(map_str);
        }
    }

    out.map_id = map_code_to_id(out.map_code, out.area_id);
    if (out.map_id == 0 || out.map_id > kMaxMapId) {
        return false;
    }

    uint32_t entity_addr = 0;
    const bool has_entity =
        (addrs.char_mgr_ptr_addr != 0) &&
        resolve_ie1_player_entity(ram, addrs, entity_addr);

    if (std::isfinite(addrs.coord_scale) && addrs.coord_scale > 0.0f) {
        uint32_t x_addr = 0;
        uint32_t y_addr = 0;
        uint32_t z_addr = 0;
        if (addrs.has_direct_coord_addresses()) {
            x_addr = addrs.player_pos_x_addr;
            y_addr = addrs.player_pos_y_addr;
            z_addr = addrs.player_pos_z_addr;
        } else if (has_entity) {
            x_addr = entity_addr + kIe1EntityPosXOffset;
            y_addr = entity_addr + kIe1EntityPosYOffset;
            z_addr = entity_addr + kIe1EntityPosZOffset;
        }

        if (x_addr != 0 && y_addr != 0 && z_addr != 0) {
            int32_t rx = 0;
            int32_t ry = 0;
            int32_t rz = 0;
            if (ram_read_i32(ram, x_addr, rx) &&
                ram_read_i32(ram, y_addr, ry) &&
                ram_read_i32(ram, z_addr, rz)) {
                const float fx = static_cast<float>(rx) * addrs.coord_scale;
                const float fy = static_cast<float>(ry) * addrs.coord_scale;
                const float fz = static_cast<float>(rz) * addrs.coord_scale;
                if (valid_position(out.map_id, fx, fy, fz)) {
                    out.x = fx;
                    out.y = fy;
                    out.z = fz;
                    out.has_coordinates = true;
                }
            }
        }
    }

    if (addrs.player_facing_addr != 0) {
        uint8_t dir = 0;
        if (ram_read_u8(ram, addrs.player_facing_addr, dir)) out.dir = dir;
    } else if (has_entity) {
        uint8_t raw_dir = 0;
        if (ram_read_u8(ram, entity_addr + kIe1EntityFacingOffset, raw_dir) && raw_dir <= 7u) {
            out.dir = raw_dir;
        }
        uint16_t raw_yaw = 0;
        if (ram_read_u16(ram, entity_addr + kIe1EntityYawOffset, raw_yaw)) {
            out.yaw_raw = raw_yaw;
        }
    }

    if (addrs.player_anim_addr != 0) {
        uint8_t anim = 0;
        if (ram_read_u8(ram, addrs.player_anim_addr, anim)) out.anim = anim;
    } else if (has_entity) {
        uint32_t anim_id = 0;
        int32_t speed = 0;
        if (ram_read_u32(ram, entity_addr + kIe1EntityAnimIdOffset, anim_id) &&
            ram_read_i32(ram, entity_addr + kIe1EntitySpeedOffset, speed)) {
            if (anim_id == kIe1AnimIdMove && speed > 0) {
                out.anim = (speed > kIe1RunSpeedThreshold) ? 2u : 1u;
            } else {
                out.anim = 0u;
            }
        }
    }

    bool busy = false;
    if (addrs.player_busy_addr != 0) {
        uint8_t raw_busy = 0;
        if (ram_read_u8(ram, addrs.player_busy_addr, raw_busy) && raw_busy != 0u) {
            busy = true;
        }
    }
    if (!busy && addrs.event_running_addr != 0 && addrs.event_state_addr != 0) {
        uint32_t ev_run = 0;
        uint32_t ev_state = 0;
        if (ram_read_u32(ram, addrs.event_running_addr, ev_run) &&
            ram_read_u32(ram, addrs.event_state_addr, ev_state) &&
            ev_run != 0u && ev_state != 0u) {
            busy = true;
        }
    }
    if (!busy && addrs.scene_mgr_ptr_addr != 0) {
        uint32_t sm = 0;
        if (ram_read_u32(ram, addrs.scene_mgr_ptr_addr, sm) && is_valid_arm9_aligned_ptr(sm)) {
            uint32_t depth0 = 0;
            uint32_t depth1 = 0;
            uint32_t sub_id = 0;
            if (ram_read_u32(ram, sm + kIe1SceneMgrDepth0Offset, depth0) &&
                ram_read_u32(ram, sm + kIe1SceneMgrDepth1Offset, depth1) &&
                ram_read_u32(ram, sm + kIe1SceneMgrSubSceneIdOffset, sub_id)) {
                if (depth0 != 0u || depth1 != 0u ||
                    (sub_id != addrs.field_hud_scene_id && sub_id != addrs.field_alt_scene_id)) {
                    busy = true;
                }
            }
        }
    }
    out.busy = busy;

    out.in_overworld = true;
    return true;
}

// --- MoveThrottle ----------------------------------------------------------------

MoveThrottle::MoveThrottle(MoveThrottleConfig config) noexcept : config_(config) {
    if (!std::isfinite(config_.pos_deadband) || config_.pos_deadband < 0.0f) {
        config_.pos_deadband = kMovePosDeadband;
    }
}

void MoveThrottle::reset() noexcept {
    has_last_ = false;
    last_map_id_ = 0;
    last_x_ = 0.0f;
    last_y_ = 0.0f;
    last_z_ = 0.0f;
    last_dir_ = 0;
    last_anim_ = 0;
    last_busy_ = false;
    last_sent_ms_ = 0;
    published_count_ = 0;
}

bool MoveThrottle::should_publish(const Ie1OverworldSnapshot& snapshot, uint64_t now_ms) const noexcept {
    if (!snapshot.in_overworld || snapshot.map_id == 0) return false;
    if (!valid_position(snapshot.map_id, snapshot.x, snapshot.y, snapshot.z)) return false;

    if (!has_last_) return true;
    if (snapshot.map_id != last_map_id_) return true;

    const uint64_t elapsed = (now_ms >= last_sent_ms_) ? (now_ms - last_sent_ms_) : 0;
    if (elapsed < config_.min_interval_ms) return false;
    if (config_.keepalive_ms != 0 && elapsed >= config_.keepalive_ms) return true;

    if (snapshot.dir != last_dir_ || snapshot.anim != last_anim_ || snapshot.busy != last_busy_) {
        return true;
    }

    const float dx = snapshot.x - last_x_;
    const float dy = snapshot.y - last_y_;
    const float dz = snapshot.z - last_z_;
    const float dist_sq = dx * dx + dy * dy + dz * dz;
    const float deadband = std::max(0.0f, config_.pos_deadband);
    return dist_sq > (deadband * deadband);
}

void MoveThrottle::mark_published(const Ie1OverworldSnapshot& snapshot, uint64_t now_ms) noexcept {
    has_last_ = true;
    last_map_id_ = snapshot.map_id;
    last_x_ = snapshot.x;
    last_y_ = snapshot.y;
    last_z_ = snapshot.z;
    last_dir_ = snapshot.dir;
    last_anim_ = snapshot.anim;
    last_busy_ = snapshot.busy;
    last_sent_ms_ = now_ms;
    ++published_count_;
}

// --- Sanitized HUD text ----------------------------------------------------------

// --- Remote players on the 3D screen ----------------------------------------------

bool project_ie1_world_point(const Arm9RamView& ram,
                             uint32_t g3d_glb_addr,
                             float x, float y, float z,
                             Ie1ScreenPoint& out) noexcept {
    out = Ie1ScreenPoint{};
    if (g3d_glb_addr == 0 || !std::isfinite(x) || !std::isfinite(y) || !std::isfinite(z)) return false;
    int32_t p[16] = {};
    int32_t cam[12] = {};
    for (uint32_t i = 0; i < 16; i++) {
        if (!ram_read_i32(ram, g3d_glb_addr + kIe1G3dGlbProjOffset + i * 4u, p[i])) return false;
    }
    for (uint32_t i = 0; i < 12; i++) {
        if (!ram_read_i32(ram, g3d_glb_addr + kIe1G3dGlbCameraOffset + i * 4u, cam[i])) return false;
    }
    uint32_t vp = 0;
    if (!ram_read_u32(ram, g3d_glb_addr + kIe1G3dGlbViewportOffset, vp)) return false;
    // Only a perspective projection (the field): w comes from the view z.
    if (p[11] == 0 || p[0] == 0 || p[5] == 0) return false;

    constexpr double k = 1.0 / 4096.0;
    const double v[3] = {double(x), double(y), double(z)};
    double t[3];  // MTX_MultVec43: the row vector times the 4x3 camera matrix (fx32 entries)
    for (int j = 0; j < 3; j++) t[j] = (v[0] * cam[j] + v[1] * cam[3 + j] + v[2] * cam[6 + j]) * k + cam[9 + j] * k;
    const double w = (t[0] * p[3] + t[1] * p[7] + t[2] * p[11]) * k + p[15] * k;
    if (!(w > 1e-4)) return false;  // behind the camera
    const double cx = (t[0] * p[0] + t[1] * p[4] + t[2] * p[8]) * k + p[12] * k;
    const double cy = (t[0] * p[1] + t[1] * p[5] + t[2] * p[9]) * k + p[13] * k;
    const double nx = cx / w, ny = cy / w;
    const double x1 = double(vp & 0xFFu), y1 = double((vp >> 8) & 0xFFu);
    const double x2 = double((vp >> 16) & 0xFFu), y2 = double((vp >> 24) & 0xFFu);
    const double sx = x1 + (nx + 1.0) * 0.5 * (x2 - x1);
    const double sy = 191.0 - y1 - (ny + 1.0) * 0.5 * (y2 - y1);
    if (!std::isfinite(sx) || !std::isfinite(sy)) return false;
    out.x = float(sx);
    out.y = float(sy);
    out.w = float(w);
    return true;
}

size_t layout_ie1_remote_markers(const Arm9RamView& ram,
                                 uint32_t g3d_glb_addr,
                                 const std::vector<RemotePlayerState>& players,
                                 int margin,
                                 std::vector<Ie1RemoteMarker>& out) {
    out.clear();
    const float left = -float(std::max(0, margin)) - 24.0f;
    const float right = 256.0f + float(std::max(0, margin)) + 24.0f;
    for (const RemotePlayerState& st : players) {
        Ie1ScreenPoint foot, head;
        if (!project_ie1_world_point(ram, g3d_glb_addr, st.render_x, st.render_y, st.render_z, foot)) continue;
        if (!project_ie1_world_point(ram, g3d_glb_addr, st.render_x, st.render_y + kIe1CharacterHeight,
                                     st.render_z, head)) {
            continue;
        }
        if (foot.x < left || foot.x > right || foot.y < -32.0f || head.y > 224.0f) continue;
        Ie1RemoteMarker m;
        m.foot_x = foot.x;
        m.foot_y = foot.y;
        m.head_y = head.y;
        m.depth = foot.w;
        m.anim = st.anim;
        m.busy = st.busy;
        m.character_id = st.character_id;
        m.name = sanitize_chat_text(st.name, kMaxChatNameChars);
        m.world_x = st.render_x;
        m.world_y = st.render_y;
        m.world_z = st.render_z;
        // Facing: 0=N (-Z), 2=E (+X), 4=S (+Z), 6=W (-X); a point half a unit ahead, on screen.
        constexpr float kStep = 0.785398163f;  // pi / 4
        const float a = float(st.facing & 7u) * kStep;
        Ie1ScreenPoint ahead;
        if (project_ie1_world_point(ram, g3d_glb_addr, st.render_x + 0.5f * std::sin(a), st.render_y,
                                    st.render_z - 0.5f * std::cos(a), ahead)) {
            const float dx = ahead.x - foot.x, dy = ahead.y - foot.y;
            const float len = std::sqrt(dx * dx + dy * dy);
            if (len > 1e-3f) {
                m.facing_dx = dx / len;
                m.facing_dy = dy / len;
            }
        }
        out.push_back(std::move(m));
    }
    std::sort(out.begin(), out.end(),
              [](const Ie1RemoteMarker& a, const Ie1RemoteMarker& b) { return a.depth > b.depth; });
    return out.size();
}

bool ie1_world_to_clip(const Arm9RamView& ram, uint32_t g3d_glb_addr, float x, float y, float z, double out[4],
                       float toward_camera) noexcept {
    for (int i = 0; i < 4; i++) out[i] = 0.0;
    if (g3d_glb_addr == 0 || !std::isfinite(x) || !std::isfinite(y) || !std::isfinite(z)) return false;
    int32_t p[16] = {};
    int32_t cam[12] = {};
    for (uint32_t i = 0; i < 16; i++) {
        if (!ram_read_i32(ram, g3d_glb_addr + kIe1G3dGlbProjOffset + i * 4u, p[i])) return false;
    }
    for (uint32_t i = 0; i < 12; i++) {
        if (!ram_read_i32(ram, g3d_glb_addr + kIe1G3dGlbCameraOffset + i * 4u, cam[i])) return false;
    }
    if (p[11] == 0 || p[0] == 0 || p[5] == 0) return false;
    constexpr double k = 1.0 / 4096.0;
    const double v[3] = {double(x), double(y), double(z)};
    double t[3];
    for (int j = 0; j < 3; j++) t[j] = (v[0] * cam[j] + v[1] * cam[3 + j] + v[2] * cam[6 + j]) * k + cam[9 + j] * k;
    t[2] += double(toward_camera);  // the camera looks down -z
    for (int j = 0; j < 4; j++) out[j] = (t[0] * p[j] + t[1] * p[4 + j] + t[2] * p[8 + j]) * k + p[12 + j] * k;
    return std::isfinite(out[0]) && std::isfinite(out[1]) && std::isfinite(out[2]) && std::isfinite(out[3]);
}

std::vector<size_t> select_ie1_leader_billboard(const std::vector<Ie1FramePolygon>& polys, const Ie1ScreenPoint& foot) {
    std::vector<size_t> out;
    if (!(foot.w > 0.0f)) return out;
    const float foot_w = foot.w * 4096.0f;
    // Several characters may stand on the feet (IE2 stacks its followers on the leader when a map
    // opens): the quads of one character share a polygon ID, and the leader is the one whose depth
    // is nearest the projected feet.
    int best_id = -1;
    float best_dw = 0.0f;
    for (int pass = 0; pass < 2; pass++) {
        std::vector<std::pair<uint32_t, uint32_t>> textures;  // (teximage, palette) of the sprite quads
        for (const Ie1FramePolygon& p : polys) {
            if (((p.teximage >> 26) & 7u) == 0) continue;  // untextured
            const float w = p.max_x - p.min_x, h = p.max_y - p.min_y;
            if (w < 4.0f || w > 72.0f || h < 4.0f || h > 96.0f) continue;
            if (h < 0.8f * w) continue;  // standing sprites only (a shadow lies flat and wide)
            const float cx = (p.min_x + p.max_x) * 0.5f;
            if (std::fabs(cx - foot.x) > std::max(3.0f, w * 0.2f)) continue;
            if (std::fabs(p.max_y - foot.y) > 4.0f) continue;  // stands on the feet
            if (std::fabs(p.mean_w - foot_w) > 0.5f * 4096.0f) continue;
            const int id = int((p.attr >> 24) & 0x3Fu);
            if (pass == 0) {
                const float dw = std::fabs(p.mean_w - foot_w);
                if (best_id < 0 || dw < best_dw) best_id = id, best_dw = dw;
                continue;
            }
            if (id != best_id) continue;
            const std::pair<uint32_t, uint32_t> key{p.teximage, p.palette};
            if (std::find(textures.begin(), textures.end(), key) == textures.end()) textures.push_back(key);
        }
        if (pass == 0) continue;
        if (textures.empty() || textures.size() > 4) return out;
        for (size_t i = 0; i < polys.size(); i++) {
            const std::pair<uint32_t, uint32_t> key{polys[i].teximage, polys[i].palette};
            if (std::find(textures.begin(), textures.end(), key) != textures.end()) out.push_back(i);
        }
    }
    if (out.size() > 12) out.clear();  // the same texture all over the frame: not a character
    return out;
}

int Ie1SpriteFrameCache::key_of(uint8_t facing, uint8_t anim) noexcept {
    return int(facing & 7u) * 3 + int(std::min<uint8_t>(anim, 2));
}

const Ie1SpriteFrameCache::Entry* Ie1SpriteFrameCache::entry(uint8_t facing, uint8_t anim) const {
    const Entry& e = entries_[size_t(key_of(facing, anim))];
    return e.frames.empty() ? nullptr : &e;
}

void Ie1SpriteFrameCache::clear() {
    for (Entry& e : entries_) e = Entry{};
    cur_key_ = -1;
}

size_t Ie1SpriteFrameCache::find_period(const std::vector<Step>& runs) {
    if (runs.size() < 3) return 0;
    // The first run may have started before the stretch and the last one is still going.
    const size_t m = runs.size() - 2;
    const Step* c = runs.data() + 1;
    for (size_t p = 2; 2 * p <= m; p++) {
        bool same = true;
        for (size_t i = 0; i < p && same; i++) {
            const Step& a = c[m - 2 * p + i];
            const Step& b = c[m - p + i];
            same = a.frame == b.frame && std::abs(int(a.length) - int(b.length)) <= 1;
        }
        if (same) return p;
    }
    return 0;
}

void Ie1SpriteFrameCache::observe(uint8_t facing, uint8_t anim, const Ie1SpriteFrame& frame) {
    if (frame.layers.empty()) return;
    const int key = key_of(facing, anim);
    Entry& e = entries_[size_t(key)];
    size_t idx = 0;
    while (idx < e.frames.size() && e.frames[idx].id != frame.id) idx++;
    if (idx == e.frames.size()) {
        if (e.frames.size() >= kMaxFrames) {  // too many pictures for one animation: start again
            e.frames.clear();
            e.runs.clear();
            e.loop.clear();
            idx = 0;
        }
        e.frames.push_back(frame);
    }
    if (key != cur_key_) {
        e.runs.clear();
        cur_key_ = key;
    }
    if (!e.runs.empty() && e.runs.back().frame == idx) {
        if (e.runs.back().length < 0xFFFF) e.runs.back().length++;
        return;
    }
    e.runs.push_back({uint16_t(idx), 1});
    if (e.runs.size() > kMaxRuns) e.runs.erase(e.runs.begin());
    if (const size_t p = find_period(e.runs)) {
        const size_t end = e.runs.size() - 1;  // the complete runs end before the new one
        e.loop.assign(e.runs.begin() + std::ptrdiff_t(end - p), e.runs.begin() + std::ptrdiff_t(end));
    }
}

const std::vector<Ie1SpriteFrameCache::Step>* Ie1SpriteFrameCache::loop(uint8_t facing, uint8_t anim) const {
    const Entry& e = entries_[size_t(key_of(facing, anim))];
    return e.loop.empty() ? nullptr : &e.loop;
}

size_t Ie1SpriteFrameCache::frame_count(uint8_t facing, uint8_t anim) const {
    return entries_[size_t(key_of(facing, anim))].frames.size();
}

const Ie1SpriteFrame* Ie1SpriteFrameCache::frame_at(uint8_t facing, uint8_t anim, uint64_t tick, bool& mirrored) const {
    mirrored = false;
    anim = std::min<uint8_t>(anim, 2);
    const uint8_t mirror = ie1_mirror_facing(facing);
    const uint8_t other_move = anim == 2 ? 1 : 2;
    // A diagonal not seen yet borrows the closest straight facing (south-east: south, then east).
    const uint8_t near_a = uint8_t((facing + 1) & 7u), near_b = uint8_t((facing + 7) & 7u);
    const bool diagonal = facing & 1u;
    const struct {
        uint8_t facing, anim;
        bool mirrored;
    } tries[] = {{facing, anim, false},     {mirror, anim, true},       {near_a, anim, false},
                 {near_b, anim, false},     {facing, other_move, false}, {mirror, other_move, true},
                 {facing, 0, false},        {mirror, 0, true}};
    const size_t count = std::size(tries);
    for (size_t i = 0; i < count; i++) {
        if ((i == 2 || i == 3) && !diagonal) continue;
        if (anim == 0 && tries[i].anim != 0) continue;  // standing never borrows a walk frame
        const Entry* e = entry(tries[i].facing, tries[i].anim);
        if (!e) continue;
        mirrored = tries[i].mirrored && tries[i].facing != facing;
        if (!e->loop.empty()) {
            uint64_t total = 0;
            for (const Step& st : e->loop) total += st.length;
            uint64_t pos = total ? tick % total : 0;
            for (const Step& st : e->loop) {
                if (pos < st.length) return &e->frames[st.frame];
                pos -= st.length;
            }
            return &e->frames[e->loop.front().frame];
        }
        // No loop yet: the frames seen, a few 3D frames each.
        return &e->frames[size_t(tick / 6) % e->frames.size()];
    }
    return nullptr;
}

RemotePlayerState ie1_ghost_test_player(const Ie1OverworldSnapshot& local, uint64_t now_ms,
                                        float radius, uint64_t period_ms) {
    RemotePlayerState st;
    st.character_id = "ghost-test";
    st.name = "Ghost";
    st.map_id = local.map_id;
    const double period = double(std::max<uint64_t>(1, period_ms));
    const double theta = 6.283185307179586 * double(now_ms % std::max<uint64_t>(1, period_ms)) / period;
    st.render_x = st.target_x = st.prev_x = local.x + radius * float(std::cos(theta));
    st.render_y = st.target_y = st.prev_y = local.y;
    st.render_z = st.target_z = st.prev_z = local.z + radius * float(std::sin(theta));
    // Moving counter-clockwise seen from above: tangent (-sin, cos) in (x, z).
    const double dx = -std::sin(theta), dz = std::cos(theta);
    const double heading = std::atan2(dx, -dz);  // 0 = north (-Z), clockwise towards east (+X)
    int dir = int(std::lround(heading / 0.7853981633974483));
    st.facing = uint8_t(((dir % 8) + 8) % 8);
    st.anim = 1;
    st.last_update_ms = st.prev_update_ms = now_ms;
    return st;
}

size_t ie1_ghost_test_npcs(const Arm9RamView& ram, const Ie1OverworldAddresses& addrs,
                           const Ie1OverworldSnapshot& local, std::vector<RemotePlayerState>& out) {
    uint32_t mgr = 0;
    if (addrs.char_mgr_ptr_addr == 0 || !ram_read_u32(ram, addrs.char_mgr_ptr_addr, mgr) ||
        !is_valid_arm9_aligned_ptr(mgr)) {
        return 0;
    }
    uint32_t party[4] = {};
    for (uint32_t i = 0; i < 4; i++) ram_read_u32(ram, mgr + addrs.char_mgr_party_handles_offset + i * 4u, party[i]);
    size_t added = 0;
    for (uint32_t slot = 0; slot < kIe1CharMgrMaxSlots; slot++) {
        const uint32_t e = mgr + addrs.char_mgr_entities_offset + slot * kIe1CharEntityStride;
        uint32_t handle = 0;
        int32_t pos[3] = {};
        if (!ram_read_u32(ram, e + kIe1EntityHandleOffset, handle) || handle == 0) continue;
        if (std::find(std::begin(party), std::end(party), handle) != std::end(party)) continue;
        if (!ram_read_i32(ram, e + kIe1EntityPosXOffset, pos[0]) || !ram_read_i32(ram, e + kIe1EntityPosYOffset, pos[1]) ||
            !ram_read_i32(ram, e + kIe1EntityPosZOffset, pos[2])) {
            continue;
        }
        RemotePlayerState st;
        char name[16];
        std::snprintf(name, sizeof name, "NPC %u", unsigned(handle >> 8));
        st.character_id = name;
        st.name = name;
        st.map_id = local.map_id;
        st.render_x = st.target_x = st.prev_x = float(pos[0]) * addrs.coord_scale;
        st.render_y = st.target_y = st.prev_y = float(pos[1]) * addrs.coord_scale;
        st.render_z = st.target_z = st.prev_z = float(pos[2]) * addrs.coord_scale;
        uint8_t facing = 0;
        ram_read_u8(ram, e + kIe1EntityFacingOffset, facing);
        st.facing = facing & 7u;
        out.push_back(std::move(st));
        added++;
    }
    return added;
}

std::string fill_notice(std::string_view text, const std::vector<std::string>& args) {
    std::string out;
    size_t next = 0;
    for (size_t at = 0; at < text.size(); ++at) {
        if (text.substr(at, 2) != "%s") {
            out.push_back(text[at]);
            continue;
        }
        if (next < args.size()) out += args[next];
        ++next;
        ++at;
    }
    return out;
}

std::string sanitize_hud_text(std::string_view input, size_t max_chars) {
    if (max_chars == 0 || input.empty()) return {};

    std::string out;
    out.reserve(std::min<size_t>(input.size(), max_chars + 4));
    bool pending_space = false;

    auto emit_space = [&]() {
        if (!out.empty()) pending_space = true;
    };

    auto emit_ascii = [&](const char* s) {
        for (; *s != '\0'; ++s) {
            const char c = *s;
            if (c == ' ') {
                emit_space();
            } else if (static_cast<unsigned char>(c) >= 0x21u && static_cast<unsigned char>(c) <= 0x7Eu) {
                if (pending_space) {
                    out.push_back(' ');
                    pending_space = false;
                }
                out.push_back(c);
            }
        }
    };

    size_t pos = 0;
    while (pos < input.size()) {
        const uint8_t b = static_cast<uint8_t>(input[pos]);
        if (b == 0x1Bu) {
            skip_ansi_escape(input, pos);
            continue;
        }
        if (b == ' ' || b == '\t' || b == '\r' || b == '\n' || b == '\v' || b == '\f') {
            emit_space();
            ++pos;
            continue;
        }
        if (b < 0x20u || b == 0x7Fu) {
            ++pos;
            continue;
        }
        if (b < 0x7Fu) {
            if (pending_space) {
                out.push_back(' ');
                pending_space = false;
            }
            out.push_back(static_cast<char>(b));
            ++pos;
            continue;
        }

        uint32_t cp = 0;
        if (!decode_utf8_step(input, pos, cp)) {
            continue;
        }
        if (is_invisible_format_cp(cp)) {
            continue;
        }
        if (const char* folded = fold_unicode_to_ascii(cp)) {
            emit_ascii(folded);
        } else {
            if (pending_space) {
                out.push_back(' ');
                pending_space = false;
            }
            out.push_back('?');
        }
    }

    if (out.size() > max_chars) {
        if (max_chars >= 4) {
            size_t cut = max_chars - 3;
            while (cut > 0 && out[cut - 1] == ' ') --cut;
            out.resize(cut);
            out.append("...");
        } else {
            out.resize(max_chars);
        }
    }
    return out;
}

// --- Chat moderation notices -------------------------------------------------------

int parse_mute_minutes(std::string_view message) noexcept {
    constexpr std::string_view kLead = "mute for ";
    const size_t at = message.find(kLead);
    if (at == std::string_view::npos) return -1;
    size_t pos = at + kLead.size();
    int minutes = 0;
    size_t digits = 0;
    while (pos < message.size() && message[pos] >= '0' && message[pos] <= '9' && digits < 6) {
        minutes = minutes * 10 + (message[pos] - '0');
        ++pos;
        ++digits;
    }
    if (digits == 0 || minutes <= 0) return -1;
    if (message.substr(pos, 8) != " minutes" && message.substr(pos, 7) != " minute") return -1;
    return minutes;
}

namespace {

// Days since 1970-01-01 of a proleptic Gregorian date (H. Hinnant's days_from_civil).
int64_t days_from_civil(int64_t y, unsigned m, unsigned d) noexcept {
    y -= m <= 2;
    const int64_t era = (y >= 0 ? y : y - 399) / 400;
    const unsigned yoe = unsigned(y - era * 400);
    const unsigned doy = (153 * (m + (m > 2 ? -3 : 9)) + 2) / 5 + d - 1;
    const unsigned doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
    return era * 146097 + int64_t(doe) - 719468;
}

// `count` decimal digits at `pos`, or -1.
int read_digits(std::string_view s, size_t pos, size_t count) noexcept {
    if (pos + count > s.size()) return -1;
    int v = 0;
    for (size_t i = 0; i < count; ++i) {
        const char c = s[pos + i];
        if (c < '0' || c > '9') return -1;
        v = v * 10 + (c - '0');
    }
    return v;
}

}  // namespace

int64_t mute_secs_until(std::string_view t, int64_t unix_now_secs) noexcept {
    // YYYY-MM-DDTHH:MM:SS[.fff][Z|+hh:mm|-hh:mm]
    if (t.size() < 20 || t.size() > 40) return -1;
    const int year = read_digits(t, 0, 4), month = read_digits(t, 5, 2), day = read_digits(t, 8, 2);
    const int hour = read_digits(t, 11, 2), minute = read_digits(t, 14, 2), second = read_digits(t, 17, 2);
    if (t[4] != '-' || t[7] != '-' || (t[10] != 'T' && t[10] != 't') || t[13] != ':' || t[16] != ':') return -1;
    if (year < 1970 || month < 1 || month > 12 || day < 1 || day > 31 || hour > 23 || minute > 59 || second > 60) {
        return -1;
    }
    size_t pos = 19;
    bool fraction = false;
    if (t[pos] == '.') {
        ++pos;
        const size_t start = pos;
        while (pos < t.size() && t[pos] >= '0' && t[pos] <= '9') ++pos;
        if (pos == start) return -1;
        // A fraction above zero ends during the next second: count it, like the server rounds up.
        fraction = t.substr(start, pos - start).find_first_not_of('0') != std::string_view::npos;
    }
    if (pos >= t.size()) return -1;
    int64_t offset = 0;
    if (t[pos] == 'Z' || t[pos] == 'z') {
        ++pos;
    } else if (t[pos] == '+' || t[pos] == '-') {
        const int oh = read_digits(t, pos + 1, 2), om = read_digits(t, pos + 4, 2);
        if (oh < 0 || om < 0 || oh > 23 || om > 59 || pos + 3 >= t.size() || t[pos + 3] != ':') return -1;
        offset = (t[pos] == '+' ? 1 : -1) * (int64_t(oh) * 3600 + int64_t(om) * 60);
        pos += 6;
    } else {
        return -1;
    }
    if (pos != t.size()) return -1;
    const int64_t end = days_from_civil(year, unsigned(month), unsigned(day)) * 86400 + int64_t(hour) * 3600 +
                        int64_t(minute) * 60 + second - offset + (fraction ? 1 : 0);
    return end > unix_now_secs ? end - unix_now_secs : 0;
}

ChatModeration chat_moderation_of(std::string_view code) noexcept {
    if (code == "profanity_blocked") return ChatModeration::Blocked;
    if (code == "links_not_allowed") return ChatModeration::LinkBlocked;
    if (code == "muted") return ChatModeration::Muted;
    if (code == "chat_rate_limited") return ChatModeration::RateLimited;
    if (code == "chat_restricted_under_16") return ChatModeration::RestrictedUnder16;
    return ChatModeration::None;
}

// --- Bounds-checked RAM match checkpoint hash ------------------------------------

bool compute_ie1_ram_match_hash(const Arm9RamView& ram,
                                uint32_t ram_addr,
                                size_t ram_len,
                                uint64_t rng_seed,
                                uint32_t tick,
                                MatchPhase phase,
                                uint8_t score_home,
                                uint8_t score_away,
                                uint64_t& out_hash) noexcept {
    if (ram_len == 0) {
        out_hash = compute_match_state_hash(rng_seed, tick, phase, score_home, score_away, nullptr, 0);
        return true;
    }
    size_t off = 0;
    if (!ram_offset_checked(ram, ram_addr, ram_len, off)) {
        return false;
    }
    out_hash = compute_match_state_hash(rng_seed, tick, phase, score_home, score_away,
                                        ram.main_ram + off, ram_len);
    return true;
}

// --- OnlineSessionController -----------------------------------------------------

OnlineSessionController::OnlineSessionController() noexcept = default;

OnlineSessionController::~OnlineSessionController() {
    stop();
}

void OnlineSessionController::reset_session_state() noexcept {
    active_ = false;
    reconnect_.reset();
    ticket_fetch_.reset();
    server_url_.clear();
    ticket_url_.clear();
    if (!ticket_key_.empty()) secure_zero_string(ticket_key_);
    ticket_key_.clear();
    bridge_options_ = OnlineBridgeOptions{};
    told_disconnected_ = false;
    welcomed_ = false;
    dev_tools_ = player_match_ = false;
    final_error_.clear();
    chat_restricted_by_age_ = false;
    overworld_reader_ = nullptr;
    tracker_.clear();
    throttle_.reset();
    match_client_.reset();
    quick_match_probe_ = {};
    last_snapshot_ = Ie1OverworldSnapshot{};
    local_character_id_.clear();
    local_name_.clear();
    current_map_id_ = 0;
    current_channel_id_ = 0;
    online_players_ = 0;
    max_players_ = 0;
    queue_position_ = 0;
    queue_len_ = 0;
    estimated_wait_secs_ = 0;
    notice_text_.clear();
    notice_key_ = nullptr;
    notice_args_.clear();
    notice_expires_ms_ = 0;
    moderation_ = ChatModeration::None;
    moderation_since_ms_ = 0;
    mute_until_ms_ = 0;
    mute_permanent_ = false;
    scratch_msgs_.clear();
    chat_log_.clear();
    chat_log_.shrink_to_fit();
    chat_seq_ = 0;
    notice_is_chat_ = false;
    friends_.clear();
    friend_online_notices_.clear();
    party_ = {};
    party_invites_.clear();
    friends_.shrink_to_fit();
}

std::string sanitize_chat_text(std::string_view input, size_t max_chars) {
    if (max_chars == 0 || input.empty()) return {};
    std::string out;
    out.reserve(std::min<size_t>(input.size(), max_chars * 4 + 4));
    size_t count = 0;  // code points written
    bool pending_space = false;
    bool cut = false;
    auto append_cp = [&](uint32_t cp) {
        if (count >= max_chars) {
            cut = true;
            return;
        }
        if (pending_space && !out.empty()) {
            if (count + 1 >= max_chars) {
                cut = true;
                return;
            }
            out.push_back(' ');
            ++count;
        }
        pending_space = false;
        if (cp < 0x80u) {
            out.push_back(static_cast<char>(cp));
        } else if (cp < 0x800u) {
            out.push_back(static_cast<char>(0xC0u | (cp >> 6)));
            out.push_back(static_cast<char>(0x80u | (cp & 0x3Fu)));
        } else if (cp < 0x10000u) {
            out.push_back(static_cast<char>(0xE0u | (cp >> 12)));
            out.push_back(static_cast<char>(0x80u | ((cp >> 6) & 0x3Fu)));
            out.push_back(static_cast<char>(0x80u | (cp & 0x3Fu)));
        } else {
            out.push_back(static_cast<char>(0xF0u | (cp >> 18)));
            out.push_back(static_cast<char>(0x80u | ((cp >> 12) & 0x3Fu)));
            out.push_back(static_cast<char>(0x80u | ((cp >> 6) & 0x3Fu)));
            out.push_back(static_cast<char>(0x80u | (cp & 0x3Fu)));
        }
        ++count;
    };
    size_t pos = 0;
    while (pos < input.size() && !cut) {
        const uint8_t b = static_cast<uint8_t>(input[pos]);
        if (b == 0x1Bu) {
            skip_ansi_escape(input, pos);
            continue;
        }
        if (b == ' ' || b == '\t' || b == '\r' || b == '\n' || b == '\v' || b == '\f') {
            if (!out.empty()) pending_space = true;
            ++pos;
            continue;
        }
        if (b < 0x20u || b == 0x7Fu) {
            ++pos;
            continue;
        }
        uint32_t cp = 0;
        if (!decode_utf8_step(input, pos, cp)) continue;
        if (cp < 0x20u || cp == 0x7Fu || is_invisible_format_cp(cp)) continue;
        if (cp == 0x2028u || cp == 0x2029u || cp == 0x00A0u || cp == 0x3000u) {  // line breaks, wide spaces
            if (!out.empty()) pending_space = true;
            continue;
        }
        if (cp >= 0xE000u && cp <= 0xF8FFu) continue;  // private use: no glyph anywhere
        append_cp(cp);
    }
    if (cut) {
        // Room for the ellipsis: drop the last code point (and a space before it).
        while (!out.empty()) {
            const uint8_t last = static_cast<uint8_t>(out.back());
            out.pop_back();
            if ((last & 0xC0u) != 0x80u) break;
        }
        while (!out.empty() && out.back() == ' ') out.pop_back();
        out.append("\xE2\x80\xA6");
    }
    return out;
}

ChatKind chat_kind_of(const ChatLogLine& line) noexcept {
    if (line.tag.empty()) return ChatKind::System;
    switch (line.channel.index()) {
        case 1: return ChatKind::Language;
        case 2: return ChatKind::World;
        case 3: return ChatKind::Private;
        case 5: return ChatKind::Group;
        case 6: return ChatKind::Club;
        default: return ChatKind::Local;  // the map, and a room (nothing opens one yet)
    }
}

bool OnlineSessionController::invite_to_party(std::string character_id) {
    if (!active_ || character_id.empty()) return false;
    return bridge_.send(ClientPartyInvite{std::move(character_id)});
}

bool OnlineSessionController::respond_party_invite(const std::string& party_id, bool accept) {
    if (!active_) return false;
    const auto it = std::find_if(party_invites_.begin(), party_invites_.end(),
                                 [&](const PartyInvite& i) { return i.party_id == party_id; });
    if (it == party_invites_.end()) return false;
    const bool sent = bridge_.send(ClientPartyRespond{party_id, accept});
    if (sent) party_invites_.erase(it);
    return sent;
}

bool OnlineSessionController::kick_from_party(std::string character_id) {
    if (!active_ || !party_.active() || party_.leader_character_id != local_character_id_) return false;
    return bridge_.send(ClientPartyKick{std::move(character_id)});
}

bool OnlineSessionController::leave_party() {
    if (!active_ || !party_.active()) return false;
    return bridge_.send(ClientPartyLeave{});
}

void OnlineSessionController::add_chat_line(ChatLogLine line) {
    line.seq = ++chat_seq_;
    const ChatKind kind = chat_kind_of(line);
    const auto same = [kind](const ChatLogLine& l) { return chat_kind_of(l) == kind; };
    if (size_t(std::count_if(chat_log_.begin(), chat_log_.end(), same)) >= kMaxChatLogLines) {
        chat_log_.erase(std::find_if(chat_log_.begin(), chat_log_.end(), same));
    }
    chat_log_.push_back(std::move(line));
}

void OnlineSessionController::add_system_chat_line(std::string text, uint64_t now_ms) {
    if (!active_) return;
    ChatLogLine line;
    line.at_ms = now_ms;
    line.tag.clear();
    line.text = sanitize_chat_text(text);
    if (line.text.empty()) return;
    add_chat_line(std::move(line));
}

std::vector<std::string> OnlineSessionController::take_friend_online_notices() {
    std::vector<std::string> out;
    out.swap(friend_online_notices_);
    return out;
}

namespace {

// 1/0, true/false, on/off, yes/no (any case); anything else: nullopt.
std::optional<bool> parse_pref_bool(const char* raw) {
    if (!raw) return std::nullopt;
    std::string v;
    for (const char* p = raw; *p && v.size() < 8; ++p) {
        if (*p == ' ' || *p == '\t') continue;
        v.push_back(static_cast<char>(std::tolower(static_cast<unsigned char>(*p))));
    }
    if (v == "1" || v == "true" || v == "on" || v == "yes") return true;
    if (v == "0" || v == "false" || v == "off" || v == "no") return false;
    return std::nullopt;
}

}  // namespace

OnlinePlayerPrefs parse_online_player_prefs(const OnlineEnvLookup& get) {
    OnlinePlayerPrefs p;
    if (!get) return p;
    if (auto v = parse_pref_bool(get("NTR_ONLINE_SHOW_NAMES"))) p.show_names = *v;
    if (auto v = parse_pref_bool(get("NTR_ONLINE_CHAT_BUBBLES"))) p.chat_bubbles = *v;
    if (auto v = parse_pref_bool(get("NTR_ONLINE_FRIEND_NOTIFY"))) p.friend_notify = *v;
    if (const char* raw = get("NTR_ONLINE_CHAT_CHANNEL")) {
        const std::string_view v(raw);
        if (v == "local") p.chat_channel = OnlineChatDefault::Local;
        else if (v == "lang" || v == "language") p.chat_channel = OnlineChatDefault::Language;
        else if (v == "global") p.chat_channel = OnlineChatDefault::Global;
    }
    return p;
}

OnlinePlayerPrefs load_online_player_prefs_from_env() {
    return parse_online_player_prefs([](const char* name) -> const char* { return std::getenv(name); });
}

std::vector<FriendPresence> OnlineSessionController::friends() const {
    std::vector<FriendPresence> out = friends_;
    for (FriendPresence& f : out) {
        if (f.name.empty()) {
            if (const RemotePlayerState* p = tracker_.find(f.character_id)) f.name = sanitize_chat_text(p->name, kMaxChatNameChars);
        }
        if (f.name.empty()) {
            for (auto it = chat_log_.rbegin(); it != chat_log_.rend(); ++it) {
                if (it->from_character_id == f.character_id && !it->from_name.empty()) {
                    f.name = it->from_name;
                    break;
                }
            }
        }
    }
    std::stable_sort(out.begin(), out.end(), [](const FriendPresence& a, const FriendPresence& b) {
        if (a.online != b.online) return a.online;
        return a.name < b.name;
    });
    return out;
}

namespace {

// Marks a notice for tools/ui_lang.py. The pause menu's L() translates it when it is drawn: here the language is unknown.
constexpr const char* L(const char* en) { return en; }

const char* phase_notice(MatchPhase phase) {
    switch (phase) {
        case MatchPhase::Warmup: return L("Warm-up");
        case MatchPhase::FirstHalf: return L("First half");
        case MatchPhase::HalfTime: return L("Half-time");
        case MatchPhase::SecondHalf: return L("Second half");
        case MatchPhase::ExtraTime: return L("Extra time");
        case MatchPhase::Penalties: return L("Penalty shoot-out");
        case MatchPhase::Finished: return L("Full time");
    }
    return L("Warm-up");
}

// What the player reads for a server refusal; null: the server's own text (English).
const char* refusal_notice(std::string_view code) {
    struct Entry {
        std::string_view code;
        const char* text;
    };
    static const Entry kTexts[] = {
        {"player_offline", L("This player is no longer online")},
        {"player_not_found", L("This player is no longer online")},
        {"blocked", L("You cannot contact this player")},
        {"wrong_game", L("This player plays another game")},
        {"party_full", L("The group is full")},
        {"target_already_in_party", L("This player is already in a group")},
        {"already_in_party", L("Leave your group first")},
        {"not_party_leader", L("Only the group's leader can do that")},
        {"party_invite_not_found", L("This invitation is over")},
        {"not_in_party", L("You are no longer in the group")},
        {"not_in_club", L("You are no longer in this club")},
    };
    for (const Entry& e : kTexts) {
        if (e.code == code) return e.text;
    }
    return nullptr;
}

// The errors that answer a match challenge.
bool challenge_refused(std::string_view code) {
    static constexpr std::string_view kCodes[] = {"player_offline", "player_not_found", "player_busy", "already_in_match",
                                                  "already_in_room", "wrong_game", "pvp_unavailable", "blocked", "rate_limited"};
    return std::find(std::begin(kCodes), std::end(kCodes), code) != std::end(kCodes);
}

// `rated`: the result moved the player's Elo. A friendly match never does.
const char* result_notice(MatchStatus status, bool rated) {
    switch (status) {
        case MatchStatus::Active:
        case MatchStatus::Completed: break;
        case MatchStatus::Disputed: return rated ? L("Match disputed (Elo %s)") : L("Match disputed");
        case MatchStatus::Cancelled: return rated ? L("Match cancelled (Elo %s)") : L("Match cancelled");
    }
    return rated ? L("Match completed (Elo %s)") : L("Match completed");
}

}  // namespace

void OnlineSessionController::set_notice(std::string text, uint64_t now_ms) {
    if (notice_ttl_ms_ == 0) {
        notice_text_.clear();
        notice_expires_ms_ = 0;
        return;
    }
    std::string clean = sanitize_hud_text(text, kMaxHudNoticeChars);
    if (clean.empty()) return;
    notice_text_ = std::move(clean);
    notice_key_ = nullptr;
    notice_args_.clear();
    notice_is_chat_ = false;
    notice_expires_ms_ = saturating_add_u64(now_ms, notice_ttl_ms_);
}

void OnlineSessionController::set_notice_text(const char* text, std::vector<std::string> args, uint64_t now_ms) {
    for (std::string& arg : args) arg = sanitize_hud_text(arg, kMaxHudNoticeChars);  // names come from the network
    set_notice(fill_notice(text, args), now_ms);
    if (notice_ttl_ms_ == 0) return;
    notice_key_ = text;
    notice_args_ = std::move(args);
}

bool OnlineSessionController::start_from_env(std::string_view game_code_or_id,
                                             OnlineSessionOptions options) {
    // Fast zero-allocation Solo check: completely dormant when either env var is unset or empty.
    const char* raw_server = std::getenv("NTR_ONLINE_SERVER");
    const char* raw_ticket = std::getenv("NTR_ONLINE_TICKET");
    if (!raw_server || !*raw_server || !raw_ticket || !*raw_ticket) {
        return false;
    }

    Cartridge cart = Cartridge::Ie1Fr;
    if (!is_online_cartridge(game_code_or_id, cart)) {
        NTR_LOG("[online] online session is restricted to European IE1 cartridges\n");
        return false;
    }

    OnlineConfig cfg;
    if (!load_online_config_from_env(cfg)) {
        return false;
    }
    if (!start(game_code_or_id, std::move(cfg), std::move(options))) return false;
    prefs_ = load_online_player_prefs_from_env();
    // The launcher's local ticket endpoint: reconnection without restarting the game.
    const char* raw_url = std::getenv("NTR_ONLINE_TICKET_URL");
    const char* raw_key = std::getenv("NTR_ONLINE_TICKET_KEY");
    if (raw_url && *raw_url && raw_key && *raw_key) set_ticket_source(raw_url, raw_key);
    return true;
}

bool OnlineSessionController::start(std::string_view game_code_or_id,
                                    OnlineConfig config,
                                    OnlineSessionOptions options) {
    if (active_) {
        if (bridge_.state() == OnlineState::Disconnected) {
            stop();
        } else {
            config.clear_secret();
            return false;
        }
    }

    Cartridge cart = Cartridge::Ie1Fr;
    if (!is_online_cartridge(game_code_or_id, cart)) {
        config.clear_secret();
        NTR_LOG("[online] online session is restricted to European IE1 cartridges\n");
        return false;
    }

    reset_session_state();
    cartridge_ = cart;
    addresses_ = options.addresses_override.value_or(online_overworld_addresses(cart));
    overworld_reader_ = std::move(options.overworld_reader);
    tracker_ = RemotePlayerTracker(
        std::max<size_t>(1, options.max_tracked_players),
        std::max<uint64_t>(1000, options.stale_player_timeout_ms),
        std::clamp<uint64_t>(options.interp_window_ms, 50, 250));
    throttle_ = MoveThrottle(options.throttle);
    notice_ttl_ms_ = options.notice_ttl_ms;
    max_messages_per_tick_ = std::max<size_t>(1, options.max_messages_per_tick);

    server_url_ = config.server_url;
    bridge_options_ = options.bridge_options;
    if (!bridge_.start(std::move(config), std::move(options.bridge_options))) {
        reset_session_state();
        return false;
    }

    active_ = true;
    NTR_LOG("[online] IE%d session started (%s)\n", online_game_of(cartridge_), cartridge_code(cartridge_));
    return true;
}

// --- Reconnection -------------------------------------------------------------------------

bool OnlineReconnectPolicy::is_final_error(std::string_view code) noexcept {
    return code == "session_replaced" || code == "account_banned" || code == "unsupported_protocol" ||
           code == "bad_engine_version" || code == "game_data_modified" || code == "game_update_required";
}

void OnlineReconnectPolicy::on_connected() noexcept {
    attempts_ = 0;
    next_at_ms_ = 0;
}

bool OnlineReconnectPolicy::due(uint64_t now_ms) noexcept {
    if (gave_up()) return false;
    if (next_at_ms_ == 0) {  // the drop is new: the first try after the shortest wait
        next_at_ms_ = saturating_add_u64(now_ms, kDelaysMs[0]);
        return false;
    }
    return now_ms >= next_at_ms_;
}

void OnlineReconnectPolicy::tried(uint64_t now_ms) noexcept {
    attempts_++;
    constexpr size_t n = sizeof(kDelaysMs) / sizeof(kDelaysMs[0]);
    next_at_ms_ = saturating_add_u64(now_ms, kDelaysMs[std::min<size_t>(attempts_, n - 1)]);
}

void OnlineSessionController::set_ticket_source(std::string url, std::string key) {
    if (!ticket_key_.empty()) secure_zero_string(ticket_key_);
    ticket_url_ = std::move(url);
    ticket_key_ = std::move(key);
}

bool OnlineSessionController::connection_over() const noexcept {
    return active_ && bridge_.state() == OnlineState::Disconnected && (ticket_url_.empty() || reconnect_.gave_up());
}

void OnlineSessionController::tick_reconnect(uint64_t now_ms) {
    if (!active_ || bridge_.state() != OnlineState::Disconnected) return;
    if (connection_over()) {
        if (!told_disconnected_) {
            told_disconnected_ = true;
            const bool no_endpoint = ticket_url_.empty();
            NTR_LOG("[online] disconnected%s\n", no_endpoint ? " (no launcher reconnection endpoint)" : ", no more tries");
            set_notice_text(L("Disconnected"), {}, now_ms);
        }
        return;
    }
    if (ticket_fetch_) {
        if (ticket_fetch_->wait_for(std::chrono::seconds(0)) != std::future_status::ready) return;
        auto [result, ticket] = ticket_fetch_->get();
        ticket_fetch_.reset();
        switch (result) {
            case TicketFetchResult::Ok: {
                OnlineConfig cfg;
                cfg.server_url = server_url_;
                cfg.ticket = std::move(ticket);
                cfg.channel_id = current_channel_id_;
                if (reconnect_session(std::move(cfg), bridge_options_)) {
                    NTR_LOG("[online] reconnecting (try %u)\n", unsigned(reconnect_.attempts()));
                }
                break;
            }
            case TicketFetchResult::Refused:
                NTR_LOG("[online] the launcher refused new session credentials: reconnection stopped\n");
                reconnect_.stop_for_good();
                break;
            case TicketFetchResult::Queued:
                NTR_LOG("[online] server full: waiting in the queue before reconnecting\n");
                break;
            case TicketFetchResult::Unavailable:
                NTR_LOG("[online] launcher reconnection endpoint unavailable (try %u)\n", unsigned(reconnect_.attempts()));
                break;
        }
        if (!ticket.empty()) secure_zero_string(ticket);
        return;
    }
    if (!reconnect_.due(now_ms)) return;
    reconnect_.tried(now_ms);
    if (reconnect_.attempts() == 1) set_notice_text(L("Reconnecting..."), {}, now_ms);
    ticket_fetch_ = std::make_shared<std::future<std::pair<TicketFetchResult, std::string>>>(
        std::async(std::launch::async, [url = ticket_url_, key = ticket_key_]() mutable {
            std::string t;
            const TicketFetchResult r = fetch_launcher_ticket(url, key, t);
            secure_zero_string(key);
            return std::make_pair(r, std::move(t));
        }));
}

bool OnlineSessionController::reconnect_session(OnlineConfig config,
                                                OnlineBridgeOptions bridge_options) {
    if (!active_) {
        config.clear_secret();
        return false;
    }
    match_client_.mark_transport_disconnected();
    if (config.reconnect_match_id.empty()) {
        config.reconnect_match_id = match_client_.pending_reconnect_match_id();
    }
    if (!bridge_.reconnect(std::move(config), std::move(bridge_options))) {
        return false;
    }
    welcomed_ = false;
    NTR_LOG("[online] online session reconnecting\n");
    return true;
}

void OnlineSessionController::stop() {
    if (!active_ && !bridge_.is_active()) {
        return;
    }
    bridge_.stop();
    reset_session_state();
    NTR_LOG("[online] IE1 session stopped\n");
}

std::vector<std::string> OnlineSessionController::take_state_messages() { return std::exchange(state_msgs_, {}); }

bool OnlineSessionController::send_state(std::string json) {
    return active_ && bridge_.state() == OnlineState::Connected && bridge_.send(ClientStateMessage{std::move(json)});
}

std::vector<std::vector<uint8_t>> OnlineSessionController::take_relays() { return std::exchange(relays_, {}); }

bool OnlineSessionController::send_relay(const std::vector<uint8_t>& payload) {
    if (!active_ || !welcomed_ || bridge_.state() != OnlineState::Connected) return false;
    std::string text = base64_encode(payload.data(), payload.size());
    return text.size() <= kMaxRoomRelayB64 && bridge_.send(ClientRoomRelay{std::move(text)});
}

bool OnlineSessionController::leave_room() {
    return active_ && bridge_.state() == OnlineState::Connected && bridge_.send(ClientLeaveRoom{});
}

OnlineTickReport OnlineSessionController::tick(uint64_t now_ms) {
    return tick(Arm9RamView{}, now_ms);
}

OnlineTickReport OnlineSessionController::tick(const Arm9RamView& ram, uint64_t now_ms) {
    OnlineTickReport report;
    if (!active_) return report;

    scratch_msgs_.clear();
    const size_t drained = bridge_.drain_messages(scratch_msgs_, max_messages_per_tick_);
    for (size_t i = 0; i < drained; ++i) {
        apply_server_message(scratch_msgs_[i], now_ms);
    }
    report.messages_processed = drained;
    tick_reconnect(now_ms);

    report.players_evicted = tracker_.tick(now_ms);

    if (bridge_.state() == OnlineState::Connected && welcomed_ && !match_client_.has_active_match()) {
        Ie1OverworldSnapshot snap;
        bool got_snap = false;
        if (overworld_reader_) {
            got_snap = overworld_reader_(snap);
        } else if (ram.main_ram && ram.main_ram_size > 0) {
            got_snap = read_ie1_overworld_from_ram(ram, addresses_, snap);
        }

        if (got_snap && snap.in_overworld && snap.map_id > 0 &&
            valid_position(snap.map_id, snap.x, snap.y, snap.z)) {
            const bool map_changed = throttle_.has_published()
                ? (snap.map_id != throttle_.last_map_id())
                : (current_map_id_ != 0 && snap.map_id != current_map_id_);

            if (throttle_.should_publish(snap, now_ms)) {
                if (bridge_.send_move(snap.map_id, snap.x, snap.y, snap.z,
                                      snap.dir, snap.anim, snap.busy)) {
                    throttle_.mark_published(snap, now_ms);
                    report.move_sent = true;
                    report.map_changed = map_changed;
                    current_map_id_ = snap.map_id;
                    if (tracker_.current_map_id() != snap.map_id) {
                        tracker_.set_local_context(local_character_id_, snap.map_id, current_channel_id_);
                    }
                }
            }
            last_snapshot_ = std::move(snap);
        } else {
            last_snapshot_.in_overworld = false;
        }
    }

    return report;
}

void OnlineSessionController::apply_server_message(const ServerMessage& msg, uint64_t now_ms) {
    if (const auto* w = std::get_if<ServerWelcome>(&msg)) {
        if (reconnect_.attempts() > 0) {
            NTR_LOG("[online] reconnected after %u tries\n", unsigned(reconnect_.attempts()));
            set_notice_text(L("Reconnected"), {}, now_ms);
        }
        reconnect_.on_connected();
        told_disconnected_ = false;
        welcomed_ = true;
        dev_tools_ = w->dev_tools;
        player_match_ = w->player_match;
        // A new session (first or after a reconnection): the server knows the map but not the
        // position yet, so the next overworld snapshot is sent at once, even standing still.
        throttle_.reset();
        local_character_id_ = w->character_id;
        local_name_ = w->name;
        local_avatar_ = w->avatar;
        local_look_ = w->look;
        current_map_id_ = w->map_id;
        current_channel_id_ = w->channel_id;
        online_players_ = w->online_players;
        max_players_ = w->max_players;
        chat_restricted_by_age_ = w->chat_restricted_by_age;
        queue_position_ = 0;
        queue_len_ = 0;
        estimated_wait_secs_ = 0;
        tracker_.apply_server_message(msg, now_ms);
        party_ = {};  // the server sends the group again when there is one
        party_invites_.clear();
        state_msgs_.clear();
        state_msgs_.push_back(w->state_json.empty() ? "{\"type\":\"welcome\"}" : w->state_json);
        return;
    }

    if (const auto* state = std::get_if<ServerStateMessage>(&msg)) {
        state_msgs_.push_back(state->json);
        return;
    }

    if (const auto* relay = std::get_if<ServerRoomRelayed>(&msg)) {
        constexpr size_t kMaxRelaysKept = 256;
        std::vector<uint8_t> bytes;
        if (relays_.size() < kMaxRelaysKept && base64_decode(relay->payload_b64, bytes)) relays_.push_back(std::move(bytes));
        return;
    }

    if (const auto* q = std::get_if<ServerQueued>(&msg)) {
        queue_position_ = q->position;
        queue_len_ = q->queue_len;
        online_players_ = q->online_players;
        max_players_ = q->max_players;
        estimated_wait_secs_ = q->estimated_wait_secs;
        return;
    }

    if (const auto* snap = std::get_if<ServerPresenceSnapshot>(&msg)) {
        current_map_id_ = snap->map_id;
        current_channel_id_ = snap->channel_id;
        tracker_.apply_server_message(msg, now_ms);
        return;
    }

    if (std::holds_alternative<ServerPlayerMoved>(msg) ||
        std::holds_alternative<ServerPlayerLeft>(msg)) {
        tracker_.apply_server_message(msg, now_ms);
        return;
    }

    if (const auto* chat = std::get_if<ServerChatMessage>(&msg)) {
        std::string line = chat_channel_tag(chat->channel);
        line.push_back(' ');
        line.append(chat->from_name.empty() ? "Player" : chat->from_name);
        line.append(": ");
        line.append(chat->text);
        set_notice(std::move(line), now_ms);
        notice_is_chat_ = true;
        ChatLogLine entry;
        entry.at_ms = now_ms;
        entry.channel = chat->channel;
        entry.tag = chat_channel_tag(chat->channel);
        entry.from_character_id = chat->from_character_id.substr(0, 64);
        entry.from_name = sanitize_chat_text(chat->from_name, kMaxChatNameChars);
        entry.text = sanitize_chat_text(chat->text, kMaxChatLineChars);
        entry.own = !local_character_id_.empty() && chat->from_character_id == local_character_id_;
        if (!entry.text.empty()) add_chat_line(std::move(entry));
        return;
    }

    if (const auto* fr = std::get_if<ServerFriendStatusChanged>(&msg)) {
        if (fr->character_id.empty() || fr->character_id.size() > 64) return;
        auto it = std::find_if(friends_.begin(), friends_.end(),
                               [&](const FriendPresence& f) { return f.character_id == fr->character_id; });
        if (it == friends_.end()) {
            if (friends_.size() >= kMaxFriendEntries) {
                // Forget the friend whose news is the oldest.
                auto oldest = std::min_element(friends_.begin(), friends_.end(),
                                               [](const FriendPresence& a, const FriendPresence& b) { return a.changed_ms < b.changed_ms; });
                friends_.erase(oldest);
            }
            friends_.push_back(FriendPresence{});
            it = friends_.end() - 1;
            it->character_id = fr->character_id;
        }
        const bool came_online = fr->online && !it->online;
        if (fr->name && !fr->name->empty()) it->name = sanitize_chat_text(*fr->name, kMaxChatNameChars);
        it->online = fr->online;
        it->map_id = fr->online ? fr->map_id : std::nullopt;
        it->channel_id = fr->online ? fr->channel_id : std::nullopt;
        it->changed_ms = now_ms;
        if (it->name.empty()) {
            if (const RemotePlayerState* p = tracker_.find(fr->character_id)) it->name = sanitize_chat_text(p->name, kMaxChatNameChars);
        }
        if (came_online && prefs_.friend_notify && friend_online_notices_.size() < kMaxFriendOnlineNotices) {
            friend_online_notices_.push_back(it->name);
        }
        return;
    }

    if (const auto* room = std::get_if<ServerRoomJoined>(&msg)) {
        set_notice_text(L("Room %s joined"), {room->code}, now_ms);
        return;
    }

    if (const auto* queued = std::get_if<ServerMatchmakingQueued>(&msg)) {
        // Only a real server message following our explicit private probe can say queued.
        if (dev_tools_ && welcomed_ && bridge_.state() == OnlineState::Connected &&
            quick_match_probe_.confirm_queue(queued->mode == MatchMode::Friendly, queued->queue_size)) {
            set_notice_text(L("Friendly match: %s in queue"), {std::to_string(queued->queue_size)}, now_ms);
            NTR_LOG("[versus] friendly matchmaking confirmed: %zu in queue\n", queued->queue_size);
        }
        return;
    }

    if (const auto* match = std::get_if<ServerMatchFound>(&msg)) {
        quick_match_probe_.finish();
        set_notice_text(L("Match vs %s (%s)"), {match->opponent.name, match->room_code}, now_ms);
        return;
    }

    if (match_client_.apply_server_message(msg)) {
        // A challenge and its answers: shown by the interface (host.cpp).
        if (const auto* declined = std::get_if<ServerMatchChallengeDeclined>(&msg)) {
            // From the player challenged; else one who had challenged this one is gone.
            if (challenge_sent_ && declined->by_character_id == challenged_id_) refuse_challenge(declined->reason.value_or(""));
        } else if (const auto* started = std::get_if<ServerMatchSessionStarted>(&msg)) {
            quick_match_probe_.finish();
            challenge_sent_ = false;
            if (match_client_.is_participant()) {
                notice_text_.clear();  // its room is no news
                notice_expires_ms_ = 0;
            } else {
                set_notice_text(L("Match live: %s vs %s"), {started->session.home_name, started->session.away_name}, now_ms);
            }
        } else if (const auto* score = std::get_if<ServerMatchScoreUpdated>(&msg)) {
            set_notice_text(L("GOAL! %s-%s"),
                            {std::to_string(score->score_home), std::to_string(score->score_away)}, now_ms);
        } else if (const auto* ph = std::get_if<ServerMatchPhaseChanged>(&msg)) {
            set_notice_text(phase_notice(ph->phase), {}, now_ms);
        } else if (const auto* warn = std::get_if<ServerMatchDesyncWarning>(&msg)) {
            if (warn->aborted) {
                set_notice_text(L("Match aborted: sync mismatch"), {}, now_ms);
            } else {
                set_notice_text(L("Sync check mismatch (%s/%s)"),
                                {std::to_string(warn->mismatch_count), std::to_string(warn->max_mismatches)}, now_ms);
            }
        } else if (const auto* spec = std::get_if<ServerMatchSpectateStarted>(&msg)) {
            set_notice_text(L("Spectating %s vs %s"), {spec->session.home_name, spec->session.away_name}, now_ms);
        } else if (const auto* spec_end = std::get_if<ServerMatchSpectateEnded>(&msg)) {
            if (!spec_end->reason.empty())  // the server's own code: for the log, not for the player
                NTR_LOG("[online] spectating ended: %s\n", sanitize_hud_text(spec_end->reason, kMaxHudNoticeChars).c_str());
            set_notice_text(L("Spectating ended"), {}, now_ms);
        } else if (const auto* dc = std::get_if<ServerMatchPlayerDisconnected>(&msg)) {
            set_notice_text(L("Player disconnected: %s s to come back"), {std::to_string(dc->grace_secs)}, now_ms);
        } else if (std::holds_alternative<ServerMatchPlayerReconnected>(msg)) {
            set_notice_text(L("Player reconnected"), {}, now_ms);
        } else if (const auto* recon = std::get_if<ServerMatchReconnected>(&msg)) {
            if (active_ && bridge_.state() == OnlineState::Connected) {
                std::vector<MatchFrame> replay;
                const size_t n = match_client_.collect_replay_frames(replay);
                if (n > 0) {
                    NTR_LOG("[online] replaying %zu unacknowledged match frames\n", n);
                    for (const MatchFrame& f : replay) {
                        bridge_.send(ClientMatchFrame{f});
                    }
                }
            }
            set_notice_text(L("Match resumed (%s-%s)"),
                            {std::to_string(recon->session.score_home), std::to_string(recon->session.score_away)}, now_ms);
        } else if (const auto* done = std::get_if<ServerMatchCompleted>(&msg)) {
            const std::string elo = (done->elo_delta >= 0 ? "+" : "") + std::to_string(done->elo_delta);
            set_notice_text(result_notice(done->status, done->elo_delta != 0), {elo}, now_ms);
        }
        return;
    }

    if (const auto* invite = std::get_if<ServerPartyInvited>(&msg)) {
        // Answered on its card (host.cpp); the same group asking again keeps one invitation.
        if (invite->party_id.empty() || invite->party_id.size() > 64) return;
        std::erase_if(party_invites_, [&](const PartyInvite& i) { return i.party_id == invite->party_id; });
        if (party_invites_.size() >= kMaxPartyInvites) party_invites_.erase(party_invites_.begin());
        party_invites_.push_back({invite->party_id, invite->from_character_id.substr(0, 64),
                                  sanitize_chat_text(invite->from_name, kMaxChatNameChars), now_ms});
        return;
    }

    if (const auto* party = std::get_if<ServerPartyUpdated>(&msg)) {
        const bool joined = party_.party_id != party->party_id;
        // Out of the members: this player left it.
        const bool in = std::any_of(party->members.begin(), party->members.end(),
                                    [&](const PartyMember& m) { return m.character_id == local_character_id_; });
        if (!in) {
            party_ = {};
            return;
        }
        if (!joined) {
            for (const PartyMember& m : party->members) {
                const auto same = [&](const PartyMember& o) { return o.character_id == m.character_id; };
                if (std::none_of(party_.members.begin(), party_.members.end(), same)) {
                    set_notice_text(L("%s joined your group"), {m.name}, now_ms);
                }
            }
        }
        party_ = {party->party_id, party->leader_character_id, party->members};
        std::erase_if(party_invites_, [&](const PartyInvite& i) { return i.party_id == party->party_id; });
        return;
    }

    if (const auto* gone = std::get_if<ServerPartyDisbanded>(&msg)) {
        std::erase_if(party_invites_, [&](const PartyInvite& i) { return i.party_id == gone->party_id; });
        if (party_.party_id == gone->party_id && party_.active()) {
            party_ = {};
            set_notice_text(gone->reason == "left_party" ? L("You are no longer in the group") : L("Your group is over"), {}, now_ms);
        }
        return;
    }

    if (std::holds_alternative<ServerTradeCompleted>(msg)) {
        set_notice_text(L("Trade completed"), {}, now_ms);
        return;
    }

    if (const auto* cancelled = std::get_if<ServerTradeCancelled>(&msg)) {
        if (!cancelled->reason.empty())
            NTR_LOG("[online] trade cancelled: %s\n", sanitize_hud_text(cancelled->reason, kMaxHudNoticeChars).c_str());
        set_notice_text(L("Trade cancelled"), {}, now_ms);
        return;
    }

    if (const auto* srv_notice = std::get_if<ServerError>(&msg);
        srv_notice && OnlineReconnectPolicy::is_final_error(srv_notice->code)) {
        reconnect_.stop_for_good();
        final_error_ = srv_notice->code;
    }
    if (const auto* srv_notice = std::get_if<ServerError>(&msg)) {
        if (const ChatModeration kind = chat_moderation_of(srv_notice->code); kind != ChatModeration::None) {
            if (kind == ChatModeration::Muted) {
                // The structured fields first (server 2026-12-21 and later), then the English
                // text of the automatic mute for older servers.
                int64_t secs = -1;
                if (srv_notice->permanent) {
                    mute_permanent_ = true;
                    mute_until_ms_ = 0;
                } else if (srv_notice->retry_after_secs.has_value()) {
                    secs = int64_t(std::min<uint64_t>(*srv_notice->retry_after_secs, kMaxMuteSecs));
                } else if (srv_notice->muted_until.has_value()) {
                    const int64_t unix_now = int64_t(std::chrono::duration_cast<std::chrono::seconds>(
                                                         std::chrono::system_clock::now().time_since_epoch())
                                                         .count());
                    secs = std::min<int64_t>(mute_secs_until(*srv_notice->muted_until, unix_now), int64_t(kMaxMuteSecs));
                } else if (const int minutes = parse_mute_minutes(srv_notice->message); minutes > 0) {
                    secs = int64_t(minutes) * 60;
                }
                if (secs >= 0) {
                    mute_permanent_ = false;
                    mute_until_ms_ = saturating_add_u64(now_ms, uint64_t(secs) * 1000u);
                }
            }
            moderation_ = kind;
            moderation_since_ms_ = now_ms;
            return;
        }
        if (challenge_sent_ && challenge_refused(srv_notice->code)) return refuse_challenge(srv_notice->code);
        if (const char* text = refusal_notice(srv_notice->code)) {
            NTR_LOG("[online] server refusal: %s\n", sanitize_hud_text(srv_notice->code, 48).c_str());
            set_notice_text(text, {}, now_ms);
        } else if (!srv_notice->message.empty()) {
            set_notice("Notice: " + srv_notice->message, now_ms);
        } else if (!srv_notice->code.empty()) {
            set_notice("Notice: " + srv_notice->code, now_ms);
        }
        return;
    }
}

OnlineHudState OnlineSessionController::hud_state(uint64_t now_ms) const {
    OnlineHudState hud;
    if (!active_) {
        hud.visible = false;
        hud.state = OnlineState::Dormant;
        return hud;
    }

    const OnlineState st = bridge_.state();
    if (st == OnlineState::Dormant) {
        hud.visible = false;
        hud.state = OnlineState::Dormant;
        return hud;
    }

    hud.visible = true;
    hud.state = st;
    hud.channel_id = current_channel_id_;
    hud.map_id = current_map_id_;
    hud.visible_players = tracker_.count();
    hud.online_players = online_players_;
    hud.max_players = max_players_;
    hud.queue_position = queue_position_;
    hud.queue_len = queue_len_;
    hud.estimated_wait_secs = estimated_wait_secs_;
    const OnlineStats stats = bridge_.stats();
    hud.rtt_ms = stats.last_rtt_ms;
    hud.silent = st == OnlineState::Connected && stats.quiet_ms > kSilentMs;

    const RealtimeMatchState ms = match_client_.state();
    hud.in_match = ms.active;
    hud.match_spectating = ms.is_spectator();
    hud.match_opponent_disconnected = ms.opponent_disconnected;
    hud.match_phase = ms.phase;
    hud.match_score_home = ms.score_home;
    hud.match_score_away = ms.score_away;
    hud.match_desync_warnings = ms.desync_warning_count;

    char buf[128] = {};
    switch (st) {
        case OnlineState::Connecting:
            std::snprintf(buf, sizeof(buf), "Online: Connecting...");
            break;
        case OnlineState::Authenticating:
            std::snprintf(buf, sizeof(buf), "Online: Authenticating...");
            break;
        case OnlineState::Queued:
            if (queue_len_ > 0) {
                std::snprintf(buf, sizeof(buf), "Online: Queue %zu/%zu (~%llus)",
                              queue_position_, queue_len_,
                              static_cast<unsigned long long>(estimated_wait_secs_));
            } else {
                std::snprintf(buf, sizeof(buf), "Online: Queued");
            }
            break;
        case OnlineState::Connected:
            if (ms.active) {
                const char* prefix = ms.is_spectator() ? "Spec" : "PvP";
                if (ms.opponent_disconnected) {
                    std::snprintf(buf, sizeof(buf), "%s %u-%u | %s | OPP DC",
                                  prefix,
                                  static_cast<unsigned>(ms.score_home),
                                  static_cast<unsigned>(ms.score_away),
                                  match_phase_str(ms.phase));
                } else if (hud.rtt_ms >= 0) {
                    std::snprintf(buf, sizeof(buf), "%s %u-%u | %s | %lldms",
                                  prefix,
                                  static_cast<unsigned>(ms.score_home),
                                  static_cast<unsigned>(ms.score_away),
                                  match_phase_str(ms.phase),
                                  static_cast<long long>(hud.rtt_ms));
                } else {
                    std::snprintf(buf, sizeof(buf), "%s %u-%u | %s",
                                  prefix,
                                  static_cast<unsigned>(ms.score_home),
                                  static_cast<unsigned>(ms.score_away),
                                  match_phase_str(ms.phase));
                }
            } else if (hud.rtt_ms >= 0) {
                std::snprintf(buf, sizeof(buf), "Online Ch %u | %zu nearby | %lldms",
                              static_cast<unsigned>(current_channel_id_),
                              hud.visible_players,
                              static_cast<long long>(hud.rtt_ms));
            } else {
                std::snprintf(buf, sizeof(buf), "Online Ch %u | %zu nearby",
                              static_cast<unsigned>(current_channel_id_),
                              hud.visible_players);
            }
            break;
        case OnlineState::Disconnected:
            std::snprintf(buf, sizeof(buf), "Online: Disconnected");
            break;
        case OnlineState::Dormant:
            break;
    }
    hud.status_line = sanitize_hud_text(buf, kMaxHudNoticeChars);

    if (!notice_text_.empty() && now_ms < notice_expires_ms_) {
        hud.notice_line = notice_text_;
        hud.notice_is_chat = notice_is_chat_;
        hud.notice_text = notice_key_;
        hud.notice_args = notice_args_;
    }

    hud.mute_permanent = mute_permanent_;
    if (!mute_permanent_ && mute_until_ms_ > now_ms) {
        hud.mute_remaining_secs = int64_t((mute_until_ms_ - now_ms + 999) / 1000);
    }
    if (moderation_ != ChatModeration::None && now_ms >= moderation_since_ms_ &&
        now_ms - moderation_since_ms_ < kChatModerationNoticeMs) {
        constexpr float kSlideMs = 350.0f;
        const float t = float(now_ms - moderation_since_ms_);
        const float edge = std::min(t, float(kChatModerationNoticeMs) - t);
        const float linear = std::clamp(edge / kSlideMs, 0.0f, 1.0f);
        hud.chat_moderation = moderation_;
        hud.chat_moderation_shown = 1.0f - (1.0f - linear) * (1.0f - linear);
    }

    return hud;
}

bool OnlineSessionController::send_chat(ChatChannel channel, std::string text) {
    if (!active_) return false;
    if (chat_restricted_by_age_ && chat_channel_restricted_under_16(channel)) {
        return false;
    }
    return bridge_.send_chat(std::move(channel), std::move(text));
}

bool OnlineSessionController::send_ping(uint64_t seq) {
    if (!active_) return false;
    return bridge_.send_ping(seq);
}

bool OnlineSessionController::switch_channel(uint16_t channel_id) {
    if (!active_ || channel_id == 0) return false;
    return bridge_.send(ClientSwitchChannel{channel_id});
}

bool OnlineSessionController::join_matchmaking(MatchMode mode) {
    if (!active_) return false;
    return bridge_.send_join_matchmaking(mode);
}

void OnlineSessionController::quick_match_test_tick(bool team_and_world_ready, uint64_t now_ms) {
    const char* mode = std::getenv("NTR_VERSUS");
    if (!mode || !quick_match_test_requested(mode)) return;
    const bool connected = state() == OnlineState::Connected;
    if (!connected) { quick_match_probe_.transport_lost(); return; }
    if (!active_ || !welcomed_ || !dev_tools_ || !player_match_ || !team_and_world_ready || quick_match_probe_.settled()) return;
    // Extra restriction for this experiment: an actual loopback WebSocket and a server
    // welcome explicitly allowing developer tools. Never log the URL or any account data.
    ParsedServerUrl parsed;
    const bool local_dev_server = parse_and_validate_server_url(server_url_, parsed) && parsed.is_loopback && !parsed.use_tls;
    const bool idle = !match_client_.has_active_match() && !match_client_.latest_challenge().has_value() && !challenge_sent_;
    const QuickMatchReadiness ready{true, local_dev_server, connected, welcomed_, player_match_, team_and_world_ready, idle};
    if (quick_match_probe_.try_join(now_ms, ready, [this] { return join_matchmaking(MatchMode::Friendly); })) {
        NTR_LOG("[versus] friendly matchmaking request admitted locally\n");
    }
}

bool OnlineSessionController::leave_matchmaking() {
    if (!active_) return false;
    return bridge_.send_leave_matchmaking();
}

bool OnlineSessionController::challenge_player(std::string target_character_id) {
    if (!active_) return false;
    challenge_refusal_.reset();
    challenged_id_ = target_character_id;
    return challenge_sent_ = bridge_.send_match_challenge(std::move(target_character_id));
}

void OnlineSessionController::refuse_challenge(std::string reason) {
    challenge_sent_ = false;
    challenge_refusal_ = std::move(reason);
}

std::optional<std::string> OnlineSessionController::take_challenge_refusal() {
    return std::exchange(challenge_refusal_, std::nullopt);
}

void OnlineSessionController::forget_match_challenge(const std::string& challenge_id) {
    match_client_.dismiss_challenge(challenge_id);
}

bool OnlineSessionController::respond_match_challenge(std::string challenge_id, bool accept, std::optional<std::string> reason) {
    if (!active_ || !bridge_.send_match_challenge_respond(challenge_id, accept, std::move(reason))) return false;
    match_client_.dismiss_challenge(challenge_id);
    return true;
}

bool OnlineSessionController::send_match_frame(uint32_t tick,
                                               uint32_t input_bits,
                                               uint16_t stylus_x,
                                               uint16_t stylus_y,
                                               MatchActionKind action_kind,
                                               const Arm9RamView* ram,
                                               uint32_t ram_addr,
                                               size_t ram_len,
                                               std::optional<uint64_t> state_hash_override) {
    if (!active_ || bridge_.state() == OnlineState::Dormant ||
        bridge_.state() == OnlineState::Disconnected) {
        return false;
    }
    const uint8_t* snap_ptr = nullptr;
    size_t snap_len = 0;
    if (ram != nullptr && ram_len > 0) {
        size_t off = 0;
        if (!ram_offset_checked(*ram, ram_addr, ram_len, off)) {
            return false;
        }
        snap_ptr = ram->main_ram + off;
        snap_len = ram_len;
    }
    MatchFrame frame;
    if (!match_client_.build_local_frame(tick,
                                         input_bits,
                                         stylus_x,
                                         stylus_y,
                                         action_kind,
                                         snap_ptr,
                                         snap_len,
                                         state_hash_override,
                                         frame)) {
        return false;
    }
    return bridge_.send(ClientMatchFrame{std::move(frame)});
}

bool OnlineSessionController::send_match_goal(uint32_t tick, MatchSide scorer_side) {
    if (!active_) return false;
    const RealtimeMatchState st = match_client_.state();
    if (!st.is_participant() || st.phase == MatchPhase::Finished || tick > kMaxMatchTicks) return false;
    const uint8_t cur_score = (scorer_side == MatchSide::Home) ? st.score_home : st.score_away;
    if (cur_score >= kMaxMatchScore) return false;
    return bridge_.send(ClientMatchGoalEvent{st.match_id, tick, scorer_side});
}

bool OnlineSessionController::send_match_phase(uint32_t tick, MatchPhase next_phase) {
    if (!active_) return false;
    const RealtimeMatchState st = match_client_.state();
    if (!st.is_participant() || st.phase == MatchPhase::Finished || tick > kMaxMatchTicks) return false;
    if (!valid_match_phase_transition(st.phase, next_phase, st.score_home, st.score_away)) return false;
    return bridge_.send(ClientMatchPhaseEvent{st.match_id, tick, next_phase});
}

bool OnlineSessionController::spectate_match(std::string match_id) {
    if (!active_) return false;
    if (match_client_.is_participant()) return false;
    return bridge_.send_match_spectate(std::move(match_id));
}

bool OnlineSessionController::leave_spectate() {
    if (!active_) return false;
    const RealtimeMatchState st = match_client_.state();
    if (!st.is_spectator() || st.match_id.empty()) return false;
    return bridge_.send(ClientMatchLeaveSpectate{st.match_id});
}

bool OnlineSessionController::reconnect_match(std::string match_id) {
    if (!active_) return false;
    if (match_id.empty()) {
        match_id = match_client_.pending_reconnect_match_id();
        if (match_id.empty()) {
            const RealtimeMatchState st = match_client_.state();
            if (st.is_participant()) match_id = st.match_id;
        }
    }
    if (match_id.empty() || !is_valid_utf8(match_id)) return false;
    return bridge_.send(ClientMatchReconnect{std::move(match_id)});
}

bool OnlineSessionController::submit_match_result(uint8_t my_score,
                                                  uint8_t opponent_score,
                                                  bool forfeited,
                                                  std::optional<std::pair<uint8_t, uint8_t>> shootout) {
    if (!active_) return false;
    if (my_score > kMaxMatchScore || opponent_score > kMaxMatchScore) return false;
    const RealtimeMatchState st = match_client_.state();
    if (!st.is_participant() || st.match_id.empty()) return false;
    ClientSubmitMatchResult result{st.match_id, my_score, opponent_score, forfeited, {}, {}};
    if (shootout) result.my_shootout = shootout->first, result.opponent_shootout = shootout->second;
    return bridge_.send(std::move(result));
}

RealtimeMatchState OnlineSessionController::match_state() const {
    if (!active_) return RealtimeMatchState{};
    return match_client_.state();
}

std::optional<PendingMatchChallenge> OnlineSessionController::pending_match_challenge() const {
    if (!active_) return std::nullopt;
    return match_client_.latest_challenge();
}

bool OnlineSessionController::poll_relayed_match_frame(RelayedMatchFrame& out) {
    if (!active_) return false;
    return match_client_.poll_relayed_frame(out);
}

size_t OnlineSessionController::drain_relayed_match_frames(std::vector<RelayedMatchFrame>& out,
                                                           size_t max_count) {
    if (!active_ || max_count == 0) return 0;
    return match_client_.drain_relayed_frames(out, max_count);
}

// --- FairPlayNotices -----------------------------------------------------------------

bool FairPlayNotices::blocked(FairPlayLock lock, uint64_t now_ms) noexcept {
    const size_t i = static_cast<size_t>(lock);
    if (i >= static_cast<size_t>(FairPlayLock::Count)) return false;
    if (told_[i] && now_ms - last_ms_[i] < kFairPlayRepeatMs) return false;
    told_[i] = true;
    last_ms_[i] = now_ms;
    lock_ = lock;
    since_ms_ = now_ms;
    showing_ = true;
    return true;
}

std::optional<FairPlayLock> FairPlayNotices::current(uint64_t now_ms) const noexcept {
    if (!showing_ || now_ms < since_ms_ || now_ms - since_ms_ >= kFairPlayNoticeMs) return std::nullopt;
    return lock_;
}

float FairPlayNotices::shown(uint64_t now_ms) const noexcept {
    if (!current(now_ms)) return 0.0f;
    const uint64_t t = now_ms - since_ms_;
    const uint64_t edge = std::min(t, kFairPlayNoticeMs - t);
    const float linear = std::min(1.0f, float(edge) / float(kFairPlayFadeMs));
    return 1.0f - (1.0f - linear) * (1.0f - linear);
}

void FairPlayNotices::reset() noexcept { *this = FairPlayNotices{}; }

// --- Automatic online save ------------------------------------------------------------

std::string online_save_signal_json(uint64_t seq, OnlineSaveReason reason, int64_t at_unix_ms, uint32_t map_id,
                                    uint64_t save_writes) {
    char buf[256];
    std::snprintf(buf, sizeof buf,
                  "{\"version\":1,\"seq\":%llu,\"reason\":\"%s\",\"at_unix_ms\":%lld,\"map_id\":%lu,\"save_writes\":%llu}\n",
                  static_cast<unsigned long long>(seq), reason == OnlineSaveReason::Exit        ? "exit"
                  : reason == OnlineSaveReason::AutoSaved ? "autosave"
                                                          : "game_saved",
                  static_cast<long long>(at_unix_ms), static_cast<unsigned long>(map_id),
                  static_cast<unsigned long long>(save_writes));
    return buf;
}

namespace {

// The value of "key" in a flat JSON object: a string (no escapes kept) or a bare number.
bool json_field(std::string_view json, std::string_view key, std::string& out) {
    const std::string quoted = "\"" + std::string(key) + "\"";
    size_t at = 0;
    while ((at = json.find(quoted, at)) != std::string_view::npos) {
        size_t p = at + quoted.size();
        while (p < json.size() && (json[p] == ' ' || json[p] == '\t' || json[p] == '\r' || json[p] == '\n')) ++p;
        if (p >= json.size() || json[p] != ':') {
            at = p;
            continue;
        }
        ++p;
        while (p < json.size() && (json[p] == ' ' || json[p] == '\t' || json[p] == '\r' || json[p] == '\n')) ++p;
        out.clear();
        if (p < json.size() && json[p] == '"') {
            ++p;
            while (p < json.size() && json[p] != '"' && out.size() < 64) {
                const unsigned char c = static_cast<unsigned char>(json[p]);
                if (c == '\\') return false;  // no escapes in these fields
                if (c >= 0x20u && c < 0x7Fu) out.push_back(static_cast<char>(c));
                ++p;
            }
            return p < json.size() && json[p] == '"';
        }
        while (p < json.size() && (json[p] == '-' || (json[p] >= '0' && json[p] <= '9')) && out.size() < 20) {
            out.push_back(json[p]);
            ++p;
        }
        return !out.empty();
    }
    return false;
}

bool parse_i64(const std::string& text, int64_t& out) {
    if (text.empty()) return false;
    char* end = nullptr;
    const long long v = std::strtoll(text.c_str(), &end, 10);
    if (!end || *end != '\0') return false;
    out = static_cast<int64_t>(v);
    return true;
}

}  // namespace

bool parse_online_save_status(std::string_view json, OnlineSaveStatus& out) {
    if (json.size() > 4096) return false;
    std::string value;
    if (!json_field(json, "state", value)) return false;
    OnlineSaveStatus st;
    if (value == "pending") st.state = OnlineSaveStatus::State::Pending;
    else if (value == "uploading") st.state = OnlineSaveStatus::State::Uploading;
    else if (value == "uploaded") st.state = OnlineSaveStatus::State::Uploaded;
    else if (value == "error") st.state = OnlineSaveStatus::State::Error;
    else return false;
    int64_t n = 0;
    if (json_field(json, "version", value) && parse_i64(value, n) && n >= 0) st.version = n;
    if (json_field(json, "at_unix_ms", value) && parse_i64(value, n) && n >= 0) st.at_unix_ms = n;
    if (json_field(json, "error", value)) {
        for (char c : value) {
            if (std::isalnum(static_cast<unsigned char>(c)) || c == '_' || c == '-') st.error.push_back(c);
        }
        if (st.error.size() > 40) st.error.resize(40);
    }
    out = std::move(st);
    return true;
}

// --- Online start (docs/online/IE1-ONLINE-BOOT.md) -----------------------------------------

namespace {
constexpr uint32_t kYeefAppAddr = 0x020C4B00u;         // g_app (literal at 0x0203ECC0)
constexpr uint32_t kIe1AppRequestedOffset = 0x08u;
constexpr uint32_t kIe1AppCurrentOffset = 0x0Cu;
constexpr uint32_t kIe1AppSceneMgrOffset = 0x30u;
constexpr uint32_t kIe1SceneDepthOffset = 0x18u;   // top screen stack depth
constexpr uint32_t kIe1SceneStackOffset = 0x20u;   // entries of 0x18 bytes (two screens of 0xC)
constexpr uint32_t kIe1SceneEntryStride = 0x18u;
constexpr uint32_t kIe1SceneEntryCurrent = 0x04u;
constexpr uint32_t kIe1SceneMaxDepth = 8u;
}  // namespace

Ie1BootAddresses ie1_boot_addresses(Cartridge cartridge) noexcept {
    int32_t shift = 0;
    switch (cartridge) {
        case Cartridge::Ie1Fr: shift = 0; break;
        case Cartridge::Ie1En: shift = kYeepBssShift; break;
        case Cartridge::Ie1It: shift = kYeeiBssShift; break;
        case Cartridge::Ie1Es: shift = kYeesBssShift; break;
        default: break;  // not IE1: ie2_boot_addresses
    }
    Ie1BootAddresses a;
    a.app_addr = apply_shift(kYeefAppAddr, shift);
    return a;
}

bool read_ie1_app_state(const Arm9RamView& ram, const Ie1BootAddresses& addrs, Ie1AppState& out) noexcept {
    out = Ie1AppState{};
    uint32_t requested = 0, current = 0, mgr = 0;
    if (!ram_read_u32(ram, addrs.app_addr + kIe1AppRequestedOffset, requested) ||
        !ram_read_u32(ram, addrs.app_addr + kIe1AppCurrentOffset, current)) {
        return false;
    }
    out.valid = true;
    out.requested_mode = requested;
    out.current_mode = current;
    uint32_t depth = 0, scene = 0;
    if (ram_read_u32(ram, addrs.app_addr + kIe1AppSceneMgrOffset, mgr) && is_valid_arm9_aligned_ptr(mgr) &&
        ram_read_u32(ram, mgr + kIe1SceneDepthOffset, depth) && depth < kIe1SceneMaxDepth &&
        ram_read_u32(ram, mgr + kIe1SceneStackOffset + depth * kIe1SceneEntryStride + kIe1SceneEntryCurrent, scene)) {
        out.top_scene = scene;
    }
    return true;
}

uint16_t ie1_online_filter_buttons(uint16_t buttons, const Ie1AppState& app,
                                   const Ie1OverworldSnapshot& overworld) noexcept {
    if ((buttons & kDsButtonStart) && app.valid && app.current_mode == kIe1AppModeStory && overworld.in_overworld &&
        !overworld.busy) {
        buttons = static_cast<uint16_t>(buttons & ~kDsButtonStart);
    }
    return buttons;
}

// --- Automatic save (docs/online/IE1-ONLINE-SAVE.md) ---------------------------------------

namespace {
constexpr uint32_t kYeefSaveManagerAddr = 0x020C51D0u;  // data_020c51d0 (literal at 0x0203EE60)
constexpr uint32_t kYeefSaveDataAddr = 0x020CAC40u;     // the save's RAM image (literal at 0x02038600)
constexpr uint32_t kIe1SaveSlotOffset = 0x4F4u;         // ov046 0x02166774: ldrb r1, [data, #0x4F4]
// IE2 (BEEF = BEBF): ov051 0x021696F0..0x02169708 (the field menu's « Sauvegarde »).
constexpr uint32_t kIe2SaveManagerAddr = 0x020C4BD0u;  // data_020c4bd0 (literal at 0x021697A0)
constexpr uint32_t kIe2SaveDataAddr = 0x020CA380u;     // the save's RAM image (literal at 0x0216979C)
constexpr uint32_t kIe2SaveSlotOffset = 0x4F8u;        // ov051 0x021696FC: ldrb r1, [data, #0x4F8]
}  // namespace

Ie1SaveAddresses ie1_save_addresses(Cartridge cartridge) noexcept {
    int32_t shift = 0;
    switch (cartridge) {
        case Cartridge::Ie1Fr: shift = 0; break;
        case Cartridge::Ie1En: shift = kYeepBssShift; break;
        case Cartridge::Ie1It: shift = kYeeiBssShift; break;
        case Cartridge::Ie1Es: shift = kYeesBssShift; break;
        case Cartridge::Ie2FrFire:
        case Cartridge::Ie2FrBlizzard:
        case Cartridge::Ie2EnFire:
        case Cartridge::Ie2EnBlizzard:
        case Cartridge::Ie2ItFire:
        case Cartridge::Ie2ItBlizzard:
        case Cartridge::Ie2EsFire:
        case Cartridge::Ie2EsBlizzard: {
            Ie1SaveAddresses a;
            a.manager_addr = kIe2SaveManagerAddr - ie2_bss_shift(cartridge);
            a.slot_addr = kIe2SaveDataAddr + kIe2SaveSlotOffset - ie2_bss_shift(cartridge);
            a.save_fn = kIe2SaveGameFn;
            a.poll_fn = kIe2SavePollFn;
            return a;
        }
    }
    Ie1SaveAddresses a;
    a.manager_addr = apply_shift(kYeefSaveManagerAddr, shift);
    a.slot_addr = apply_shift(kYeefSaveDataAddr + kIe1SaveSlotOffset, shift);
    a.save_fn = kIe1SaveGameFn;
    a.poll_fn = kIe1SavePollFn;
    return a;
}

bool ie1_save_screen_open(const Arm9RamView& ram, uint32_t app_addr) noexcept {
    constexpr uint32_t kTargetSceneOffset = 0x08u;  // entry(d, lane) + 8: the scene asked for
    uint32_t mgr = 0, depth = 0, scene = 0;
    return ram_read_u32(ram, app_addr + kIe1AppSceneMgrOffset, mgr) && is_valid_arm9_aligned_ptr(mgr) &&
           ram_read_u32(ram, mgr + kIe1SceneDepthOffset, depth) && depth > 0 && depth < kIe1SceneMaxDepth &&
           ram_read_u32(ram, mgr + kIe1SceneStackOffset + depth * kIe1SceneEntryStride + kTargetSceneOffset, scene) &&
           scene == kIe1SaveScreenScene;
}

bool Ie1AutoSave::safe(const Ie1AutoSaveInput& in) noexcept {
    return in.story_mode && in.in_overworld && !in.busy && in.has_coordinates && in.map_id != 0 && !in.write_pending;
}

void Ie1AutoSave::start(uint64_t interval_frames) noexcept {
    *this = Ie1AutoSave{};
    interval_ = interval_frames > 0 ? interval_frames : 1;
    phase_ = Phase::Idle;
    next_due_ = interval_;
}

void Ie1AutoSave::request(Reason reason) noexcept {
    if (phase_ == Phase::Off) return;
    urgent_ = true;
    reason_ = reason;
    if (phase_ == Phase::Idle) phase_ = Phase::Due;
}

bool Ie1AutoSave::tick(const Ie1AutoSaveInput& in) noexcept {
    if (phase_ == Phase::Off) return false;
    frame_++;
    // Calm frames in a row on the same map: a door, a map change or a menu starts again.
    if (safe(in) && in.map_id == last_map_) {
        if (safe_frames_ < UINT32_MAX) safe_frames_++;
    } else {
        safe_frames_ = safe(in) ? 1 : 0;
    }
    last_map_ = in.map_id;
    if (phase_ == Phase::Writing) {
        if (frame_ - write_started_ > kIe1AutoSaveWriteTimeoutFrames) finish(Outcome::TimedOut);
        return false;
    }
    if (phase_ == Phase::Idle && frame_ >= next_due_) {
        phase_ = Phase::Due;
        reason_ = Reason::Interval;
    }
    return phase_ == Phase::Due && safe_frames_ >= kIe1AutoSaveSettleFrames;
}

void Ie1AutoSave::on_started(int32_t result) noexcept {
    if (phase_ != Phase::Due) return;
    if (result == 0) {
        phase_ = Phase::Writing;
        write_started_ = frame_;
    } else {
        finish(Outcome::Refused);
    }
}

void Ie1AutoSave::on_polled(int32_t result) noexcept {
    if (phase_ != Phase::Writing) return;
    if (result == 1) return;
    finish(result == 0 ? Outcome::Saved : Outcome::Refused);
}

void Ie1AutoSave::on_game_saved() noexcept {
    if (phase_ == Phase::Idle) next_due_ = frame_ + interval_;
}

Ie1AutoSave::Outcome Ie1AutoSave::take_outcome() noexcept {
    const Outcome o = outcome_;
    outcome_ = Outcome::None;
    return o;
}

void Ie1AutoSave::finish(Outcome outcome) noexcept {
    outcome_ = outcome;
    phase_ = Phase::Idle;
    urgent_ = false;
    if (outcome == Outcome::Saved) {
        saves_++;
        next_due_ = frame_ + interval_;
    } else {
        next_due_ = frame_ + std::min<uint64_t>(interval_, kIe1AutoSaveRetryFrames);
    }
}

const char* ie1_autosave_reason_name(Ie1AutoSave::Reason reason) noexcept {
    switch (reason) {
        case Ie1AutoSave::Reason::Interval: return "every few minutes";
        case Ie1AutoSave::Reason::Quit: return "on quit";
        case Ie1AutoSave::Reason::Disconnect: return "connection lost";
    }
    return "?";
}

uint64_t ie1_autosave_interval_secs(const char* env) noexcept {
    if (!env || !*env) return kIe1AutoSaveDefaultSecs;
    uint64_t v = 0;
    for (const char* p = env; *p; ++p) {
        if (*p < '0' || *p > '9') return kIe1AutoSaveDefaultSecs;
        v = v * 10 + uint64_t(*p - '0');
        if (v > kIe1AutoSaveMaxSecs) return kIe1AutoSaveMaxSecs;
    }
    return std::clamp<uint64_t>(v, kIe1AutoSaveMinSecs, kIe1AutoSaveMaxSecs);
}

}  // namespace ntr::online
