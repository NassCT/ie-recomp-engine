# A match between two players (IE1 and IE2, private test, roadmap 5.3)

Two players leave the world of the online game, play a real match of the game against each other
with their own story teams, and come back to the exact place they left. A player challenges another one from
their card (section 7). Which games can meet (`versus_supported`):

| | IE1 (`YEEF`, `YEEP`, `YEEI`, `YEES`) | IE2 (`BEEF`, `BEEP`, `BEEI`, `BEES`, and Blizzard's `BEB*`) |
|---|---|---|
| IE1 | yes, any two languages: one program, its data moved | no: two different programs |
| IE2 | no | yes, any two languages, Firestorm against Blizzard too: one program, its data moved |

The Japanese cartridges are not in the online game. The addresses of this match are the same less one
constant on each cartridge (IE1: English `0x560`, Spanish `0x120`, Italian `0x200`; IE2: English `0x620`, Spanish `0x1E0`, Italian
`0x3C0`, code below `0x020A0604` in place): `test_versus_addresses.py` finds them again through the code, but
for a few fields that no code names alone. A game refuses by itself what it cannot
play (`other_version`). A team of fewer than eleven players (the first chapters) cannot challenge; challenged, its game refuses
(`team_incomplete`) and tells both players why.

The button is there only when the server says in `welcome` that it carries these matches (`player_match`): an older one relays
too few packets and has no shoot-out in its reports.

## 1. The route: the cartridge's own wireless match

The cartridge holds a complete match for two consoles: a lobby, the exchange of the teams, a second
human player on the field, duels chosen on both sides, half-time, extra time, the shoot-out. It is
not a lockstep of inputs: the host's game is right, it sends the state and the guest sends its
orders. The two games may therefore drift by a few frames, and what differs between two PCs
(display options, frame timing, native sound) does not matter. This is why the server's lockstep of inputs
(`match_frame`, state hashes) is not used by this match.

So nothing of the match is ours. What we give it is the air between the two consoles:

| Layer | Who | Where |
|---|---|---|
| match, lobby, net layer (`Net_*`), `WH_*`, `WM_*` | the cartridge (ARM9) | `config/*/names.tsv` |
| wireless manager of the ARM7 | ours | `runtime/src/arm7_wm.cpp` |
| the air: whole messages, in order | a `WmLink` | `runtime/src/wm_link.h` |
| in tests | UDP on this machine, `NTR_WM_LINK=<my port>:<other port>` | `wm_link.cpp` |
| online | `WmRelay`, a reliable stream over the server's `room_relay` | `wm_relay.cpp` |

The answers of the wireless manager are given in the middle of the screen (line 104), not at the V-Blank:
the net step of the guest (`Net_StepChild`) reads the state then a flag, and an answer landing
between the two made it leave ("Connexion interrompue").

IE2 came first because its match is the best understood ([`MATCH-AI.md`](../modding/MATCH-AI.md)).
IE1 has the same mode, and `carry_names.py` finds the same functions there. What IE1 has of its own is in section 2.

## 2. The way there and back (`runtime/src/versus.cpp`)

1. **Calm, saved, kept.** On the free overworld: the normal online save, then the exact moment (a savestate in memory)
   and the save memory. After 3 s without a calm moment (a dialogue, a menu, a scene) the moment is kept as it is, and the
   team that plays is the one of the last save: the player finds the dialogue again after the match.
2. **Lobby.** The machine goes back to the game as it was once started, the save's state is put in
   as for the online start, and the multiplayer mode is opened on its lobby (scene 15) instead of the
   story. The states of the lobby are set by its own functions: host for one, search and
   join for the other. Once the guest is there, the host's lobby is given the states its player's answers would
   lead to: entry closed, options kept, sides, start. The guest's follows the packets by itself; the host waits
   for it at each step.
3. **Match.** The rules (scene 0x77) and the two teams (0x34) are answered with the routine their "OK" calls
   (`MatchRules_SetState`, `MatchTeams_SetState`), with the rules of the cartridge: two halves of 30 min, extra time,
   shoot-out. Our loading card covers all of it until the pitch (0x37) is drawn and its fade is over: the players place
   their team and start with "Début", as before any match of the story. Behind the card the game runs up to four times
   faster and draws nothing. The exchange of the teams (scene 0x49) is
   about 190 pieces. The cartridge sends one when the other console has said it has the one before: 190 round trips. Our
   link loses nothing and keeps the order, so the next piece leaves as soon as the one before has left (`on_exchange`), and
   every packet that comes is read, not only the newest of the frame. The teams received are the same, byte for byte.
4. **Over.** At the final whistle and after "Victoire !" or "Défaite", the game wants to show records and to
   save: we leave there. The kept moment and the save memory are put back.

The story team plays. The match reads other fields than the story does: the member list goes into
the first saved multiplayer team, each member gets its place (character `+0xC5`; without it the
field is empty), the team a captain, a crest the match can draw (101 and up) and the online player's name.
All of that is gone when the moment comes back.

| Address (Feu, FR) | What |
|---|---|
| `0x020C44C0` | the application: `+0x08` mode asked, `+0x0C` mode (1 title and multiplayer, 2 match, 3 story) |
| `0x020CA380` | the match under way: the clock (two words, 1/30 s), `+0x1A` wireless |
| `0x020CA3FD` | 1 once the match is decided |
| `0x020CA3FF` | period: 0 to 2 first half (before, playing, over), 3 to 5 second, 6 to 11 extra time, 12 shoot-out, 15 after the end |
| `0x020CA406` | not 0 on the console of the second team |
| `0x020CA408` | goals, a byte per team |
| `0x020C4A78` | not 0 from the page after the match |
| `0x020E8CD4` | the shoot-out: goals of each team (two words), then the round |
| `0x020E8A6C` | member lists, 0x20 bytes each: 0 story team, 2 the one that plays, 3 to 5 the saved teams |
| `0x020CDC20` | consoles connected, a bit each |
| `0x020C44F0` | the scene manager, which is the mode object |
| mode object `+0x1D14` | the lobby: `+0x0C` state, `+0x10` next state, `+0x18` state after the team, `+0x40` cursor |

IE1's (French): application `0x020C4B00`, match `0x020CAC40` (goals `+0x86`, second team `+0x84`, period `+0x7E`, over `+0x7D`),
page after the match `0x020C5078`, shoot-out `0x020E9354`, member lists `0x020E914C`, consoles `0x020CE340`, lobby at `+0x1C9C` of the
mode object (cursor `+0x38`).

Lobby states: 1 menu, 5 host starts, 7 host waits, 8 participants, 0xB search, 0xC list, 0xD join,
0xE wait, 0x10 confirm, 0x11 rules, 0x12 start the match, 0x14 leave, 0x1D team, 0x1F team refused.

**Inazuma Eleven 1.** The same way, with these differences (`ie1_lobby_addresses`, all addresses of the four European
cartridges are the French one's less a constant):

| | IE2 | IE1 |
|---|---|---|
| team | chosen in the lobby among three saved multiplayer teams: the story team is put in the first one | no saved team: the story team goes straight into list 2, the one that plays |
| sides | one page, given by the host (`Lobby_TeamSides`) | each player answers (states 0x15, 0x16, 0x17), then the host starts |
| after the exchange of the teams | rules (0x77) | formation (0x5A), shirts (0x48), rules (0x77), pitch (0x3F): each player answers the first two, the host the others |
| what is kept | | the story's formation, the game's two shirts, 30 min halves, extra time, shoot-out, Raimon's pitch |

Each page is answered as soon as it takes an answer, with the routine or the state its "OK" gives. The formation can still be
changed on the pitch, before "Début".

## 3. Over the server (`runtime/src/versus_online.cpp`)

When the server opens a match session, both games go to the match by themselves. The home player hosts.
The link's messages leave once a frame in one packet (`room_relay`; up to 7200 a minute during an IE2 match), are
numbered, acknowledged, and sent again when the relay drops them.

- **A cut.** After 1.5 s without news the game stops ("The match waits"), so that the game's own time-out (600 frames)
  does not end the match before the server's 30 s. When the player is back, the match goes on where it was.
- **Too long.** The server closes the match; the one who stayed goes back to the world, and so does the other one when
  they are back.
- **Lost for good.** The last try to come back has failed, or another PC has taken the session: this side goes back to the
  world by itself.
- **A player closes the game.** The other one hears it at once and goes back to the world; it is a forfeit.
  A game that dies without a word is a cut: the other one waits the server's 30 s.
- **The lobby is left** (only the host has "Annuler" there): both go back to the world. Both report that they gave up,
  so the server files the match as `cancelled`.
- **The result.** Both games report the goals, and those of the shoot-out when there was one; the server records a match
  when the two agree. With equal goals the shoot-out gives the winner.

### The shoot-out: the same result on both sides

The cartridge never sends the result of a kick. Each console works it out: the host when the ball goes in, is saved or goes
out; the guest about 200 frames sooner, by comparing the two cells chosen. The cells always arrive, so the results agree.
What did not always agree is the place they are written to (`match + 0x5B4` on IE2, `+ 0x554` on IE1: goals, round, results of the round's two kicks):

- after a goal's film the guest waits (play state 3) for the host to say that the film is over, then plays what follows: in a
  shoot-out, the end of the round. The host says it for a few frames only. On a late or uneven link the guest never saw it,
  and the host's next order took it straight to the next kick with its round still open. The next result then replaced the
  last one, on the guest only: 4 - 3 on one side and 3 - 4 on the other, and a disputed match;
- the same could happen with a line of text still on the guest's screen when the host opened a choice.

`on_host_packet` now takes any later order as « the film is over », and holds that order until the guest is through. As a
safety, the host's engine sends its count after each kick (`wm_note_send`, message 7 of the link, which the game does not
see and an older engine ignores); the guest keeps the host's if its own round was still open
and the note is what closing it gives: a host cannot move a goal otherwise.

## 4. Nobody waits for ever

Before the pitch: 60 s for the other player to come, 120 s in the lobby in all, 60 s from there to the pitch; then both are
back in the world. On the pitch:

The cartridge has no time limit: it waits for each player's answer for as long as it takes, and only gives up after 600
frames without a packet. `button_play_wait()` says what the match waits for on this console, `versus.cpp` counts, and when
the time is up `button_play_answer()` answers with the game's own routines (another answer every 40 frames if one is refused).

| The match waits for | Time | Once the other has answered | Answer when the time is up |
|---|---|---|---|
| « Début », first kick-off (and its text, and the Menu opened from it) | 60 s | 15 s | « Début »; a player is moved if the ball needs one |
| « Début », later kick-offs | 30 s | 15 s | the same |
| « Temps mort » | 45 s | 15 s | « Continuer » |
| the statistics (half time, the end) | 30 s | 10 s | on |
| the order of the shoot-out | 45 s | | the order as it is |
| a kick (kick-off, throw-in, corner, free kick) | 15 s | | a pass to the best placed |
| a duel, a shot, a block, a penalty, after a goal | 20 s | | the first command (penalty: a cell at random) |
| a line of text that stops the play | 25 s | | on |

The time left is shown at the top (`ui::match_clock`): always on the screens that stop the match, the last ten seconds in
play. The one who has answered sees the other's time. Taking an answer back, or opening the Menu, does not give time back.

## 5. Trying it

Two games without a server, step by step (`tools/bot/pair.py`):

    python3 tools/bot/pair.py serve <exe> <folder> <save A> <save B> NTR_ONLINE_IE2=1 NTR_ONLINE_BOOT_TEST=1 \
        A:NTR_VERSUS=host B:NTR_VERSUS=join
    python3 tools/bot/pair.py c <folder> "w 300; a k A 4 60; shot 1"

On IE1 without `NTR_ONLINE_IE2`. `B:EXE=<other exe>` and `B:PAK=<other package>` put two cartridges together.

`NTR_WM_LINK_DELAY=<frames>` slows the link down. With a local server (`ONLINE_IE2_ENABLED=true`,
`ONLINE_DEV_TOOLS=true`): `FREE=60`, each game with its `NTR_ONLINE_*` variables,
`NTR_VERSUS=challenge:<character id>` for one and `NTR_VERSUS=accept` for the other.

### Private quick-friendly matchmaking probe (5.10)

For **two separate synthetic test accounts and their own local test saves** on the same local
server, use the existing server harness, but set `A:NTR_VERSUS=quick B:NTR_VERSUS=quick` instead
of challenge/accept. The local driver also accepts an explicit `quick` option, for example
`python3 tools/bot/versus_local/duel.py <fresh-number> quick` (add `ie2` for an IE2 pair,
with the existing local paths adapted). It refuses a reused run directory in this mode.
Both games must use a supported DS online cartridge (European IE1 or
IE2), reach a calm overworld with eleven players, and be welcomed by a
loopback `ws://` server with `ONLINE_DEV_TOOLS=true` and live matches enabled. No route or
account is created by the probe. Never point this harness at the public server.

The command is an explicit test-only opt-in, not an ordinary game option. One locally admitted
friendly queue request per session; up to five local admission attempts one second apart if
nothing was enqueued. A successful local admission is **not** a server acknowledgement. Only a
real `matchmaking_queued` (friendly, positive count) shows the waiting notice. An immediate
pairing may go directly to `match_found` and `match_session_started`; the existing relay and
cartridge match path then take over. No ranked queue, fabricated score, training mode or public
menu is added. There is deliberately no cancel confirmation UI: the existing leave message
has no acknowledgement. Exit the local test session to leave the queue; the server's teardown
removes it. Do not retry automatically after an admitted request, even after reconnect.

`tools/tests/test_quick_match_probe.py` checks the pure policy and wiring with synthetic
clients. With two games on a local server (31 December): French and English IE2 both asked for the queue, were put together
and played. The waiting notice was not seen in the renderer.

Tests: `tools/tests/test_wireless.py` (the wireless manager on a link, and the relay stream with
losses, delay and cuts).

## 6. What was checked, and what was not

Checked with two real games on one PC (Tempête de Feu, French, two story saves):

- a whole match to the end: both halves, extra time, shoot-out, "Victoire !" on one side and "Défaite" on the other,
  the same score, clock and period on both. The clock and the goals were written in memory to get there
  sooner: no match has been played for its full length without that;
- the return: the memory is the kept one but for what any frame changes, and the save file was not written after the
  save that precedes the match;
- through a local server: challenge, match, result recorded with both reports; a cut of 12 s, then of 45 s; a cut past
  the 30 s; the window closed in the middle of the match; the lobby left by the host;
- two runs of one game with the same inputs have the same memory until the link opens, clock bytes aside. After it they
  differ a little (the timing of the messages), which this match allows;
- with 6 and 12 frames of delay each way (`NTR_WM_LINK_DELAY`, about 0.1 and 0.2 s) the match starts and its clock runs on both sides; how it feels
  to play was not judged.

- in two real windows through a local server: the challenge from the card, refused, not answered, accepted with the mouse and with
  the keyboard, accepted during a dialogue; the pitch with no input of either player; a match to its end, the result, the
  rematch asked and accepted; the other player's window closed on the pitch;
- a match of two bots through that server, goals never written (the clock was, once a period): extra time, then a shoot-out
  of six rounds, 5 - 4 reported by both;
- about 5 minutes of play without the clock written: it was the same on both sides or within 1.6 s of it, and each game sent
  30 KB/s (host) or 15 KB/s (guest) to the server.

- an honest match in two windows (bots; neither goals nor clock written) through a local server at a ping of 60 ms, ± 5 ms,
  1 % of losses: the whole normal time, 2 - 2, the goals equal in every sample and the clocks within 0.1 match minute.
  The machine only drew about 15 frames a second: this says nothing of how it feels at full speed. Extra time was hurried;
- two rematches in a row, so three matches, the last one accepted with the game's menu open;
- the teams' exchange with 0 to 9 frames of delay each way (12 starts out of 12), the players' records identical on both
  sides; through the server at a ping of 120 ms, the pitch 18 to 19 s after the challenge;
- two players who never press anything: placement, kick-off, choices, half-time, extra time and the first shots of the
  shoot-out go by. That pair was not followed to the end.

Inazuma Eleven 1 and Feu against Glace, two real games on one PC over the direct link (no server), bots, the clock written once a period:

- Italian against Italian: from the challenge to the pitch with no page answered by hand, a match to its end (one goal written, 1 - 0
  and 0 - 1), both back at their place; another with no goal: extra time, a shoot-out, both back. During a shoot-out the score in
  memory was the one on screen; the final score of a shoot-out was not read;
- French against French: a match to its end and the return, but with a build older than the answers to the shirts and pitch pages: those two
  were written in memory;
- Italian (host) against French: the pitch, each in its language. Not played: that older French build left there;
- Feu against Glace: a match to its end (one goal written), both back at their place.

Through a local server on 2026-12-25 (`tools/bot/versus_local/duel.py`; two bots on one Linux PC, a relay giving each link its delay, jitter
and losses). Each match below was recorded as `completed`, both reports alike, and both players came back to the world:

| Games | Link, one way | How | Result |
|---|---|---|---|
| IE1 French, both | none added | nothing written in memory, the whole normal time | 0 - 8, the goals equal in every sample |
| IE1 French, both | 15 ms ± 5, 1 % | nobody presses anything, nothing written: the time limits alone | 0 - 1 |
| IE1 French and English | 40 ms ± 5 | clock hurried, a network cut of 12 s | 0 - 2 |
| IE1 French, both | 5 ms ± 3; 30 ms ± 30, 2 %; 50 ms ± 50, 3 % | clock hurried, goals put back to 0: a shoot-out | 32 kicks, 0 different, the host's note never needed |
| IE1 French, both | 5 ms ± 3 | the same, the guest's round reopened by hand four times | put right four times |
| IE2 Feu French, both | 5 ms ± 3 | the same, six times | put right six times, 5 - 6 |
| IE2 (31 December): English, both; French and English; English and Spanish | none added | clock hurried, goals put back to 0: a shoot-out | 5 - 4 each time, 12 kicks, 0 different |
| IE2 (31 December): Italian (host) against French | 40 ms ± 10, 1 % | the same | 0 - 3, 6 kicks, 0 different |
| IE2 (31 December): French against English Blizzard | 20 ms ± 5 | the same | 4 - 3, 10 kicks, 0 different |
| IE2 (31 December): French Firestorm against Italian Blizzard | 20 ms ± 5 | the same | 4 - 5, 12 kicks, 0 different |
| IE2 (31 December): Spanish Blizzard (host) against French Blizzard | 40 ms ± 10, 1 % | the same | 7 - 6, 18 kicks, 0 different |
| IE1 (31 December): French against Italian | 20 ms ± 5 | the same | 4 - 5, 12 kicks, 0 different |
| IE1 (31 December): French and Spanish, met through the friendly queue | 20 ms ± 5 | the same | 12 - 11, 26 kicks, 0 different |

A player who closes the game: the other one is back in the world at once; when that last word is lost, after the server's 30 s. The same when that
player's connection is taken over by a second game (30.5 s measured on 31 December; before, the other one waited for ever).

The rematch on IE1 (31 December, French, two windows, no delay added, `win rematch=H,H...`, the clock hurried): five matches in two
sessions, each recorded as `completed` with both reports alike. The first pair played two whole matches to a shoot-out (4 - 5, then
1 - 3; 21 kicks, 0 different), the second asked with "Rematch" and accepted from the other card. The second pair (short matches, one goal
written in memory) asked at the same moment (one match opens); then one player went on, was asked at the top of the screen and refused,
and asked in turn from the other's card, which was accepted. A player who has left: "is no longer online".

`fps=` above 120 sends more than the server's 7200 messages a minute: they are dropped until the minute ends, the match stalls and can
end with « the link is too far behind ». The bench only: a real game sends 60 a second.

Not checked: more than 32 real kicks; a full match at full speed; a real
gamepad; two PCs over the Internet; a person playing instead of the bot; Windows.

The shoot-out, kick by kick on both sides: two games linked on one PC, the pictures not drawn, the choices answered early, at
the last moment, by the countdown or both at once, the shoot-out kept endless. Delay and jitter in frames, each way:

| Delay, jitter, loss | Kicks | Different | |
|---|---|---|---|
| 6, 6, 1 % | 8 | 6 | before the correction |
| 1, 0, 0 | 15 | 1 | before the correction |
| 6, 6, 1 % | 15 | 0 | corrected (`on_host_packet` alone, without the host's count) |
| 12, 6, 2 % | 9 | 0 | the same |
| 3, 3, 1 % | 16 | 0 | the same |
| 0, 12, 3 % | 17 | 7 | the same: one round lost at the 11th kick, the next ones follow |

One lost round makes the kicks after it different too: count the lost rounds, not the kicks. In the last line the host's
« film over » and its next order came in the same frame, with the same number; `on_host_packet` now holds that one as well,
and the 32 kicks through a server above were played with it. The cells chosen were the same on both sides in
every kick. The host's count alone, without the correction, put right the 11 lost rounds of a run of 55 kicks (6, 6, 1 %).

Still open:

- a few hundred kicks at 0 to 12 frames;
- four pairs, before and after the correction, lost their link before the shoot-out ("Connexion interrompue", the
  guest first: exchange of the teams, team screens, pitch, statistics). Not explained: it may come from the test's own link;
- the goals of normal and extra time: the few compared (one or two a match, given by the test) were the same on both sides,
  the guest 22 to 258 frames later. A goal given that way often leaves the match in the choice after the goal, both
  players answering in turn without end; it is not known whether a real goal can do it.

Provisional:

- behind the loading card the DS lobby and its two screens still run (the exchange of the two teams, then
  a few screens that wait for each other). Nothing is pressed for the player, but it is still the cartridge's way in, not ours;
- the rules cannot be chosen; IE1's pitch neither.

## 7. The interface (`runtime/src/host.cpp`, "A match between players")

- **Challenge.** The button is on a player's card (a click on them, or their name in the lists for the keyboard and the
  pad). It is there only when both games have the match (`versus_supported`), nobody has blocked the other and no match is
  under way.
- **The request.** At the top centre, with the time left (30 s, as on the server). Mouse: its two buttons. Keyboard and
  pad: the friends' key (F, RT) opens it as a card. It is also the first line of the online menu's Friends tab.
- **The answer.** Refused, gone, not available (already in a room or a match), a game that cannot play it, no answer:
  each has its sentence. A game without the match refuses by itself (`other_version`). When two players challenge each other,
  the match starts.
- **Accepted during a dialogue or a menu.** The match waits for the end of it (60 s at most) and says so.
- **On the pitch.** The badge shows only when the connection has something to say; the chat stays between the scores and
  the answers of a duel (`online_chat_area`), and above the text during a dialogue in the world.
- **The end.** Back in the world: the result, the goals, the shoot-out, "Rematch" (the card says when the other player has already asked for it). A player who left gives the other one the win.

On the session controller: `challenge_player`, `take_challenge_refusal`, `pending_match_challenge`,
`respond_match_challenge`; then `versus_online_take_end`.
