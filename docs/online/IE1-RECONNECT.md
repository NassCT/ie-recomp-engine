# IE1 Online: Reconnecting Without Restarting the Game

Roadmap `5.2`. When the WebSocket to the gateway drops (Wi-Fi, a server restart, a deploy), the game reconnects by
itself: the player keeps the map, the party and the match in progress (`match_reconnect` within the server's 30 s
grace window, as before).

## Why the launcher is asked

Gateway tickets are one-time and live 60 s (`POST /v1/online/ticket`); the game never holds the account's tokens.
So the game asks the launcher, which is signed in, for a new ticket. The launcher's local tunnel only copies bytes
once the WebSocket is open: it cannot replace the ticket inside `hello` without parsing frames, so the game opens a
**new** WebSocket itself with the new ticket.

## Engine side (done)

- `fetch_launcher_ticket(url, key, ticket)` ([`online_bridge.h`](../../runtime/include/ntr/online_bridge.h)):
  `GET <url>` over plain HTTP/1.1 to a **loopback** address only (`http://127.0.0.1:<port>/...`), with
  `Authorization: Bearer <key>`, 5 s at most. `200` + `{"ticket":"iet_..."}`: a ticket; `202`: the server is full
  (queued), try later; `401`/`403`: refused, stop; anything else: unavailable, try later. The key and the ticket are
  zeroed after use and never logged.
- `OnlineReconnectPolicy` ([`ie1_online_hooks.h`](../../runtime/include/ntr/ie1_online_hooks.h)): after a drop,
  tries after 1, 2, 4, 8, 15 then every 30 s, 24 tries at most (about 10 minutes); a `welcome` starts over. It stops
  for good on `session_replaced`, `account_banned`, `unsupported_protocol`, `bad_engine_version`, `game_data_modified`,
  `game_update_required`, or when the
  launcher refuses a ticket.
- `OnlineSessionController::tick` runs it while the bridge is `Disconnected`: the ticket is fetched on a worker
  thread (the game never waits), then `reconnect_session` opens the new connection to the same server URL and
  channel. Notices: "Reconnecting...", "Reconnected", or "Disconnected" when it stops.
- **A server that goes silent** (cable pulled out, Wi-Fi lost without an error): TCP alone would wait for many
  minutes. The game pings every 5 s (`keepalive_interval_ms`); after 9 s without a word the badge says « The
  connection does not answer… » in yellow, after 30 s (`dead_peer_ms`) the connection is closed and the tries
  above start. Seen with two IE2 games and a relay that stops passing bytes: back by itself after 36 s of silence.
- Without `NTR_ONLINE_TICKET_URL`/`NTR_ONLINE_TICKET_KEY` (an older launcher) nothing changes: a drop stays a drop.
- Test: `test_reconnect` in `tools/tests/cpp/ie1_online_hooks_test.cpp` (the policy's timing, the HTTP answers
  against a local endpoint, and a full loop: welcomed, dropped, new ticket, welcomed again on a new connection).

## What the launcher must add (`src-tauri/src/online_tunnel.rs` and where the game is started)

1. When starting an online game, make a random key per launch (32 bytes from the OS, hex) and pass two more
   environment variables next to `NTR_ONLINE_SERVER` and `NTR_ONLINE_TICKET`:
   - `NTR_ONLINE_TICKET_URL=http://127.0.0.1:<tunnel port>/v1/online/ticket-refresh`
   - `NTR_ONLINE_TICKET_KEY=<the key>`
2. In the tunnel's request handling (`handle`, which already reads the request head): a request whose path is
   `/v1/online/ticket-refresh`, method `GET`, from a loopback peer, is **not** forwarded. If its
   `Authorization: Bearer` value equals the key (constant-time comparison), the launcher calls
   `POST /v1/online/ticket` with the account's access token (refreshing it first if needed) and answers the game with
   the server's status and JSON body as they are (`200` `{"ticket", "ws_path", ...}` or `202` queued), with
   `Content-Length` and `Connection: close`. A wrong or missing key: `401`, nothing else. The signed-out case
   (no account, revoked device): `401`. At most one request per second (the game asks far less).
3. Keep the tunnel listening for the whole game session (it already does), since the new WebSocket goes through it
   too.
4. Never log the key or the ticket. The key dies with the game process.

The tunnel does not need to understand WebSocket frames: the game does the reconnection.
