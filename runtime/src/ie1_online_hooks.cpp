// IE1 online overworld state reader, throttled movement publisher, sanitized HUD state,
// and session controller (Roadmap 5.2, Decisions 0007 and 0012).
//
// Strictly dormant in Solo mode: when NTR_ONLINE_SERVER or NTR_ONLINE_TICKET is unset or
// empty, no heap allocations, threads, sockets, RAM polls, or HUD overlays occur.
#include <ntr/common.h>
#include <ntr/ie1_online_hooks.h>

#include <algorithm>
#include <cctype>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <limits>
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
        case 0x201Du: return "\"";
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
    out_entity_addr = 0;
    if (char_mgr_ptr_addr == 0) return false;

    uint32_t mgr = 0;
    if (!ram_read_u32(ram, char_mgr_ptr_addr, mgr) || !is_valid_arm9_aligned_ptr(mgr)) {
        return false;
    }

    int32_t party_count = 0;
    if (!ram_read_i32(ram, mgr + kIe1CharMgrPartyCountOffset, party_count) || party_count <= 0) {
        return false;
    }

    uint32_t leader_handle = 0;
    if (!ram_read_u32(ram, mgr + kIe1CharMgrPartyHandlesOffset, leader_handle) || leader_handle == 0) {
        return false;
    }

    for (uint32_t slot = 0; slot < kIe1CharMgrMaxSlots; ++slot) {
        const uint32_t slot_offset = kIe1CharMgrEntitiesOffset + slot * kIe1CharEntityStride;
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
        resolve_ie1_player_entity(ram, addrs.char_mgr_ptr_addr, entity_addr);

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
                if (depth0 != 0u || depth1 != 0u || sub_id != addrs.field_hud_scene_id) {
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

// --- OnlineSessionController -----------------------------------------------------

OnlineSessionController::OnlineSessionController() noexcept = default;

OnlineSessionController::~OnlineSessionController() {
    stop();
}

void OnlineSessionController::reset_session_state() noexcept {
    active_ = false;
    welcomed_ = false;
    chat_restricted_by_age_ = false;
    overworld_reader_ = nullptr;
    tracker_.clear();
    throttle_.reset();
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
    notice_expires_ms_ = 0;
    scratch_msgs_.clear();
}

void OnlineSessionController::set_notice(std::string text, uint64_t now_ms) {
    if (notice_ttl_ms_ == 0) {
        notice_text_.clear();
        notice_expires_ms_ = 0;
        return;
    }
    std::string clean = sanitize_hud_text(text, kMaxHudNoticeChars);
    if (clean.empty()) return;
    notice_text_ = std::move(clean);
    notice_expires_ms_ = saturating_add_u64(now_ms, notice_ttl_ms_);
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
    if (!is_ie1_online_cartridge(game_code_or_id, cart)) {
        NTR_LOG("[online] online session is restricted to European IE1 cartridges\n");
        return false;
    }

    OnlineConfig cfg;
    if (!load_online_config_from_env(cfg)) {
        return false;
    }
    return start(game_code_or_id, std::move(cfg), std::move(options));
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
    if (!is_ie1_online_cartridge(game_code_or_id, cart)) {
        config.clear_secret();
        NTR_LOG("[online] online session is restricted to European IE1 cartridges\n");
        return false;
    }

    reset_session_state();
    cartridge_ = cart;
    addresses_ = options.addresses_override.value_or(ie1_overworld_addresses(cart));
    overworld_reader_ = std::move(options.overworld_reader);
    tracker_ = RemotePlayerTracker(
        std::max<size_t>(1, options.max_tracked_players),
        std::max<uint64_t>(1000, options.stale_player_timeout_ms),
        std::clamp<uint64_t>(options.interp_window_ms, 50, 250));
    throttle_ = MoveThrottle(options.throttle);
    notice_ttl_ms_ = options.notice_ttl_ms;
    max_messages_per_tick_ = std::max<size_t>(1, options.max_messages_per_tick);

    if (!bridge_.start(std::move(config), std::move(options.bridge_options))) {
        reset_session_state();
        return false;
    }

    active_ = true;
    NTR_LOG("[online] IE1 session started (%s)\n", cartridge_code(cartridge_));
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

    report.players_evicted = tracker_.tick(now_ms);

    if (bridge_.state() == OnlineState::Connected && welcomed_) {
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
        welcomed_ = true;
        local_character_id_ = w->character_id;
        local_name_ = w->name;
        current_map_id_ = w->map_id;
        current_channel_id_ = w->channel_id;
        online_players_ = w->online_players;
        max_players_ = w->max_players;
        chat_restricted_by_age_ = w->chat_restricted_by_age;
        queue_position_ = 0;
        queue_len_ = 0;
        estimated_wait_secs_ = 0;
        tracker_.apply_server_message(msg, now_ms);
        set_notice("Connected as " + w->name + " (Ch " + std::to_string(w->channel_id) + ")", now_ms);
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
        return;
    }

    if (const auto* room = std::get_if<ServerRoomJoined>(&msg)) {
        set_notice("Room " + room->code + " joined", now_ms);
        return;
    }

    if (const auto* match = std::get_if<ServerMatchFound>(&msg)) {
        set_notice("Match vs " + match->opponent.name + " (" + match->room_code + ")", now_ms);
        return;
    }

    if (const auto* invite = std::get_if<ServerPartyInvited>(&msg)) {
        set_notice("Party invite from " + invite->from_name, now_ms);
        return;
    }

    if (std::holds_alternative<ServerTradeCompleted>(msg)) {
        set_notice("Trade completed", now_ms);
        return;
    }

    if (const auto* cancelled = std::get_if<ServerTradeCancelled>(&msg)) {
        if (cancelled->reason.empty()) {
            set_notice("Trade cancelled", now_ms);
        } else {
            set_notice("Trade cancelled: " + cancelled->reason, now_ms);
        }
        return;
    }

    if (const auto* srv_notice = std::get_if<ServerError>(&msg)) {
        if (!srv_notice->message.empty()) {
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
    hud.rtt_ms = bridge_.stats().last_rtt_ms;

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
            if (hud.rtt_ms >= 0) {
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

}  // namespace ntr::online
