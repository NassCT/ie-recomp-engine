# The offline tournament

A new mode, **behind a test switch**: three matches in a row with the player's own team, against teams of the cartridge
that get stronger. The player's save knows nothing of it: no experience, no item, no record, no match counted.

`NTR_TOURNAMENT=1`, Inazuma Eleven 1 and 2, European cartridges. Never online, not on Android. No page in the menus yet.

## What the player sees

- Walking about in the world, L + R held for a second: the screen goes dark and the first match opens, with the team's
  usual pages before it.
- A match won: back in the world, on the same spot, and three seconds later the next one. L + R held there stops.
- A draw goes on: extra time, then the shoot-out, as in the cup of the story.
- A match lost, or left: the tournament ends, back on the same spot.
- Quick saves and quick loads do nothing during a match of the tournament. The rewind does not leave the match.

## Starting a chosen match

Everything is the game's own. The field does the same before a match of the story, a friendly or a wild encounter
(ov000 `0x02104C40` in IE2, `0x02104914` in IE1):

1. both screens fade out, and the field waits for the end of it;
2. *choose the match*: the record of `games.dat` is copied into the match, with its opponent, level, number and script;
3. the application is asked for the match mode. It changes once the field has nothing left on its way.

French cartridges, Tempête de Feu for IE2 (the others: `moved()` in `runtime/src/game_address.h`):

| What | IE1 | IE2 |
|---|---|---|
| the match | `0x020E8E00` | `0x020E8720` |
| choose the match (match, record of `games.dat`): 0 when there is none | `0x0206CD78` | `0x0206DC84` |
| set the opponent's level (match, 0, d): the average level of the player's team + d; (match, 1, n): n. From 1 to 99 | `0x0206CCA4` | `0x0206DB94` |
| the average level of a team (match, 0: the player's) | `0x0206B4B8` | `0x0206C2A8` |
| the application: mode asked at +8, mode at +0xC (1 title, 2 match, 3 story) | `0x020C4B00` | `0x020C44C0` |
| ask for a mode | `0x0203E2FC` | `0x0203E400` |
| is a fade out begun? / begin one of n frames / is it still going? (screen 0 stands for both) | `0x02132E6C` / `0x02132B88` / `0x02132CD4` | `0x02133CD8` / `0x02133A24` / `0x02133B38` |

The match mode then prepares the teams itself.

`games.dat` (`data_iz/logic/`, and the language's folder in IE1) has 512 records of 48 bytes. The number to give is the
place in the file. What the tournament reads: `0x00` the opponent, `0x03` its level, `0x0A` the rule (1: 11 against 11),
`0x0C` the half it starts at, `0x0D` 1 for a friendly, `0x10` bit 0 for no presentation. The friendlies of IE2 go from level 3
to level 93.

## Extra time and the shoot-out

What follows a period is in the match's rule (`gamerule.dat`, copied to the match + `0x22C`), in the half-word at +6:

| Bit | The match has |
|---|---|
| `0x02` | a second half |
| `0x04` | extra time |
| `0x08` | the second half of extra time |
| `0x10` | a shoot-out |

The friendlies use rule 1 (the value of `0x0A` in `games.dat`; `0x23`): a draw ends them. The cup matches of the story use rule 4 (`0x3F`). The engine sets
the three bits all through a match of the tournament, because the game copies the rule again while the match opens
(bits set just after *choose the match* are gone at the kick-off).

## Reading the result

| What | IE1 | IE2 |
|---|---|---|
| 1 once the match is decided | `0x020CACBD` | `0x020CA3FD` |
| the period, 12 and more for the shoot-out | `0x020CACBE` | `0x020CA3FF` |
| the goals, a byte per team, the player's first | `0x020CACC6` | `0x020CA408` |
| the shoot-out: the goals of each team, then the round (words) | `0x020E9354` | `0x020E8CD4` |

« Decided » keeps the value of the match before until the new one is set up: it counts once it has been 0.

The engine leaves 200 frames after it turns to 1, when « Fin du match » and « Victoire ! » have been shown, before the page
of the experience and the items.

## The save does not change

Before each match the engine keeps the exact moment of the world (as a quick save, in memory) and the image of the save.
From there to the return, what the game saves stays in memory. After the match the moment and the image are put back, so
the player finds the world as it was to the frame, and the file is never written. If the moment cannot be loaded, the
game goes back to its title with the save of before.

Closing the program in the middle of a match is like closing it in the world just before: the file is untouched, and what
was not saved is lost.

## Which teams

`runtime/src/tournament_draw.cpp`, without the engine: among the 11-a-side friendlies, one match per team, three whose
levels in the file are nearest to the player's team −2, +1 and +4, each stronger than the one before. The match is then
played at exactly those levels from the average of the team, so a strong team never has an easy round.

## The pieces

| File | What |
|---|---|
| `runtime/src/tournament_draw.cpp`, `ntr/tournament.h` | the draw |
| `runtime/src/tournament.cpp` | the rounds, the calls into the game, the moment and the save |
| `runtime/src/host.cpp` (`tick_tournament`) | is the world calm, L + R, the messages |
| `tools/tests/test_tournament.py` | the draw |
