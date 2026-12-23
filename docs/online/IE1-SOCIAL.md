# Players, chat and groups in the game (IE1, IE2)

What a player can do with the others without leaving the game. Code: `host.cpp` (`g_onl`),
`ui.cpp` (`online_*`), `ie1_online_hooks.cpp` (group, chat log), `online_social.cpp` and
`online_bridge.cpp` (the launcher's answers).

## A player's card

Opened by a click on a player on the map, or from the lists (Players, Friends, the group). It
offers what is possible now, nothing else: message, add or accept as a friend, invite to the
group (or remove from it, for the leader), remove from the friends, block, report. There is no
challenge button: matches between players are not connected to the game yet.

- **Block** and **Remove** ask first, with Cancel chosen.
- **Report** asks for a reason (`harassment`, `chat`, `cheating`, `username`, `impersonation`,
  `other`) and joins the last line that player wrote, with its channel.
- A request (friend, group) shows a small card at the top; it can be answered with the mouse or
  in the Friends page (F). It never takes the keys away from the game.

## Chat

One tab per channel: local, language, world, private, group, club. A tab only shows when the
channel can be used: no world nor private before 16, group and club when the player has one.
Each keeps its own last 60 lines (`kMaxChatLogLines`), so a busy channel never pushes a private
message out. Private, group and club messages not read yet are counted on the tab and beside
the chat key. A private message answers the last player who wrote or the one chosen on a card.
With a gamepad the chat offers ready-made sentences. A short press of the players' button (LT) opens it, when no
button of the gamepad is set for the chat; held, LT shows the players.

## Other players during a dialogue

They stay drawn, half transparent and without a name, while the player is in a dialogue or a
scene on the map (`gpu3d_clone_pending_polygon(..., alpha)`). The chat's lines move to the top of
the picture meanwhile, away from the dialogue box.

## The launcher's side

The game has no access to the account: friends, blocks and reports go through the launcher, on
its loopback address, with this launch's key.

| Variable | Meaning |
|---|---|
| `NTR_ONLINE_SOCIAL_URL` | `http://127.0.0.1:<port>/v1/online/social` |
| `NTR_ONLINE_TICKET_KEY` | the key also used to renew the ticket (`Authorization: Bearer`) |

`GET` (every 30 s, when the menu opens and after each action):

```json
{"friends":[{"id":"","character_id":"","name":"","online":true,"map_id":4,"channel_id":1}],
 "incoming_requests":[{"id":"","character_id":"","name":""}], "outgoing_requests":[],
 "club":{"id":"","name":"","tag":""}, "blocked":["character_id"]}
```

`POST` `{"action":"friend|accept|decline|remove|block|report","id":"","character_id":"","category":"","excerpt":"","channel":""}`:
200, or the server's status with `{"error":{"code":""}}`.

A block works both ways: the server tells neither player anything about the other (place, chat). A player just
blocked is hidden at once; when the lists no longer have them (unblocked in the launcher), they are seen again.

A friend's `game` (`ie1`, `ie2`) tells where they are when it is not this one: messages go across, a group does
not, so the card does not offer it.

Without the variable (an older launcher, or a test) the friend, block and report actions are not
shown; messages and groups go through the game's own connection and stay.

A friend request therefore reaches the game within 30 s, not at once.
