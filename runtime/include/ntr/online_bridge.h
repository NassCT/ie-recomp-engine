// IE1 online multiplayer client protocol codec, RFC 6455 WebSocket transport,
// non-blocking background bridge, and remote overworld player tracker.
//
// Strictly dormant in Solo mode: unless explicitly launched with valid online
// credentials (NTR_ONLINE_SERVER + NTR_ONLINE_TICKET or explicit start()),
// OnlineBridge performs zero heap allocations, starts zero threads, and opens
// zero sockets. Wire types match ie-recomp-server/crates/ie-protocol v1.
#pragma once

#include "ntr/ie1_sprite_sheet.h"
#include <array>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <string_view>
#include <variant>
#include <vector>

namespace ntr::online {

// --- Protocol constants (aligned 1:1 with ie-recomp-server/crates/ie-protocol) ---

// 2: IE2 cartridge codes (BEEF, BEBF) in welcome and presence; the server accepts 1..2 and asks
// 2 for an IE2 session. Avatars are optional fields and need no new version.
inline constexpr uint16_t kProtocolVersion = 2;
inline constexpr size_t kMaxChatLen = 300;
inline constexpr size_t kMaxChannelPlayers = 50;
inline constexpr uint8_t kMinRoomPlayers = 2;
inline constexpr uint8_t kMaxRoomPlayers = 4;
inline constexpr size_t kMaxRoomRelayB64 = 6 * 1024;
inline constexpr uint32_t kMaxMapId = 4096;
inline constexpr float kMaxCoordAbs = 100000.0f;
inline constexpr size_t kMaxPartyMembers = 4;
inline constexpr size_t kMaxTradeItems = 8;
inline constexpr uint16_t kMaxTradeItemQty = 99;
inline constexpr uint8_t kMaxMatchScore = 99;
inline constexpr size_t kMaxMatchSpectators = 16;
inline constexpr uint64_t kDefaultMatchReconnectGraceSecs = 30;
inline constexpr uint32_t kMatchCheckpointIntervalTicks = 60;
inline constexpr uint8_t kMatchMaxDesyncMismatches = 3;
inline constexpr uint16_t kDsScreenWidth = 256;
inline constexpr uint16_t kDsScreenHeight = 192;
inline constexpr uint16_t kMaxMatchStylusX = kDsScreenWidth - 1;   // 255 (strict DS pixel bound)
inline constexpr uint16_t kMaxMatchStylusY = kDsScreenHeight - 1;  // 191 (strict DS pixel bound)
inline constexpr uint32_t kMaxMatchTicks = 1000000;

// Client transport, queue, and real-time match safety bounds.
inline constexpr size_t kMaxWsFrameBytes = 64 * 1024;
inline constexpr size_t kServerMaxWsFrameBytes = 16 * 1024;
inline constexpr size_t kSendQueueCapacity = 128;
inline constexpr size_t kRecvQueueCapacity = 256;
inline constexpr size_t kDefaultMaxTrackedPlayers = 64;
inline constexpr uint64_t kDefaultStalePlayerTimeoutMs = 10000;
inline constexpr uint64_t kDefaultInterpWindowMs = 100;
inline constexpr size_t kMatchRelayRingCapacity = 256;
inline constexpr size_t kMatchPendingFrameHistoryCapacity = 128;
inline constexpr size_t kMaxPendingMatchChallenges = 8;

// --- Shared wire enums and data types --------------------------------------------

enum class Cartridge : uint8_t {
    Ie1Fr,  // "YEEF"
    Ie1En,  // "YEEP"
    Ie1It,  // "YEEI"
    Ie1Es,  // "YEES"
    // IE2 (private test, NTR_ONLINE_IE2=1, docs/online/IE2-HOOKS.md). Firestorm and Blizzard share one world.
    Ie2FrFire,      // "BEEF"
    Ie2FrBlizzard,  // "BEBF"
    Ie2EnFire,      // "BEEP"
    Ie2EnBlizzard,  // "BEBP"
    Ie2ItFire,      // "BEEI"
    Ie2ItBlizzard,  // "BEBI"
    Ie2EsFire,      // "BEES"
    Ie2EsBlizzard,  // "BEBS"
};

const char* cartridge_code(Cartridge cartridge) noexcept;
const char* cartridge_language(Cartridge cartridge) noexcept;
bool parse_cartridge(std::string_view code, Cartridge& out) noexcept;

// A player's look when the server sends none (older servers): Mark.
constexpr uint16_t kDefaultLook = 1;

struct PlayerPresence {
    std::string character_id;
    std::string name;
    Cartridge cartridge = Cartridge::Ie1Fr;
    uint32_t map_id = 0;
    uint16_t channel_id = 0;
    float x = 0.0f;
    float y = 0.0f;
    float z = 0.0f;
    uint8_t dir = 0;
    uint8_t anim = 0;
    bool busy = false;
    uint16_t look = kDefaultLook;  // IE1 character ID of the player's look (server IE1_LOOKS)
    Ie1Avatar avatar{};            // part-by-part look (IE1-AVATAR.md), drawn instead of `look` when present

    bool operator==(const PlayerPresence&) const = default;
};

bool valid_position(uint32_t map_id, float x, float y, float z) noexcept;

struct ChatChannelLocal {
    uint32_t map_id = 0;
    bool operator==(const ChatChannelLocal&) const = default;
};
struct ChatChannelLanguage {
    std::string lang;
    bool operator==(const ChatChannelLanguage&) const = default;
};
struct ChatChannelGlobal {
    bool operator==(const ChatChannelGlobal&) const = default;
};
struct ChatChannelPrivate {
    std::string to_character_id;
    bool operator==(const ChatChannelPrivate&) const = default;
};
struct ChatChannelRoom {
    std::string room_id;
    bool operator==(const ChatChannelRoom&) const = default;
};
struct ChatChannelParty {
    std::string party_id;
    bool operator==(const ChatChannelParty&) const = default;
};
struct ChatChannelClub {
    std::string club_id;
    bool operator==(const ChatChannelClub&) const = default;
};

using ChatChannel = std::variant<
    ChatChannelLocal,
    ChatChannelLanguage,
    ChatChannelGlobal,
    ChatChannelPrivate,
    ChatChannelRoom,
    ChatChannelParty,
    ChatChannelClub>;

bool chat_channel_restricted_under_16(const ChatChannel& channel) noexcept;
// Validates known project language channel codes ("en", "fr", "it", "es", "de", "ja").
bool is_supported_chat_language(std::string_view lang) noexcept;

enum class RoomKind : uint8_t {
    FriendlyMatch,  // "friendly_match"
    RankedMatch,    // "ranked_match"
    Trade,          // "trade"
    CoopChallenge,  // "coop_challenge"
};

const char* room_kind_str(RoomKind kind) noexcept;
bool parse_room_kind(std::string_view s, RoomKind& out) noexcept;

enum class MatchMode : uint8_t {
    Friendly,  // "friendly"
    Ranked,    // "ranked"
};

const char* match_mode_str(MatchMode mode) noexcept;
bool parse_match_mode(std::string_view s, MatchMode& out) noexcept;

enum class MatchStatus : uint8_t {
    Active,     // "active"
    Completed,  // "completed"
    Disputed,   // "disputed"
    Cancelled,  // "cancelled"
};

const char* match_status_str(MatchStatus status) noexcept;
bool parse_match_status(std::string_view s, MatchStatus& out) noexcept;

enum class MatchPhase : uint8_t {
    Warmup,      // "warmup"
    FirstHalf,   // "first_half"
    HalfTime,    // "half_time"
    SecondHalf,  // "second_half"
    ExtraTime,   // "extra_time"
    Penalties,   // "penalties"
    Finished,    // "finished"
};

const char* match_phase_str(MatchPhase phase) noexcept;
bool parse_match_phase(std::string_view s, MatchPhase& out) noexcept;
bool valid_match_phase_transition(MatchPhase current,
                                  MatchPhase next,
                                  uint8_t score_home,
                                  uint8_t score_away) noexcept;

enum class MatchSide : uint8_t {
    Home,  // "home"
    Away,  // "away"
};

const char* match_side_str(MatchSide side) noexcept;
bool parse_match_side(std::string_view s, MatchSide& out) noexcept;
constexpr MatchSide match_side_other(MatchSide side) noexcept {
    return (side == MatchSide::Home) ? MatchSide::Away : MatchSide::Home;
}

enum class MatchActionKind : uint8_t {
    Input,         // "input"
    Hissatsu,      // "hissatsu"
    Tactics,       // "tactics"
    Substitution,  // "substitution"
    Timeout,       // "timeout"
};

const char* match_action_kind_str(MatchActionKind kind) noexcept;
bool parse_match_action_kind(std::string_view s, MatchActionKind& out) noexcept;

bool valid_match_stylus(uint16_t x, uint16_t y) noexcept;
void clamp_match_stylus(uint16_t& x, uint16_t& y) noexcept;
constexpr bool is_match_checkpoint_tick(uint32_t tick) noexcept {
    return tick > 0 && (tick % kMatchCheckpointIntervalTicks) == 0;
}

struct MatchFrame {
    std::string match_id;
    uint64_t seq = 0;
    uint32_t tick = 0;
    uint32_t input_bits = 0;
    uint16_t stylus_x = 0;
    uint16_t stylus_y = 0;
    MatchActionKind action_kind = MatchActionKind::Input;
    std::optional<uint64_t> state_hash;

    bool operator==(const MatchFrame&) const = default;
};

struct MatchSessionSnapshot {
    std::string match_id;
    uint64_t rng_seed = 0;
    MatchMode mode = MatchMode::Friendly;
    bool rated = false;
    std::string home_character_id;
    std::string home_name;
    Cartridge home_cartridge = Cartridge::Ie1Fr;
    std::string away_character_id;
    std::string away_name;
    Cartridge away_cartridge = Cartridge::Ie1Fr;
    MatchPhase phase = MatchPhase::Warmup;
    uint8_t score_home = 0;
    uint8_t score_away = 0;
    uint32_t tick = 0;
    size_t spectator_count = 0;
    bool home_connected = true;
    bool away_connected = true;
    int64_t started_at_ms = 0;

    bool operator==(const MatchSessionSnapshot&) const = default;
};

// Deterministic endian-independent 64-bit FNV-1a anti-desync checkpoint hash over
// match seed, simulation tick, phase, authoritative score, and optional RAM snapshot.
uint64_t compute_match_state_hash(uint64_t rng_seed,
                                  uint32_t tick,
                                  MatchPhase phase,
                                  uint8_t score_home,
                                  uint8_t score_away,
                                  const uint8_t* ram_snapshot = nullptr,
                                  size_t ram_snapshot_len = 0) noexcept;

struct MatchOpponent {
    std::string character_id;
    std::string name;
    Cartridge cartridge = Cartridge::Ie1Fr;
    int32_t elo = 0;

    bool operator==(const MatchOpponent&) const = default;
};

struct TradeItem {
    uint16_t kind = 0;
    uint32_t item_id = 0;
    uint16_t qty = 0;

    bool operator==(const TradeItem&) const = default;
};

bool valid_trade_items(const std::vector<TradeItem>& items) noexcept;

struct TradeParticipantState {
    std::string character_id;
    std::vector<TradeItem> items;
    bool ready = false;
    bool confirmed = false;

    bool operator==(const TradeParticipantState&) const = default;
};

struct PartyMember {
    std::string character_id;
    std::string name;
    Cartridge cartridge = Cartridge::Ie1Fr;
    uint32_t map_id = 0;
    uint16_t channel_id = 0;

    bool operator==(const PartyMember&) const = default;
};

// --- ClientMessage variants (client -> gateway) ----------------------------------

struct ClientHello {
    uint16_t protocol_version = kProtocolVersion;
    std::string ticket;
    std::string engine_version;
    std::string game_data{};  // digest of the cartridge data the game reads (empty: not sent)
    bool operator==(const ClientHello&) const = default;
};

struct ClientPing {
    uint64_t seq = 0;
    bool operator==(const ClientPing&) const = default;
};

struct ClientMove {
    uint32_t map_id = 0;
    float x = 0.0f;
    float y = 0.0f;
    float z = 0.0f;
    uint8_t dir = 0;
    uint8_t anim = 0;
    bool busy = false;
    bool operator==(const ClientMove&) const = default;
};

struct ClientSwitchChannel {
    uint16_t channel_id = 0;
    bool operator==(const ClientSwitchChannel&) const = default;
};

struct ClientChat {
    ChatChannel channel = ChatChannelGlobal{};
    std::string text;
    bool operator==(const ClientChat&) const = default;
};

struct ClientCreateRoom {
    RoomKind kind = RoomKind::FriendlyMatch;
    uint8_t max_players = kMinRoomPlayers;
    bool operator==(const ClientCreateRoom&) const = default;
};

struct ClientJoinRoom {
    std::string code;
    bool operator==(const ClientJoinRoom&) const = default;
};

struct ClientLeaveRoom {
    bool operator==(const ClientLeaveRoom&) const = default;
};

struct ClientRoomRelay {
    std::string payload_b64;
    bool operator==(const ClientRoomRelay&) const = default;
};

struct ClientJoinMatchmaking {
    MatchMode mode = MatchMode::Friendly;
    bool operator==(const ClientJoinMatchmaking&) const = default;
};

struct ClientLeaveMatchmaking {
    bool operator==(const ClientLeaveMatchmaking&) const = default;
};

struct ClientMatchChallenge {
    std::string target_character_id;
    bool operator==(const ClientMatchChallenge&) const = default;
};

struct ClientMatchChallengeRespond {
    std::string challenge_id;
    bool accept = false;
    std::optional<std::string> reason = std::nullopt;  // a refusal's: "other_version", this game cannot play the match; "team_incomplete"
    bool operator==(const ClientMatchChallengeRespond&) const = default;
};

struct ClientMatchFrame {
    MatchFrame frame;
    bool operator==(const ClientMatchFrame&) const = default;
};

struct ClientMatchGoalEvent {
    std::string match_id;
    uint32_t tick = 0;
    MatchSide scorer_side = MatchSide::Home;
    bool operator==(const ClientMatchGoalEvent&) const = default;
};

struct ClientMatchPhaseEvent {
    std::string match_id;
    uint32_t tick = 0;
    MatchPhase next_phase = MatchPhase::FirstHalf;
    bool operator==(const ClientMatchPhaseEvent&) const = default;
};

struct ClientMatchSpectate {
    std::string match_id;
    bool operator==(const ClientMatchSpectate&) const = default;
};

struct ClientMatchLeaveSpectate {
    std::string match_id;
    bool operator==(const ClientMatchLeaveSpectate&) const = default;
};

struct ClientMatchReconnect {
    std::string match_id;
    bool operator==(const ClientMatchReconnect&) const = default;
};

struct ClientSubmitMatchResult {
    std::string match_id;
    uint8_t my_score = 0;
    uint8_t opponent_score = 0;
    bool forfeited = false;
    std::optional<uint8_t> my_shootout = std::nullopt, opponent_shootout = std::nullopt;  // when the match went to one
    bool operator==(const ClientSubmitMatchResult&) const = default;
};

struct ClientTradeSetOffer {
    std::vector<TradeItem> items;
    bool operator==(const ClientTradeSetOffer&) const = default;
};

struct ClientTradeSetReady {
    bool ready = false;
    bool operator==(const ClientTradeSetReady&) const = default;
};

struct ClientTradeConfirm {
    bool operator==(const ClientTradeConfirm&) const = default;
};

struct ClientPartyInvite {
    std::string target_character_id;
    bool operator==(const ClientPartyInvite&) const = default;
};

struct ClientPartyRespond {
    std::string party_id;
    bool accept = false;
    bool operator==(const ClientPartyRespond&) const = default;
};

struct ClientPartyLeave {
    bool operator==(const ClientPartyLeave&) const = default;
};

struct ClientPartyKick {
    std::string target_character_id;
    bool operator==(const ClientPartyKick&) const = default;
};

struct ClientPartySyncChannel {
    bool operator==(const ClientPartySyncChannel&) const = default;
};

// A message of the online state protocol (ntr/online_state.h), already written.
struct ClientStateMessage {
    std::string json;
    bool operator==(const ClientStateMessage&) const = default;
};

using ClientMessage = std::variant<
    ClientHello,
    ClientPing,
    ClientMove,
    ClientSwitchChannel,
    ClientChat,
    ClientCreateRoom,
    ClientJoinRoom,
    ClientLeaveRoom,
    ClientRoomRelay,
    ClientJoinMatchmaking,
    ClientLeaveMatchmaking,
    ClientMatchChallenge,
    ClientMatchChallengeRespond,
    ClientMatchFrame,
    ClientMatchGoalEvent,
    ClientMatchPhaseEvent,
    ClientMatchSpectate,
    ClientMatchLeaveSpectate,
    ClientMatchReconnect,
    ClientSubmitMatchResult,
    ClientTradeSetOffer,
    ClientTradeSetReady,
    ClientTradeConfirm,
    ClientPartyInvite,
    ClientPartyRespond,
    ClientPartyLeave,
    ClientPartyKick,
    ClientPartySyncChannel,
    ClientStateMessage>;

// --- ServerMessage variants (gateway -> client) ----------------------------------

struct ServerWelcome {
    std::string character_id;
    std::string name;
    Cartridge cartridge = Cartridge::Ie1Fr;
    uint32_t map_id = 0;
    uint16_t channel_id = 0;
    size_t online_players = 0;
    size_t max_players = 0;
    bool chat_restricted_by_age = false;
    uint16_t look = kDefaultLook;
    Ie1Avatar avatar{};  // the player's own avatar (absent: none)
    // The whole message when the server holds the game (« state », ntr/online_state.h), else empty.
    std::string state_json{};
    bool player_match = false;  // it carries a match between two players (an older one lacks what the match needs)
    bool dev_tools = false;  // a test server: scripts, NTR_FAST and the benchmark stay on
    bool operator==(const ServerWelcome&) const = default;
};

struct ServerQueued {
    size_t position = 0;
    size_t queue_len = 0;
    size_t online_players = 0;
    size_t max_players = 0;
    uint64_t estimated_wait_secs = 0;
    bool operator==(const ServerQueued&) const = default;
};

struct ServerPong {
    uint64_t seq = 0;
    int64_t server_time_ms = 0;
    bool operator==(const ServerPong&) const = default;
};

struct ServerPresenceSnapshot {
    uint32_t map_id = 0;
    uint16_t channel_id = 0;
    std::vector<PlayerPresence> players;
    bool operator==(const ServerPresenceSnapshot&) const = default;
};

struct ServerPlayerMoved {
    PlayerPresence presence;
    bool operator==(const ServerPlayerMoved&) const = default;
};

struct ServerPlayerLeft {
    std::string character_id;
    bool operator==(const ServerPlayerLeft&) const = default;
};

struct ServerChatMessage {
    std::string id;
    ChatChannel channel = ChatChannelGlobal{};
    std::string from_character_id;
    std::string from_name;
    std::string text;
    int64_t sent_at_ms = 0;
    bool operator==(const ServerChatMessage&) const = default;
};

struct ServerRoomJoined {
    std::string room_id;
    std::string code;
    RoomKind kind = RoomKind::FriendlyMatch;
    std::string host_character_id;
    std::vector<std::string> members;
    uint8_t max_players = 0;
    bool operator==(const ServerRoomJoined&) const = default;
};

struct ServerRoomUpdated {
    std::string room_id;
    std::string code;
    std::string host_character_id;
    std::vector<std::string> members;
    bool operator==(const ServerRoomUpdated&) const = default;
};

struct ServerRoomLeft {
    std::string room_id;
    bool operator==(const ServerRoomLeft&) const = default;
};

struct ServerRoomRelayed {
    std::string from_character_id;
    std::string payload_b64;
    bool operator==(const ServerRoomRelayed&) const = default;
};

struct ServerMatchmakingQueued {
    MatchMode mode = MatchMode::Friendly;
    size_t queue_size = 0;
    bool operator==(const ServerMatchmakingQueued&) const = default;
};

struct ServerMatchFound {
    std::string match_id;
    std::string room_code;
    MatchOpponent opponent;
    MatchMode mode = MatchMode::Friendly;
    bool operator==(const ServerMatchFound&) const = default;
};

struct ServerMatchChallenged {
    std::string challenge_id;
    std::string from_character_id;
    std::string from_name;
    Cartridge from_cartridge = Cartridge::Ie1Fr;
    bool operator==(const ServerMatchChallenged&) const = default;
};

struct ServerMatchChallengeDeclined {
    std::string challenge_id;
    std::string by_character_id;
    std::optional<std::string> reason = std::nullopt;  // "left", "other_version", "team_incomplete"; none: refused
    bool operator==(const ServerMatchChallengeDeclined&) const = default;
};

struct ServerMatchSessionStarted {
    MatchSessionSnapshot session;
    MatchSide your_side = MatchSide::Home;
    bool operator==(const ServerMatchSessionStarted&) const = default;
};

struct ServerMatchFrameAck {
    std::string match_id;
    uint64_t seq = 0;
    uint64_t server_seq = 0;
    uint32_t tick = 0;
    bool operator==(const ServerMatchFrameAck&) const = default;
};

struct ServerMatchFrameRelayed {
    std::string match_id;
    std::string from_character_id;
    MatchSide side = MatchSide::Home;
    uint64_t server_seq = 0;
    MatchFrame frame;
    bool operator==(const ServerMatchFrameRelayed&) const = default;
};

struct ServerMatchScoreUpdated {
    std::string match_id;
    uint32_t tick = 0;
    uint8_t score_home = 0;
    uint8_t score_away = 0;
    MatchSide scorer_side = MatchSide::Home;
    bool operator==(const ServerMatchScoreUpdated&) const = default;
};

struct ServerMatchPhaseChanged {
    std::string match_id;
    uint32_t tick = 0;
    MatchPhase phase = MatchPhase::Warmup;
    bool operator==(const ServerMatchPhaseChanged&) const = default;
};

struct ServerMatchDesyncWarning {
    std::string match_id;
    uint32_t tick = 0;
    uint8_t mismatch_count = 0;
    uint8_t max_mismatches = kMatchMaxDesyncMismatches;
    bool aborted = false;
    bool operator==(const ServerMatchDesyncWarning&) const = default;
};

struct ServerMatchSpectateStarted {
    MatchSessionSnapshot session;
    bool operator==(const ServerMatchSpectateStarted&) const = default;
};

struct ServerMatchSpectateEnded {
    std::string match_id;
    std::string reason;
    bool operator==(const ServerMatchSpectateEnded&) const = default;
};

struct ServerMatchPlayerDisconnected {
    std::string match_id;
    std::string character_id;
    MatchSide side = MatchSide::Home;
    uint64_t grace_secs = kDefaultMatchReconnectGraceSecs;
    bool operator==(const ServerMatchPlayerDisconnected&) const = default;
};

struct ServerMatchPlayerReconnected {
    std::string match_id;
    std::string character_id;
    MatchSide side = MatchSide::Home;
    bool operator==(const ServerMatchPlayerReconnected&) const = default;
};

struct ServerMatchReconnected {
    MatchSessionSnapshot session;
    MatchSide your_side = MatchSide::Home;
    uint64_t last_ack_seq = 0;
    bool operator==(const ServerMatchReconnected&) const = default;
};

struct ServerMatchCompleted {
    std::string match_id;
    MatchStatus status = MatchStatus::Active;
    int32_t elo_delta = 0;
    int32_t new_elo = 0;
    bool operator==(const ServerMatchCompleted&) const = default;
};

struct ServerTradeStateUpdated {
    std::string room_id;
    uint64_t revision = 0;
    std::vector<TradeParticipantState> participants;
    bool operator==(const ServerTradeStateUpdated&) const = default;
};

struct ServerTradeCompleted {
    std::string trade_id;
    std::vector<TradeItem> received;
    bool operator==(const ServerTradeCompleted&) const = default;
};

struct ServerTradeCancelled {
    std::string room_id;
    std::string reason;
    bool operator==(const ServerTradeCancelled&) const = default;
};

struct ServerPartyInvited {
    std::string party_id;
    std::string from_character_id;
    std::string from_name;
    bool operator==(const ServerPartyInvited&) const = default;
};

struct ServerPartyUpdated {
    std::string party_id;
    std::string leader_character_id;
    std::vector<PartyMember> members;
    bool operator==(const ServerPartyUpdated&) const = default;
};

struct ServerPartyDisbanded {
    std::string party_id;
    std::string reason;
    bool operator==(const ServerPartyDisbanded&) const = default;
};

struct ServerFriendStatusChanged {
    std::string character_id;
    bool online = false;
    std::optional<uint32_t> map_id;
    std::optional<uint16_t> channel_id;
    std::optional<std::string> name;  // The friend's character name (absent from older servers)
    bool operator==(const ServerFriendStatusChanged&) const = default;
};

struct ServerError {
    std::string code;
    std::string message;
    // `muted` only (all optional, absent from older servers): end of the mute (RFC 3339, UTC),
    // seconds left, or a mute with no end date (then the two others are absent).
    std::optional<std::string> muted_until = std::nullopt;
    std::optional<uint64_t> retry_after_secs = std::nullopt;
    bool permanent = false;
    bool operator==(const ServerError&) const = default;
};

// A message of the online state protocol, as it came (ntr/online_state.h reads it).
struct ServerStateMessage {
    std::string json;
    bool operator==(const ServerStateMessage&) const = default;
};

using ServerMessage = std::variant<
    ServerWelcome,
    ServerQueued,
    ServerPong,
    ServerPresenceSnapshot,
    ServerPlayerMoved,
    ServerPlayerLeft,
    ServerChatMessage,
    ServerRoomJoined,
    ServerRoomUpdated,
    ServerRoomLeft,
    ServerRoomRelayed,
    ServerMatchmakingQueued,
    ServerMatchFound,
    ServerMatchChallenged,
    ServerMatchChallengeDeclined,
    ServerMatchSessionStarted,
    ServerMatchFrameAck,
    ServerMatchFrameRelayed,
    ServerMatchScoreUpdated,
    ServerMatchPhaseChanged,
    ServerMatchDesyncWarning,
    ServerMatchSpectateStarted,
    ServerMatchSpectateEnded,
    ServerMatchPlayerDisconnected,
    ServerMatchPlayerReconnected,
    ServerMatchReconnected,
    ServerMatchCompleted,
    ServerTradeStateUpdated,
    ServerTradeCompleted,
    ServerTradeCancelled,
    ServerPartyInvited,
    ServerPartyUpdated,
    ServerPartyDisbanded,
    ServerFriendStatusChanged,
    ServerStateMessage,
    ServerError>;

// --- Zero-dependency JSON codec --------------------------------------------------

bool is_valid_utf8(std::string_view text) noexcept;
bool encode_client_message(const ClientMessage& msg, std::string& out_json);
bool decode_client_message(std::string_view json, ClientMessage& out_msg);
bool encode_server_message(const ServerMessage& msg, std::string& out_json);
bool decode_server_message(std::string_view json, ServerMessage& out_msg);

// --- Configuration & URL security validation -------------------------------------

struct OnlineConfig {
    std::string server_url;          // NTR_ONLINE_SERVER
    std::string ticket;              // NTR_ONLINE_TICKET (one-time token; never logged)
    std::string character_id;        // Optional NTR_ONLINE_CHARACTER_ID
    uint16_t channel_id = 0;         // Optional NTR_ONLINE_CHANNEL_ID (0 = server default)
    std::string engine_version;      // Optional override (defaults to NTR_ENGINE_VERSION)
    std::string reconnect_match_id;  // Optional NTR_ONLINE_RECONNECT_MATCH_ID (auto MatchReconnect on Welcome)

    // Zeroes ticket bytes before release.
    void clear_secret() noexcept;
};

struct ParsedServerUrl {
    bool use_tls = false;
    bool is_loopback = false;
    std::string scheme;       // "wss" or "ws"
    std::string host;         // normalized lowercase host (no IPv6 brackets)
    std::string host_header;  // formatted HTTP Host header value
    uint16_t port = 0;
    std::string path;         // always begins with '/'
};

// Returns false immediately with zero allocations when NTR_ONLINE_SERVER or
// NTR_ONLINE_TICKET is unset or empty.
bool load_online_config_from_env(OnlineConfig& out);

// Reconnection without restarting the game (docs/online/IE1-RECONNECT.md): the launcher's local
// tunnel answers GET <NTR_ONLINE_TICKET_URL> (loopback http:// only) with Authorization: Bearer
// <NTR_ONLINE_TICKET_KEY> by taking a new one-time ticket for the signed-in account.
enum class TicketFetchResult : uint8_t {
    Ok,           // ticket_out holds a fresh ticket
    Queued,       // the server is full (202): try again later
    Refused,      // 401/403: signed out, banned or a wrong key; retrying does not help
    Unavailable,  // no launcher endpoint, a timeout, or an answer that does not parse
};
TicketFetchResult fetch_launcher_ticket(std::string_view url, std::string_view key, std::string& ticket_out,
                                        uint32_t timeout_ms = 5000);

// Friends, blocks and reports from the game (docs/online/IE1-SOCIAL.md). They belong to the
// account, which only the launcher holds: GET <NTR_ONLINE_SOCIAL_URL> gives the lists below, POST
// asks for one action, both on the launcher's loopback address with NTR_ONLINE_TICKET_KEY.
struct SocialFriend {
    std::string id;            // the friendship, to remove it
    std::string character_id;  // the character shown for that friend
    std::string name;
    bool online = false;
    std::optional<uint32_t> map_id;
    std::optional<uint16_t> channel_id;
    std::string game;  // "ie1", "ie2": the game of that character; empty from an older launcher
    bool operator==(const SocialFriend&) const = default;
};
struct SocialRequest {
    std::string id;
    std::string character_id;
    std::string name;
    bool operator==(const SocialRequest&) const = default;
};
struct SocialClub {
    std::string id, name, tag;
    bool operator==(const SocialClub&) const = default;
};
struct SocialState {
    std::vector<SocialFriend> friends;
    std::vector<SocialRequest> incoming, outgoing;
    std::optional<SocialClub> club;
    std::vector<std::string> blocked;  // character IDs
    bool operator==(const SocialState&) const = default;
};
inline constexpr size_t kMaxSocialEntries = 200;  // per list

enum class SocialAction : uint8_t { AddFriend, Accept, Decline, RemoveFriend, Block, Report };
struct SocialAsk {
    SocialAction action = SocialAction::AddFriend;
    std::string id;            // Accept, Decline, RemoveFriend: the friendship
    std::string character_id;  // AddFriend, Block, Report
    std::string name;          // for the message shown afterwards; never sent
    std::string category;      // Report: harassment, chat, cheating, username, impersonation, other
    std::string excerpt;       // Report: what the player wrote last ("" when nothing)
    std::string channel;       // Report: where ("" when not from the chat)
};
bool parse_social_state(std::string_view json, SocialState& out);
std::string social_ask_json(const SocialAsk& ask);

struct LauncherAnswer {
    int status = 0;     // 0: the launcher did not answer
    std::string body;
};
// One HTTP request to the launcher's tunnel (loopback http:// only, any other address is refused):
// GET when `body` is empty, else POST with that JSON.
LauncherAnswer launcher_request(std::string_view url, std::string_view key, std::string_view body, uint32_t timeout_ms,
                                size_t max_answer = 256 * 1024);

// Validates server_url: accepts wss:// to any valid host and ws:// strictly to
// loopback (127.0.0.1, localhost, [::1]). Rejects remote ws://, localhost.evil.*,
// userinfo (@), control characters, and malformed ports.
bool parse_and_validate_server_url(std::string_view url, ParsedServerUrl& out);

// --- Crypto & RFC 6455 WebSocket primitives --------------------------------------

std::array<uint8_t, 20> sha1_digest(const uint8_t* data, size_t len) noexcept;
std::string base64_encode(const uint8_t* data, size_t len);
bool base64_decode(std::string_view input, std::vector<uint8_t>& out);
bool csprng_bytes(uint8_t* out, size_t len) noexcept;
std::string ws_compute_accept_key(std::string_view client_key);

std::string ws_build_handshake_request(const ParsedServerUrl& url,
                                       std::string_view client_key,
                                       std::string_view engine_version);
bool ws_validate_handshake_response(std::string_view response_headers,
                                    std::string_view expected_accept);

enum class WsOpcode : uint8_t {
    Continuation = 0x0,
    Text = 0x1,
    Binary = 0x2,
    Close = 0x8,
    Ping = 0x9,
    Pong = 0xA,
};

struct WsFrame {
    WsOpcode opcode = WsOpcode::Text;
    std::vector<uint8_t> payload;
};

enum class WsDecodeStatus : uint8_t {
    NeedMoreData,
    FrameReady,
    ProtocolViolation,
    FrameTooLarge,
};

bool ws_encode_frame(WsOpcode opcode,
                     const uint8_t* payload,
                     size_t len,
                     bool mask,
                     const uint8_t mask_key[4],
                     std::vector<uint8_t>& out);

bool ws_encode_client_frame(WsOpcode opcode,
                            const uint8_t* payload,
                            size_t len,
                            std::vector<uint8_t>& out);

class WsFrameDecoder {
public:
    explicit WsFrameDecoder(size_t max_frame_bytes = kMaxWsFrameBytes,
                            bool require_unmasked = true) noexcept;

    void reset() noexcept;
    bool append(const uint8_t* data, size_t len);
    WsDecodeStatus next_frame(WsFrame& out);

private:
    size_t max_frame_bytes_ = kMaxWsFrameBytes;
    bool require_unmasked_ = true;
    std::vector<uint8_t> buf_;
    size_t read_pos_ = 0;

    bool in_fragment_ = false;
    WsOpcode fragment_opcode_ = WsOpcode::Text;
    std::vector<uint8_t> fragment_buf_;
};

// --- Transport interface (plain loopback socket + injectable TLS backend) --------

enum class TransportIoResult : uint8_t {
    Ok,
    WouldBlock,
    Closed,
    Disconnected,
};

class OnlineTransport {
public:
    virtual ~OnlineTransport() = default;
    virtual bool connect(const ParsedServerUrl& url, uint32_t timeout_ms) = 0;
    virtual void close() = 0;
    virtual bool is_connected() const = 0;
    virtual TransportIoResult read_nonblocking(uint8_t* buf, size_t cap, size_t& out_bytes) = 0;
    virtual TransportIoResult write_nonblocking(const uint8_t* buf, size_t len, size_t& out_bytes) = 0;
    virtual bool poll_ready(uint32_t timeout_ms, bool want_write) = 0;
    virtual void wake() {}
};

// Plain non-blocking TCP socket transport (POSIX + Winsock2). Refuses wss://
// endpoints and non-loopback hosts; intended for loopback tests and local
// launcher TLS proxy endpoints.
class PlainSocketTransport final : public OnlineTransport {
public:
    PlainSocketTransport() noexcept;
    ~PlainSocketTransport() override;

    PlainSocketTransport(const PlainSocketTransport&) = delete;
    PlainSocketTransport& operator=(const PlainSocketTransport&) = delete;

    bool connect(const ParsedServerUrl& url, uint32_t timeout_ms) override;
    void close() override;
    bool is_connected() const override;
    TransportIoResult read_nonblocking(uint8_t* buf, size_t cap, size_t& out_bytes) override;
    TransportIoResult write_nonblocking(const uint8_t* buf, size_t len, size_t& out_bytes) override;
    bool poll_ready(uint32_t timeout_ms, bool want_write) override;
    void wake() override;

private:
    struct SocketState;
    std::unique_ptr<SocketState> sock_;
};

using OnlineTransportFactory =
    std::function<std::unique_ptr<OnlineTransport>(const ParsedServerUrl&)>;

// --- Remote overworld presence & interpolation tracker ---------------------------

struct RemotePlayerState {
    std::string character_id;
    std::string name;
    Cartridge cartridge = Cartridge::Ie1Fr;
    uint32_t map_id = 0;
    uint16_t channel_id = 0;

    float prev_x = 0.0f;
    float prev_y = 0.0f;
    float prev_z = 0.0f;
    float target_x = 0.0f;
    float target_y = 0.0f;
    float target_z = 0.0f;
    float render_x = 0.0f;
    float render_y = 0.0f;
    float render_z = 0.0f;

    uint8_t facing = 0;
    uint8_t anim = 0;
    bool busy = false;

    uint16_t sprite_id = 0;
    Ie1Avatar avatar{};  // drawn instead of sprite_id when present and on the local cartridge
    std::string club_tag;

    uint64_t prev_update_ms = 0;
    uint64_t last_update_ms = 0;
    uint64_t interp_window_ms = kDefaultInterpWindowMs;
};

class RemotePlayerTracker {
public:
    explicit RemotePlayerTracker(size_t max_players = kDefaultMaxTrackedPlayers,
                                 uint64_t stale_timeout_ms = kDefaultStalePlayerTimeoutMs,
                                 uint64_t default_interp_ms = kDefaultInterpWindowMs) noexcept;

    void clear() noexcept;
    void set_local_context(std::string local_character_id, uint32_t map_id, uint16_t channel_id);
    void apply_presence_snapshot(const ServerPresenceSnapshot& snapshot, uint64_t now_ms);
    bool apply_player_moved(const PlayerPresence& presence, uint64_t now_ms);
    bool apply_player_left(std::string_view character_id);
    bool set_player_visuals(std::string_view character_id, uint16_t sprite_id, std::string club_tag);
    void apply_server_message(const ServerMessage& msg, uint64_t now_ms);

    // Evicts stale entities and linearly interpolates remaining players toward target positions.
    size_t tick(uint64_t now_ms);

    size_t count() const noexcept { return players_.size(); }
    size_t max_players() const noexcept { return max_players_; }
    uint32_t current_map_id() const noexcept { return current_map_id_; }
    uint16_t current_channel_id() const noexcept { return current_channel_id_; }
    const std::vector<RemotePlayerState>& players() const noexcept { return players_; }
    const RemotePlayerState* find(std::string_view character_id) const noexcept;

private:
    size_t max_players_ = kDefaultMaxTrackedPlayers;
    uint64_t stale_timeout_ms_ = kDefaultStalePlayerTimeoutMs;
    uint64_t default_interp_ms_ = kDefaultInterpWindowMs;

    bool has_context_ = false;
    std::string local_character_id_;
    uint32_t current_map_id_ = 0;
    uint16_t current_channel_id_ = 0;
    std::vector<RemotePlayerState> players_;
};

// --- Real-time PvP match session client state machine (Roadmap 5.3) --------------

enum class MatchLocalRole : uint8_t {
    None,
    Home,
    Away,
    Spectator,
};

struct PendingMatchChallenge {
    std::string challenge_id;
    std::string from_character_id;
    std::string from_name;
    Cartridge from_cartridge = Cartridge::Ie1Fr;

    bool operator==(const PendingMatchChallenge&) const = default;
};

struct RelayedMatchFrame {
    std::string from_character_id;
    MatchSide side = MatchSide::Home;
    uint64_t server_seq = 0;
    MatchFrame frame;

    bool operator==(const RelayedMatchFrame&) const = default;
};

struct RealtimeMatchState {
    bool active = false;
    bool completed = false;
    bool reconnect_pending = false;

    std::string match_id;
    uint64_t rng_seed = 0;
    MatchMode mode = MatchMode::Friendly;
    bool rated = false;
    MatchLocalRole local_role = MatchLocalRole::None;

    std::string home_character_id;
    std::string home_name;
    Cartridge home_cartridge = Cartridge::Ie1Fr;
    std::string away_character_id;
    std::string away_name;
    Cartridge away_cartridge = Cartridge::Ie1Fr;

    MatchPhase phase = MatchPhase::Warmup;
    uint8_t score_home = 0;
    uint8_t score_away = 0;
    uint32_t tick = 0;
    size_t spectator_count = 0;
    int64_t started_at_ms = 0;

    bool home_connected = true;
    bool away_connected = true;
    bool opponent_disconnected = false;
    uint64_t opponent_disconnect_grace_secs = 0;

    uint64_t local_seq = 0;
    uint64_t last_ack_seq = 0;
    uint64_t last_server_seq = 0;
    uint32_t last_local_tick = 0;

    uint8_t desync_warning_count = 0;
    uint8_t max_desync_mismatches = kMatchMaxDesyncMismatches;
    uint32_t last_desync_tick = 0;
    bool desync_aborted = false;

    MatchStatus final_status = MatchStatus::Active;
    int32_t elo_delta = 0;
    int32_t new_elo = 0;
    std::string spectate_end_reason;

    uint64_t relayed_frames_received = 0;
    uint64_t relayed_frames_dropped = 0;
    uint64_t relayed_frames_rejected = 0;

    bool is_participant() const noexcept {
        return active && (local_role == MatchLocalRole::Home || local_role == MatchLocalRole::Away);
    }
    bool is_spectator() const noexcept {
        return active && local_role == MatchLocalRole::Spectator;
    }
    std::optional<MatchSide> local_side() const noexcept {
        if (local_role == MatchLocalRole::Home) return MatchSide::Home;
        if (local_role == MatchLocalRole::Away) return MatchSide::Away;
        return std::nullopt;
    }
};

// Thread-safe, bounded-memory, SDL-free client state machine for real-time IE1 PvP
// matches. Default construction performs zero heap allocations (strict Solo dormancy).
class MatchSessionClient {
public:
    explicit MatchSessionClient(size_t relay_ring_capacity = kMatchRelayRingCapacity,
                                size_t pending_history_capacity = kMatchPendingFrameHistoryCapacity) noexcept;

    MatchSessionClient(const MatchSessionClient&) = delete;
    MatchSessionClient& operator=(const MatchSessionClient&) = delete;

    void reset() noexcept;

    // Applies an authoritative ServerMessage to the match state machine and bounded ring.
    // Returns true if the message belonged to the match protocol and was handled.
    bool apply_server_message(const ServerMessage& msg);

    // Builds the next monotonic outbound MatchFrame for an active participant match:
    // enforces monotonic seq, non-decreasing tick <= kMaxMatchTicks, strict DS stylus
    // clamping to [0..255] x [0..191], automatic FNV-1a state_hash at 60-tick checkpoints,
    // and bounded unacknowledged frame retention for seamless MatchReconnect replay.
    bool build_local_frame(uint32_t tick,
                           uint32_t input_bits,
                           uint16_t stylus_x,
                           uint16_t stylus_y,
                           MatchActionKind action_kind,
                           const uint8_t* ram_snapshot,
                           size_t ram_snapshot_len,
                           std::optional<uint64_t> state_hash_override,
                           MatchFrame& out_frame);

    // Synchronizes an externally built ClientMatchFrame into local sequence / unack history.
    void record_sent_frame(const MatchFrame& frame);

    // Marks transport drop during an active participant match so reconnect can trigger MatchReconnect.
    void mark_transport_disconnected() noexcept;

    // Returns match_id when a participant match awaits MatchReconnect after a transport drop.
    std::string pending_reconnect_match_id() const;

    // Collects all retained unacknowledged frames (seq > last_ack_seq) in ascending seq order.
    size_t collect_replay_frames(std::vector<MatchFrame>& out) const;

    // Queries & bounded ring drain.
    bool has_active_match() const noexcept;
    bool is_participant() const noexcept;
    bool is_spectator() const noexcept;
    RealtimeMatchState state() const;
    size_t relayed_queue_size() const noexcept;
    size_t unacked_frame_count() const noexcept;
    bool poll_relayed_frame(RelayedMatchFrame& out);
    size_t drain_relayed_frames(std::vector<RelayedMatchFrame>& out, size_t max_count = 64);

    // Bounded incoming direct friendly match challenges.
    std::optional<PendingMatchChallenge> latest_challenge() const;
    bool dismiss_challenge(std::string_view challenge_id);

private:
    void apply_snapshot_locked(const MatchSessionSnapshot& snap, MatchLocalRole role);
    void prune_acked_locked(uint64_t ack_seq);
    void record_unacked_locked(const MatchFrame& frame);
    bool push_relayed_locked(RelayedMatchFrame frame);
    void clear_rings_locked() noexcept;

    mutable std::mutex mu_;
    size_t relay_cap_ = kMatchRelayRingCapacity;
    size_t pending_cap_ = kMatchPendingFrameHistoryCapacity;

    RealtimeMatchState state_;
    // Per-side (Home=0, Away=1) high-water marks: each participant's WS task emits strictly
    // monotonic server_seq and frame.seq, while Home and Away may interleave for spectators.
    std::array<uint64_t, 2> last_relayed_server_seq_{0, 0};
    std::array<uint64_t, 2> last_relayed_frame_seq_{0, 0};

    // Fixed-capacity ring backed by std::vector (0 heap allocs until first active match).
    std::vector<RelayedMatchFrame> relay_ring_;
    size_t relay_head_ = 0;
    size_t relay_count_ = 0;

    // Bounded ascending-seq history of unacknowledged local MatchFrames for replay on reconnect.
    std::vector<MatchFrame> unacked_frames_;
    std::vector<PendingMatchChallenge> pending_challenges_;
};

// --- Non-blocking OnlineBridge ---------------------------------------------------

enum class OnlineState : uint8_t {
    Dormant,
    Connecting,
    Authenticating,
    Queued,
    Connected,
    Disconnected,
};

struct OnlineBridgeOptions {
    uint32_t connect_timeout_ms = 5000;
    uint32_t handshake_timeout_ms = 5000;
    uint32_t keepalive_interval_ms = 5000;  // 0 disables periodic ClientPing
    // A connected server that says nothing for this long (not even to a ping) is gone: the
    // connection is closed and the reconnection starts. TCP alone would wait for many minutes.
    uint32_t dead_peer_ms = 30000;          // 0, or no ping: never
    OnlineTransportFactory transport_factory;
    // The digest of the game's data for `hello` (game_digest.h): false while it is being worked
    // out. Asked before connecting, on the bridge's thread, for game_data_wait_ms at most.
    std::function<bool(std::string&)> game_data{};
    uint32_t game_data_wait_ms = 30000;
};

struct OnlineStats {
    uint64_t messages_sent = 0;
    uint64_t messages_received = 0;
    uint64_t bytes_sent = 0;
    uint64_t bytes_received = 0;
    uint64_t send_dropped = 0;
    uint64_t recv_dropped = 0;
    uint64_t decode_rejected = 0;
    int64_t last_rtt_ms = -1;
    uint64_t quiet_ms = 0;  // connected: since the server's last word
};

class OnlineBridge {
public:
    // Default-constructed bridge is strictly dormant: zero heap allocations,
    // zero threads, zero sockets.
    OnlineBridge() noexcept;
    ~OnlineBridge();

    OnlineBridge(const OnlineBridge&) = delete;
    OnlineBridge& operator=(const OnlineBridge&) = delete;

    // Reads NTR_ONLINE_SERVER + NTR_ONLINE_TICKET from environment.
    // Returns false immediately with zero allocations when unset (Solo mode).
    bool start_from_env(OnlineBridgeOptions options = {});

    // Starts the bridge with explicit configuration. Validates URL and ticket
    // before allocating state or spawning the background I/O thread.
    bool start(OnlineConfig config, OnlineBridgeOptions options = {});

    // Reconnects using a fresh one-time ticket while preserving active real-time match
    // state and unacknowledged frames, automatically sending MatchReconnect on Welcome
    // and replaying unacknowledged frames upon MatchReconnected.
    bool reconnect(OnlineConfig config, OnlineBridgeOptions options = {});

    // Sends a clean WebSocket Close frame (if connected), stops and joins the
    // I/O thread, wipes ticket bytes, and returns to Dormant state.
    void stop();

    // Lock-free checks safe to call every game frame.
    bool is_active() const noexcept {
        return state_.load(std::memory_order_acquire) != OnlineState::Dormant;
    }
    OnlineState state() const noexcept { return state_.load(std::memory_order_acquire); }

    // Non-blocking outbound enqueue (bounded at kSendQueueCapacity).
    bool send(const ClientMessage& msg);
    bool send_move(uint32_t map_id, float x, float y, float z, uint8_t dir, uint8_t anim, bool busy = false);
    bool send_chat(ChatChannel channel, std::string text);
    bool send_ping(uint64_t seq);

    // Real-time PvP match outbound helpers (Roadmap 5.3; dormant no-op returning false in Solo).
    bool send_join_matchmaking(MatchMode mode);
    bool send_leave_matchmaking();
    bool send_match_challenge(std::string target_character_id);
    bool send_match_challenge_respond(std::string challenge_id, bool accept, std::optional<std::string> reason = std::nullopt);
    bool send_match_frame(uint32_t tick,
                          uint32_t input_bits,
                          uint16_t stylus_x,
                          uint16_t stylus_y,
                          MatchActionKind action_kind = MatchActionKind::Input,
                          const uint8_t* ram_snapshot = nullptr,
                          size_t ram_snapshot_len = 0,
                          std::optional<uint64_t> state_hash_override = std::nullopt);
    bool send_match_goal_event(uint32_t tick, MatchSide scorer_side);
    bool send_match_phase_event(uint32_t tick, MatchPhase next_phase);
    bool send_match_spectate(std::string match_id);
    bool send_match_leave_spectate();
    bool send_match_reconnect(std::string match_id = {});
    bool send_submit_match_result(uint8_t my_score, uint8_t opponent_score, bool forfeited = false);

    // Non-blocking inbound dequeue (bounded at kRecvQueueCapacity).
    bool poll_message(ServerMessage& out);
    size_t drain_messages(std::vector<ServerMessage>& out, size_t max_count = 64);

    // Thread-safe real-time match state & bounded relayed frame ring accessors.
    RealtimeMatchState match_state() const;
    std::optional<PendingMatchChallenge> pending_match_challenge() const;
    bool poll_relayed_match_frame(RelayedMatchFrame& out);
    size_t drain_relayed_match_frames(std::vector<RelayedMatchFrame>& out, size_t max_count = 64);

    OnlineStats stats() const noexcept;

private:
    struct Impl;
    std::atomic<OnlineState> state_{OnlineState::Dormant};
    std::unique_ptr<Impl> impl_;
};

}  // namespace ntr::online
