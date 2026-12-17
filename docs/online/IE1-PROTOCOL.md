# IE1 Online Client Protocol & Bridge (`ie-protocol` v1)

Roadmap `5.2` (Decisions `0007` and `0012`).

This document describes the engine-side IE1 online client foundation in
[`runtime/include/ntr/online_bridge.h`](../../runtime/include/ntr/online_bridge.h) and
[`runtime/src/online_bridge.cpp`](../../runtime/src/online_bridge.cpp), aligned 1:1 with
`ie-recomp-server/crates/ie-protocol` (`PROTOCOL_VERSION = 1`).

Only numeric IDs, coordinates, and player-chosen text travel on the wire — never game code,
ROM assets, or copyrighted tables.

## 1. Strict Solo Isolation

Online multiplayer is opt-in per launch and completely dormant in Solo mode:

- Default-constructed `ntr::online::OnlineBridge` stays in `OnlineState::Dormant` with
  **zero heap allocations, zero background threads, and zero open sockets**.
- Activation requires BOTH environment variables to be explicitly provided by the launcher
  (or an explicit `OnlineBridge::start(config)` call):
  - `NTR_ONLINE_SERVER`: Gateway WebSocket URL.
  - `NTR_ONLINE_TICKET`: Short-lived one-time session ticket (`iet_...`) issued by the
    launcher via `POST /v1/online/ticket`.
  - `NTR_ONLINE_CHARACTER_ID` *(optional)*: Character hint (server `welcome` is authoritative).
  - `NTR_ONLINE_CHANNEL_ID` *(optional)*: Preferred initial channel ID (`1..65535`; `0` keeps
    the server-assigned channel).
- **URL policy (`parse_and_validate_server_url`)**:
  - Remote connections **MUST** use `wss://`.
  - Plaintext `ws://` is accepted **exclusively** for exact loopback hosts (`127.0.0.1`,
    `localhost`, `[::1]`) to support local loopback tests and local launcher TLS proxies.
  - Remote plaintext `ws://`, spoofed loopback suffixes (`localhost.evil.com`,
    `127.0.0.1.evil.com`, `sub.localhost`), userinfo (`@`), fragments (`#`), invalid ports,
    and ASCII control characters (CRLF injection) are strictly rejected.
- **Secret hygiene**: Session tickets are never logged, and their memory buffers are zeroed
  immediately after framing the initial `hello` message and on bridge shutdown.

## 2. Transport Layer & TLS Architecture (`OnlineTransport`)

The client implements RFC 6455 framing and HTTP/1.1 WebSocket Upgrade in pure C++20 with zero
external dependencies:

- **Clean-room crypto**: Embedded FIPS 180-4 SHA-1 and RFC 4648 Base64 verify
  `Sec-WebSocket-Accept` in constant time (`Base64(SHA-1(key + GUID))`).
- **CSPRNG masking**: Client-to-server frames are always masked using OS cryptographic
  randomness (`getrandom` / `/dev/urandom` on Unix, `arc4random_buf` on BSD/macOS,
  `BCryptGenRandom` on Windows).
- **Memory bounds**:
  - Incoming and outgoing WebSocket frames are capped at `kMaxWsFrameBytes` (64 KiB; note the
    server gateway enforces a 16 KiB inbound frame limit).
  - HTTP upgrade headers are capped at 8 KiB.
  - JSON parser enforces UTF-8 validity, max depth 32, and max 4096 AST nodes per frame.
  - Background I/O queues are bounded (`send_queue` cap 128, `recv_queue` cap 256) so game
    frames never block or grow unboundedly under packet bursts.
- **Separated TLS backend (`OnlineTransport`)**:
  - `PlainSocketTransport` (non-blocking POSIX / Winsock2 TCP socket) refuses `wss://` and
    non-loopback hosts so cleartext traffic can never leak to remote endpoints.
  - Production `wss://` connections plug into `OnlineBridgeOptions::transport_factory` without
    pulling OpenSSL into the engine build kit. Two clean deployment paths are supported:
    1. **Local launcher TLS proxy** (zero extra engine dependencies): the Rust Tauri launcher
       terminates TLS (`rustls` / QUIC `4433/udp` or `wss://`) and exposes an authenticated
       ephemeral `ws://127.0.0.1:<port>/v1/online/ws` tunnel to the child game process.
    2. **Native TLS `OnlineTransport` backend**: inject a platform TLS implementation
       (Schannel on Windows, SecureTransport on macOS, or an embedded Rust/TLS static library)
       via `OnlineBridgeOptions::transport_factory`.

## 3. Wire Protocol (`ie-protocol` v1)

All real-time gateway messages are UTF-8 JSON objects carried inside RFC 6455 Text frames
(`GET /v1/online/ws`). Top-level messages are internally tagged with `"type"` (`snake_case`).
Chat channels are internally tagged with `"kind"` (`snake_case`).

### 3.1 Supported Cartridges (`Cartridge`)

European IE1 cartridges share the online world (Japanese `YEEJ` is excluded):

| Variant | Wire code | Language |
|---|---|---|
| `Cartridge::Ie1Fr` | `"YEEF"` | `"fr"` |
| `Cartridge::Ie1En` | `"YEEP"` | `"en"` |
| `Cartridge::Ie1It` | `"YEEI"` | `"it"` |

### 3.2 `ClientMessage` (Client -> Gateway)

| `"type"` | Fields | Notes |
|---|---|---|
| `"hello"` | `protocol_version` (`1`), `ticket`, `engine_version` | Must be the first frame (5 s server timeout) |
| `"ping"` | `seq` (`u64`) | Heartbeat / RTT measurement |
| `"move"` | `map_id` (`<= 4096`), `x`, `y`, `z` (`|c| <= 100000`), `dir` (`u8`), `anim` (`u8`), `busy` (`bool`, default `false`) | ~10 Hz overworld update |
| `"switch_channel"` | `channel_id` (`u16`) | Switch map channel (max 50 players/channel) |
| `"chat"` | `channel` (`ChatChannel`), `text` (`<= 300` chars) | Filtered server-side; `global`/`private` blocked under 16 |
| `"create_room"` | `kind` (`friendly_match`\|`ranked_match`\|`trade`\|`coop_challenge`), `max_players` (`2..4`) | Returns 6-char room code |
| `"join_room"` | `code` | Join existing room |
| `"leave_room"` | *(none)* | Leave current room |
| `"room_relay"` | `payload_b64` (`<= 6144` chars) | Opaque lockstep / wireless relay packet |
| `"join_matchmaking"` | `mode` (`friendly`\|`ranked`) | Enter matchmaking queue |
| `"leave_matchmaking"` | *(none)* | Leave matchmaking queue |
| `"submit_match_result"` | `match_id`, `my_score` (`<= 99`), `opponent_score` (`<= 99`), `forfeited` (`bool`, default `false`) | Dual-report server adjudication |
| `"trade_set_offer"` | `items` (`<= 8` entries of `{kind, item_id, qty 1..99}`) | Resets both players' ready/confirmed flags |
| `"trade_set_ready"` | `ready` (`bool`) | Phase 1 lock-in |
| `"trade_confirm"` | *(none)* | Phase 2 final confirmation at matching revision |
| `"party_invite"` | `target_character_id` | Invite up to 4 members |
| `"party_respond"` | `party_id`, `accept` (`bool`) | Accept or decline invitation |
| `"party_leave"` | *(none)* | Leave current party |
| `"party_kick"` | `target_character_id` | Leader only |
| `"party_sync_channel"` | *(none)* | Move to leader's map channel |

### 3.3 `ChatChannel` (`"kind"` tag)

- `{"kind":"local","map_id":<u32>}`
- `{"kind":"language","lang":"fr"|"en"|"it"}`
- `{"kind":"global"}` *(restricted under 16)*
- `{"kind":"private","to_character_id":"<uuid>"}` *(restricted under 16)*
- `{"kind":"room","room_id":"<uuid>"}`
- `{"kind":"party","party_id":"<uuid>"}`
- `{"kind":"club","club_id":"<uuid>"}`

### 3.4 `ServerMessage` (Gateway -> Client)

| `"type"` | Fields | Notes |
|---|---|---|
| `"welcome"` | `character_id`, `name`, `cartridge`, `map_id`, `channel_id`, `online_players`, `max_players`, `chat_restricted_by_age` | Authentication succeeded; bridge transitions to `Connected` |
| `"queued"` | `position`, `queue_len`, `online_players`, `max_players`, `estimated_wait_secs` | Server cap reached; bridge transitions to `Queued` |
| `"pong"` | `seq`, `server_time_ms` (`i64`) | Updates `OnlineStats::last_rtt_ms` |
| `"presence_snapshot"` | `map_id`, `channel_id`, `players` (`PlayerPresence[]`) | Full map channel roster |
| `"player_moved"` | Flattened `PlayerPresence` (`character_id`, `name`, `cartridge`, `map_id`, `channel_id`, `x`, `y`, `z`, `dir`, `anim`, `busy`) | Incremental peer update |
| `"player_left"` | `character_id` | Peer left map/channel or disconnected |
| `"chat_message"` | `id`, `channel`, `from_character_id`, `from_name`, `text`, `sent_at_ms` | Filtered chat broadcast |
| `"room_joined"` | `room_id`, `code`, `kind`, `host_character_id`, `members`, `max_players` | Room join confirmation |
| `"room_updated"` | `room_id`, `code`, `host_character_id`, `members` | Roster or host change |
| `"room_left"` | `room_id` | Left room |
| `"room_relayed"` | `from_character_id`, `payload_b64` | Relayed peer payload |
| `"matchmaking_queued"` | `mode`, `queue_size` | Queued for match |
| `"match_found"` | `match_id`, `room_code`, `opponent` (`{character_id, name, cartridge, elo}`), `mode` | Opponent paired |
| `"match_completed"` | `match_id`, `status` (`active`\|`completed`\|`disputed`\|`cancelled`), `elo_delta`, `new_elo` | Adjudication outcome |
| `"trade_state_updated"` | `room_id`, `revision` (`u64`), `participants` (`{character_id, items, ready, confirmed}[]`) | Escrow state update |
| `"trade_completed"` | `trade_id`, `received` (`TradeItem[]`) | Atomic escrow commit |
| `"trade_cancelled"` | `room_id`, `reason` | Escrow cancelled |
| `"party_invited"` | `party_id`, `from_character_id`, `from_name` | Incoming party invite |
| `"party_updated"` | `party_id`, `leader_character_id`, `members` (`{character_id, name, cartridge, map_id, channel_id}[]`) | Party roster update |
| `"party_disbanded"` | `party_id`, `reason` | Party dissolved |
| `"friend_status_changed"` | `character_id`, `online`, `map_id` (`u32\|null`), `channel_id` (`u16\|null`) | Real-time friend presence |
| `"error"` | `code`, `message` | Gateway rejection notice |

## 4. Overworld Presence & Interpolation (`RemotePlayerTracker`)

`RemotePlayerTracker` maintains deterministic remote player state for the active map channel:

- **Hard cap**: Bounded to `kDefaultMaxTrackedPlayers` (64) tracked remote entities for a
  predictable memory and rendering budget.
- **Self-exclusion & zone isolation**: Automatically excludes the local `character_id` from
  `welcome` and clears entities when switching `map_id` or `channel_id`.
- **Linear interpolation**: Smoothly interpolates `(render_x, render_y, render_z)` between
  updates (clamped `[50 ms, 250 ms]` window, defaulting to `100 ms` for ~10 Hz updates) and
  snaps immediately on teleport-sized jumps (`> 50` world units).
- **Stale eviction**: Entities without updates for `kDefaultStalePlayerTimeoutMs` (10 s) are
  evicted during `tick(now_ms)`.

## 5. Log Hygiene

Per the RecompLauncher troubleshooting scanner rule, all `[online]` log lines avoid the
trigger words `missing`, `not found`, `error`, and `failed` (using `rejected`, `unavailable`,
`disconnected`, or `timed out` instead), and never print credentials or tokens.
