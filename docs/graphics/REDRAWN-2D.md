# The 2D redrawn at a higher resolution

`[video] hd_textures = true` (Pause › Display › **HD textures**, 6 languages; off by default: the outlines are guessed, and
the owner does not want small faces changed unasked). It takes the place of the screen filter. Roadmap 4.9, IE1 and IE2, every cartridge: nothing in it depends on the game.

The menus, frames, icons, sprites and letters of the DS are 256×192 pictures. The values of the filter choose
how those pixels are enlarged; this one draws the picture again. The outline of a letter or an icon is a staircase of
pixels that stands for a line: the line is found and drawn at the size of the picture shown, with the exact part of
each new pixel it covers. Flat colours, straight lines and the square corners of the frames do not change. Nothing is
stored or shipped: the outlines are found in what the player's own cartridge draws, each time it draws it.

## How it works

`runtime/src/art2d.cpp` (the outlines) and `runtime/src/gpu2d.cpp` (the picture).

1. While the DS draws its lines, the engine keeps every layer apart: the four backgrounds and the sprites, with their
   priorities, windows, blending and brightness, line by line.
2. At the end of the picture, each layer is looked at on its own. For each corner of each pixel, the colours along the
   two diagonals say whether an outline cuts it (the rule of the xBR family of enlargers, written here from its
   description), at 45°, flatter or steeper. Transparent counts as a colour, so the outline of a sprite is found in the
   sprite, whatever is behind it: this is what a filter on the finished picture cannot do. Where thin strokes meet (the
   bar of a t, the foot of an I), the corners stay square: filled in, they made blobs of the letters.
3. The picture is enlarged as before, then the pixels with a cut corner are drawn again: what each layer shows on both
   sides of the line is put together with the layers under it, by the same rules as the DS (priorities, windows,
   blending, the 3D behind or in front, brightness), and mixed by the part covered.

The picture is at least four times finer than the DS's (3D ×1 and ×4: ×4; ×2: ×4; ×3: ×6; ×5 and more: the 3D's
size); the 3D keeps its own resolution. Then it is fitted to the window in whole pixels (the last step smoothed). Rows whose layers did not
change since the last picture are kept: a still menu costs almost nothing.

The games also draw flat pictures with their **3D engine**: the portraits and boxes of the dialogues, the characters of
the field maps, the players of a match. The 3D engine already knows them (`looks_like_sprite`); their textures get the
same outlines, four times larger, once, and are kept with the decoded texture (`redraw_texture` in `gpu3d.cpp`). A pixel
there is drawn or not, as in the game: the edge of a character is moved, never made translucent. This needs the 3D at ×2
or more (Auto starts there); what the game reads back from the 3D (a capture) can then differ at an outline.

The textures of the scenery and the models are drawn again the same way (`g_redraw_scenery`).

The text is another setting, **Game font** (`[video] text_font`, [`NATIVE-SCREENS.md`](../features/NATIVE-SCREENS.md)). It is `ds` at the start. With `modern`,
or with `traced`, which only `NTR_INTERFACE=original_hd` shows since 2026-12-24,
**the game's text is not in the picture any more** (`text_hd_window`): the renderers put what is under a letter in its
place and say where each one is, in which colours and what covers it (`gpu2d_window_letters`, `gpu3d_window_letters`);
`window_text.cpp` then draws them over the window, at its resolution. With `traced`, **in the game's own font**: the cartridge has it only
as small bitmaps of strokes one pixel wide, and `traced_letter.cpp` makes lines of them, through the middle of their
pixels, with the slopes and the curves evened out and the straight strokes and square corners kept. Each letter is where
the game puts it. The small font has too few pixels to show its shapes: its letters are drawn as those of the large one.
The dialogue box writes with the same letters. No letter is stored or shipped: they are traced from the player's cartridge.
`modern` (`text_hd_window_font`) writes in Barlow Semi Condensed instead, a word starting and ending where the game's does.
A text takes the brightness and the blending of the screen. A letter the game has partly drawn over is not one any more.
A mod's HD font stays in the picture.

With `traced`, the words that are part of a picture (« Retour » on a button) are found by their shape in `word_pictures.h`
(`word_picture.cpp`, made with `tools/word_pictures.py`, IE1 and IE2 in French and IE1 in English) and drawn as lines in a
larger copy of it. The grey dots that soften them on a DS go; an outline stays. The table has a number per word, nothing of
the games. The 2D layers, and the words too thick, clipped or shaded, keep their pixels. The other words that the game keeps as pictures (the names
of the techniques) go through this filter. A picture taken from the game's memory (the bot's `shot`) does not have the
window's text; a screenshot (F12) does.
Turning HD textures on in the menu sets a 3D resolution of ×1 or ×2 to Auto: the DS draws its dialogue boxes, faces and letters with
the 3D engine, and at ×2 there is no room for a smooth outline.
Measured headless on IE2's deer park, with the software renderer: 13.5 ms a frame instead of 9.9 at 3D ×2, 34 instead
of 27 at ×4.

What does not go through it: letters drawn from the player's HD font (they are already drawn at that size), the
scenery and the 3D models, a line the game shows from memory (videos).
With `renderer = gpu` the graphics card puts the pictures with 3D together itself. It gets, for each pixel an outline
cuts, all that the pixel can show and draws the same thing (`pack_cut_pixels` in `gpu2d.cpp`, `cut_pixel` in
`compose.comp.hlsl`), at the resolution of the 3D: nothing is smoothed at ×1, little at ×2. `NTR_GPU_COMPARE=1` compares
it with the processor's picture.

`docs/modding/MODS.md` (HD textures) still wins where a player installs better pictures.

## Tests

`tools/tests/test_render_polish.py` (`cpp/render_polish_test.cpp`): square corners and straight lines stay, a
diagonal is the same in its four mirrors, the covers are the areas of the cuts; a scene of 128 sprites with blending,
windows and priorities keeps the colour of every DS pixel in its middle, and keeping the unchanged rows gives the
picture made from nothing. `test_gpu3d_mt.py` (`cpp/gpu3d_mt_test.cpp`): a sprite of the 3D engine is drawn again, the
other polygons do not change, 1 and 4 threads give the same picture.

## Cost

Measured headless on a shared 4-core machine at 3D ×2, processor time of all the threads: IE1, 8000 frames to a match,
17 ms a frame instead of 11. IE2 in widescreen, 3950 frames, 23 ms on average from one frame to the next instead of 11.
With the 3D's resolution on Auto, it is lowered when the processor does not follow. Seen in both games (French cartridges), in
a real window in widescreen too; not tried on a phone nor on a slow PC.
