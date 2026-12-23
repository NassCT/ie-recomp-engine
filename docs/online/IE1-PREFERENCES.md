# IE1 online: the player's preferences

Roadmap 5.2 (private test, not published). The player sets them in the launcher
(**Multiplayer › Settings**); they are saved on the account by the server
(`GET/PATCH /v1/online/preferences`, see the server's `docs/api.md`) and follow the player from
one PC to another.

## Who applies what

| Preference | Values (default first) | Applied by |
|---|---|---|
| Appear offline | off, on | **server**: friends and club members see the player offline; no `friend_status_changed` goes out for them |
| Friend requests | everyone, friends of friends, nobody | **server**: refuses the request (`403`) |
| Tell me when a friend comes online | on, off | **engine** (`NTR_ONLINE_FRIEND_NOTIFY`) |
| Chat channel when the chat opens | local, language, global | **engine** (`NTR_ONLINE_CHAT_CHANNEL`) |
| Names above the players | on, off | **engine** (`NTR_ONLINE_SHOW_NAMES`) |
| Chat shown over the game | on, off | **engine** (`NTR_ONLINE_CHAT_BUBBLES`) |
| Chat filter | always strict | **server**, not a setting (owner's rule: a strict filter that cannot be bypassed) |

## Variables passed by the launcher

Read once by `OnlineSessionController::start_from_env` (`load_online_player_prefs_from_env`,
`parse_online_player_prefs` for tests). A missing or unknown value keeps the default.

| Variable | Values |
|---|---|
| `NTR_ONLINE_SHOW_NAMES` | `1`/`0` (also `true`/`false`, `on`/`off`, `yes`/`no`) |
| `NTR_ONLINE_CHAT_BUBBLES` | same |
| `NTR_ONLINE_FRIEND_NOTIFY` | same |
| `NTR_ONLINE_CHAT_CHANNEL` | `local`, `lang`, `global` |

## In the game (`host.cpp`)

- **Names**: `ui::online_name_tag` draws nothing when names are off (the players are still drawn).
- **Chat over the game**: when off, the players' lines are drawn only while the chat line is
  open (T); the game's own lines (game saved, a friend online) still show.
- **Chat channel**: the first time the chat line opens, it starts on the chosen channel's
  tab (Tab, or a click, goes to the next). `global` falls back to `local` under 16 (the server refuses it anyway).
- **Friend online**: `friend_status_changed` with `online: true` for a friend not known online
  gives one translated line in the chat log, « Axel est en ligne. » (the server sends `name`; the
  game falls back to the name seen on the map, then to « Un ami est en ligne. »). A friend
  already online whom the game hears of for the first time (a map change) counts once too.
  Nothing when the setting is off.

The preferences change at the next launch (the launcher passes them each time).
