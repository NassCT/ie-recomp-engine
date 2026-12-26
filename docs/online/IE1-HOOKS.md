# IE1 Online Overworld Hooks & Session Controller

Roadmap `5.2` (Decisions `0007` and `0012`).

This document describes the engine-side IE1 online session controller, version-aware ARM9 RAM
overworld reader, throttled movement publisher, and Online Mode HUD wired into `host.cpp`:

- Header: [`runtime/include/ntr/ie1_online_hooks.h`](../../runtime/include/ntr/ie1_online_hooks.h)
- Implementation: [`runtime/src/ie1_online_hooks.cpp`](../../runtime/src/ie1_online_hooks.cpp)
- Host integration: [`runtime/src/host.cpp`](../../runtime/src/host.cpp)
- Wire protocol & WebSocket transport: [`IE1-PROTOCOL.md`](IE1-PROTOCOL.md)

Only numeric map IDs, coordinates, animation/facing flags, and player-chosen text leave the
client — never game code, ROM assets, or copyrighted tables.

## 1. Strict Solo Mode Dormancy & Cartridge Scope

Online hooks are strictly opt-in per launch and 100% dormant in Solo mode:

- Default-constructed `ntr::online::OnlineSessionController` starts in `OnlineState::Dormant`
  with **zero heap allocations, zero background threads, zero open sockets, zero guest RAM
  polling, and zero HUD overlays**.
- `OnlineSessionController::start_from_env()` checks `NTR_ONLINE_SERVER` and `NTR_ONLINE_TICKET`
  first. When either variable is unset or empty, it returns `false` immediately with zero
  allocations and zero log lines.
- In [`runtime/src/host.cpp`](../../runtime/src/host.cpp):
  - `start_online_if_enabled()` runs at the end of `host_init()` (both windowed and headless).
  - `tick_online()` checks `if (!g_online.is_active()) return;` before touching `memory()` or
    `overlay_at()`.
  - `draw_online_hud()` checks `if (!g_online.is_active()) return;` before touching SDL.
  - `g_online.stop()` runs cleanly in `quit()`, `relaunch()`, and `abandon_setup()`.
- **European IE1 cartridge scope**: `is_ie1_online_cartridge()` accepts only European IE1 game
  codes and build IDs (`YEEF` / `ie1`, `YEEP` / `ie1en`, `YEEI` / `ie1it`, `YEES` / `ie1es`). IE2
  (`BEEF`, `BEBF`, `BEEP`, `BEBP`, `BEEI`, `BEBI`, `BEES`, `BEBS`, `ie2fr`, `ie2en`, `ie2it`,
  `ie2es`) and Japanese IE1 (`YEEJ`, `ie1jp`) are refused cleanly and have any supplied session
  ticket wiped from memory immediately. Exception for development: with `NTR_ONLINE_IE2=1` the French IE2
  cartridges (`BEEF`, `BEBF`) are accepted with IE2's address table ([`IE2-HOOKS.md`](IE2-HOOKS.md)).

## 2. Version-Aware Verified ARM9 RAM Table (`Ie1OverworldAddresses`)

All European IE1 builds share identical save-mirror layouts, overlay IDs, and engine struct
layouts, differing only by a constant BSS/overlay shift documented in
[`docs/modding/IE1-SAVE.md`](../modding/IE1-SAVE.md) and
[`runtime/src/game_ie1*.h`](../../runtime/src/game_ie1.h). Every overworld BSS symbol below was
**live-verified** on the compiled French game (`YEEF`, across `mr01b04`, `mr01i11`, and `mr01b51`,
all 8 movement directions, walk/run animations, NPC dialogues, in-engine cutscenes, and all pause
menus/subscreens) and **byte-verified** in the decompressed `arm9.bin` and `ov000.bin` binaries
(plus 345/345 unanimous `config/ie1*/dsd` relocation votes) across all four European cartridges:

| Field | Source | `YEEF` (`ie1`, FR) | `YEEP` (`ie1en`, EN, `-0x560`) | `YEEI` (`ie1it`, IT, `-0x200`) | `YEES` (`ie1es`, ES, `-0x120`) |
|---|---|---:|---:|---:|---:|
| `presence_overlay_area` | `NTR_PRESENCE_AREA` | `0x020FCD40` | `0x020FC7E0` | `0x020FCB40` | `0x020FCC20` |
| `movie_overlay_area` | `NTR_PRESENCE_MOVIE_AREA` | `0x021747A0` | `0x02174240` | `0x021745A0` | `0x02174680` |
| `story_overlay_id` / `title_overlay_id` / `movie_overlay_id` | `game_ie1*.h` | `0` / `3` / `88` | `0` / `3` / `88` | `0` / `3` / `88` | `0` / `3` / `88` |
| `save_ram_base` (save `0x0C0`) | `IE1-SAVE.md` | `0x020CACEC` | `0x020CA78C` | `0x020CAAEC` | `0x020CABCC` |
| `player_name_addr` (save `0x4C0`) | `IE1-SAVE.md` | `0x020CB0EC` | `0x020CAB8C` | `0x020CAEEC` | `0x020CAFCC` |
| `area_id_addr` (save `0x4EC`) | `IE1-SAVE.md` | `0x020CB118` | `0x020CABB8` | `0x020CAF18` | `0x020CAFF8` |
| `chapter_addr` (save `0x50A`) | `IE1-SAVE.md` | `0x020CB136` | `0x020CABD6` | `0x020CAF36` | `0x020CB016` |
| `place_map_str_addr` (`FieldPlace + 0x588`) | Live + `0x0209AB38` | `0x020D4808` | `0x020D42A8` | `0x020D4608` | `0x020D46E8` |
| `char_mgr_ptr_addr` (`CharacterManager*`) | Live + `0x02085BB4` | `0x020C4C2C` | `0x020C46CC` | `0x020C4A2C` | `0x020C4B0C` |
| `event_running_addr` (`EventScriptManager + 0x6A64`) | Live + `0x020525D4` | `0x020E093C` | `0x020E03DC` | `0x020E073C` | `0x020E081C` |
| `event_state_addr` (`EventScriptManager + 0x6A78`) | Live + `0x020525D4` | `0x020E0950` | `0x020E03F0` | `0x020E0750` | `0x020E0830` |
| `scene_mgr_ptr_addr` (`g_app + 0x30`, `SceneManager*`) | Live + `0x0203F310` | `0x020C4B30` | `0x020C45D0` | `0x020C4930` | `0x020C4A10` |

### Live Overworld Pointer Chains & Struct Layouts (Identical Across `YEEF`/`YEEP`/`YEEI`/`YEES`)

1. **Current map string (`place_map_str_addr`)**:
   - Static BSS 16-byte NUL-terminated ASCII string inside `FieldPlace` (`0x020D4280 + 0x588` on
     `YEEF`, same copy serialized to save offset `0x5044`), updated immediately on every room and
     map transition (`"mr01b04"` -> `"mr01i11"` -> `"mr01b51"` even when `area_id` stays `37`).
2. **Player entity (`char_mgr_ptr_addr` -> `CharacterManager*` -> `FieldEntity`)**:
   - `resolve_ie1_player_entity()` mirrors the game's exact `CharacterManager::GetEntity(0)` /
     `FindByHandle` / `GetSlot` functions (`0x02085BB4`, `0x02085298`, `0x0208530C`, byte-identical
     across `YEEF`/`YEEP`/`YEEI`/`YEES`):
     - Read aligned ARM9 pointer `mgr = *char_mgr_ptr_addr` (e.g. `0x021838E0` on `YEEF`).
     - Require `party_count = *(int32_t*)(mgr + 0x28) > 0` and
       `leader_handle = *(uint32_t*)(mgr + 0x18) != 0` (e.g. `0x00000100`).
     - Scan up to 24 slots (`mgr + 0x30 + slot * 0xD4`) for `*(uint32_t*)(entity + 0x5C) == leader_handle`.
   - Verified `FieldEntity` offsets:
     - `+0x60` (`u32`): animation ID (`0xC350` idle, `0xC351` moving)
     - `+0x64` (`u8`): 8-way compass facing (`0=N`, `1=NE`, `2=E`, `3=SE`, `4=S`, `5=SW`, `6=W`, `7=NW`)
     - `+0x6A` (`u16`): continuous 16-bit yaw angle (`0x0000=E`, `0x4000=S`, `0x8000=W`, `0xC000=N`)
     - `+0x84`, `+0x88`, `+0x8C` (`i32` × 3): NDS `fx32` (20.12 fixed-point, scale `1.0f / 4096.0f`)
       world position `(x, y, z)` (`+X` East, `+Y` Up, `+Z` South)
     - `+0xA0` (`i32`, `fx32`): movement speed (`0` idle, `0x140` walk, `0x1E0` run); decoded with
       `+0x60 == 0xC351` into protocol `anim` (`0` = idle, `1` = walk, `2` = run when `speed > 0x180`).
3. **Busy / cutscene / dialogue / menu state (`event_running_addr`, `event_state_addr`, `scene_mgr_ptr_addr`)**:
   - **Event script / dialogue / in-engine cutscene / door fade**: mirrors
     `EventScriptManager::IsRunning()` (`0x020525D4`, byte-identical across all 4 ROMs): both
     `*(u32*)event_running_addr != 0` and `*(u32*)event_state_addr != 0`.
   - **Pause menu & full-screen subscreens (Players, Inventory, Formation, System, Save)**:
     dereferences aligned ARM9 pointer `sm = *scene_mgr_ptr_addr` (e.g. `0x02197960` on `YEEF`,
     verified via `0x0203E04C`/`0x0203E114`) and marks busy when `stack_depth[0]` (`sm + 0x18`) != 0,
     `stack_depth[1]` (`sm + 0x1C`) != 0, or `sub_scene_id` (`sm + 0x30`) != `0x83` (normal Field HUD).
4. **Safety & flat overrides**:
   - Every pointer dereference and RAM read checks alignment and `[0x02000000, 0x02400000)` bounds
     capped by `Arm9RamView::main_ram_size`. Null/uninitialized pointers degrade safely
     (`has_coordinates = false`, `busy = false`) without crashing.
   - Cutscenes (`movie_overlay_id == 88`, checked first because overlay `0` can stay resident
     underneath) and non-story screens (title overlay `3`, uninitialized `-1`, matches) return
     `in_overworld = false`.
   - Flat-address override fields (`player_pos_x/y/z_addr`, `player_facing_addr`,
     `player_anim_addr`, `player_busy_addr`) stay `0` by default and remain supported for synthetic
     overrides or tests.

### Cross-Region Map ID Mapping (`map_code_to_id`)

European `YEEF`, `YEEP`, `YEEI`, and `YEES` cartridges share the same world:

- Valid ASCII map strings (e.g. `"mr01b04"`, case-insensitive) hash deterministically via 32-bit
  FNV-1a into `[256, kMaxMapId]` (`256..4096`).
- When no ASCII map string is configured or present, a non-zero `area_id` byte maps directly
  into `[1, 255]`, avoiding collisions with hashed map codes.
- `0` indicates an inactive or unknown location and never publishes `ClientMove`.

## 3. Movement Throttling & Remote Presence

- **`MoveThrottle`**:
  - Steady-state rate cap: `kMoveMinIntervalMs = 100 ms` (maximum 10 Hz).
  - Jitter deadband: `kMovePosDeadband = 0.05` world units (Euclidean 3D distance).
  - `dir`, `anim`, and `busy` changes publish on the next allowed 10 Hz slot even when standing
    still.
  - **Map transitions flush immediately**, bypassing `min_interval_ms`, and update
    `RemotePlayerTracker::set_local_context()` so peers from the previous map are cleared right
    away.
  - **Keepalive**: a player standing still sends the same position again every
    `kMoveKeepAliveMs = 4000 ms` (`MoveThrottleConfig::keepalive_ms`, 0 turns it off). Other
    clients drop a player after `kDefaultStalePlayerTimeoutMs = 10 s` without news, so without it
    an idle player vanished from everyone's screen after 10 s (seen in the local end-to-end test of
    2026-12-22). Cost: one small frame every 4 s per idle player.
  - **New session**: every `welcome` (first connection or after a reconnection) resets the
    throttle, so the next overworld snapshot goes out at once. The server knows the map from the
    character but not the position: without this, a player who did not move after a reconnection
    stayed at `(0, 0, 0)` for the others.
- **Remote player interpolation**: Each `OnlineSessionController::tick()` drains up to
  `max_messages_per_tick` (default 64) inbound `ServerMessage`s, updates session/HUD metadata
  and `RemotePlayerTracker`, and ticks linear interpolation + stale-entity eviction.
- **Under-16 chat guard (Decision 0012)**: When `ServerWelcome::chat_restricted_by_age` is true,
  `OnlineSessionController::send_chat()` blocks `global` and `private` channels client-side as
  defense-in-depth alongside server-side enforcement.

## 4. Online Mode HUD & Log Hygiene

- **Online badge (`ui::online_badge`, drawn by `draw_imgui_overlays` in `host.cpp`)**: while
  `g_online.is_active()` and `hud.visible` (never in Solo mode), a translated ImGui strip in the
  top corner opposite `draw_toast()` (6 languages): « ONLINE » / « EN LIGNE », then
  `Channel N · M nearby · R ms`, the score in a match, the queue position, « Connecting… » or
  « Connection lost » (green, yellow or red). Under it, the temporary notice (`notice_ttl_ms`,
  default 5 s): sanitized chat messages (`[L]`, `[EN]`/`[FR]`/`[IT]`/`[ES]`/`[DE]`/`[JA]`, `[G]`,
  `[PM]`, `[R]`, `[P]`, `[C]`), room/match/party/trade events, or gateway notices. The window
  title ends with « — Online » (translated) for the whole session.
- **Diagnostic status pill (`draw_online_hud` in `host.cpp`)**: the ASCII `status_line`
  (`Online Ch N | M nearby | Rms`, `Online: Queue P/L (~Ws)`, `PvP`/`Spec`/`OPP DC`) drawn with
  `SDL_RenderDebugText`, now only in diagnostic mode (`host_verbose_logs()`).
- **Fair play (`online_rules()` in `host.cpp`)**: the server has the last word, so for the
  whole online session fast forward (held and toggled, every speed, touch button and
  `NTR_FAST_FORWARD`), rewind (and its captures), savestates (F5/F9, bot `state save/load`,
  `NTR_STATE_SAVE/_LOAD`, the Android resume slot), auto A (held and toggled), `NTR_POKE` and
  Restart are off. Their keys simply do nothing online (owner's decision, 2026-12-21): no card,
  only a `[online] fair play: … is off while online` log line, once per action and at most every
  `kFairPlayRepeatMs` (`FairPlayNotices` now only paces that line). The touch fast forward
  button is hidden. A reset requested by the game itself still restarts. Solo mode is
  unchanged: `online_rules()` is `g_online.is_active()`, false without a ticket.
- **No pause online, the online menu instead (PokeMMO model, owner's decision 2026-12-21)**: the
  game never stops online. `end_windowed_frame` never calls `run_pause` / `open_menu` (both also
  return at once when `online_rules()`); the pause key does nothing; the menu key (Escape, the
  guide button, Android back) opens and closes the **online menu** (`ui::online_panel`), a window
  drawn in the overlay frame over the running game: tabs Settings (the pause menu's Display,
  Sound, Controls and Accessibility pages, without what is off online), Players (this map and channel,
  nearest first: name, club tag, « Right here » / « Close by » / « Further away » or « Busy »;
  there is no per-player ping in the protocol, the player's own ping is in the header), Friends
  (`friend_status_changed` events: online first, « Here, on your map » / « Online · channel N »
  / « Offline »; a friend's name is found on the map or in the chat, else « A friend »; adding
  friends is done in the launcher) and Quit (with a confirmation). Its footer shows the online
  save's state and the shortcuts. Settings changed there are applied after the frame
  (`OnlineUi::settings_dirty`), Quit at the end of the frame.
- **Inputs while the menu or the chat line is open (`online_ui_captures`, `online_ui_event`)**:
  keys, text, mouse, touch and controller events go to ImGui only; the game gets no button
  (the team stands still, the game and the other players go on). Closing gives the inputs back
  (`forget_held_keys`, `ui::release_inputs`).
- **Multiplayer shortcuts (`kBindOnlinePlayers`, `kBindOnlineChat`, `kBindOnlineFriends`)**:
  `online_players` (hold: who is here, `ui::online_players_overlay`), `online_chat` (the chat
  line) and `online_friends` (the online menu on Friends). Defaults: keyboard Tab, T, F;
  controller left trigger (players) and right trigger (friends), no chat (it needs a keyboard).
  They are set in the online menu's Controls page (section « ONLINE », only shown online) and
  may share an input with the solo shortcuts that do nothing online (`can_share_input` in
  `ui.cpp`: Tab is also fast forward, F auto A, the triggers rewind and fast forward). Enter
  stays the DS Start button, so the chat key is T.
- **Chat line and chat log (`ui::online_chat_input`, `ui::online_chat_log`)**: the chat key opens
  a one-line box at the bottom left; Enter sends (`send_chat`, text through
  `sanitize_chat_text`, at most 300 characters), Tab cycles the channel (Local = this map, the
  interface's language, Global; Global is skipped for players under 16), Escape closes. The
  server routes a message back to its sender, so no local echo. The log
  (`OnlineSessionController::chat_log`, the last `kMaxChatLogLines` = 60) is drawn at the bottom
  left: each line stays 12 s then fades, all lines on a backdrop while the line is open. Names
  and texts keep their Unicode (`sanitize_chat_text`: valid UTF-8 only, no escapes, controls,
  bidi or invisible characters, no private use), and the characters the fonts cannot draw
  (emoji) are dropped when drawn. A chat message no longer goes in the strip under the badge
  (`OnlineHudState::notice_is_chat`), which keeps the server's other news. The moderation cards
  below are unchanged. The owner's « Enter/T » for the chat: T only, Enter being Start.
- **Automatic online save**: see `docs/online/IE1-ONLINE-SAVE.md`: the game saves by itself every
  2 minutes on the free overworld, on Quit and when the connection drops (its own save routine,
  called from the `Task_RunAll` hook, a small « Saved » pill); a signal file is written each time
  the save file changes and the launcher uploads it (« Game saved: your progress goes to the
  server. » in the chat log for the player's own saves).
- **Chat moderation card (`draw_chat_notice` in `host.cpp`, `ui::chat_notice`)**: the gateway
  errors `profanity_blocked`, `links_not_allowed`, `muted`, `chat_rate_limited` and
  `chat_restricted_under_16` (`chat_moderation_of`) are not shown as the server's English text but
  as a card at the top centre of the ImGui overlay, in the interface's language (`L()`, 6
  languages), for `kChatModerationNoticeMs` (10 s). A `muted` error records the end of the mute,
  so the card says how long is left, also on later `muted` refusals without it. The end comes
  from, in order: `retry_after_secs`, `muted_until` (RFC 3339, `mute_secs_until`), then the
  English text of an older server's automatic mute (`Automatic mute for N minutes: ...`,
  `parse_mute_minutes`). `permanent: true` shows a mute with no end date. The card points to the
  launcher's Settings › Account page, where the sanction is listed and can be appealed.
- **HUD text sanitization (`sanitize_hud_text`)**:
  - Strips ANSI escape sequences (CSI, OSC, 2-byte ESC), ASCII/C1 control bytes, Bidi override
    characters, and zero-width formatters.
  - Folds common European Latin accents and typography to printable 7-bit ASCII, collapses
    whitespace to single spaces, and truncates to `kMaxHudNoticeChars` (72 chars) with `"..."`.
- **RecompLauncher log hygiene**:
  - No `[online]` `NTR_LOG` line contains the RecompLauncher troubleshooting trigger words
    `missing`, `not found`, `error`, or `failed`.
  - Session tickets (`NTR_ONLINE_TICKET`) are never written to logs and are wiped from memory
    after framing `ClientHello` or upon rejection.

## 5. Verification

```sh
python3 -m unittest tools/tests/test_ie1_online_hooks.py tools/tests/test_online_bridge.py
```

The test suite compiles `online_bridge.cpp` and `ie1_online_hooks.cpp` under C++20 (`-Wall -Wextra -Werror`)
and verifies zero-allocation Solo dormancy, cartridge scope filtering, `YEEF`/`YEEP`/`YEEI`/`YEES` RAM
bounds and BSS shifts, `MoveThrottle` deadband/10 Hz/map-change flush, `sanitize_hud_text`,
`OnlineSessionController` state machine + under-16 guard, static + runtime log hygiene, and a
live RFC 6455 loopback integration test against a Python `ie-protocol` v1 WebSocket server.
