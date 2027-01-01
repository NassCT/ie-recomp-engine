# The station: from one game to the other

A first try, **off by default**: a character in front of the station of Inazuma Eleven 1 and 2 takes the player to the
other game, without the launcher. Only the trip: no item or level goes from one save to the other, and no player
either, unless the guest below is turned on.

`[game] station = true` in the settings file of the game one leaves from (or `NTR_STATION=1`). The game the train opens
has its train too, to come back, whatever its own setting.

**The switch** is « Train between the two games » on the pause menu's Game page, shown with `NTR_TRIALS=1` only until the
owner has seen it. It counts from the next start of the game. As the square stays empty when the other game is not
ready, a line under it says why (`station_report`, read again each time the menu opens): the other game is not beside
this one, it has no save, its station is still closed, the game must be
restarted, or a mod changed the scripts the agent goes into. During a trip the switch is greyed: the train runs until both
games are closed. A cartridge without a train shows
the switch greyed. The launcher has the same switch and the same lines (`src-tauri/src/train.rs`), one setting for both
games.

## What the player sees

- The character is on the station's square (`mr02b07`, the same map in both games), only when the other game is beside
  this one and has a save.
- The station of the other save is still closed: he says so. Open: he asks, saves the game by the game's own routine,
  and the other game opens in the world, behind a card.
- The player arrives at the station. A save made where the travel map cannot be opened (a room, a dungeon), or one that
  starts with a scene of the story, opens where it was saved: the story is never skipped.

## The pieces

| File | What |
|---|---|
| `runtime/src/station_script.cpp`, `ntr/station.h` | without the engine: is the station open in a save, the character and his texts added to a chapter's script, the packs, LZ10 |
| `runtime/src/station.cpp` | the other game and its save, the hooks, the files put in place |
| `runtime/src/station_guest.cpp`, `ntr/station_guest.h` | without the engine: the guest put in a save's image and taken out of it |
| `runtime/src/host.cpp` (`tick_ride`, `ride_away`) | the save, the card, the two processes |
| `tools/event_script.py` | the same writing as a tool, for mods ([`WORLD.md`](../modding/WORLD.md)) |

Nothing of the game is in the repository: the scripts are read from the player's cartridge, changed in memory.

**Is it open?** The places of the travel map are in the save, 12 entries of 8 bytes a region, from 0xA4 of the place's
block (0x4ABC in IE1, 0x4CC8 in IE2, whose Tokyo is region 1): order, number, two zeros, the chapter's script. The
station is number 6.

**The « yes »** is a line for the game's debug log (`0x3070`) whose number is ours: the event hook sees it.

**Arriving.** The save is put in the game's variables as for an online start ([`IE1-ONLINE-BOOT.md`](../online/IE1-ONLINE-BOOT.md)).
Once the world is calm, the engine does what the travel map does when a place is touched: the next map, the place's
number (region × 12 + number), the chapter's script, then the field's scene again. The save on disk does not change
until the player saves.

**Two processes.** The first game stays, without a window, starts the other one and waits. A game that ends with code 76
took the train back, 75 asks to be started again, any other code ends both. The launcher follows one process, as before.

## The guest

Behind a test switch: `NTR_STATION_GUEST=1`, with the train on. Before the train leaves, a card asks who comes along: one
player of this game, or nobody.

- He plays at the level of the other team, with the techniques he learns by levelling up. Players of the other game's
  story, and those it already has, are not offered. In the other team he sits on the bench when a place is free, else in
  the reserve.
- **The save on disk never holds him.** He is put in its image when it is read and taken out of every image before it
  is written. He is kept beside it, in `<save>.sav.guest`. The first time, the save is copied to `<save>.sav.before-guest`.
- He goes home when the player takes the train back. His progress there is lost.
- A player with two forms (Shawn Froste) needs the record of his other form too (`guest_players` in the save), or the
  game shows him at level 0.

What going away takes care of (`guest_leave`, and `guest_excluded` when the player takes him out of the club himself):

- What he wears goes back to the bag, and one pair of plain boots (item 151, his own) leaves it if he wears others.
  Only one: the game adds a pair each time a boots list is opened on other boots, for any player, and never takes one back.
  A bag with 99 of them is left alone, it may not have taken his.
- Who had his place in the eleven, or walked with the hero before him, has it back, also after several exchanges. Whom the
  player has sent to the reserve stays there.
- The other lists: `lineup_other`, and IE2's "multi 1" to "multi 3" (16 uids each, from the team + 0x90, 0xB0 and 0xD0;
  0xB0 is deduced from the two others). After the four of the "Défi" (+ 0x80) come their places, which are no uids.
- After an exclusion the game's memory still has his other form and the boots: every save is cleaned until it is closed.
- Quick saves are not shared between with him, after he left, and without him (`station_guest_memory`): the slot says it is
  empty. The rewind is cleared when he leaves the club.
- If he cannot be taken out, nothing is written, and the player is told that the last good save is kept.

Seen in the game (French IE1 and Firestorm, Linux): Shawn in IE1's eleven, a match and his Dribble rafale; the return;
an exclusion, then saves, the rewind and quick saves; boots and a bracelet lent and given back; a save refused on purpose.
Jim Wraith in IE2's eleven and "Défi", with the ball in a match.

Known and rare: the same player joining by himself between the exclusion and the next save is taken for the guest; quick
saves made after he left say they are empty at the next launch.

Seen too (Linux, the other cartridges made from the same save, its header changed): IE1 and *Tempête de Glace* in French, IE1 and
*Blizzard* in English, IE1 and *Tormenta de Fuego* in Spanish, IE1 and *Tempesta di Fuoco* in Italian: a guest there, another one back. After the return the
save holds the same as before, apart from the place and the time. IE1's save read again without the option, with the guest
off and with him: the same file, nobody in it. In matches, guests use their techniques: Jim Wraith « Spirale de défense »
(Firestorm), Maxwell Carson « Ballon illusoire » (*Tempête de Glace*).

Still to do before it is offered to players: Windows.

## Limits

- European IE1 and IE2, both versions, in the four languages (`station.cpp`), a game of the same language first.
  Not online, not on Android, not the Japanese ones.
- With both versions of IE2 beside IE1, the one with the latest save is taken (or the one the player came from).
- Checked through all the chapters with French IE1 and Firestorm only: both ways, there and back, 22 saves; once
  there and back with the Windows games under Wine, not on a real Windows PC.
- Quick saves hold the changed scripts: with the train on, or once the other station opens, the slots are not those made
  before. They come back with the option off. Loading one, or a rewind, during a trip cancels it.
- The first game's process, without a window, is what the launcher follows. Ended by force (Task Manager), it leaves the
  other game running.
- The other game's save is the one its settings name (`[game] save`).
- A character added to a map shows when the map is entered: not in a save made on the square itself and continued from the
  title, until one leaves it and comes back. Arriving by the train, the square is entered again, also from such a save
  (the train itself saves there): before 2027-01-01 the agent was missing after one trip there and back.

## IE3

Read in its files, nothing written. The event scripts have nearly the same format, the square is the same map, and
place *n* of the travel map is a bit of the save: the station is place 27. Missing: a direct start in the world, the hook for
the « yes », saving then handing over to another program (IE3 is another engine, which the launcher starts in its own
way). And its station is closed in the 117 story saves used for the tests (chapters 5 to 11): the chapters' scripts
open it in the last of their steps, so probably once the story is over (not checked).
