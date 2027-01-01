# The native 3D renderer: the graphics card draws the 3D

Roadmap 4.9. `[video] renderer = gpu` (« 3D drawn by: Graphics card (test) » in the pause menu, Display page), off by
default. The processor renderer (`runtime/src/gpu3d.cpp`) stays the reference and the fallback.

## What stays and what moves

- **Stays on the processor**: the geometry engine (matrices, lighting, clipping, polygon list), and with it everything
  the game reads back: box, position and vector tests, `RAM_COUNT`, the clip matrix. Widescreen, the in-between frames,
  the online players and photo mode work on the polygon list, so nothing changes for them. Textures are decoded there too.
- **Moves to the graphics card**: drawing the polygons, edge marking, anti-aliasing, fog, and putting the 3D between the
  2D layers of the screen. The finished picture is a texture the window draws directly.

## How it draws

The compute shaders (`runtime/shaders/gpu3d/`), run through SDL's GPU API (Vulkan, Direct3D 12, Metal):

| Pass | When | What |
|---|---|---|
| `raster` | once per 3D frame | each pixel goes through the triangles of its 8×8 native-pixel tile in the DS's drawing order, and keeps its depth, colour, alpha, IDs, shadow mask and coverage in registers |
| `post` | once per 3D frame | edge marking, anti-aliasing, fog |
| `compose` | once per shown frame | the 3D between the 2D layers written down line by line (`BigLine`, gpu2d.cpp), blending, windows, HD letters, master brightness, widescreen columns, the 3D mask in alpha |

With the soft shadows of SMOOTH-3D.md (off at the start), `raster` runs twice, and `corners` four times in between.
With the hour or the weather (SKY.md), `sky` goes over the finished scene, then `raster` draws what the game lays flat over it, and `post` runs again. Asking for them asks for the graphics card too.

Why compute shaders and not the graphics card's own triangle drawing: a DS pixel depends on what is already there in ways
fixed blending cannot express (a translucent polygon never covers its own ID, shadows look at the ID and at a mask,
« equal » depth has a tolerance, anti-aliasing remembers the colour underneath). Emulators that use normal triangles
approximate these. Here the shader runs the processor renderer's arithmetic on the same setup values
(`build_triangles`), so the two agree and can be compared pixel by pixel.

**Textures and palettes changing during a frame.** The DS draws the 3D ahead of the picture, from texture memory as the
game left it after VBlank. The frame is described at line 0 (`build_scene`): textures are decoded, palette included, at
that moment, and copied. What the game writes later cannot reach it. A decoded texture has a serial number and is
uploaded once; the cache of `prepare_textures` says when texture or palette memory changed (generation of each 16 KiB).

**The 2D and the 3D.** The big picture never comes back. Instead, the 2D layers go up (about 400 KB per frame; only what changed with `NTR_NATIVE_2D=1`, see [`PERFORMANCE.md`](PERFORMANCE.md)) and are
put together there. The game itself only needs the 3D when it captures the display into its own memory; the processor
then draws that frame at the DS's size (`ensure_native`), exactly as with `resolution_3d = 1` (above it, the processor
renderer samples its large picture for this, which can differ on the edges). So **what the game can read never depends on the graphics card**
(saves, replays, online). HD letters whose colours come from the 3D under them ask for it too.

**Frames nobody sees.** A frame is only drawn when the window asks for its picture (`Gpu3dNative::picture`): light frames
and the frames fast forward skips cost no drawing.

## When it cannot

The game checks and goes back to the processor by itself, says why in the log (`[3d] renderer = gpu: ...`) and in the
menu:

- the window is not on Vulkan, Direct3D 12 or Metal (`api = d3d11` or `opengl`, an old card);
- a shader or a buffer is refused;
- a made-up frame with every kind of polygon, drawn by both at the start, differs in more than 1 % of its pixels;
- a frame costs the card more than 14 ms five measurements in a row (a software driver, a very old card). Supersampling
  goes down first, one step at a time; without it, the processor draws the same frame four times, and only gets the 3D
  back when it is faster (at large sizes it often is not, and the card works while the game goes on);
- the game did not get through its last two starts with the card (a driver that takes it down): `<settings file>-3d-start.txt`
  counts them and goes away after 300 3D frames or 1,200 shown, or when the game is closed. Choosing « Processor », then « Graphics card »
  again tries once more, and so does another version of the engine;
- a call fails while playing (driver reset): the frame on screen is drawn again by the processor and the game goes on.

The automatic 3D resolution and the « the PC does not keep up » notice take the card's time when it is the slower of the two.

**The whole card stops answering** (a driver reset: `VK_ERROR_DEVICE_LOST`, `DXGI_ERROR_DEVICE_REMOVED`): no driver gives it back
to the process that lost it, and the window itself can show nothing more. `present()` in `host.cpp` notices it; nothing is shown any
more, the game runs until it is kept in savestate slot 0 (as when the app goes to the background), leaves a small file
(`<game>-card-lost.txt`) and starts again, by itself or through the launcher (`card_loss_tick`, `card_loss.h`). Lost again within ten
minutes, that start uses Direct3D 11 or OpenGL, and the one after the processor only. `tools/bot/card_loss.py` loses a simulated card
in the game, the menu, the pause, photo mode, a replay's slow motion and with the second window; `tools/bot/faults.py`, while the game writes its save, with what else can go wrong
around the game (gamepad, display, sleep, settings, disk, sound).

## Settings

| `[video]` | Environment | |
|---|---|---|
| `renderer = software \| gpu` | `NTR_RENDERER` (also without a window, with `SDL_VIDEO_DRIVER=offscreen`; never judged too slow) | who draws the 3D |
| `supersampling = off \| 2 \| 3 \| 4` | `NTR_SUPERSAMPLING` | the 3D drawn 2, 3 or 4 times finer each way, then averaged: true anti-aliasing, of edges and of textures seen from afar. In the pause menu: Edge smoothing › Strong (×2). Lowered by itself when the frame would be larger than 10 million pixels |

## Test frames and comparison

`NTR_FRAME_DUMP=<folder>` with `NTR_FRAME_DUMP_AT=<frame>,<frame>` (or `NTR_FRAME_DUMP_EVERY=<n>`) and
`NTR_3D_SCALE=2` keeps frames of the game: polygons, registers, texture memory, 2D layers (`runtime/src/frame_dump.h`).
**They hold game data: never in the repository.**

```sh
cmake --build <build> --target gpu3d_compare
gpu3d_compare --scale 1 --out <folder> *.frame     # both renderers, differing pixels, pictures
gpu3d_compare --scale 4 --bench 50 *.frame         # what a frame costs, both ways
```

`NTR_GPU_COMPARE=<n>` (with `NTR_RENDERER=gpu`) does the same while the game runs: one 3D frame in n (1: all of them) is drawn by both, the log
counts what differs and `NTR_FRAME_DUMP` keeps those frames.

## What was compared

2026-12-25, a software graphics card (Mesa's lavapipe), every picture against the processor's: no pixel differs.

- Linux, Vulkan, ×2: the story chapters of `tools/bot/chapters.py` (towns, menus, dialogues, matches).
- **The Windows build, Direct3D 12**, under Wine (docs/development/DEVELOPMENT.md, « The Windows build on Linux »): 130 random
  frames at ×2 and ×3, bilinear textures, HD letters and supersampling included, then the French IE2 in 16:9 from a town to
  the first half of a match, 3 600 pictures.

What it takes from the processor, on three captured frames at ×4: 0.7 to 1.5 ms instead of 6 to 33 ms (four cores). With every
polygon cut in 16 (507 become 7,992): 9.5 ms instead of 49 ms. The time of a real card is still to be measured.

## Measuring it on a player's PC

No graphics card was available to write this: only a software one, which draws the right pixels but says nothing about
speed. The numbers of real cards come from the players' PCs:

1. in a scene with 3D (a town, a match), open Pause › Display › Advanced › **3D test** and press « Run the test » (shown to every player on a PC, not online; save first: a driver that crashes takes the game down);
2. the game stands still for some fifteen seconds: up to 200 made-up frames that go through every register, polygon kind
   and size, then the scene on the screen with both renderers at every size from ×1 to ×10 and with supersampling;
3. keep playing for ten seconds: the graphics card draws, and the processor draws every picture again to compare (the
   game may slow down meanwhile);
4. the result is copied as one message of Discord (a summary, then the times; `test_3d_message.h`), also when there is no usable card, and kept whole in `<settings file>-3d-test.txt`, next to the settings file. Done again in another scene before the game is closed, it adds to the same result.

It works whether « 3D drawn by » is on or off, and puts that back. The file holds the game's title, the engine's version,
the graphics card and its driver, and numbers: no picture, no save, no player name, no path. It is written after each
step, so it says how far the test went if a driver takes the game down. `NTR_3D_TEST=<frame>` starts it by itself at that
frame. What to read:

- the card's name and API, and `differ`: 0, or a few pixels per million;
- for each size, the processor's time, and the card's time next to the processor time it leaves. Under about 8 ms at a
  size, that size is comfortable (a DS frame lasts 16.7 ms, and the window needs some of it);
- « While playing »: pictures with differences, and where.

The graphics card does not become the default before this was read on real cards.

## Known differences

On the captured frames (towns, dialogues, menus, videos, matches, technique cut-ins and a goal, both games), all pixels
are the same at ×1 to ×4. What may differ:

- a graphics card whose own division is off: `divide()` in `raster.comp.hlsl` corrects it, to within a few quotients per
  million, which show only when a colour or a texel also sits exactly on a boundary.

HD letters inside 3D textures (the dialogues) are sent as 8×8 parts per texel, all the detail they have, so they are the
same at every size. The accessibility colour filters and the second window need the picture in memory: it comes back
from the card for them, which is slower. As in the processor renderer, the clear image (rear plane bitmap) and one-dot
polygon hiding are not drawn.

## Shaders

`tools/gpu3d_shaders.py` compiles them into `runtime/src/gpu3d_shaders_embedded.h` (SPIR-V, DXIL, MSL), committed: no shader
compiler is needed to build the game. `--check` verifies that the header matches the sources.
The Shaders workflow rebuilds it on `dev` when a source changes.
