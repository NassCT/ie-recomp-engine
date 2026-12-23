# A match between two players (IE2, private test, roadmap 5.3)

Two players leave the world of the online game, play a real match of the game against each other
with their own story teams, and come back to the exact place they left. Works with *Tempête de Feu*
and *Tempête de Glace* (`BEEF`, `BEBF`; only Feu has been tried). A player challenges another one from
their card (section 7).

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

IE2 was chosen because its match is the best understood ([`MATCH-AI.md`](../modding/MATCH-AI.md)).
IE1 has the same mode and `carry_names.py` finds the same functions there; its lobby fields and
data addresses are still to be mapped (`lobby_addresses` in `versus.cpp`).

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
| mode object `+0x1D14` | the lobby: `+0x0C` state, `+0x10` next state, `+0x18` state after the team, `+0x40` cursor |

Lobby states: 1 menu, 5 host starts, 7 host waits, 8 participants, 0xB search, 0xC list, 0xD join,
0xE wait, 0x10 confirm, 0x11 rules, 0x12 start the match, 0x14 leave, 0x1D team, 0x1F team refused.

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

## 4. Nobody waits for ever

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

`NTR_WM_LINK_DELAY=<frames>` slows the link down. With a local server (`ONLINE_IE2_ENABLED=true`,
`ONLINE_DEV_TOOLS=true`): `FREE=60`, each game with its `NTR_ONLINE_*` variables,
`NTR_VERSUS=challenge:<character id>` for one and `NTR_VERSUS=accept` for the other.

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

Not checked: a full match at full speed; the answers "not available" and "cannot play this match" on screen (the
server's tests cover them); a real gamepad; two PCs over the Internet; Blizzard; the English, Italian and Spanish cartridges (not mapped);
Feu against Glace; a person playing instead of the bot.

Known fault, cause not found: once, in two windows at a ping of 60 ms, the last shot of a shoot-out went in on one side and not
on the other (4 - 3 and 3 - 4). Both players read "Defeat" and the server marked the match disputed. That build still misread
the wait of a shoot-out and pressed buttons there; with the corrected one, the first five rounds of another shoot-out (4 - 4, not followed further) were the same
on both sides at a ping of 120 ms. That is not enough to call it fixed.

Provisional:

- behind the loading card the DS lobby and its two screens still run (the exchange of the two teams, then
  a few screens that wait for each other). Nothing is pressed for the player, but it is still the cartridge's way in, not ours;
- the rules cannot be chosen;
- IE1 has no match between players.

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
