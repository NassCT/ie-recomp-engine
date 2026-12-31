// IE1 online overworld state reader, throttled movement publisher, and session controller
// (Roadmap 5.2, Decisions 0007 and 0012).
//
// Strictly dormant in Solo mode: when NTR_ONLINE_SERVER or NTR_ONLINE_TICKET is unset or empty,
// OnlineSessionController performs zero heap allocations, starts zero threads, opens zero
// sockets, reads zero guest RAM, and draws zero HUD overlays.
//
// Scoped strictly to European Inazuma Eleven 1 cartridges (YEEF French, YEEP English, YEEI
// Italian). IE2 cartridges and Japanese IE1 (YEEJ) are refused cleanly.
//
// Pure C++20 logic with no SDL or ImGui dependencies: wired into runtime/src/host.cpp and
// tested standalone by tools/tests/cpp/ie1_online_hooks_test.cpp.
#pragma once

#include <ntr/online_bridge.h>
#include <ntr/quick_match_probe.h>

#include <cstddef>
#include <cstdint>
#include <functional>
#include <future>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace ntr::online {

// --- Overworld hook constants ----------------------------------------------------

inline constexpr uint32_t kArm9MainRamBase = 0x02000000u;
inline constexpr uint32_t kArm9MainRamSize = 4u << 20;  // 4 MiB main RAM
inline constexpr uint32_t kArm9MainRamEnd = kArm9MainRamBase + kArm9MainRamSize;

inline constexpr uint64_t kMoveMinIntervalMs = 100;  // 10 Hz max steady-state move rate
inline constexpr float kMovePosDeadband = 0.05f;     // World-unit jitter deadband
// A player standing still sends its position again this often, so other clients (which drop a
// player after kDefaultStalePlayerTimeoutMs = 10 s without news) keep drawing it.
inline constexpr uint64_t kMoveKeepAliveMs = 4000;
inline constexpr size_t kMaxHudNoticeChars = 72;     // Single-line SDL debug text cap
inline constexpr uint64_t kDefaultNoticeTtlMs = 5000;
inline constexpr size_t kMaxChatLineChars = 300;      // The server's limit for one message
inline constexpr size_t kMaxChatNameChars = 24;
inline constexpr size_t kMaxChatLogLines = 60;        // Lines kept for the chat log, per kind of channel
inline constexpr size_t kMaxFriendEntries = 200;
inline constexpr size_t kMaxFriendOnlineNotices = 8;  // "X is online" lines waiting for the host
inline constexpr size_t kDefaultMaxMessagesPerTick = 64;

// Monotonic wall-clock time in milliseconds (std::chrono::steady_clock).
uint64_t steady_clock_ms() noexcept;

// --- Cartridge scope validation --------------------------------------------------

// Resolves European IE1 game codes ("YEEF", "YEEP", "YEEI", "YEES") or build IDs ("ie1", "ie1en",
// "ie1it", "ie1es") to a Cartridge enum. Returns false for IE2 ("BEEF", "BEBF", "BEEP", "BEBP",
// "BEEI", "BEBI", "BEES", "BEBS", "ie2fr", "ie2en", "ie2it", "ie2es"), Japanese IE1 ("YEEJ",
// "ie1jp"), or any unknown identifier.
bool is_ie1_online_cartridge(std::string_view game_code_or_id, Cartridge& out) noexcept;

// --- Version-aware IE1 ARM9 RAM address table ------------------------------------

// Verified BSS/overlay addresses come from docs/modding/IE1-SAVE.md, runtime/src/game_ie1*.h,
// live RAM probing on YEEF, and cross-ROM ARM9/ov000 disassembly across YEEF/YEEP/YEEI/YEES:
//   - YEEF (ie1,   French):  BSS shift  0x000
//   - YEEP (ie1en, English): BSS shift -0x560
//   - YEEI (ie1it, Italian): BSS shift -0x200
//   - YEES (ie1es, Spanish): BSS shift -0x120
//
// Struct offsets inside CharacterManager, FieldEntity, EventScriptManager, and SceneManager are
// byte-identical across all four European cartridges (YEEF, YEEP, YEEI, YEES).
inline constexpr uint32_t kIe1CharMgrPartyHandlesOffset = 0x18u;
inline constexpr uint32_t kIe1CharMgrPartyCountOffset = 0x28u;
inline constexpr uint32_t kIe1CharMgrEntitiesOffset = 0x30u;
inline constexpr uint32_t kIe1CharEntityStride = 0xD4u;
inline constexpr uint32_t kIe1CharMgrMaxSlots = 24u;

inline constexpr uint32_t kIe1EntityHandleOffset = 0x5Cu;
inline constexpr uint32_t kIe1EntityAnimIdOffset = 0x60u;
inline constexpr uint32_t kIe1EntityFacingOffset = 0x64u;
inline constexpr uint32_t kIe1EntityYawOffset = 0x6Au;
inline constexpr uint32_t kIe1EntityPosXOffset = 0x84u;
inline constexpr uint32_t kIe1EntityPosYOffset = 0x88u;
inline constexpr uint32_t kIe1EntityPosZOffset = 0x8Cu;
inline constexpr uint32_t kIe1EntitySpeedOffset = 0xA0u;

inline constexpr uint32_t kIe1AnimIdIdle = 0xC350u;
inline constexpr uint32_t kIe1AnimIdMove = 0xC351u;
inline constexpr int32_t kIe1RunSpeedThreshold = 0x180;  // walk = 0x140, run = 0x1E0 (fx32)

inline constexpr uint32_t kIe1SceneMgrDepth0Offset = 0x18u;
inline constexpr uint32_t kIe1SceneMgrDepth1Offset = 0x1Cu;
inline constexpr uint32_t kIe1SceneMgrSubSceneIdOffset = 0x30u;
inline constexpr uint32_t kIe1FieldHudSceneId = 0x83u;

// NitroSystem G3D global state (NNS_G3dGlb) read by NNS_G3dWorldPosToScrPos (0x0202BAFC, the same
// code on YEEF/YEEP/YEEI/YEES; Sprite3D_IsOnScreen projects characters with it). Offsets inside
// the struct: the projection matrix (MtxFx44), the camera matrix (MtxFx43) and the packed
// viewport (x1 | y1 << 8 | x2 << 16 | y2 << 24). See docs/online/IE1-REMOTE-PLAYERS.md.
inline constexpr uint32_t kIe1G3dGlbProjOffset = 0x08u;
inline constexpr uint32_t kIe1G3dGlbCameraOffset = 0x4Cu;
inline constexpr uint32_t kIe1G3dGlbViewportOffset = 0xA0u;

struct Ie1OverworldAddresses {
    Cartridge cartridge = Cartridge::Ie1Fr;
    int32_t bss_shift = 0;

    // Verified overlay slots (runtime/src/game_ie1*.h).
    uint32_t presence_overlay_area = 0;  // Main overlay area (0 = story/overworld, 3 = title)
    uint32_t movie_overlay_area = 0;     // Cutscene Mobiclip overlay area (88 = movie)
    int story_overlay_id = 0;
    int title_overlay_id = 3;
    int movie_overlay_id = 88;

    // Verified save-mirror BSS addresses (docs/modding/IE1-SAVE.md, save 0xC0 -> RAM base).
    uint32_t save_ram_base = 0;     // Save offset 0x0C0 (inventory start)
    uint32_t player_name_addr = 0;  // Save offset 0x4C0 (Shift-JIS, 16 bytes)
    uint32_t area_id_addr = 0;      // Save offset 0x4EC (u8 area ID)
    uint32_t chapter_addr = 0;      // Save offset 0x50A (u8 story chapter)

    // Live-verified overworld BSS addresses & pointer roots (docs/online/IE1-HOOKS.md).
    uint32_t place_map_str_addr = 0;  // FieldPlace + 0x588: ASCII map ID e.g. "mr01b04" (16 bytes)
    uint32_t char_mgr_ptr_addr = 0;   // Static pointer -> heap CharacterManager* (player pos/dir/anim)
    uint32_t event_running_addr = 0;  // EventScriptManager + 0x6A64 (u32, non-zero with state)
    uint32_t event_state_addr = 0;    // EventScriptManager + 0x6A78 (u32, non-zero with running)
    uint32_t scene_mgr_ptr_addr = 0;  // g_app + 0x30: static pointer -> heap SceneManager* (menus)
    uint32_t field_hud_scene_id = kIe1FieldHudSceneId;
    // A second scene ID of the free overworld (IE2: the field's other scene, 0x82, is sometimes
    // the one at +0x30 after a save is loaded); IE1's by default, i.e. none.
    uint32_t field_alt_scene_id = kIe1FieldHudSceneId;
    uint32_t g3d_glb_addr = 0;        // NNS_G3dGlb: camera/projection/viewport (remote players)

    // CharacterManager header layout: IE1's by default; IE2 moved it by 0x10
    // (docs/online/IE2-HOOKS.md). The FieldEntity layout is the same in both games.
    uint32_t char_mgr_party_handles_offset = kIe1CharMgrPartyHandlesOffset;
    uint32_t char_mgr_party_count_offset = kIe1CharMgrPartyCountOffset;
    uint32_t char_mgr_entities_offset = kIe1CharMgrEntitiesOffset;

    // Optional flat-address overrides (0 by default; when set, override the pointer chain).
    uint32_t player_pos_x_addr = 0;   // Signed 32-bit fixed-point (20.12 fx32) X coordinate
    uint32_t player_pos_y_addr = 0;   // Signed 32-bit fixed-point (20.12 fx32) Y coordinate
    uint32_t player_pos_z_addr = 0;   // Signed 32-bit fixed-point (20.12 fx32) Z coordinate
    uint32_t player_facing_addr = 0;  // u8 facing direction (0..7)
    uint32_t player_anim_addr = 0;    // u8 animation state (0=idle, 1=walk, 2=run)
    uint32_t player_busy_addr = 0;    // u8 busy/menu/dialogue flag (non-zero = busy)
    float coord_scale = 1.0f / 4096.0f;

    bool has_direct_coord_addresses() const noexcept {
        return player_pos_x_addr != 0 && player_pos_y_addr != 0 && player_pos_z_addr != 0;
    }

    bool has_coord_addresses() const noexcept {
        return char_mgr_ptr_addr != 0 || has_direct_coord_addresses();
    }
};

// Returns the verified address table for a supported European IE1 cartridge.
Ie1OverworldAddresses ie1_overworld_addresses(Cartridge cartridge) noexcept;

// --- Bounds-checked ARM9 main RAM view -------------------------------------------

struct Arm9RamView {
    const uint8_t* main_ram = nullptr;
    size_t main_ram_size = 0;
    int active_main_overlay = -1;
    int active_movie_overlay = -1;
};

bool ram_read_u8(const Arm9RamView& ram, uint32_t addr, uint8_t& out) noexcept;
bool ram_read_u16(const Arm9RamView& ram, uint32_t addr, uint16_t& out) noexcept;
bool ram_read_u32(const Arm9RamView& ram, uint32_t addr, uint32_t& out) noexcept;
bool ram_read_i32(const Arm9RamView& ram, uint32_t addr, int32_t& out) noexcept;
bool ram_read_ascii(const Arm9RamView& ram, uint32_t addr, size_t max_len, std::string& out);

// Resolves the live player (party slot 0) FieldEntity ARM9 address from CharacterManager* using
// the game's own lookup (party_count > 0, leader_handle = *(mgr+0x18), matching *(slot+0x5C)
// across 24 slots at mgr + 0x30 with stride 0xD4). Performs full ARM9 bounds and alignment checks.
bool resolve_ie1_player_entity(const Arm9RamView& ram,
                               uint32_t char_mgr_ptr_addr,
                               uint32_t& out_entity_addr) noexcept;
// The same with the CharacterManager layout of addrs (IE1 or IE2).
bool resolve_ie1_player_entity(const Arm9RamView& ram,
                               const Ie1OverworldAddresses& addrs,
                               uint32_t& out_entity_addr) noexcept;

// --- Overworld state snapshot & reader -------------------------------------------

struct Ie1OverworldSnapshot {
    bool in_overworld = false;     // True when actively exploring the overworld
    bool has_coordinates = false;  // True when x/y/z came from verified/configured coordinates
    uint32_t map_id = 0;           // Protocol map ID in 1..kMaxMapId (0 = unknown/inactive)
    uint8_t area_id = 0;           // Verified IE1 RAM area byte (save offset 0x4EC)
    uint8_t chapter = 0;           // Verified IE1 RAM chapter byte (save offset 0x50A)
    float x = 0.0f;
    float y = 0.0f;
    float z = 0.0f;
    uint8_t dir = 0;               // 8-way compass: 0=N, 1=NE, 2=E, 3=SE, 4=S, 5=SW, 6=W, 7=NW
    uint16_t yaw_raw = 0;          // 16-bit yaw (0x0000=E, 0x4000=S, 0x8000=W, 0xC000=N)
    uint8_t anim = 0;              // 0=idle, 1=walk, 2=run
    bool busy = false;             // True during events, cutscenes, dialogues, menus, subscreens
    std::string map_code;          // Verified ASCII map string e.g. "mr01b04"
};

// Maps an optional ASCII map code (e.g. "mr01b04") or fallback u8 area ID into a stable
// protocol map_id in [0, kMaxMapId], identical across YEEF/YEEP/YEEI cartridges.
uint32_t map_code_to_id(std::string_view map_code, uint8_t fallback_area_id) noexcept;

// Reads the current IE1 overworld state safely through bounds-checked ARM9 RAM reads.
// Returns true iff out.in_overworld is true.
bool read_ie1_overworld_from_ram(const Arm9RamView& ram,
                                 const Ie1OverworldAddresses& addrs,
                                 Ie1OverworldSnapshot& out);

// Optional override callback for supplying overworld snapshots (unit tests, integration
// tests, or live runtime hooks once coordinate pointers are probed).
using Ie1OverworldReader = std::function<bool(Ie1OverworldSnapshot& out)>;

// --- Remote players on the 3D screen (docs/online/IE1-REMOTE-PLAYERS.md) ----------

// A world point (world units, as Ie1OverworldSnapshot and RemotePlayerState) projected with the
// game's own camera, the same math as NNS_G3dWorldPosToScrPos. x/y are DS 3D-screen pixels
// (0..256 x 0..192 inside the viewport; outside it in the widescreen side columns or off
// screen). w is the clip-space depth (> 0 in front of the camera).
struct Ie1ScreenPoint {
    float x = 0.0f;
    float y = 0.0f;
    float w = 0.0f;
};

bool project_ie1_world_point(const Arm9RamView& ram,
                             uint32_t g3d_glb_addr,
                             float x, float y, float z,
                             Ie1ScreenPoint& out) noexcept;

// Height of a field character, feet to top of the head, in world units (measured on Mark, YEEF).
inline constexpr float kIe1CharacterHeight = 1.9f;

// One remote player to draw over the 3D screen: feet and head in DS 3D-screen pixels.
struct Ie1RemoteMarker {
    float foot_x = 0.0f;
    float foot_y = 0.0f;
    float head_y = 0.0f;
    float depth = 0.0f;        // Clip-space w: larger is farther (markers are sorted far to near)
    float facing_dx = 0.0f;    // Facing direction on screen (unit vector, 0 when unknown)
    float facing_dy = 0.0f;
    uint8_t anim = 0;          // 0 idle, 1 walk, 2 run
    bool busy = false;
    std::string character_id;  // whose card a click on the player opens
    std::string name;          // as the chat shows it (sanitize_chat_text)
    float world_x = 0.0f, world_y = 0.0f, world_z = 0.0f;  // feet, world units
};

// Projects every remote player on the local map. `margin` is the widescreen side column width
// (DS pixels) of the 3D screen: players beyond the 4:3 edge stay visible inside it.
size_t layout_ie1_remote_markers(const Arm9RamView& ram,
                                 uint32_t g3d_glb_addr,
                                 const std::vector<RemotePlayerState>& players,
                                 int margin,
                                 std::vector<Ie1RemoteMarker>& out);

// A fake remote player walking in a circle around the local one (NTR_ONLINE_GHOST_TEST).
RemotePlayerState ie1_ghost_test_player(const Ie1OverworldSnapshot& local, uint64_t now_ms,
                                        float radius = 3.0f, uint64_t period_ms = 8000);

// NTR_ONLINE_GHOST_TEST=npc: one fake remote player on every character of CharacterManager that is
// not in the local party, at the character's own position (a marker must cover each of them:
// the check that the projection matches the game's picture).
size_t ie1_ghost_test_npcs(const Arm9RamView& ram, const Ie1OverworldAddresses& addrs,
                           const Ie1OverworldSnapshot& local, std::vector<RemotePlayerState>& out);

// --- Remote players drawn as the game's own sprite (gpu3d swap hook) -------------

// The clip-space coordinates (x, y, z, w; world units, the 20.12 values / 4096) of a world point
// through the game's camera and projection (NNS_G3dGlb). `toward_camera` moves the point that many
// world units toward the camera in view space first (a depth margin for occlusion tests).
bool ie1_world_to_clip(const Arm9RamView& ram, uint32_t g3d_glb_addr, float x, float y, float z,
                       double out[4], float toward_camera = 0.0f) noexcept;

// A polygon of the 3D frame being built, as the swap hook sees it (gpu3d_pending_polygon).
struct Ie1FramePolygon {
    float min_x = 0, max_x = 0, min_y = 0, max_y = 0;  // native pixels of the 4:3 frame
    float mean_w = 0;                                  // clip w (20.12)
    uint32_t teximage = 0, palette = 0, attr = 0;
};

// The polygons of the local leader's billboard: the sprite quads standing on the leader's feet
// (`foot`, projected with ie1 NNS_G3dGlb; `foot.w` in world units) and every other polygon with
// the same texture (its shadow). Indices into `polys`, in order; empty when the leader is not
// drawn this frame.
std::vector<size_t> select_ie1_leader_billboard(const std::vector<Ie1FramePolygon>& polys,
                                                const Ie1ScreenPoint& foot);

// One sprite frame of the leader: the host texture of each layer and the texture coordinates of
// each polygon of the billboard (sprite layers, then shadows, in the game's order).
struct Ie1SpriteLayer {
    uint32_t teximage = 0, palette = 0;  // as drawn (palette identifies the layer)
    uint16_t host_tex = 0;               // gpu3d_host_texture_capture slot
};
struct Ie1SpritePoly {
    uint8_t layer = 0;  // index into Ie1SpriteFrame::layers
    uint8_t count = 0;
    float u[10] = {}, v[10] = {};
};
struct Ie1SpriteFrame {
    uint64_t id = 0;  // the layers' content hashes, combined
    std::vector<Ie1SpriteLayer> layers;
    std::vector<Ie1SpritePoly> polys;
};

// The leader's frames seen so far, by facing (0..7) and animation (0 idle, 1 walk, 2 run), with
// the loop each animation plays, learned by watching it (the game keeps only the frame shown in
// texture VRAM). Remote players are drawn with the frame of their own facing and animation; until
// the local player has shown it once, the mirrored facing (east for west...) or the live frame.
class Ie1SpriteFrameCache {
public:
    // The frame the leader showed on one 3D frame (30 or 60 per second, any steady rate).
    void observe(uint8_t facing, uint8_t anim, const Ie1SpriteFrame& frame);
    // A break in the leader's animation (a map change, a menu): the run in progress is dropped.
    void interrupt() noexcept { cur_key_ = -1; }
    void clear();

    // The frame for `facing`/`anim` at `tick` (3D frames since any origin); `mirrored` when it is
    // the frame of the mirrored facing, to be flipped horizontally. Null when nothing fits.
    const Ie1SpriteFrame* frame_at(uint8_t facing, uint8_t anim, uint64_t tick, bool& mirrored) const;

    // The loop learned for a key (frame indices into frames(key) and their length in 3D frames).
    struct Step {
        uint16_t frame = 0;
        uint16_t length = 0;
    };
    const std::vector<Step>* loop(uint8_t facing, uint8_t anim) const;
    size_t frame_count(uint8_t facing, uint8_t anim) const;

    // Finds the shortest period of a sequence of runs (frame, length): the smallest p such that
    // the last 2p complete runs repeat with period p (frames equal, lengths within 1). 0 when none.
    static size_t find_period(const std::vector<Step>& runs);

private:
    static constexpr size_t kKeys = 8 * 3;
    static constexpr size_t kMaxFrames = 24;
    static constexpr size_t kMaxRuns = 48;
    struct Entry {
        std::vector<Ie1SpriteFrame> frames;
        std::vector<Step> runs;  // the current stretch; the last one is in progress
        std::vector<Step> loop;
    };
    static int key_of(uint8_t facing, uint8_t anim) noexcept;
    const Entry* entry(uint8_t facing, uint8_t anim) const;
    Entry entries_[kKeys];
    int cur_key_ = -1;
};

// Mirror image of a facing across the screen's vertical axis (east <-> west).
inline uint8_t ie1_mirror_facing(uint8_t facing) noexcept { return uint8_t((8u - (facing & 7u)) & 7u); }

// --- Throttled movement publisher ------------------------------------------------

struct MoveThrottleConfig {
    uint64_t min_interval_ms = kMoveMinIntervalMs;  // 100 ms -> 10 Hz cap
    float pos_deadband = kMovePosDeadband;          // Minimum movement delta in world units
    uint64_t keepalive_ms = kMoveKeepAliveMs;       // Same position sent again (0: never)
};

class MoveThrottle {
public:
    explicit MoveThrottle(MoveThrottleConfig config = {}) noexcept;

    void reset() noexcept;

    // Returns true when `snapshot` should trigger a ClientMove packet at `now_ms`:
    //   - First valid overworld snapshot since reset, OR
    //   - map_id changed (flushes immediately, bypassing min_interval_ms), OR
    //   - Elapsed time >= min_interval_ms AND position moved beyond pos_deadband or
    //     dir/anim/busy changed, OR
    //   - Elapsed time >= keepalive_ms (standing still: other clients keep the player).
    bool should_publish(const Ie1OverworldSnapshot& snapshot, uint64_t now_ms) const noexcept;
    void mark_published(const Ie1OverworldSnapshot& snapshot, uint64_t now_ms) noexcept;

    const MoveThrottleConfig& config() const noexcept { return config_; }
    bool has_published() const noexcept { return has_last_; }
    uint32_t last_map_id() const noexcept { return last_map_id_; }
    uint64_t last_sent_ms() const noexcept { return last_sent_ms_; }
    uint64_t published_count() const noexcept { return published_count_; }

private:
    MoveThrottleConfig config_;
    bool has_last_ = false;
    uint32_t last_map_id_ = 0;
    float last_x_ = 0.0f;
    float last_y_ = 0.0f;
    float last_z_ = 0.0f;
    uint8_t last_dir_ = 0;
    uint8_t last_anim_ = 0;
    bool last_busy_ = false;
    uint64_t last_sent_ms_ = 0;
    uint64_t published_count_ = 0;
};

// --- Chat moderation notices -------------------------------------------------------

// A chat message the server refused, or a mute: shown to the player as a translated card
// (host.cpp, ui::chat_notice), never as the server's English text.
enum class ChatModeration : uint8_t {
    None = 0,
    Blocked,            // `profanity_blocked`
    LinkBlocked,        // `links_not_allowed`: links and invitations to other apps
    Muted,              // `muted`: mute_remaining_secs says for how long when it is known
    RateLimited,        // `chat_rate_limited`
    RestrictedUnder16,  // `chat_restricted_under_16`
};

// How long a chat moderation card stays on screen.
inline constexpr uint64_t kChatModerationNoticeMs = 10000;

// The minutes of the server's automatic mute message ("Automatic mute for 15 minutes: ..."),
// or -1 when the text gives none (a moderator's mute, or "Your account is currently muted").
int parse_mute_minutes(std::string_view message) noexcept;

// Whole seconds from `unix_now_secs` to the end of a mute given as RFC 3339
// ("2026-12-21T10:15:00Z", fraction and +hh:mm offset allowed), rounded up and 0 once past;
// -1 when the text is not such a date.
int64_t mute_secs_until(std::string_view rfc3339, int64_t unix_now_secs) noexcept;

// The longest mute the card counts down (longer ones are shown as this; the server caps
// moderator mutes at 10 years).
inline constexpr uint64_t kMaxMuteSecs = 10ull * 366 * 24 * 3600;

// The ChatModeration of a gateway `error` code; None for the other codes.
ChatModeration chat_moderation_of(std::string_view code) noexcept;

// --- Sanitized HUD state ---------------------------------------------------------

// Converts untrusted UTF-8 server/chat text into single-line printable 7-bit ASCII safe for
// SDL_RenderDebugText: strips ANSI escape sequences and control characters, folds common
// Latin accents, collapses whitespace, and caps length to max_chars (with "..." ellipsis).
// `text` with each %s replaced by the next argument (nothing once they are used up).
std::string fill_notice(std::string_view text, const std::vector<std::string>& args);
std::string sanitize_hud_text(std::string_view input, size_t max_chars = kMaxHudNoticeChars);

// Chat text kept as Unicode for the online chat log (drawn with ImGui, which has the accents and
// the Japanese glyphs): valid UTF-8 only, ANSI escapes, control and invisible/bidi characters
// removed, whitespace collapsed to single spaces, capped to `max_chars` code points ("…" added).
std::string sanitize_chat_text(std::string_view input, size_t max_chars = kMaxChatLineChars);

// Bounds-checked ARM9 main RAM checkpoint hash helper for real-time PvP anti-desync.
// When ram_len == 0, hashes match metadata only and returns true. When ram_len > 0,
// validates [ram_addr, ram_addr + ram_len) strictly inside ARM9 main RAM before hashing.
bool compute_ie1_ram_match_hash(const Arm9RamView& ram,
                                uint32_t ram_addr,
                                size_t ram_len,
                                uint64_t rng_seed,
                                uint32_t tick,
                                MatchPhase phase,
                                uint8_t score_home,
                                uint8_t score_away,
                                uint64_t& out_hash) noexcept;

// One line of the online chat log (OnlineSessionController::chat_log). Text and name are
// sanitize_chat_text'ed; `tag` is chat_channel_tag's ("[L]", "[FR]", "[G]"...).
struct ChatLogLine {
    uint64_t seq = 0;          // Increases by one for each line added
    uint64_t at_ms = 0;        // Steady clock when it arrived
    ChatChannel channel = ChatChannelLocal{};
    std::string tag;
    std::string from_character_id;
    std::string from_name;
    std::string text;
    bool own = false;          // Sent by this player (the server routes it back to its sender)
};

// The chat's tabs (docs/online/IE1-SOCIAL.md): each kind of channel keeps its own last lines, so a
// busy world chat never pushes a private message out. System: the game's own lines.
enum class ChatKind : uint8_t { Local, Language, World, Private, Group, Club, System };
ChatKind chat_kind_of(const ChatLogLine& line) noexcept;

// A group invitation not answered yet.
struct PartyInvite {
    std::string party_id;
    std::string from_character_id;
    std::string from_name;
    uint64_t at_ms = 0;
};
inline constexpr size_t kMaxPartyInvites = 5;

// The player's group, from the server's party_updated events (no members: not in a group).
struct PartyState {
    std::string party_id;
    std::string leader_character_id;
    std::vector<PartyMember> members;
    bool active() const noexcept { return !party_id.empty(); }
};

// A friend's presence, from the server's friend_status_changed events.
struct FriendPresence {
    std::string character_id;
    std::string name;          // Known once seen on a map or in the chat; empty otherwise
    bool online = false;
    std::optional<uint32_t> map_id;
    std::optional<uint16_t> channel_id;
    uint64_t changed_ms = 0;
    std::string game;          // "ie1", "ie2"; empty when nothing told it
};

// A connected server is asked for an answer every few seconds: past this long without one, the
// badge says so instead of « online ».
inline constexpr uint64_t kSilentMs = 9000;

struct OnlineHudState {
    bool visible = false;               // Strictly false in Solo / Dormant mode
    OnlineState state = OnlineState::Dormant;
    uint16_t channel_id = 0;
    uint32_t map_id = 0;
    size_t visible_players = 0;
    size_t online_players = 0;
    size_t max_players = 0;
    size_t queue_position = 0;
    size_t queue_len = 0;
    uint64_t estimated_wait_secs = 0;
    int64_t rtt_ms = -1;
    bool silent = false;  // connected, but the server has not answered for kSilentMs
    bool in_match = false;
    bool match_spectating = false;
    bool match_opponent_disconnected = false;
    MatchPhase match_phase = MatchPhase::Warmup;
    uint8_t match_score_home = 0;
    uint8_t match_score_away = 0;
    uint8_t match_desync_warnings = 0;
    std::string status_line;            // Printable ASCII badge text
    std::string notice_line;            // Printable ASCII chat/server toast (empty if expired)
    bool notice_is_chat = false;        // notice_line is a chat message (shown in the chat log too)
    const char* notice_text = nullptr;  // The notice's English with a %s per argument, to translate; null: notice_line as is
    std::vector<std::string> notice_args;
    ChatModeration chat_moderation = ChatModeration::None;  // Card to show (None when expired)
    float chat_moderation_shown = 0.0f;  // 0..1, fades in and out
    int64_t mute_remaining_secs = -1;    // Known remaining mute time, -1 when unknown or over
    bool mute_permanent = false;         // The server said the mute has no end date
};

// --- Player preferences (docs/online/IE1-PREFERENCES.md) -------------------------
//
// Saved on the player's account (GET/PATCH /v1/online/preferences) and passed by the launcher
// at launch. The server applies its own (appear offline, who may send friend requests); these
// are the game's. The chat filter is always on and has no setting.
enum class OnlineChatDefault : uint8_t { Local, Language, Global };

struct OnlinePlayerPrefs {
    bool show_names = true;      // NTR_ONLINE_SHOW_NAMES: name tags above the other players
    bool chat_bubbles = true;    // NTR_ONLINE_CHAT_BUBBLES: chat lines shown over the game
    bool friend_notify = true;   // NTR_ONLINE_FRIEND_NOTIFY: a line when a friend comes online
    OnlineChatDefault chat_channel = OnlineChatDefault::Local;  // NTR_ONLINE_CHAT_CHANNEL
    bool operator==(const OnlinePlayerPrefs&) const = default;
};

// Reads the variables through `get` (name -> value or nullptr). Booleans: 1/0, true/false,
// on/off, yes/no; the channel: local, lang, global. Anything else keeps the default.
using OnlineEnvLookup = std::function<const char*(const char*)>;
OnlinePlayerPrefs parse_online_player_prefs(const OnlineEnvLookup& get);
OnlinePlayerPrefs load_online_player_prefs_from_env();

// --- OnlineSessionController -----------------------------------------------------

struct OnlineSessionOptions {
    OnlineBridgeOptions bridge_options;
    MoveThrottleConfig throttle;
    std::optional<Ie1OverworldAddresses> addresses_override;
    Ie1OverworldReader overworld_reader;
    size_t max_tracked_players = kDefaultMaxTrackedPlayers;
    uint64_t stale_player_timeout_ms = kDefaultStalePlayerTimeoutMs;
    uint64_t interp_window_ms = kDefaultInterpWindowMs;
    uint64_t notice_ttl_ms = kDefaultNoticeTtlMs;
    size_t max_messages_per_tick = kDefaultMaxMessagesPerTick;
};

struct OnlineTickReport {
    size_t messages_processed = 0;
    size_t players_evicted = 0;
    bool move_sent = false;
    bool map_changed = false;
};

// --- Reconnection without restarting the game (docs/online/IE1-RECONNECT.md) ------------------
//
// When the connection drops, the session asks the launcher for a new one-time ticket
// (fetch_launcher_ticket) and reconnects, with a growing wait between tries. This class only
// decides when (pure, unit-tested); OnlineSessionController does the work.
class OnlineReconnectPolicy {
public:
    static constexpr uint64_t kDelaysMs[] = {1000, 2000, 4000, 8000, 15000, 30000};
    static constexpr uint32_t kMaxAttempts = 24;  // about 10 minutes of tries, then the player is told

    // The connection is up and welcomed: the next drop starts from the shortest wait.
    void on_connected() noexcept;
    // The server ended the session for good (replaced by another session, banned, protocol)
    // or the launcher refused a ticket: no more tries.
    void stop_for_good() noexcept { stopped_ = true; }
    // The connection is down at now_ms: true when a try is due (the first one at once... after
    // the first wait).
    bool due(uint64_t now_ms) noexcept;
    // A try starts now: the next one waits longer.
    void tried(uint64_t now_ms) noexcept;
    bool gave_up() const noexcept { return stopped_ || attempts_ >= kMaxAttempts; }
    uint32_t attempts() const noexcept { return attempts_; }
    uint64_t next_at_ms() const noexcept { return next_at_ms_; }
    void reset() noexcept { *this = OnlineReconnectPolicy{}; }

    // Server error codes that end a session for good.
    static bool is_final_error(std::string_view code) noexcept;

private:
    uint32_t attempts_ = 0;
    uint64_t next_at_ms_ = 0;  // 0: the drop was not seen yet
    bool stopped_ = false;
};

class OnlineSessionController {
public:
    // Strictly dormant when default-constructed: zero heap allocations, zero threads, zero
    // sockets, zero RAM polling.
    OnlineSessionController() noexcept;
    ~OnlineSessionController();

    OnlineSessionController(const OnlineSessionController&) = delete;
    OnlineSessionController& operator=(const OnlineSessionController&) = delete;

    // Checks NTR_ONLINE_SERVER + NTR_ONLINE_TICKET first. Returns false immediately with zero
    // allocations and zero logs when unset (Solo mode). When set, enforces European IE1
    // cartridge scope before starting OnlineBridge.
    bool start_from_env(std::string_view game_code_or_id, OnlineSessionOptions options = {});

    // Explicit start with caller-supplied OnlineConfig (for tests or programmatic launch).
    // Enforces European IE1 cartridge scope and zeroes credentials on rejection.
    bool start(std::string_view game_code_or_id,
               OnlineConfig config,
               OnlineSessionOptions options = {});

    // Reconnects the WebSocket transport using a fresh ticket while preserving active
    // real-time PvP match state and unacknowledged frames for seamless MatchReconnect.
    bool reconnect_session(OnlineConfig config, OnlineBridgeOptions bridge_options = {});

    // Cleanly disconnects OnlineBridge, resets session state, and returns to Dormant.
    // Safe and zero-cost to call repeatedly or in Solo mode.
    void stop();

    // Lock-free / single-branch activity check safe to call every game frame.
    bool is_active() const noexcept { return active_; }
    OnlineState state() const noexcept {
        return active_ ? bridge_.state() : OnlineState::Dormant;
    }
    bool is_welcomed() const noexcept { return welcomed_; }
    // The server is a test one: the developer inputs stay on (`dev_tools` of `welcome`).
    bool dev_tools() const noexcept { return dev_tools_; }
    // It carries a match between two players (`player_match` of `welcome`).
    bool player_match() const noexcept { return player_match_; }
    // The code of the error that ended the session for good, empty when none did.
    const std::string& final_error() const noexcept { return final_error_; }
    // The connection is lost and nothing brings it back: no more tries, or the server ended the session for good.
    bool connection_over() const noexcept;

    // Per-frame pump: drains bounded inbound messages, updates RemotePlayerTracker + HUD state,
    // reads IE1 overworld state, and publishes throttled ClientMove frames when connected.
    // Immediate no-op in Solo mode.
    OnlineTickReport tick(const Arm9RamView& ram, uint64_t now_ms);
    OnlineTickReport tick(uint64_t now_ms);

    // Applies a single decoded ServerMessage directly (also exposed for deterministic unit tests).
    void apply_server_message(const ServerMessage& msg, uint64_t now_ms);

    // Builds the current sanitized HUD snapshot. Strictly returns visible=false in Solo mode.
    OnlineHudState hud_state(uint64_t now_ms) const;

    // Convenience outbound helpers (no-op returning false when inactive).
    bool send_chat(ChatChannel channel, std::string text);
    bool send_ping(uint64_t seq);
    bool switch_channel(uint16_t channel_id);
    // The online state protocol (ntr/online_state.h): each `welcome` (with or without « state »)
    // and `state_*` message since the last call, as JSON; and a message to send.
    std::vector<std::string> take_state_messages();
    bool send_state(std::string json);
    // What the other player of the match (or the room) relayed since the last call, decoded, and a
    // relay to send (at most kMaxRoomRelayB64 once encoded). versus_online.h.
    std::vector<std::vector<uint8_t>> take_relays();
    bool send_relay(const std::vector<uint8_t>& payload);
    bool leave_room();

    // Real-time PvP match helpers (Roadmap 5.3; strict no-op returning false in Solo mode).
    bool join_matchmaking(MatchMode mode);
    // Explicit NTR_VERSUS=quick loopback/developer test only; never auto-queues normal players.
    void quick_match_test_tick(bool team_and_world_ready, uint64_t now_ms);
    bool leave_matchmaking();
    bool challenge_player(std::string target_character_id);
    bool respond_match_challenge(std::string challenge_id, bool accept, std::optional<std::string> reason = std::nullopt);
    bool send_match_frame(uint32_t tick,
                          uint32_t input_bits,
                          uint16_t stylus_x,
                          uint16_t stylus_y,
                          MatchActionKind action_kind = MatchActionKind::Input,
                          const Arm9RamView* ram = nullptr,
                          uint32_t ram_addr = 0,
                          size_t ram_len = 0,
                          std::optional<uint64_t> state_hash_override = std::nullopt);
    bool send_match_goal(uint32_t tick, MatchSide scorer_side);
    bool send_match_phase(uint32_t tick, MatchPhase next_phase);
    bool spectate_match(std::string match_id);
    bool leave_spectate();
    bool reconnect_match(std::string match_id = {});
    // `shootout`: its goals (mine, theirs) when the match went to one.
    bool submit_match_result(uint8_t my_score, uint8_t opponent_score, bool forfeited = false,
                             std::optional<std::pair<uint8_t, uint8_t>> shootout = std::nullopt);

    RealtimeMatchState match_state() const;
    std::optional<PendingMatchChallenge> pending_match_challenge() const;
    // The challenge of another player goes away without an answer (its time is over).
    void forget_match_challenge(const std::string& challenge_id);
    // Why the last challenge_player will not become a match, once: "" refused, else the server's
    // reason or error code ("left", "other_version", "player_busy", "player_offline"...).
    std::optional<std::string> take_challenge_refusal();
    bool poll_relayed_match_frame(RelayedMatchFrame& out);
    size_t drain_relayed_match_frames(std::vector<RelayedMatchFrame>& out, size_t max_count = 64);
    const MatchSessionClient& match_client() const noexcept { return match_client_; }

    Cartridge cartridge() const noexcept { return cartridge_; }
    bool chat_restricted_by_age() const noexcept { return chat_restricted_by_age_; }
    const Ie1OverworldAddresses& addresses() const noexcept { return addresses_; }
    const RemotePlayerTracker& tracker() const noexcept { return tracker_; }
    const MoveThrottle& throttle() const noexcept { return throttle_; }
    const Ie1OverworldSnapshot& last_snapshot() const noexcept { return last_snapshot_; }
    uint16_t channel_id() const noexcept { return current_channel_id_; }
    uint32_t map_id() const noexcept { return current_map_id_; }
    size_t queue_position() const noexcept { return queue_position_; }
    size_t queue_len() const noexcept { return queue_len_; }
    uint64_t estimated_wait_secs() const noexcept { return estimated_wait_secs_; }
    OnlineStats bridge_stats() const noexcept { return bridge_.stats(); }
    const std::string& local_name() const noexcept { return local_name_; }
    const std::string& local_character_id() const noexcept { return local_character_id_; }
    // The player's own avatar from `welcome` (none when the server sent none).
    const Ie1Avatar& local_avatar() const noexcept { return local_avatar_; }
    // The player's own look from `welcome` (a character ID of the game), 0 before.
    uint16_t local_look() const noexcept { return local_look_; }
    size_t online_players() const noexcept { return online_players_; }

    // The chat log: the last kMaxChatLogLines messages, oldest first.
    const std::vector<ChatLogLine>& chat_log() const noexcept { return chat_log_; }
    // The friends the server told about (online first, then by name); at most kMaxFriendEntries.
    std::vector<FriendPresence> friends() const;
    // The group (server party_* messages; docs/online/IE1-SOCIAL.md).
    const PartyState& party() const noexcept { return party_; }
    const std::vector<PartyInvite>& party_invites() const noexcept { return party_invites_; }
    bool invite_to_party(std::string character_id);
    bool respond_party_invite(const std::string& party_id, bool accept);
    bool leave_party();
    bool kick_from_party(std::string character_id);  // the leader only
    // Appends a line written by the host (no channel tag, no sender): "Game saved"...
    void add_system_chat_line(std::string text, uint64_t now_ms);

    // The player's preferences (start_from_env reads them from the launcher's variables).
    const OnlinePlayerPrefs& player_prefs() const noexcept { return prefs_; }
    void set_player_prefs(const OnlinePlayerPrefs& prefs) noexcept { prefs_ = prefs; }
    // The names of the friends who came online since the last call (empty name: not known),
    // when friend_notify is on; the host writes the translated line.
    std::vector<std::string> take_friend_online_notices();

private:
    void set_notice(std::string text, uint64_t now_ms);
    // `text`: English, marked with L() for the catalogues, with one %s per argument. It must outlive the notice.
    void set_notice_text(const char* text, std::vector<std::string> args, uint64_t now_ms);
    void reset_session_state() noexcept;

    bool active_ = false;
    bool welcomed_ = false;
    bool dev_tools_ = false;
    bool player_match_ = false;
    std::string final_error_;
    bool chat_restricted_by_age_ = false;

    Cartridge cartridge_ = Cartridge::Ie1Fr;
    Ie1OverworldAddresses addresses_;
    Ie1OverworldReader overworld_reader_;

    OnlineBridge bridge_;
    RemotePlayerTracker tracker_;
    MoveThrottle throttle_;
    MatchSessionClient match_client_;
    QuickMatchProbe quick_match_probe_;
    void refuse_challenge(std::string reason);
    bool challenge_sent_ = false;  // an answer is due
    std::string challenged_id_;
    std::optional<std::string> challenge_refusal_;
    Ie1OverworldSnapshot last_snapshot_;

    std::string local_character_id_;
    std::string local_name_;
    Ie1Avatar local_avatar_;
    uint16_t local_look_ = 0;
    uint32_t current_map_id_ = 0;
    uint16_t current_channel_id_ = 0;
    size_t online_players_ = 0;
    size_t max_players_ = 0;
    size_t queue_position_ = 0;
    size_t queue_len_ = 0;
    uint64_t estimated_wait_secs_ = 0;

    uint64_t notice_ttl_ms_ = kDefaultNoticeTtlMs;
    size_t max_messages_per_tick_ = kDefaultMaxMessagesPerTick;
    std::string notice_text_;
    const char* notice_key_ = nullptr;  // set_notice_text's
    std::vector<std::string> notice_args_;
    uint64_t notice_expires_ms_ = 0;

    ChatModeration moderation_ = ChatModeration::None;
    uint64_t moderation_since_ms_ = 0;
    uint64_t mute_until_ms_ = 0;  // End of the last mute whose length the server told
    bool mute_permanent_ = false; // The last mute the server told has no end date

    std::vector<ServerMessage> scratch_msgs_;
    std::vector<std::string> state_msgs_;
    std::vector<std::vector<uint8_t>> relays_;

    void add_chat_line(ChatLogLine line);
    std::vector<ChatLogLine> chat_log_;
    uint64_t chat_seq_ = 0;
    bool notice_is_chat_ = false;
    std::vector<FriendPresence> friends_;
    OnlinePlayerPrefs prefs_;
    std::vector<std::string> friend_online_notices_;
    PartyState party_;
    std::vector<PartyInvite> party_invites_;

    // Reconnection (NTR_ONLINE_TICKET_URL / NTR_ONLINE_TICKET_KEY from the launcher).
    void tick_reconnect(uint64_t now_ms);
    OnlineReconnectPolicy reconnect_;
    std::string server_url_;  // as started, to reconnect to
    std::string ticket_url_;
    std::string ticket_key_;  // secret: zeroed on stop
    OnlineBridgeOptions bridge_options_;
    std::shared_ptr<std::future<std::pair<TicketFetchResult, std::string>>> ticket_fetch_;
    bool told_disconnected_ = false;

public:
    // The reconnection state, for the HUD and tests.
    const OnlineReconnectPolicy& reconnect_policy() const noexcept { return reconnect_; }
    // Where to ask for fresh tickets (start_from_env reads the launcher's variables).
    void set_ticket_source(std::string url, std::string key);
};

// --- Fair play while online (Roadmap 5.2) -----------------------------------------
//
// The server has the last word, so an online session is played at the speed of everyone
// else: while OnlineSessionController::is_active(), the host (host.cpp) turns off fast
// forward, rewind, savestates (shortcuts, pause menu, NTR_STATE_*), auto A, NTR_POKE and the
// pause menu's Restart. Solo mode is untouched. FairPlayNotices only decides when the player
// is told (a translated card, drawn by the host); it never touches the game.

enum class FairPlayLock : uint8_t { FastForward, Rewind, Savestates, AutoA, Restart, Count };

inline constexpr uint64_t kFairPlayNoticeMs = 4000;  // How long the card stays on screen
inline constexpr uint64_t kFairPlayRepeatMs = 10000; // The same lock is told again at most this often
inline constexpr uint64_t kFairPlayFadeMs = 300;     // Slide in / out

class FairPlayNotices {
public:
    // A blocked attempt at `lock`. Returns true when the card is shown for it now: the first
    // time, then again only kFairPlayRepeatMs after it was last shown (a held key or a
    // repeated press is told once).
    bool blocked(FairPlayLock lock, uint64_t now_ms) noexcept;
    // The lock of the card on screen, if any.
    std::optional<FairPlayLock> current(uint64_t now_ms) const noexcept;
    // How visible the card is: 0 (hidden) to 1, easing in and out.
    float shown(uint64_t now_ms) const noexcept;
    void reset() noexcept;

private:
    uint64_t last_ms_[static_cast<size_t>(FairPlayLock::Count)] = {};
    bool told_[static_cast<size_t>(FairPlayLock::Count)] = {};
    FairPlayLock lock_ = FairPlayLock::FastForward;
    uint64_t since_ms_ = 0;
    bool showing_ = false;
};

// --- Automatic online save (Roadmap 5.2, docs/online/IE1-ONLINE-SAVE.md) ------------
//
// Online there is no savestate and no save to think about: the game's own save (NTR_SAVE) is
// what the launcher sends to the server (PUT /v1/online/saves/current). Each time the game has
// written it, the host writes a small signal file (NTR_ONLINE_SAVE_SIGNAL, by default
// "<NTR_SAVE>.online.json") so that the launcher uploads it during the session instead of only
// at exit; the launcher answers in "<signal>.status" and the online menu shows that answer.

// GameSaved: the player saved in the game; AutoSaved: the engine's automatic save
// (Ie1AutoSave below); Exit: once, when the game quits.
enum class OnlineSaveReason : uint8_t { GameSaved, Exit, AutoSaved };

// The signal file's content: one line of JSON,
// {"version":1,"seq":N,"reason":"game_saved"|"autosave"|"exit","at_unix_ms":T,"map_id":M,"save_writes":W}.
std::string online_save_signal_json(uint64_t seq, OnlineSaveReason reason, int64_t at_unix_ms, uint32_t map_id,
                                    uint64_t save_writes);

struct OnlineSaveStatus {
    enum class State : uint8_t { Unknown, Pending, Uploading, Uploaded, Error };
    State state = State::Unknown;
    int64_t version = -1;      // The server's save version after the upload, -1 when unknown
    int64_t at_unix_ms = 0;    // When the launcher wrote this state
    std::string error;         // The server's error code ("rate_limited", "version_mismatch"...), ASCII
};

// Reads the launcher's "<signal>.status" file: {"state":"pending"|"uploading"|"uploaded"|
// "error","version":N,"at_unix_ms":T,"error":"code"}. Unknown keys are ignored; false when
// "state" is missing or unknown.
bool parse_online_save_status(std::string_view json, OnlineSaveStatus& out);

// --- Online start: the game's application (Roadmap 5.2, docs/online/IE1-ONLINE-BOOT.md) ------
//
// Online, the player's world is opened from our own save state, without the game's logos, movie,
// title or file screens (ntr/online_start.h). What follows reads which mode the game is in.
//
// The application object g_app (FR 0x020C4B00, shifted like the rest of the BSS): +0x08 the
// mode asked for (0 none), +0x0C the current mode, +0x30 the mode's SceneManager, whose top
// screen scene is at +0x20 + depth * 0x18 + 4 (depth at +0x18). Read in the game's switcher
// (0x0203EAD8). Same code in YEEF/YEEP/YEEI/YEES (relocations of config/ie1*/dsd: 0x0203ECC0 ->
// g_app, shifted by the BSS shift).

// The reset parameter the game's wireless mode leaves for itself: the application then skips its
// startup mode, whose overlay is not even loaded.
inline constexpr uint32_t kIe1OnlineBootResetParameter = 0x15;
inline constexpr uint32_t kIe1AppModeTitle = 1;
inline constexpr uint32_t kIe1AppModeMatch = 2;
inline constexpr uint32_t kIe1AppModeStory = 3;
inline constexpr uint32_t kIe1AppModeStartup = 4;
inline constexpr uint16_t kDsButtonStart = 1u << 3;

struct Ie1BootAddresses {
    uint32_t app_addr = 0;  // g_app
};

Ie1BootAddresses ie1_boot_addresses(Cartridge cartridge) noexcept;

struct Ie1AppState {
    bool valid = false;
    uint32_t requested_mode = 0;  // g_app + 0x08 (0: no change asked)
    uint32_t current_mode = 0;    // g_app + 0x0C
    uint32_t top_scene = 0;       // the mode's top screen scene (0 when there is none)
};

// Reads g_app and its SceneManager, bounds-checked; false when g_app is out of RAM.
bool read_ie1_app_state(const Arm9RamView& ram, const Ie1BootAddresses& addrs, Ie1AppState& out) noexcept;

// Online, START on the free overworld opens the game's « Quit? Back to the title screen » box:
// it does nothing (the box never opens). Anywhere else START reaches the game as usual.
uint16_t ie1_online_filter_buttons(uint16_t buttons, const Ie1AppState& app,
                                   const Ie1OverworldSnapshot& overworld) noexcept;

// --- Automatic save (Roadmap 5.2, docs/online/IE1-ONLINE-SAVE.md) --------------------------
//
// Online, as in PokeMMO, the game saves by itself: every few minutes on the free overworld,
// when the player quits and when the connection drops. The engine calls the game's own save
// routine, the one behind the field menu's « Save » (ov046 0x02166780), with no screen and no
// sound: SaveManager::Save(manager, slot, async = 1) at 0x020384E0 serialises the game into a
// heap buffer (the same bytes as the menu: position, map, team, flags, play time, the save
// counter) and starts the card write; SaveManager::Poll(manager) at 0x02038D48 then answers 1
// while the write runs, 0 once it is done (the buffer freed), < 0 on a card error. The manager is
// data_020c51d0 on YEEF (literal at 0x0203EE60), shifted like the rest of the BSS; its +0x44
// holds the write's buffer (0: no save in progress). The slot is the byte at save data + 0x4F4
// (0x020CB134 on YEEF), read as the menu does. Same code at the same addresses in
// YEEF/YEEP/YEEI/YEES (config/ie1*/dsd: func_020384e0 and func_02038d48, size 0x640 and 0x64).
// The calls are made from the Task_RunAll hook (task.cpp), between two frames of the game's main
// loop, before the scenes update: the field menu calls the same routine from its scene.

inline constexpr uint32_t kIe1SaveGameFn = 0x020384E0u;
inline constexpr uint32_t kIe1SavePollFn = 0x02038D48u;
// IE2 (BEEF = BEBF, one executable): the same two routines, matched instruction by instruction
// (config/ie2fr/dsd: func_0203838c size 0x728, same arguments and buffer at +0x44; func_02038cdc
// size 0x64, identical to IE1's Poll). The field menu's « Sauvegarde » (overlay 51, 0x021696E4)
// calls Save(data_020c4bd0, *(u8*)(0x020CA380 + 0x4F8), 1), as IE1's overlay 46 does.
inline constexpr uint32_t kIe2SaveGameFn = 0x0203838Cu;
inline constexpr uint32_t kIe2SavePollFn = 0x02038CDCu;
inline constexpr uint32_t kIe1SaveMgrBufferOffset = 0x44u;
inline constexpr uint64_t kIe1AutoSaveDefaultSecs = 120;       // every 2 minutes of play
inline constexpr uint64_t kIe1AutoSaveMinSecs = 10;            // NTR_ONLINE_AUTOSAVE_SECS bounds
inline constexpr uint64_t kIe1AutoSaveMaxSecs = 3600;
inline constexpr uint32_t kIe1AutoSaveSettleFrames = 30;       // the overworld calm for 0.5 s first
inline constexpr uint32_t kIe1AutoSaveWriteTimeoutFrames = 600;  // a write that never ends: given up
inline constexpr uint64_t kIe1AutoSaveRetryFrames = 60 * 30;   // after a refused save: 30 s later
inline constexpr uint32_t kIe1AutoSaveQuitWaitFrames = 180;    // Quit waits at most 3 s for the save

// The field menu's save screen (« Sauvegarde », overlay 46): scene 0x60 pushed on the bottom
// screen's lane of the SceneManager (measured on YEEF: depth[0] = 1, entry(1, lane 0) + 8 = 0x60;
// « Joueurs » is 0x71). Online, it shows that the game also saves by itself. IE2: the same scene
// 0x60 (overlay 51), case 6 of the scene factory's switch on id - 0x5A (ov000 0x020FD634), as
// IE1's (ov000 0x020FD2F8).
inline constexpr uint32_t kIe1SaveScreenScene = 0x60u;

struct Ie1SaveAddresses {
    uint32_t manager_addr = 0;  // SaveManager (data_020c51d0 on YEEF, data_020c4bd0 on IE2)
    uint32_t slot_addr = 0;     // the save slot byte (save data 0x020CAC40 + 0x4F4 on YEEF)
    uint32_t save_fn = 0;       // SaveManager::Save (kIe1SaveGameFn / kIe2SaveGameFn)
    uint32_t poll_fn = 0;       // SaveManager::Poll (kIe1SavePollFn / kIe2SavePollFn)
    bool mapped() const noexcept { return manager_addr != 0 && slot_addr != 0 && save_fn != 0 && poll_fn != 0; }
};

Ie1SaveAddresses ie1_save_addresses(Cartridge cartridge) noexcept;

// True when the bottom screen's top scene is the field menu's save screen (kIe1SaveScreenScene).
// `app_addr` is g_app (Ie1BootAddresses::app_addr); bounds-checked, false when unreadable.
bool ie1_save_screen_open(const Arm9RamView& ram, uint32_t app_addr) noexcept;

// What the automatic save looks at, once a frame.
struct Ie1AutoSaveInput {
    bool story_mode = false;       // g_app: current mode story, no mode change asked
    bool in_overworld = false;     // Ie1OverworldSnapshot::in_overworld
    bool busy = false;             // an event, a dialogue, a door, a menu or a subscreen
    bool has_coordinates = false;  // the player's entity is there
    uint32_t map_id = 0;           // 0: unknown (a map change)
    bool write_pending = false;    // SaveManager + 0x44 != 0: a save is being written
};

// The policy, in frames of play (the game never stops online). Pure: the host reads the input,
// asks should_start() and makes the two guest calls, then reports their results.
class Ie1AutoSave {
public:
    enum class Reason : uint8_t { Interval, Quit, Disconnect };
    enum class Phase : uint8_t {
        Off,      // Solo, or not IE1 Europe
        Idle,     // waiting for the next save
        Due,      // a save is wanted, at the next safe moment
        Writing,  // the game's routine was called, its card write runs
    };
    enum class Outcome : uint8_t { None, Saved, Refused, TimedOut };

    void start(uint64_t interval_frames) noexcept;
    // A save as soon as it is safe (quit, connection lost), whatever the interval.
    void request(Reason reason) noexcept;
    // Once a frame. True when the host should call the save routine this frame.
    bool tick(const Ie1AutoSaveInput& in) noexcept;
    // The value SaveManager::Save returned: 0 the write started, anything else refused.
    void on_started(int32_t result) noexcept;
    // The value SaveManager::Poll returned: 1 still writing, 0 done, < 0 a card error.
    void on_polled(int32_t result) noexcept;
    // The player saved through the game's own menu: the interval starts again.
    void on_game_saved() noexcept;
    // The result of the last finished attempt, read once (None afterwards).
    Outcome take_outcome() noexcept;

    Phase phase() const noexcept { return phase_; }
    bool on() const noexcept { return phase_ != Phase::Off; }
    bool writing() const noexcept { return phase_ == Phase::Writing; }
    // A save asked by request() is waiting or running.
    bool urgent() const noexcept { return urgent_; }
    Reason reason() const noexcept { return reason_; }
    uint64_t frames() const noexcept { return frame_; }
    uint32_t saves() const noexcept { return saves_; }
    // Frames of calm overworld in a row (the save waits for kIe1AutoSaveSettleFrames).
    uint32_t safe_frames() const noexcept { return safe_frames_; }
    static bool safe(const Ie1AutoSaveInput& in) noexcept;

private:
    void finish(Outcome outcome) noexcept;

    Phase phase_ = Phase::Off;
    Reason reason_ = Reason::Interval;
    Outcome outcome_ = Outcome::None;
    bool urgent_ = false;
    uint64_t interval_ = 0;
    uint64_t frame_ = 0;
    uint64_t next_due_ = 0;
    uint64_t write_started_ = 0;
    uint32_t safe_frames_ = 0;
    uint32_t last_map_ = 0;
    uint32_t saves_ = 0;
};

const char* ie1_autosave_reason_name(Ie1AutoSave::Reason reason) noexcept;

// NTR_ONLINE_AUTOSAVE_SECS: seconds between automatic saves (kIe1AutoSaveDefaultSecs when null,
// empty or not a number; clamped to [kIe1AutoSaveMinSecs, kIe1AutoSaveMaxSecs]).
uint64_t ie1_autosave_interval_secs(const char* env) noexcept;

}  // namespace ntr::online
