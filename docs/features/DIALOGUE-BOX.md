# The dialogue box

The story's dialogues in a box of ours, drawn over the window at its real resolution: who speaks, their face, the text
and the answers. IE1 and IE2, European cartridges. Only with the interface **New**
(Pause › Display › Game interface, `NATIVE-SCREENS.md`). With the DS's screens, a chosen Game font (`text_font`) other than the
DS's lifts the game's box the same way, but draws that
same box again (`dialogue_sharp`): the cartridge's frame, colours, tabs and answers at their places, with the game's own
font drawn as lines (`text_game_letter`), or a sharp one. The DS's letters leave it to the DS's picture.

## What it is

The game still runs its own box: the speed of the letters, the pages, the cursor, the sounds and the script are the
cartridge's. Only the drawing changes.

- **Left out of the picture.** The DS draws its box with flat polygons of the 3D engine. `gpu3d_set_lift`
  (`runtime/src/gpu3d.cpp`) takes the places in video memory of the box's textures, asked again at each 3D frame,
  leaves their polygons out and lists them, only when the frame of the box is one of them.
- **Read.** `runtime/src/dialogue_view.cpp` reads the window's object: the page (rows, colours, letters shown so far),
  the answers and the one chosen. The face is the game's picture with its own pixels, a mod's, or, with `[video] hd_textures`, enlarged with straight outlines (`art2d.h`). The name
  is only a picture in the game: its letters are noted when the game sets it (a hook), and known again by the picture
  after a savestate. A name never heard is shown as the game's picture.
- **Drawn.** `runtime/ui/dialogue_box.h`, in the colours of `runtime/ui/theme.h`, over each copy of the bottom screen. The rows are cut where the game cuts them,
  and the box slides in and out with the game's. While the game is stopped (pause, its menu) a picture of the box taken
  then is shown: drawing it again would take the menu's clicks and keys.
- **The badge.** A key with a bolt on the bottom right corner, always there: blue and dim while the letters come or an answer
  is asked, orange and blinking when a button goes on, with that button above it. It is the DS's little ball: it lights up
  when the game shows its own, and its brightness is read from it, so it blinks in the game's time and stops with it.
- **Answers.** They come once the question is written, as on the DS. A plate each, the chosen one yellow with its button. The game has them as one picture: « Oui / Non » is known by
  its place in the window, the others (`kAnswers` in `dialogue_view.cpp`: the shops' « Acheter / Vendre / Quitter », the mode, the
  caravan...) by the content of the picture, a hash. A picture that is not in the table keeps the game's own buttons, in our
  panel: those of the cartridges other than the French ones and the English IE1. The small screen goes up when it would hide them, wherever the player put it. A click
  on an answer is given to the game as a touch on its own; the places of the DS's answers, which are not seen, are not
  clickable.

The screenshot shortcut takes the window with the box. The picture of a savestate and the bot's `shot` take the DS
screens, so the box is missing there, as in the preview of the Display page and a picture
the game captures of its own 3D; use `window NAME` in `tools/bot/drive.py`.

## Where the DS's box stays

- The phone layout, the second window, online, and the replay of a recorded session.
- A run without a window.

## Tried

In the game, on real scenes of both cartridges: narration without a name, one and several pages, the badge image by image, « Oui / Non » with the
keys and with a gamepad's buttons, 16:9. On IE2 only: a click on an answer, the gamepad stylus on one, the pause and its menu during a dialogue, the screenshot, the 3D drawn by the
graphics card, the hybrid, stacked, side-by-side and single layouts, the closing of
the box image by image with « 3D fluide » on and off, and the game's own buttons (by hiding from the reader that the
answers were « Oui » and « Non »). On IE1 only: a shop's three answers, with the small screen at
its default place, in the middle on the right and at a place of the player's. The other sets of answers were read in the cartridge's
files but not seen in the game. Blizzard and the other languages are built from the same code but were not tried. Not tried either: a mod that replaces the faces.
