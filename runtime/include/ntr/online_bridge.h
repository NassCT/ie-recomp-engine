// IE1 online multiplayer client protocol codec, RFC 6455 WebSocket transport,
// non-blocking background bridge, and remote overworld player tracker.
//
// Strictly dormant in Solo mode: unless explicitly launched with valid online
// credentials (NTR_ONLINE_SERVER + NTR_ONLINE_TICKET or explicit start()),
// OnlineBridge performs zero heap allocations, starts zero threads, and opens
// zero sockets. Wire types match ie-recomp-server/crates/ie-protocol v1.
#pragma once

#include <array>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <variant>
#include <vector>

namespace ntr::online {

// --- Protocol constants (aligned 1:1 with ie-recomp-server/crates/ie-protocol) ---

inline constexpr uint16_t kProtocolVersion = 1;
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

// Client transport and queue safety bounds.
inline constexpr size_t kMaxWsFrameBytes = 64 * 1024;
inline constexpr size_t kServerMaxWsFrameBytes = 16 * 1024;
inline constexpr size_t kSendQueueCapacity = 128;
inline constexpr size_t kRecvQueueCapacity = 256;
inline constexpr size_t kDefaultMaxTrackedPlayers = 64;
inline constexpr uint64_t kDefaultStalePlayerTimeoutMs = 10000;
inline constexpr uint64_t kDefaultInterpWindowMs = 100;

// --- Shared wire enums and data types --------------------------------------------

enum class Cartridge : uint8_t {
    Ie1Fr,  // "YEEF"
    Ie1En,  // "YEEP"
    Ie1It,  // "YEEI"
    Ie1Es,  // "YEES"
};

const char* cartridge_code(Cartridge cartridge) noexcept;
const char* cartridge_language(Cartridge cartridge) noexcept;
bool parse_cartridge(std::string_view code, Cartridge& out) noexcept;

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

struct ClientSubmitMatchResult {
    std::string match_id;
    uint8_t my_score = 0;
    uint8_t opponent_score = 0;
    bool forfeited = false;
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
    ClientSubmitMatchResult,
    ClientTradeSetOffer,
    ClientTradeSetReady,
    ClientTradeConfirm,
    ClientPartyInvite,
    ClientPartyRespond,
    ClientPartyLeave,
    ClientPartyKick,
    ClientPartySyncChannel>;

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
    bool operator==(const ServerFriendStatusChanged&) const = default;
};

struct ServerError {
    std::string code;
    std::string message;
    bool operator==(const ServerError&) const = default;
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
    ServerMatchCompleted,
    ServerTradeStateUpdated,
    ServerTradeCompleted,
    ServerTradeCancelled,
    ServerPartyInvited,
    ServerPartyUpdated,
    ServerPartyDisbanded,
    ServerFriendStatusChanged,
    ServerError>;

// --- Zero-dependency JSON codec --------------------------------------------------

bool is_valid_utf8(std::string_view text) noexcept;
bool encode_client_message(const ClientMessage& msg, std::string& out_json);
bool decode_client_message(std::string_view json, ClientMessage& out_msg);
bool encode_server_message(const ServerMessage& msg, std::string& out_json);
bool decode_server_message(std::string_view json, ServerMessage& out_msg);

// --- Configuration & URL security validation -------------------------------------

struct OnlineConfig {
    std::string server_url;      // NTR_ONLINE_SERVER
    std::string ticket;          // NTR_ONLINE_TICKET (one-time token; never logged)
    std::string character_id;    // Optional NTR_ONLINE_CHARACTER_ID
    uint16_t channel_id = 0;     // Optional NTR_ONLINE_CHANNEL_ID (0 = server default)
    std::string engine_version;  // Optional override (defaults to NTR_ENGINE_VERSION)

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
    uint32_t keepalive_interval_ms = 15000;  // 0 disables periodic ClientPing
    OnlineTransportFactory transport_factory;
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

    // Non-blocking inbound dequeue (bounded at kRecvQueueCapacity).
    bool poll_message(ServerMessage& out);
    size_t drain_messages(std::vector<ServerMessage>& out, size_t max_count = 64);

    OnlineStats stats() const noexcept;

private:
    struct Impl;
    std::atomic<OnlineState> state_{OnlineState::Dormant};
    std::unique_ptr<Impl> impl_;
};

}  // namespace ntr::online
