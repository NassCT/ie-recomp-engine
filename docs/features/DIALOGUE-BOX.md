# The dialogue box

The story's dialogues in a box of ours, drawn over the window at its real resolution: who speaks, their face, the text
and the answers. IE1 and IE2, European cartridges. With our own interface,
off since 2026-12-24 (`NTR_INTERFACE=native`, `NATIVE-SCREENS.md`), and in the menu themes (`NTR_THEME`, "In a theme" below). With the DS's screens, a chosen Game font (`text_font`) other than the
DS's lifts the game's box the same way, but draws that
same box again (`dialogue_sharp`): the cartridge's frame, colours, tabs and answers at their places, with the game's own
font drawn as lines (`text_game_letter`), or a sharp one. The DS's letters leave it to the DS's picture.

## What it is

The game still runs its own box: the speed of the letters, the pages, the cursor, the sounds and the script are the
cartridge's. Only the drawing changes.

- **Left out of the picture.** The DS draws its box with flat polygons of the 3D engine. While the game sends its sprites
  (hooks around `Sprites_Draw`), each polygon is marked with the piece of the box it is and the picture it is sent for
  (`gpu3d_set_pieces`, `runtime/src/gpu3d.cpp`). The mark follows it until it is shown, two pictures later or in one added
  in between, and what is marked is never drawn by the game's picture. The words are read at the same moment and kept with it. Neither may be asked of the
  game's memory when the picture is made: the game has gone on, may have closed its window or turned the page, and its
  own box would show for a picture or two.
- **The end.** The game's box goes first and the face slides away after it. Ours has the face inside: it goes with the box.
  `dialogue_sharp` draws the face to the end, as the DS.
- **Read.** `runtime/src/dialogue_view.cpp` reads the window's object: the page (rows, colours, letters shown so far),
  the answers and the one chosen. The face is the game's picture with its own pixels, a mod's. The name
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

## In a theme

`runtime/ui/themed_dialogue.h` draws the same box in the colours and letters of the theme's pages, on their sheet of 1280 x 720 standing
on the bottom of the screen. Everything else is as above: what is read, what is left out of the picture, the clicks. During a match
(`native_in_match`) and on a phone the theme leaves the box as it is without one. On the light theme the game's coloured words are
darkened to be read (`themed_talk_ink`).

Looks (Nass, 2027-01-01): the character is cut by the lower edge of the box (the empty rows under some faces are measured and left
out, `themed_talk_bust`) and stands out at the top; the answers have no frame around them, close to each other and to the box; the
answers, the name and the box have slightly round corners, except in Arcade, which is all squares.

The name and the face come together (`together` in `dialogue_view.cpp`): the games change the name up to ten pictures before the face,
so the box keeps the name it had until the face is there or the line starts.

Seen on 2027-01-01: IE2 in the four themes (face, name, text, three answers), the opening by steps, a click on an answer at 4:3, 21:9, the
pause during a dialogue; IE1 in Arcade (face, name, the badge lit). Without a theme IE2's pictures are those of the build before.
`test_themed_pages` draws it with words in
the game's colours, nobody speaking, a name and answers known only as the game's picture, and clicks each answer. Not seen in the game: those
pictures, a match's own box, a real gamepad or touch screen.

## Where the DS's box stays

- During a match, in a theme.
- The phone layout, the second window, online, and the replay of a recorded session.
- A run without a window.

## Checking that the game's own never shows

`python3 tools/bot/interface_audit.py --saves FOLDER` plays chapters with `NTR_INTERFACE_AUDIT=1`: at each picture shown,
those added by smooth 3D included, the engine looks for polygons whose texture is where the box had one in the last half
second (`dialogue_left_to_the_game`), whatever was marked. One is a failure.

## Tried

In the game, on real scenes of both cartridges: narration without a name, one and several pages, the badge image by image, « Oui / Non » with the
keys and with a gamepad's buttons, 16:9. On IE2 only: a click on an answer, the gamepad stylus on one, the pause and its menu during a dialogue, the screenshot, the 3D drawn by the
graphics card, the hybrid, stacked, side-by-side and single layouts, the closing of
the box image by image with « 3D fluide » on and off, and the game's own buttons (by hiding from the reader that the
answers were « Oui » and « Non »). On IE1 only: a shop's three answers, with the small screen at
its default place, in the middle on the right and at a place of the player's. The other sets of answers were read in the cartridge's
files but not seen in the game. Blizzard and the other languages are built from the same code but were not tried. Not tried either: a mod that replaces the faces.
