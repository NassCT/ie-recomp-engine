# A match between two players (IE2, private test, roadmap 5.3)

Two players leave the world of the online game, play a real match of the game against each other
with their own story teams, and come back to the exact place they left. Works with *Tempête de Feu*
and *Tempête de Glace* (`BEEF`, `BEBF`; only Feu has been tried). Nothing of it is reachable
without a server that opens matches: no button exists yet (section 6).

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

1. **Calm.** The match waits for the free overworld (no dialogue, no menu), 60 s at most.
2. **Saved, kept.** The normal online save, then the exact moment (a savestate in memory) and the
   save memory.
3. **Lobby.** The machine goes back to the game as it was once started, the save's state is put in
   as for the online start, and the multiplayer mode is opened on its lobby (scene 15) instead of the
   story. The states of the lobby are set by its own functions: host for one, search and
   join for the other. No menu is shown and no button is pressed for the player.
4. **Match.** The players confirm the opponent, the rules, the field and their formation on the game's screens.
5. **Over.** At the final whistle and after "Victoire !" or "Défaite", the game wants to show records and to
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
- **A player closes the game.** The other one hears it at once and goes back to the world; it is a forfeit.
  A game that dies without a word is a cut: the other one waits the server's 30 s.
- **The lobby is left** (only the host has "Annuler" there): both go back to the world. Both report that they gave up,
  so the server files the match as `disputed`.
- **The result.** Both games report the goals; the server records a match when the two agree. A match decided by the shoot-out is
  reported with the goals of the match, so as a draw.

## 4. Trying it

Two games without a server, step by step (`tools/bot/pair.py`):

    python3 tools/bot/pair.py serve <exe> <folder> <save A> <save B> NTR_ONLINE_IE2=1 NTR_ONLINE_BOOT_TEST=1 \
        A:NTR_VERSUS=host B:NTR_VERSUS=join
    python3 tools/bot/pair.py c <folder> "w 300; a k A 4 60; shot 1"

`NTR_WM_LINK_DELAY=<frames>` slows the link down. With a local server (`ONLINE_IE2_ENABLED=true`,
`ONLINE_DEV_TOOLS=true`): `FREE=60`, each game with its `NTR_ONLINE_*` variables,
`NTR_VERSUS=challenge:<character id>` for one and `NTR_VERSUS=accept` for the other.

Tests: `tools/tests/test_wireless.py` (the wireless manager on a link, and the relay stream with
losses, delay and cuts).

## 5. What was checked, and what was not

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

Not checked: two PCs over the Internet; Blizzard; the English, Italian and Spanish cartridges (not mapped);
Feu against Glace; a person playing instead of the bot.

Provisional:

- the lobby, rules, field and formation screens are still the DS game's own. The aim is to go from the
  challenge straight to the kick-off;
- the goals of the shoot-out are not read;
- IE1 has no match between players.

## 6. For the interface

Nothing else is needed to start a match than, on the session controller:

- `challenge_player(character_id)`; `pending_match_challenge()` gives the one received;
- `respond_match_challenge(challenge_id, accept)`.

The rest follows from the server's answer. To show the button, wait for these two: the
player is on the same game (IE2 only for now) and is not already in a match.
