# Playing with the buttons, and the text speed

Part of the DS engine (IE1 and IE2, European cartridges, and the Japanese IE1), on by default, without a mod; Pause › Controls ›
« Play with the buttons » (`[game] button_play = false`) turns it off, matches included. On a DS some
screens and the whole of a match only answer the stylus; on a PC the keyboard and the gamepad play them too.
The mouse and touch keep working at the same time: while the stylus is down the buttons do nothing, so whichever
the player used last wins. Code: `runtime/src/button_play.cpp` (`button_play.h`), called by the host once a frame
before the native mods. Roadmap 4.8. The game's own texts and pictures name these buttons too:
[`CONTROL-WORDS.md`](CONTROL-WORDS.md).

The buttons are the DS buttons of **Settings › Controls** (keyboard and gamepad, by key position by default: W A S D
on a QWERTY keyboard are Z Q S D on an AZERTY one). A small strip shows what the buttons do on
the screen shown now, with the key or the gamepad button bound to them, as the device used last shows it (6
languages), only where the picture shows nothing of the game's own interface: outside the screens, or in the
widescreen columns of a screen (the game draws its buttons and texts in the 4:3 middle). In a layout without such a
place (stacked, side by side, hybrid in 4:3) the strip is not drawn, so it never hides a button or a text; checked on
window captures of the placement screen in the hybrid, wide, single, second-window, stacked and side-by-side layouts.
In a match a yellow arrow marks the player the buttons move.
Trial only (`NTR_TRIALS=1`, Accessibility › Distinct match markers, default off): the
same player's mark is a white outlined chevron and the existing pass target is a hollow
diamond. The two shapes are constrained to their actual game screen, including the phone
layout and the second window. No new player selection, target prediction or game rule;
off during online play.

## What the buttons do

| Where | Button | What happens | How |
|---|---|---|---|
| Name keyboard (new game) | A | types the key under the cursor (the D-pad moves it, as on a DS) | the game's own |
| Field | Select | opens the bag | the game's own button for it, X |
| « Sortez votre stylet ! » | A | goes on | the story's script is told that a touch ended (below) |
| The teams before a match | A / X | « Suite » / « Infos » | the game's own routine |
| Placement before a kick-off or a set piece, time-out (« Temps mort ») | D-pad, A | a cursor on « Début », « Continuer », « Menu » (and « Fuite » in a small match, never the first choice); A presses it | **the game's own routine** (below) |
| | X | our player nearest to the ball goes next to it (« Placez un joueur près du ballon ») | the game's own routine for a player held |
| | Y | he goes 56 px away from it (« trop près du ballon ») | the same |
| | R held | **any of our players is moved with the stick or the D-pad**; X picks the next one, the view follows him | the same |
| | L held | the D-pad moves the view | the game's own |
| Statistics (half time, full time) | A | « Continuer » | the game's own button for it, B |
| After a goal | D-pad, A / Y | « Retour au match » or « Revoir » / « Revoir » | the game's own routine |
| Match, open play | stick or D-pad | **the player we control runs that way** (360° on the stick, 8 ways on the D-pad and the keys) | **the game's own order** (below) |
| | A (our ball) | pass to the teammate in the direction held (else the best one towards the goal) | the game's kick routine |
| | B (our ball) | shot (on IE2 the long shot « T » when the game offers it) | the game's kick routine, or its button |
| | A (their ball) | the player we control goes for the ball | the game's own order |
| | X (their ball) | control the next of our players nearest to the ball | (the module's choice) |
| | Select | time-out, when the game offers it | the game's own routine |
| | Y held | the D-pad moves the view | the game's own |
| | L or R held (2 s) | the burning phase (« Frénésie »), as on a DS | the game's own |
| Set piece (kick-off, corner, free kick) | A | the kick, to the teammate in the direction held; nobody that way: to the one A alone gives | the game's kick routine |
| Duel, shot choice, defensive choice, techniques | D-pad, A | a yellow cursor on the commands; A takes it | the game's own routine |
| | B / X | back (also from the techniques to the first commands) / the techniques, when the screen has them | the game's own routine |
| **Penalty**, in the match and the shoot-out, for the shooter and the keeper | D-pad, A | the cursor on the goal's five cells, lit by the game itself; A takes the cell | the game's own routine |
| Order of the shoot-out's shooters | D-pad, A | (the game answers the buttons there) | the game's own |
| A line of text over the field (« Tir adverse! Que faire? ») | A | goes on | the game's own routine |

The player we control: ours with the ball; else the one picked with X; else our field player nearest to the ball.

That table is the **first way** (`[game] button_style = first`). The one on at the start. Open play has a second one,
below, off until chosen; every other line of the table is the same in both.

### The second way to play a match

`[game] button_style = second` (Pause › Controls › « Match with the buttons »; `NTR_BUTTON_STYLE` for a test). The owner found the
first way poor (2026-12-25). Played again and read, it has these faults: one player obeys where the stylus commands the
whole team; he runs on for up to 48 px once the direction is released; after the ball is lost the buttons keep the player
who lost it (seen: he stood still for 120 frames while the rival left); nothing says who gets a pass; A sends a defender
for 45 frames only.

Three ways were compared: one player moved directly, as in football games (and Victory Road, the series' first game
without a stylus); a cursor that imitates the stylus, too slow while the match runs; and the match stopped while orders are given, as
the tactical pause of strategy games on consoles. The second way is the first of these plus the last.

| Button | Our ball | Their ball |
|---|---|---|
| stick, D-pad | the holder runs that way, and **stops when it is released** | the player with the yellow arrow, the same |
| A | pass to the teammate under the **white arrow** (the one in the direction held) | held: he goes for the ball as long as it is held |
| B | shot | |
| X | | another player: the one in the direction held, else the next one nearest to the ball; kept 150 frames |
| **L** held, or a tap to begin and another to end | **orders**: the match waits | the same |
| Y held, Select, R held | the view, the time-out, the burning phase (L no longer starts it) | the same |

- **Who we control** without the ball: the player a pass flies to, at once; else the one best placed between the ball and our goal. Another
  takes his place only when he is 24 px nearer, 110 px while the stick is pushed, never during the 150 frames after X.
- **Orders**: a push of the direction goes to the next player that way; A held with the direction draws his run,
  as the stylus would (the green arrow is the game's own); B erases it; the view follows. When L is released everybody goes.
  The mouse draws runs as well while the match waits.
- **The stop is the game's own.** Before each step of the match the play screen asks a routine of its own (its virtual method +0x58; IE1
  main `0x0203F86C`, IE2 main `0x0203FA38`, not moved by the languages) whether something has the screen; not 0, nobody
  moves and the clock waits, as during a dialogue. A hook after it answers 1. Not in a match between two consoles, where
  the orders are given while the match goes on, nor in the Japanese IE1 (not mapped: no orders there).
- **The run drawn is the game's own.** The routine the stylus calls while it draws (IE1 `0x02107BC0`, IE2 `0x02108218`: screen, x, y) takes the player
  from the screen's +0x2C, or from +0x30 for the first place, which empties his path; it keeps ten places at most, inside the field, and
  sends the messages of a match between two consoles itself. The path is in the order: +0x34 the places, +0x84 the one he runs to, +0x85 how many.

### The buttons' places

`[gamepad] by_label = true`: while A, B, X and Y still have the places of a Nintendo gamepad or those of an Xbox one, they take those of the
gamepad just plugged in, so that A is the button marked A (the cross on a PlayStation one), as in the pause menu. Buttons the
player has moved are left alone, and placing one of the four in the menu writes `by_label = false`. On the keyboard each of the six buttons has a second key for the right hand (J, K, I, U, O, and
Space for L), beside W A S D; the keys of before still work.

### The game's own run

The game keeps, for every player of a match, an **order** (`docs/modding/MATCH-AI.md`: x, y where he runs to, and
an action at `+0x1C`). A path drawn with the stylus gives the drawn player the action `0x0A` (« the player we
control runs ») through `SetAction`. While a direction is held, the module writes that order every frame: the
action `0x0A` and a point 48 px ahead of the player in that direction. The game then runs him there with its own
animation, speed and ball control (a holder keeps dribbling), so the run follows the stick at any angle; when the
direction is released the game's own AI takes him back. No touch is made for a run.

One order is not touched. The kicker of a **penalty** gets the action `0x24` from the game (IE1 `0x02065A90`, IE2
`0x02066824`): he goes to the ball and shoots by himself. A run written over it, by a direction held or by A at that
moment, took the kick away, and the match stayed there for good: the kick routine refuses every other kick of a
penalty (the Japanese IE1 was not read for it).

The players are read **by slot**, through the table of pointers after the roster (`+0x81F0`, the one the
game's own routine reads), because the ball names a slot. The ranks in the roster are not the slots, and each
match played without leaving the game puts its rivals 11 entries further (IE1: the 15th, the 26th, ... the 70th;
IE2: the 16th, the 32nd, the 43rd, the 59th).
Read by rank among 32, the rivals were lost from the third match on: B did nothing any more, and a player with another
slot than his rank could not take a free kick.

### Measured: how fast a run answers

`NTR_BUTTON_LOG=1` logs the controlled player every frame of a match, and the module logs `run answered after N
frames` when, after a press or a turn of more than 45°, the player first moves within 37° of the direction held
(measured 2026-12-22, IE1 friendly match against Occulte and IE2 match against the fake emperors, from the tests'
routes):

| Case | Frames until he moves that way |
|---|---|
| A player running towards a pass, up held the way he already went (IE2) | 1 |
| The holder, standing, then left held (a 90° turn) (IE1) | 4 |
| The holder dribbling up, then down held (a 180° turn) (IE1) | 14 |
| The player who has just received a pass (IE1) | 32 (the game's control of the ball first) |
| The kicker right after his kick-off pass (IE1) | ~24 (the end of his kick) |

He then runs at the game's own pace (about 1 px a frame, 0.7 to 1 for a holder dribbling). What limits it is the
game itself, not the order: the game keeps the order the module writes (the action stays `0x0A` frame after
frame, the AI does not take it back while a direction is held), but it finishes a kick, a ball control or a turn
before it follows a new direction, and during a set piece (the kick-off, a corner, a free kick) nobody moves until
the kick: the stick then only aims the kick.

### The game's own choices

A screen of a match handles the end of a touch in one routine, which takes the touch areas pressed. The module calls
it from a hook on the screen's update with the area under the cursor, so nothing is touched and the stylus stays free.
It does nothing while a dialogue has the screen, as the game's own handler. A penalty is the state `0xF` of the play
screen (step `0x34`: the choice of the cell, areas `0x1E` to `0x22`), in the match and in the shoot-out, which has its
own class with the same routines. The routine that lights the cell under the stylus is given the cursor's cell.

### No touch is simulated

The module never touches the screen for the player: `button_play_input` only reads whether the player's own stylus is
down. Where no button of the game does it, the game's own routine is called, or its own state is given what the
stylus would have left there:

- **A player held at the placement.** The game's routine for a player held (IE1 `0x02168294`, IE2 `0x0216B3B0`) takes
  a place of the screen; it keeps the game's limits (the halfway line, the distances to the others and to the ball), so
  a player stops where the stylus would have stopped him.
- **A message at the placement** (state 7): the change of state the end of a touch does (IE1 `0x02167814`, IE2
  `0x0216A924`, state 8).
- **« Suite » and « Infos »**: the routine the end of a touch calls (IE1 `0x021671FC`, IE2 `0x0216A180`) with the area
  9 or 8. The game takes A itself only while the players come in.
- **« Sortez votre stylet ! »**: the screen has no handler; the story's script waits. It is given the buttons
  pressed once a frame (IE1 `0x02054858`, IE2 `0x02054B90`), where the end of a touch is the bit `0x4000`: A sets it.
- **A dialogue over the match** (half time, the end): the script takes A itself. Outside open play, with no choice on
  the screen, A is therefore left to the game as well.

### What was gone through with the buttons only

French cartridges, 2026-12-23. **IE1 and IE2**: the way to a match (stylus screen, dialogues, teams, placement,
kick-off, passes, runs, duels); in IE1 a whole match with it, shortened by a test mod (half time, statistics, end,
back on the field). The shop, the choice of a player for training and its result, friendly matches, scout,
transfers, rules, club search, player index, order of the members, technique passing and tutorial answer the game's
own buttons (most of these screens name them); they were opened by putting their scene on the game's stack, so the
shop was empty and no purchase was made. **IE1**: the Multiplayer menu, its keyboard, Contact Mode with its warnings and
settings. Not gone through: what needs a second console. English, Italian and Spanish cartridges use the same code with
the shifts below and were not played.

**Japanese IE1** (`YEEJ`, 2026-12-23), a new game with the buttons only: name, first dialogues, walk, menus, stylus
screens, the small battles, the practice match, then the 11-a-side match against 帝国 to the next chapter: placement,
kick-off, passes, runs, duels (command and technique), shots, time-out, half time, replay menu, statistics. The shop
and the travel map take the game's own buttons. Penalties, for the shooter and the keeper, were seen with the test
mod `all_penalties.c`. In the shoot-out the state 4 is not the ball in play but the wait before a kick: a kick asked for
there blocked the game for good, so the buttons do nothing then. Not met: extra time.

What the Japanese build does differently, handled by the module:

- There is no kick routine apart from the play screen's press: a pass or a shot goes through that press, with a place
  of the field.
- After a goal the first button is もう一度見る (the replay, area `0xE`) and the second 試合再開 (`0xF`): the direction
  starts on the second one, as on the European cartridges (« Revoir » `0x15`, « Retour au match » `0x16`).
- The statistics take A themselves; the European ones are given B.
- There is no « T » on a long shot, and the technique the story asks for is the only one the game accepts in the match
  against 帝国 (its buttons refuse the stylus too).

## Text speed

Pause › Game › **Text speed**: *As in the game* (default), *Fast* (three letters a frame) or *Instant* (each page
at once). `[game] text_speed = game | fast | instant`; `NTR_TEXT_SPEED` for tests. The game still writes every
letter: a replacement hook on its letter printer (IE1 `0x02057e80`, Japan `0x020418d0`, IE2 `0x020583a8`) runs it again within the
frame; a pause written in the text is kept. The window counts its letters at `+0x1E85` on IE1 and `+0x1E81` on IE2.

## Online

Both are allowed online: they give no advantage in the shared world. (Native mods stay refused online.)

In a match between two players (IE2, [`VERSUS.md`](../online/VERSUS.md)), the guest plays the second team: its players
have the slots 16 to 31 of the roster, the host's 0 to 15. A run is asked for as the stylus asks for one there, by the two
messages "forget this player's path" (type 1) and "add this place" (type 2): the host's game moves everybody. The same
module gives the answer of a player whose time is up.

## Addresses

IE1 and IE2 differ only by the tables of `button_play.cpp` (French cartridges, and a third one for the Japanese IE1); each `game_<game>.h` names the
table (`NTR_BP_GAME`) and the shift of its cartridge (`NTR_BP_SHIFT`: IE1 English 0x560, Italian 0x200, Spanish 0x120;
IE2 English 0x620, Italian 0x3C0, Spanish 0x1E0). The IE2 addresses were found by comparing the code of the two
games (functions matched by their instructions, calls and relocations masked) and checked in the game; the other
cartridges' by `tools/port_addresses.py`, every reference agreeing. Found on the way: the match roster marks the
keepers with the flag `0x80` of `+0xF0` (slot 0 is the captain, not always the keeper: Mark plays in the field in
IE2's last chapter); IE2's camera holds x before y (IE1 y before x); the « Sortez votre stylet ! » screen is neither
the scene manager's current screen nor updated every frame, so it is recognised by its overlay (IE1 66, IE2 71).

| Screen | IE1 (`YEEF`) | IE2 (`BEEF`) |
|---|---|---|
| Scene manager | `0x02197960` (pointer `0x020C4B30`; `0x02197800` in a match between players) | `0x0219B920` (pointer `0x020C44F0`) |
| Name keyboard | ov040, class `0x02169B44` | ov045, class `0x0216CAC4` |
| Teams before a match | ov064, `0x02169354` | ov069, `0x0216C2D4` |
| Placement | ov061, `0x0216A600` | ov066, `0x0216D7E0` |
| Statistics | ov062, `0x021690F8` | ov067, `0x0216C0F8` |
| Time-out | ov060, `0x02168CD0` | ov065, `0x0216BC90` |
| Play screen (state at +8: 4 play, 0xB duel, 0xF penalty, 0x3D after a goal) | ov001, `0x02129AF4` | ov001, `0x0212A908` |
| Play screen of the shoot-out (the same routines) | ov001, `0x0212A27C` | ov001, `0x0212B090` |
| Order of the shoot-out's shooters | ov063, `0x02168198` | ov068, `0x0216B118` |
| Roster, ball, camera | `0x020E09E0`, `0x020C4E80`, `0x020C4D98` | `0x020E0300`, `0x020C4940`, `0x020C476C` |

The Japanese IE1 (`YEEJ`) is another build: the scene manager through the pointer `0x020FB630`, the name keyboard ov029
`0x0215A15C`, the teams ov050 `0x0215AC20`, the placement ov047 `0x0215B2E8`, the statistics ov048 `0x0215A1C8`, the
time-out ov046 `0x02159BF8`, the play screen ov001 `0x0212DBB8` (shoot-out `0x0212E12C`), the roster `0x020F5400` (0x188
bytes a player), the ball `0x020F0920`, the camera `0x020F0850`, the stylus screen ov051.

## Tests

`tools/tests/test_button_play.py` (the helper mod `native_mods/all_penalties.c` makes every foul a penalty). Recorded inputs (`NTR_INPUT`, the bot's pipe, a session replay) are DS inputs,
as they were recorded: the module leaves them alone unless `NTR_BUTTON_PLAY=1` (the tests of this module; `=0`
turns it off). Local test saves: `IE1_MATCH_SAVE` (before the friendly match against Occulte), `IE2_MATCH_SAVE`
(before the match against the fake emperors).
