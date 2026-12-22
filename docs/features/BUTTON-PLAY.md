# Playing with the buttons, and the text speed

Part of the DS engine (IE1 and IE2, European cartridges), always on, with no setting and no mod: on a DS some
screens and the whole of a match only answer the stylus; on a PC the keyboard and the gamepad play them too.
The mouse and touch keep working at the same time: while the stylus is down the buttons do nothing, so whichever
the player used last wins. Code: `runtime/src/button_play.cpp` (`button_play.h`), called by the host once a frame
before the native mods. Roadmap 4.8.

The buttons are the DS buttons of **Settings › Controls** (keyboard and gamepad, by key position by default: W A S D
on a QWERTY keyboard are Z Q S D on an AZERTY one). A small strip shows what the buttons do on
the screen shown now, with the key or the gamepad button bound to them, as the device used last shows it (6
languages), only where the picture shows nothing of the game's own interface: outside the screens, or in the
widescreen columns of a screen (the game draws its buttons and texts in the 4:3 middle). In a layout without such a
place (stacked, side by side, hybrid in 4:3) the strip is not drawn, so it never hides a button or a text; checked on
window captures of the placement screen in the hybrid, wide, single, second-window, stacked and side-by-side layouts.
In a match a yellow arrow marks the player the buttons move.

## What the buttons do

| Where | Button | What happens | How |
|---|---|---|---|
| Name keyboard (new game) | A | types the key under the cursor (the D-pad moves it, as on a DS) | a touch on the key |
| Field | Select | opens the bag, wherever its icon was put | a touch on the icon (found by a hook on `FieldMenu_OnTouch`) |
| « Sortez votre stylet ! » | A | goes on | a touch |
| The teams before a match | A | « Suite » | a touch |
| Placement before a kick-off or a set piece, time-out (« Temps mort ») | D-pad, A | a cursor on « Début », « Continuer », « Menu »; A presses it | **the game's own routine** (below) |
| | X | our player nearest to the ball goes next to it (« Placez un joueur près du ballon ») | a drag |
| | Y | he goes 56 px away from it (« trop près du ballon ») | a drag |
| | L held | the D-pad moves the view | the game's own |
| Statistics (half time, full time) | A | « Continuer » | a touch |
| After a goal | D-pad, A / Y | « Retour au match » or « Revoir » / « Revoir » | the game's own routine |
| Match, open play | stick or D-pad | **the player we control runs that way** (360° on the stick, 8 ways on the D-pad and the keys) | **the game's own order** (below) |
| | A (our ball) | pass to the teammate in the direction held (else the best one towards the goal) | the game's kick routine |
| | B (our ball) | shot (on IE2 the long shot « T » when the game offers it) | the game's kick routine, or its button |
| | A (their ball) | the player we control goes for the ball | the game's own order |
| | X (their ball) | control the next of our players nearest to the ball | (the module's choice) |
| | Select | time-out, when the game offers it | the game's own routine |
| | Y held | the D-pad moves the view | the game's own |
| | L or R held (2 s) | the burning phase (« Frénésie »), as on a DS | the game's own |
| Set piece (kick-off, corner, free kick) | A | the kick, to the teammate in the direction held | the game's kick routine |
| Duel, shot choice, defensive choice, techniques | D-pad, A | a yellow cursor on the commands; A takes it | the game's own routine |
| | B / X | back / the techniques, when the screen has them | the game's own routine |
| **Penalty**, in the match and the shoot-out, for the shooter and the keeper | D-pad, A | the cursor on the goal's five cells, lit by the game itself; A takes the cell | the game's own routine |
| Order of the shoot-out's shooters | D-pad, A | (the game answers the buttons there) | the game's own |
| A line of text over the field (« Tir adverse! Que faire? ») | A | goes on | a touch in the middle |

The player we control: ours with the ball; else the one picked with X; else our field player nearest to the ball.

### The game's own run

The game keeps, for every player of a match, an **order** (`docs/modding/MATCH-AI.md`: x, y where he runs to, and
an action at `+0x1C`). A path drawn with the stylus gives the drawn player the action `0x0A` (« the player we
control runs ») through `SetAction`. While a direction is held, the module writes that order every frame: the
action `0x0A` and a point 48 px ahead of the player in that direction. The game then runs him there with its own
animation, speed and ball control (a holder keeps dribbling), so the run follows the stick at any angle; when the
direction is released the game's own AI takes him back. No touch is made for a run.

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

### Still a touch, and what still needs a stylus

Given to the game as a touch: a line of text over the field, « Suite », the statistics, the key of the name keyboard,
the bag, « Sortez votre stylet ! », and the drags of X and Y at the placement.

Nothing met so far needs the mouse. Gone through with the buttons only (French cartridges of IE1 and IE2, 2026-12-22):
title, files, the field's whole menu with its sub-menus, transfers (IE1), Multiplayer menu, its name keyboard, the
crest (IE1). At the placement the players can still only be put exactly where one wants with the stylus. Not gone
through: shops, training, trades, Contact Mode and wireless play.

## Text speed

Pause › General › **Text speed**: *As in the game* (default), *Fast* (three letters a frame) or *Instant* (each page
at once). `[game] text_speed = game | fast | instant`; `NTR_TEXT_SPEED` for tests. The game still writes every
letter: a replacement hook on its letter printer (IE1 `0x02057e80`, IE2 `0x020583a8`) runs it again within the
frame; a pause written in the text is kept. The window counts its letters at `+0x1E85` on IE1 and `+0x1E81` on IE2.

## Online

Both are allowed online: they give no advantage in the shared world. (Native mods stay refused online.)

## Addresses

IE1 and IE2 differ only by the two tables of `button_play.cpp` (French cartridges); each `game_<game>.h` names the
table (`NTR_BP_GAME`) and the shift of its cartridge (`NTR_BP_SHIFT`: IE1 English 0x560, Italian 0x200, Spanish 0x120;
IE2 English 0x620, Italian 0x3C0, Spanish 0x1E0). The IE2 addresses were found by comparing the code of the two
games (functions matched by their instructions, calls and relocations masked) and checked in the game; the other
cartridges' by `tools/port_addresses.py`, every reference agreeing. Found on the way: the match roster marks the
keepers with the flag `0x80` of `+0xF0` (slot 0 is the captain, not always the keeper: Mark plays in the field in
IE2's last chapter); IE2's camera holds x before y (IE1 y before x); the « Sortez votre stylet ! » screen is neither
the scene manager's current screen nor updated every frame, so it is recognised by its overlay (IE1 66, IE2 71).

| Screen | IE1 (`YEEF`) | IE2 (`BEEF`) |
|---|---|---|
| Scene manager | `0x02197960` | `0x0219B920` (pointer `0x020C44F0`) |
| Name keyboard | ov040, class `0x02169B44` | ov045, class `0x0216CAC4` |
| Teams before a match | ov064, `0x02169354` | ov069, `0x0216C2D4` |
| Placement | ov061, `0x0216A600` | ov066, `0x0216D7E0` |
| Statistics | ov062, `0x021690F8` | ov067, `0x0216C0F8` |
| Time-out | ov060, `0x02168CD0` | ov065, `0x0216BC90` |
| Play screen (state at +8: 4 play, 0xB duel, 0xF penalty, 0x3D after a goal) | ov001, `0x02129AF4` | ov001, `0x0212A908` |
| Play screen of the shoot-out (the same routines) | ov001, `0x0212A27C` | ov001, `0x0212B090` |
| Order of the shoot-out's shooters | ov063, `0x02168198` | ov068, `0x0216B118` |
| Roster, ball, camera | `0x020E09E0`, `0x020C4E80`, `0x020C4D98` | `0x020E0300`, `0x020C4940`, `0x020C476C` |

## Tests

`tools/tests/test_button_play.py` (the helper mod `native_mods/all_penalties.c` makes every foul a penalty). Recorded inputs (`NTR_INPUT`, the bot's pipe, a session replay) are DS inputs,
as they were recorded: the module leaves them alone unless `NTR_BUTTON_PLAY=1` (the tests of this module; `=0`
turns it off). Local test saves: `IE1_MATCH_SAVE` (before the friendly match against Occulte), `IE2_MATCH_SAVE`
(before the match against the fake emperors).
