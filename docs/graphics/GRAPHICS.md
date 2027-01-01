# Graphics: roadmap for GPU, AA and upscalers

Checklist for giving the player the option to use the GPU (Vulkan, Direct3D 12, Metal) instead of the software
renderer and, on top of that, better anti-aliasing, TAA and upscalers (FSR, DLSS). The checked items already
exist; the rest is a plan. Each phase delivers something the player already uses, even if the following ones never
ship.

**Rules for every phase:**
- Software stays the default and the reference: it is deterministic, runs without a window and decides what is
  "right".
- The game does not notice the backend: the 256×192 `g_native`, the DS screen capture and the registers come out
  the same.
- Everything optional, in `[video]` in `ie2firestorm.ini` and in the launcher. If the API does not open (old driver, WSL2
  without a GPU), the game says so in the log and falls back to software.
- A release with nothing from the game, as today: shaders and SDKs come through `sdk/` or precompiled, if the
  license allows it.

## Already there

- [x] Software 3D (`runtime/src/gpu3d.cpp`): the geometry engine builds the polygon list; on `SWAP_BUFFERS` it is
  drawn at the start of the next frame, as on the hardware
- [x] Multi-core 16-row horizontal strip rasterizer (`kStripRows = 16`, per-strip triangle binning and L2-resident
  strips) over a reusable `BandPool` (`NTR_3D_THREADS`: `0`/unset = auto clamped to 1..4 cores, `1` = single-threaded,
  explicit `2..16` up to 16 threads; active for `scale >= 2` with ≥16 polygons), bit-for-bit identical across any
  thread count
- [x] Z/W-buffer, the seven texture formats (cache in `decode_textures`), modulate/decal/toon/highlight/shadow,
  translucency, alpha test, polygon ID, edge marking, fog and the DS's AA. The AA blends a partly covered edge
  pixel with what lay under it; an anti-aliased opaque polygon also draws the pixels just outside its outline (up
  to half a native pixel) over another opaque polygon at the same depth, so the seam two polygons share is a mix
  of both and never shows the layers below (thin dark lines along the ground's triangles otherwise, worst at 2×
  and up; `test_ie2_ground_seams.py`)
- [x] Internal resolution from 1× to 10× (`resolution_3d`, `NTR_3D_SCALE`, `kMax3dScale`); the game reads
  `g_native` and the window uses the large frame (`gpu3d_hi_row_color/alpha`)
- [x] 2D + 3D composition on the CPU (`runtime/src/gpu2d.cpp`), 2D layers stretched
- [x] Presentation through SDL_Renderer (`host.cpp`: `SDL_UpdateTexture` + `SDL_RenderTexture`), with the
  `nearest` filter, ImGui through `imgui_impl_sdlrenderer3`

Today's limits: above 4× the 3D asks for a strong processor; 5-bit colour per channel (RGB555); uploading and
composing large frames costs memory bandwidth. Measurements, and what the window does when a frame takes too long:
[PERFORMANCE.md](PERFORMANCE.md).

## Phase 0 — Presentation on the GPU (SDL_GPU)

The base for the rest. SDL_GPU comes with SDL3 and covers Vulkan, D3D12 and Metal with one code path. Since SDL
3.4, SDL_Renderer itself runs on top of it (`SDL_CreateGPURenderer`). So drawing the screens, the notices and ImGui
(`imgui_impl_sdlrenderer3`) stay the same, and the device is reachable (`SDL_GetGPURendererDevice`) for the next
phases. This replaced the `Presenter` interface and `imgui_impl_sdlgpu3`, which were the initial plan.

- [x] `[video] api = auto|d3d11|opengl|vulkan|d3d12` and `NTR_GPU_API`: `auto` is SDL_GPU on the API SDL
  picks (Direct3D 12 or Vulkan), else SDL's default renderer (Direct3D 11 on Windows, OpenGL on Linux); `d3d11` and `opengl` pin SDL's renderer to that API; `vulkan` and
  `d3d12` are SDL_GPU (marked BETA in the interface)
- [x] Fallback: if the chosen API does not open, the log says why and the game uses the default renderer
- [x] Log of the API in use (`[host] renderer: SDL_GPU (vulkan)`), also shown in the pause menu
- [x] ImGui (pause menu, achievement notices) working over SDL_GPU on D3D12 and Vulkan
- [x] `lcd` filter (out of the menu since 2026-12-24): whole pixels (integer nearest upscaling into a render target, then linear up to the screen size)
  with the DS screen grid multiplied on top (one cell per DS pixel), without a shader, on any API
- [x] `hd_textures` (out of the menu since 2026-12-24): the menus, sprites and portraits drawn again at a higher resolution ([`REDRAWN-2D.md`](REDRAWN-2D.md))
- [x] Option in the launcher and the pause menu (Video → Graphics API, Upscaling filter); the API applies when the
  game opens
- [x] **Done when:** window captures come out the same with the default renderer and with SDL_GPU. On Windows,
  with `nearest` and with `lcd`, D3D11, SDL_GPU/D3D12 and SDL_GPU/Vulkan gave pixel-identical images. WSL2 has no
  Vulkan driver and the fallback to OpenGL worked
- [x] `[video] vsync = auto|on|off` (1.7.c-16, the picture judders or tears while it scrolls, mostly in
  borderless full screen). See "Presentation and pacing" below
- [x] `[video] fps_cap = 60|30` (2.5.b): presents every second frame at a steady 30 fps while keeping game logic,
  sound and controls at full 60 Hz DS speed (intended for frame-generation tools; skips display of non-shown frames
  via light frames and disables `interpolate_3d` while active)
- [x] `[video] fps_cap = unlimited` (4.9), with `interpolate_3d`: as many pictures as the PC makes. See "Smooth 3D" below
- [x] `[video] interpolate_3d` (4.9, off by default): "Smooth 3D", up to one picture per refresh of the display.
  See "Smooth 3D" below
- [x] `[video] second_window = false|true` (2.5.c): opens the top screen (or bottom with `swap_screens`) in a second
  independent SDL3 window with the `nearest`/`lcd` filters, `hd_textures` and `integer_scale`, keeping vsync on the main
  window only
- [x] `[video] layout = phone` and `[video] phone_screens = auto|stacked|side-by-side` (2.7.e): mobile touch layout
  (`runtime/src/touch_pad.h`, [`ANDROID.md`](../development/ANDROID.md)); `widescreen` and `second_window` do not
  apply in phone layout
- [x] `auto` prefers SDL_GPU (Direct3D 12 / Vulkan / Metal) and falls back cleanly to SDL's default renderer when
  unavailable
- [x] Metal: on macOS (roadmap 2.7.c), `api = auto` takes SDL_GPU on Metal and loads the embedded MSL 2.3 fragment
  shaders (`runtime/src/shaders_embedded.h`, generated with `spirv-cross --msl --msl-version 20300 --msl-decoration-binding`,
  entrypoint `main0`), unlocking SMAA in the pause menu (`runtime/ui/ui.cpp`)

### Presentation and pacing (1.7.c-16)

Until 0.1.60 every API presented without vsync, and the game kept the DS's 59.8261 frames/s on its own clock
(`wait_frame`). Read in SDL 3.4.18's sources, what vsync 0 then does:

| API | vsync 0 | vsync 1 (or n) |
|---|---|---|
| `d3d11` (SDL's renderer) | `Present(0, DXGI_PRESENT_ALLOW_TEARING)` when the swap chain allows tearing and is not exclusive full screen, else `DXGI_PRESENT_DO_NOT_WAIT` (a frame is dropped when the queue is full); flip-sequential, 2 buffers, frame latency 1 | `Present(n, 0)`, n = 1 to 4 |
| `opengl` | `SDL_GL_SetSwapInterval(0)` | swap interval n |
| SDL_GPU (`auto`, `vulkan`, `d3d12`) | mailbox, else immediate (tearing), else FIFO; one frame in flight | FIFO; only 1 (no 2 to 4) |

Full screen is SDL's borderless desktop full screen (`SDL_SetWindowFullscreen` with no mode set): Windows lets
such a window flip on its own (independent flip), so `ALLOW_TEARING` and immediate really tear there, while a
window is composed by DWM and does not. With 59.83 frames/s on a 60 Hz display, the refresh that shows a new frame
slides by 0.29 % of a frame each frame: a tear line crawling over the picture (D3D11, immediate), or, through the
compositor or mailbox, a frame shown twice every 4.6 s and, while a frame is ready close to a refresh, the jitter of
the frames' work making refreshes alternately repeat and skip frames. `tools/tests/cpp/frame_pacer_test.cpp`
simulates it: frames of 3 to 12 ms of work, two minutes, about 650 repeated refreshes and 630 dropped frames.

`[video] vsync = auto` (default) locks the game to a display within 0.5 % of n × 59.83 Hz: vsync every n refreshes,
the present's wait for the display paces the game (`FramePacer`, `runtime/src/frame_pacer.h`), at 60 Hz 0.29 %
faster than a DS, and the audio pacer's rate follows (`AudioPacer::set_speed`). In the same simulation: no repeated
or dropped frame, with the display reporting its rate exactly or 0.1 % off. A frame that misses a refresh makes the
next one run without being shown (the game and its sound keep their time); a present that does not wait (a hidden
window) leaves the pacing to the pacer's clock, 0.3 % faster than the display. 120 Hz locks with `d3d11` and
`opengl` directly (swap interval 2); on `SDL_GPU` (whose FIFO swap chain only supports interval 1), refresh multiples
such as 120, 180 and 240 Hz (and `fps_cap = 30`) lock without tearing via pre-present cadence pacing (`plan_vsync` /
`cadence_sync` in `runtime/src/frame_pacer.h`). Non-multiple rates such as 75 or 144 Hz keep the DS clock (`on`: with
vsync, a frame shown twice now and then, no tearing). The pause menu and the pause screen stop sleeping 16 ms after a
present that waited.

Not checked on a real display yet (this was written without a GPU): that each API's present waits as modelled
(the pacer counts a present of 0.5 ms or more ending near its deadline as a wait), and the `[pacing]` line
(`NTR_PACING_LOG`) on Windows in full screen.

## Phase 1 — Post-processing over the software image

Full-screen passes over the screens, without touching the rasterizer. They need neither depth nor motion vectors.

- [x] 3D mask in the frame's alpha byte (`gpu2d.cpp`: 0xFF where the 3D is the top layer, 0 elsewhere), so the
  passes do not blur the HUD and the 2D text. In this game part of the HUD is 3D (the field backpack) and is in
  the mask
- [x] FXAA: taken away (2026-12-23), see "What was taken away" below
- [x] SMAA 1x (`runtime/shaders/smaa_edges`, `smaa_weights` and `smaa_blend.frag.hlsl` over the unmodified
  `smaa/SMAA.hlsl` from iryoku/smaa, MIT, high preset): luma edges, blending weights (with the area and search
  textures, embedded in `shaders_embedded.h`) and blending, one set per screen at the frame size. An edge only
  counts between two pixels of the mask, so the 2D is never blended. Vulkan and D3D12 give identical images. On
  the field it smooths the field lines, the slanted wall and the shadow better than FXAA did
- [x] FSR 1: taken away (2026-12-23), see "What was taken away" below
- [ ] Sharpening (CAS) alone
- [x] Own shaders through SDL_Renderer's `SDL_GPURenderState` over SDL_GPU, in HLSL, kept precompiled in
  `runtime/src/shaders_embedded.h` (`tools/shaders.py`; `--update-msl` regenerates MSL while keeping SPIR-V/DXIL
  intact; verified without writing by `tools/shaders.py --check` in CI), so the player's PC needs no shader compiler.
  SPIR-V by glslc or dxc, DXIL by dxc (`~/tools/dxc-*/bin/dxc`; pinned release and SHA-256 in
  `.github/workflows/shaders.yml`), and MSL 2.3 by `spirv-cross --msl --msl-version 20300 --msl-decoration-binding`
  (entrypoint `main0`). The fragment shader inputs are `TEXCOORD0` (colour, `[[user(locn0)]]`) and `TEXCOORD1`
  (uv, `[[user(locn1)]]`), as in SDL's vertex shader
- [x] `[video] post_aa = off|smaa`, in the pause menu (Display › Edge smoothing). With `d3d11` or `opengl` (or `auto`
  without SDL_GPU), the log says the pass stayed off
- [x] 3D polygons drawn like 2D sprites (textured, the same w at every vertex, the texture straight with each texel
  on 1 to 4 whole native pixels: characters on the field maps, portraits, text boxes and menus the game draws in
  3D) stay out of the 3D mask of the enlarged picture (`gpu3d_hi_row_sprite`) and of `smooth_textures`:
  SMAA leaves their pixel art sharp (roadmap 1.7.c-20, 1.7.c-21)
- [x] Display page of the pause menu (the launcher no longer has it: each setting in one place), see below

### The Display page and its preview (2026-12-23)

Three parts: **Picture** (3D resolution, who draws the 3D, edge smoothing, texture smoothing, pictures per second, game font),
**Screens** (window, widescreen, second window, layout, scaling) and **Advanced** (vsync, renderer, 3D test). A choice of three or more is a
list that opens (`choice_row`, `list_box` in `ui.cpp`). **Pictures per second** is one setting for `interpolate_3d` and
`fps_cap`: Original, Smooth (the 3D at the display's rate), Unlimited (as many pictures as the PC makes) or 30 at most.

Beside them (above them on a narrow window), the **preview**: the scene the menu was opened on, drawn again with the
settings of the moment and shown pixel for pixel, so what is seen is what the game will show. Holding C, Y / Triangle
or the button shows it as it was when the menu was opened. Drag the picture, or push the right stick, or press I J K
L, to look elsewhere; it starts on the middle of the 3D.

- `gpu2d.cpp` keeps the lines of the last frame shown (`gpu2d_keep_frame`, only while the menu is about to open);
  `gpu2d_show_again` makes the picture again from them, after `gpu3d_draw_again` drew the 3D list again at the new
  size. The game does not run and none of its memory changes: nothing is drawn, read back or kept for it.
- `host.cpp` ("The Display page's preview") uploads it and draws it as the window would, filter and edge smoothing
  included, into a texture; once per change of a setting, not per menu frame.
- The time it took is compared with a frame's (`preview::too_heavy`): a size the PC cannot follow says so in yellow at
  once, before the player leaves the page, and names the way out. The notice during the game stays
  ([PERFORMANCE.md](PERFORMANCE.md)).
- A scene without 3D says where to look for some; a size with more pixels than the display can show is not offered
  (`preview::size_useful`; the one in use stays).
- `[video] supersampling` and `post_aa` are one row, **Edge smoothing**: Off, Light (SMAA) and, when the graphics card
  draws the 3D, Strong (supersampling ×2; ×3 and ×4 can still be written in the settings file).

The small screen of widescreen has no setting: its place and size are changed with the mouse in the game (right click
held, wheel, double right-click to put it back), remembered in `pip_spot`, `pip_x`, `pip_y` and `pip_size`; the page
says so under Widescreen. The side of the small screens in Hybrid (`wide_side`) stays in the settings file only.

### What was taken away

The owner tried every choice on their PC: too many looked alike or served nothing. Compared on the same frames of both
games; an old settings file (or launcher) that still has one gets the nearest left, without a message
(`migrate_display`, `config.cpp`).

| Gone | Why | Now |
|---|---|---|
| `filter = linear` (Soft) | only a blur | `nearest` |
| `filter = sharp` | the same picture as Pixels but for the width of a few pixels | `nearest` |
| `post_aa = fxaa` | the same edges as SMAA, and it also softens the drawings | `smaa` |
| `filter = lcd` (DS grid), `hd_textures`, `interface = native` | the owner does not want them (2026-12-24) | the DS's pixels and screens; keys forgotten |
| `swap_screens` (menu row) | the owner does not want it (2026-12-24) | the key and F4 stay |
| `resolution_3d = 9` and `10` | the same largest size in the three games | `8` |
| `upscaler = fsr1` | made for natural images: on pixel art, a slight sharpening nobody noticed | nothing |

## Phase 2 — 3D rasterizer on the GPU

The geometry engine stays on the CPU; only rasterization goes to the GPU.

Done as compute shaders rather than triangles and stencil, off by default: how it works, what is checked and how to
measure it is in [`NATIVE-3D.md`](NATIVE-3D.md). The list below was the plan; what is left:

- [x] `[video] renderer = software|gpu` and `NTR_RENDERER`, back to the processor by itself when the card cannot
- [x] Z and W depth, textures, repeat/flip/clamp, toon/highlight, translucency, alpha test, IDs, shadows, edge marking,
  fog, AA, wireframe: the processor renderer's arithmetic, compared pixel by pixel
- [x] 2D and 3D put together on the GPU; what the game reads is still drawn by the processor, at the DS's size
- [x] `NTR_GPU_COMPARE=1`, and captured frames replayed by `gpu3d_compare`
- [ ] Measured on real graphics cards (Pause › Display › 3D test)
- [ ] On by default
- [ ] Scale above 10× without CPU cost
- [ ] Optional: `color_depth = ds|full` (8 bits per channel, less banding in the fog and the translucency)
- [ ] Optional: `texture_filter = off|bilinear|anisotropic` (the DS does not filter; the software renderer already
  has `smooth_textures`, bilinear)
- [ ] An open path for the mods' high-resolution textures (the software renderer already draws them: `hd/textures/`
  in [`MODS.md`](../modding/MODS.md), "HD textures")

## Polygons as the DS draws them (roadmap 1.8.c)

Found by playing the same inputs in melonDS and in the port, `video.resolution_3d = 1`, original interface, and comparing
the pictures pixel by pixel. The 2D screens seen (maps, menus, team pages, the match's scoreboard) are identical. In
`build_triangles` (`gpu3d.cpp`), which the processor and the graphics card share:

- **Rows, not triangles** (every size): the DS fills a polygon row by row from its left side to its right one. A fan of
  triangles gives the same picture only when colors and texture coordinates go straight across it; a floor whose corners
  are lit differently showed a crease along its diagonal. Such a polygon is cut into 2x2 to 8x8 pieces along its rows.
  So is a polygon folded inwards on one side (the trail of IE2's « Tourbillon vivant »): a fan would fill its notch.
- **15 bits of depth** (every size): a corner's depth is cut as on the DS. Of two characters at nearly the same depth, the
  first drawn stays in front.
- **Solid texels hide what is behind** (every size): bit 11 of a polygon's attributes only says whether its translucent
  pixels write their depth. Its opaque ones always do, also when its texture has both (formats A3I5 and A5I3): the giant
  of « Tempête de feu » lost its face to the flames behind it.
- **Whole pixels** (x1 only): corners are cut down to a whole pixel and read at the pixel's top left. A native picture drawn
  between enlarged ones (fast forward) keeps exact places, or it would jump.

What still differs at x1: single texels of slanted textures (the DS rounds its perspective correction to 8 or 9 bits), and
the ball, a little narrower than on the DS, which also fills the last pixels of a polygon's sides.

## Phase 3 — Real anti-aliasing

- [ ] MSAA 2×/4×/8× in the GPU rasterizer (`[video] msaa`)
- [ ] Edge marking and fog over the resolved samples (or per sample, if the difference shows)
- [ ] SSAA: render above the window and reduce with a good filter, without the 10× ceiling
- [ ] `outline_scale`: thicken the characters' black outline (edge marking) with the scale, to keep the DS look
  at high resolution
- [ ] The DS's AA can be turned off when there is MSAA

## Phase 4 — TAA and temporal upscalers

All of them need jitter, depth and motion vectors. The hard part is the vectors: the DS sends a new polygon list
every frame, with nothing saying which is which.

- [ ] Subpixel jitter (Halton) in the projection, only in the player's image (`g_native` gets no jitter)
- [ ] Linear depth per pixel (comes from Phase 2)
- [ ] Camera motion vectors: reprojection by the previous frame's projection matrix (solves the scenery)
- [ ] Per-polygon vectors: match polygons between frames by texture, palette, matrix and order in the command
  block, keeping the previous positions (solves the characters)
- [ ] If matching is not enough: a stable ID per model (player, ball) from the game's draw calls
- [ ] Reactive mask for the 2D, the HUD, animated textures, technique particles and the Mobiclip videos
- [ ] Own TAA (no SDK), to validate jitter, vectors and masks
- [ ] FSR 2/3 (AMD FidelityFX SDK, MIT, Vulkan and D3D12, any GPU)
- [ ] DLSS and DLAA (NVIDIA, RTX only), through Streamline or the DLSS SDK
- [ ] XeSS (Intel), optional
- [ ] Native mode (FSR/DLAA with input equal to output) as AA only
- [ ] `[video] upscaler = off|fsr1|taa|fsr|dlss|xess`, `upscaler_quality = native|quality|balanced|performance` and
  `NTR_UPSCALER`
- [ ] Out of scope: frame generation, made from finished pictures. The game's own 3D (30 pictures/s) is drawn at the
  display's rate from its polygons instead: see "Smooth 3D" below. Its matching of objects by texture and
  palette (`frame_between.h`) is what per-polygon vectors would need.

## Widescreen (`video.widescreen`)

Experimental, `auto` by default (since 2026-12-10). One setting, `[video] widescreen = auto | 16:10 | 16:9 | 21:9 | off`
("Widescreen" in the pause menu's Display page; `auto` picks `21:9` on a display at least 2.05 times as wide as
it is high, `16:9` from 1.68 times, `16:10` from 1.50 times (16:10, 3:2), `off` below (4:3, 5:4), again when the window changes
display or a display changes mode: `host.cpp`, `auto_widescreen`), gives the window its shape and widens the 3D at once: one screen large in a 16:10, 16:9 or 21:9
window, the other small over it (picture in picture, moved with the mouse), and the 3D widened to the window.
`layout` (hybrid, stacked, side-by-side, single) applies when it is off. Older files are read as the nearest new
setting (`config.cpp`, `migrate_widescreen`): `layout = wide` or `ultrawide` becomes `16:9` or `21:9` whatever
their `widescreen = true/false` (the layout then reads `hybrid`), and a `true` or `false` left under another
layout becomes `off` (it did nothing there). The game's log says which one applies
(`[host] widescreen: 21:9 (96 more 3D columns on each side)`).

**How IE2 sets its projection.** Logged with a temporary hook on `MTX_LOAD_4x4` in projection mode (hokkaido
street, walking): the field camera loads a perspective matrix every 3D frame (`m[0] = 8920`, `m[5] = 11892`, so
4:3 and a vertical field of view of about 38°; `m[11] = -4096`), sometimes multiplied by a 4x3 matrix (`MTX_MULT`,
the camera); the 2D drawn with the 3D engine uses an orthographic projection (`48, 64, -3`, translated by -6144):
256×192 units onto the screen. The matrices come through the GX FIFO from shared NitroSDK-style code, not from
one place per scene, so patching the game's matrices would mean hooking that code, and the game also reads the
results back (`CLIPMTX_RESULT`, position and box tests: culling, picking, 2D markers over the 3D).

**What the renderer does instead** (`gpu3d.cpp`, `widescreen.h`, `gpu3d_set_widescreen`): the frame gets 26 (16:10,
308×192), 42 (16:9, 340×192) or 96 (21:9, 448×192) more native columns on each side. For a viewport as wide as the
screen (`0..255`), both polygon clipping (in double precision to avoid 32-bit clip subtraction overflow) and GX
`BOX_TEST` (`0x70`, in exact 64-bit integer arithmetic) move their left and right clip planes out by `(256 + 2 *
margin) / 256`, and polygons are shifted by the margin. Each submitted polygon list carries its own margin through
`SWAP_BUFFERS`, in-between frames, light-frame redraws and savestates so toggling widescreen never shifts an
in-flight frame. The internal geometry list gets 2× headroom while widescreen is active (`4096` polygons / `12288`
vertices) so extra side-margin objects do not hit the 4:3 ceiling, while `RAM_COUNT` readback stays clamped to DS
limits (`2048` / `6144`). The 4:3 picture does not change by a pixel: perspective scenes show more on the sides,
orthographic 2D stays centred, and sub-viewports keep exact 4:3 bounds. `POS_TEST` (`0x71`), `CLIPMTX_RESULT`
(`0x04000640`), the game's matrices and the 256×192 `g_native` (2D engine, display capture) stay 4:3 so 2D markers,
billboards and touch picking stay aligned.

**2D** (`gpu2d.cpp`, `widescreen.h`): engine A's enlarged picture is built that much wider on frames that show 3D.
In the widened margin columns, `side_pixel` keeps 2D backgrounds behind the 3D (such as a sky) and the backdrop,
and drops sprites as well as 2D layers drawn in front of the 3D (dialogue boxes, HUD frames, borders touching the
4:3 edge) so their border pixels are never smeared sideways over the widened 3D. Full-screen uniform 2D fades and
top/bottom black letterbox bars still carry across the full width (`compute_keep_overlay`). Non-3D scanlines inside
a widescreen frame only repeat uniform lines and leave non-uniform 2D lines with black margins. A frame without 3D
stays 4:3, drawn centred in the widescreen area. HD text, effects and master brightness apply as usual.

**A picture with no 3D beside it** (the town map, issue #12 of the launcher): when the 3D shows nothing on the
sides (`gpu3d_sides_empty`: empty, or only 2D drawn with it) and the 2D behind it is a picture, the side columns are
black instead of streaks of its edges. `picture_behind` (`widescreen.h`) tells a picture from a plain sky, which still
goes on sideways: more than one line in eight changes color within 16 columns of an edge, by more than 2 of 31 (a
dithered gradient stays plain).

**Around a 4:3 page** (`page_surround.h`, `draw_page_bands` in `host.cpp`): a menu, the teams or a title in a wide window
has no black bands: each row of its first and last columns goes on sideways up to the edge of the large screen's area,
a quarter darker at the far end, under the small screen. The colours are read once a picture (`upload_page_edges`), and a
button that touches one edge ("Quitter") is left out (`PageEdges::clean`): a short stretch where the two edges differ,
beside which that edge has the other one's colour. Only the window draws it: the game's picture, the screenshots of the
screens and widescreen off are as before. `gpu2d_page_sides` says which pictures: a menu, and a card with nothing in 3D
("VS", the formation before a match) or with a picture behind it, if its two edges are plain (at most 16 changes of
colour from top to bottom, `PageEdges::plain`; `PageVerdict` keeps the answer while a face slides in). A match beside a touchline keeps its own sides. Movies keep their black bands (`gpu2d_movie`: colours put in memory pixel by
pixel), and so do a phone and the second window.

**Beside the map to travel by** (`map_sides.h`, `draw_map_beside` in `host.cpp`; IE1's town, IE2's Japan and its nine
regions): its picture is 256 x 192, without anything beside it. Carried on column by column, Japan's sea was streaks, and
the towns were between black bands. The picture is read from the player's cartridge (`native_travel_ground`) and put in the
middle of a larger one, made once a map, out of focus beside it: a town seen back from its edge, the sea of Japan carried
on. It goes out of focus little by little over the last 12 columns of the map (`MapCanvas::kOver`), so that no line shows
where the map ends. `map_shown` compares these columns with the game's picture: how lit it is (a fade to black or to white),
and where a name or a button is over the map, which stays as it is. The sides are black when another picture is there. The
touch does not change. The Japanese IE1 keeps black sides.

**The small screen keeps out of the way** (`small_screen.h`, `small_screen_tick` in `host.cpp`; no setting, only in
the widescreen layout and while the bottom screen is the large one):
- *Nothing on it* (one colour for 0.25 s: films, prologue, fades): it fades out, clicks go through to the large screen,
  and it fades back in once the game draws there for 0.05 s.
- *Something to read under its place*: it goes to the top of the window on the same side, smaller if it would still
  reach the text, and comes back 0.6 s after the end. What is there is read from the game, not from the picture: the
  dialogue window and its answers (`game::State::dialogue`), the field's menu (`field_menu_open`), the commands of a
  stopped match (`button_play_commands`). While a story script runs (`event_running`) it stays up, so it does not move
  between two lines. In open play it keeps its place (the time-out and shot icons are at the top right).
- *A picture with nothing on its sides* (menus, the name's keyboard, the teams): the large picture moves over to the
  other side instead, whole at 16:9 and up to 15 % smaller at 16:10; at 21:9 both already fit. These menus are 2D drawn
  with the 3D engine: `gpu3d_sides_empty` knows them by their polygons, all at the same distance and not filling both
  sides (a match is drawn that way too, but its pitch does). When such a page is on the small screen (IE1's help and
  settings), its 4:3 middle is shown, so that the large one keeps its size (`small_middle_only`).
- *The player's choice wins*: a place other than the default is never left, except while a dialogue's answers are under it; taken with the mouse during a dialogue, it
  stays where it is put until the end of that dialogue. A change of size keeps the automatic moves.

**A full page of 2D over a place** (the notices of the start, IE2's prologue panel): one opaque polygon over exactly the
DS's screen, in front of a room already loaded. `page_over_scene` (`gpu3d.cpp`) finds it and the side columns are
black, instead of showing the room.

**Touch** (`host.cpp`, `point_in_screen`, `touch_reach`, `host_touch`, `host_touch_wide`; game hooks in
`wide_touch.cpp`): the whole picture of the bottom screen is the touch screen, widened columns included, for the
mouse, the gamepad stylus (its cursor goes into them) and the scripts (`drive.py t -40 100`). The DS only gives
x from 0 to 255: the SDK's `TP_GetCalibratedPoint` (0x0200F1A0; IE1 0x0200F150) clamps the point (and the ARM7's
sample is an ADC reading, clamped too), so `host_touch` gives the ARM7 the nearest point of the 4:3 border. For
IE2 (`ie2fr`, `ie2en`, `ie2it`, `ie2es`) and IE1 EU (`ie1`, `ie1en`, `ie1it`, `ie1es`), hooks in `config/<game>/hle.tsv` hand the wide x to the
code that can take it (IE1 uses the same engine layout, with `r8`/`r9` for touch/menu in `FieldMenu_OnTouch` vs
`r9`/`r10` in IE2):
- `Input_PollTouch` (0x0203F1DC) fills a ring of three TPData and copies the last good one to 0x020C44E0, which it
  hands to the touch listeners of the screens. That copy keeps the 4:3 point; while overlay 0 (the story: the
  field) is loaded and the bottom screen shows widened 3D, the hook keeps the wide x on the host (-96 to 351 at
  21:9) through `WideTouchTracker` (`widescreen.h`). Because the game's ring buffer lags the stylus by a frame and
  the default DS calibration rounds pixel 255 to 254, the tracker records wide presses even before `TPData.touch`
  rises and matches both `0..1` (left) and `254..255` (right) for up to 2 lag frames so quick taps and releases in
  the side margins never drop their wide x. The field menu's handler (`FieldMenu_OnTouch`, r1 = 0x020C44E0) gets the
  wide x, as a signed halfword, only for a touch that began on the bag icon (its hit test and its drag read it
  signed); for that call only, the 4:3 point coming back for the listeners after it. The same handler walks Mark
  towards the stylus and reads x as 8 bits there: given the wide x, a drag from the middle of the screen into the
  side columns turned him around (-4 read as 252, 262 as 6; fixed 2026-12-11). With the 4:3 border point, a touch in
  the side columns walks him towards that side, as on a DS. Matches (overlay 1) and the 2D menus keep the 4:3 point:
  their code was not checked for x outside 0-255.
- The bag icon (the menu, top right of the exploration screen, dragged anywhere; its place kept at 0x020D3B60 +
  0x938 and in the save at 0x5600): the drag (`FieldMenu_OnTouch`, `ov000` 0x02105DD8, at 0x02105F6C) clamps
  x - 16 to 1..224 (y to 1..160), keeps it in the icon's sprite (menu + 0xFA, x at + 0xA = menu + 0x104) and
  calls `Bag_SetPlace` (0x0209E2C8); `Bag_GetPlace` (0x0209E2D8) clamps it again when the screen opens (0 or less:
  224). In widescreen the icon goes to both edges of the widened picture (1 - margin to 224 + margin). Dropped
  beside the 4:3 picture, the game would not draw it: `Sprite_DrawPart` (IE1 0x020912AC, IE2 0x02093A9C) gives up a
  part from x 255 or whose right side is below 0, unless it is turned (which is why the icon being dragged shows
  anywhere). `hle_wide_bag_draw` gives the bag's part, and no other sprite's, an angle of 1 for that call: under a
  step of the sine table, it turns nothing. The game's place
  never leaves the DS's range: `Bag_SetPlace` gets 1 or 224 for any wide x, which the engine keeps for the session, so
  the save is one a DS writes; `Bag_GetPlace` gives the wide x back when the screen opens in widescreen. A place
  past 224 in a save made with the first version of this hook (up to 249) is brought back to 224 when read, its x
  kept as the wide one. Preserving the wide x on release only triggers when lifted (not while actively dragging back
  through x 248..255 or 0..7), so pulling the bag back into the 4:3 area moves smoothly pixel by pixel. When widescreen is
  turned off or narrowed (or a savestate made in a wider mode is loaded), `FieldMenu_OnTouch` brings an icon past
  the current limit back inside bounds and has the game draw its sprite again (`ov000` 0x02100B40); loading a
  savestate in widescreen also restores the host wide x from the icon's position.
- With widescreen off the hooks pass no x outside 0-255: the touch poll and the drag only act while the bottom
  picture has widened columns. A click or tap outside the drawn bottom screen (black bars, empty window area, the
  gap beside the small screen) is not a touch in any layout (`window_to_touch`; checked with xdotool in the
  hybrid, stacked, single, side-by-side, 16:9 and 21:9 layouts). Once a press starts inside the bottom screen, an
  active drag clamps cleanly to the edges of that bottom-screen rectangle (`window_to_touch_drag`), so dragging to
  the far margin or across the picture-in-picture top screen never stalls in the interior. The gamepad stylus uses
  `std::floor` (`widescreen_stylus_pixel`) so negative coordinates in the left widescreen margin map uniformly
  without shifting by one column.
- `NTR_WIDE_LOG=1` logs each wide point and bag place (`[wide]`).
- **Camera zoom** (`[video] camera_zoom`, 60 to 100, default 100; `field_zoom` in `runtime/src/wide_touch.cpp`): in the
  towns the game keeps the sine and cosine of half its vertical angle of view (570/4056, 8 degrees) in the camera
  reached by `NTR_FIELD_CAMERA` (`runtime/src/game_*.h`). Below 100 the runtime writes a wider angle there once a
  frame, so the game's own code culls and places the stylus with it. Only the two known pairs are ever replaced: a
  match (1334/3873) or a scene with another angle is left alone. Savestates hold the game's own angle; an input
  recording notes each change as `# zoom <frame> <percent>`, and a replay follows those lines instead of the
  setting. `NTR_ZOOM=<percent>` forces a value in tests. Limits: more black around small rooms.

**3D character/NPC sprite culling (`Sprite3D_IsOnScreen` → `wide_sprite_cull`):** across all nine IE1 and IE2 game
builds (13 cartridges: `ie1`/`ie1en`/`ie1it`/`ie1es` `0x02095C74`, `ie1jp` `0x0207EEE8`, `ie2fr`/`ie2en`/`ie2it`/`ie2es`
`0x0209855C`), the engine's 3D sprite draw loop calls `Sprite3D_IsOnScreen`, which projects each 3D character or
billboard through `NNS_G3dWorldPosToScrPos` (`NTR_WIDE_WORLD_TO_SCR`) and rejects it outside `[-16, 272) × [-32, 224)`.
`hle_wide_sprite_cull` (`runtime/src/wide_touch.cpp`, `wide_sprite_on_screen` in `widescreen.h`) widens the X check
symmetrically to `[-16 - margin, 272 + margin)` whenever `gpu3d_wide_perspective_margin() > 0` (full-width viewport
with a perspective projection in `gx.proj`, independent of camera yaw/pitch/roll), initializing the scratch `(sx, sy)`
outputs to an offscreen sentinel with an 8-byte-aligned guest stack frame so behind-camera sprites (`w <= 0`, where
NitroSystem returns `-1` without writing `*px`/`*py`) stay cleanly culled. 4:3 mode, orthographic views and
sub-viewports delegate straight to the original guest code, and `NNS_G3dWorldPosToScrPos` itself stays 4:3 so 2D
overhead markers and speech bubbles never shift. `NTR_LOG_3D=1` reports both `box tests` and `sprite culls` kept by
widescreen.

**Mirrored 3D dialogue boxes and axis-aligned UI quads (`1.7.c-26`):** IE1 and IE2 draw dialogue boxes in 3D as four
mirrored sprite quadrants sharing a repeating 128×64 texture with a DS integer-origin fractional UV offset (`-0.5` on
dialogue boxes, `-1/16` on flipped field sprites). `gpu3d.cpp` reverses this flip bias (`sprite_flip_uv_bias`) under
continuous pixel-center rasterization so repeating textures never wrap onto the opposite edge as a vertical line beside
dialogue boxes at any scale or widescreen ratio, and skips edge-AA dimming and `shared_edges` on screen-parallel
axis-aligned quads (`is_axis_aligned_screen_poly`) to avoid 1 px vertical fringes on cutscene veils and mid-box seams
while keeping diagonal 3D anti-aliasing intact (`tools/tests/cpp/widescreen_test.cpp`).

**Limits (game-code-side, requiring per-game ROM verification):**
- GX `BOX_TEST`-based culling (`gpu3d.cpp`, `widescreen.h`) and 3D character/billboard culling (`Sprite3D_IsOnScreen`,
  `wide_touch.cpp`) now use the widened frustum across 16:10, 16:9 and 21:9, so 3D models/props tested via `BOX_TEST`
  and 3D NPCs/characters in the widened side margins stay visible instead of popping out at the 4:3 border. Any
  remaining scene-specific CPU culling in game ARM code outside `BOX_TEST` and `Sprite3D_IsOnScreen` (for example,
  map chunks culled against a private 4:3 copy of the camera matrices in an overlay) would still require per-overlay
  hooks. Widening the game's own camera aspect (`0x1555` = 4/3) directly is intentionally avoided because it squeezes
  the projection and shifts 2D markers / touch picking.
- 2D drawn over the 3D (dialogue boxes, HUD, sprites) stays 4:3 in the middle; the top screen's map (2D) stays 4:3.
- Only the 3D of engine A is widened; the screen showing a display capture of the other one stays 4:3.
- Outside the story field (`ie2fr`, `ie2en`, `ie2it`, `ie2es`, `ie1`, `ie1en`, `ie1it`, `ie1es` overlay 0: `ie1jp`,
  matches and 2D menus), the game sees a touch beside the 4:3 part as one on its border (above). On the field, only
  the bag icon gets the wide point.

## Slow fades (`video.smooth_fades`)

The DS fades a picture in 16 steps. Most fades of the games take a step every second frame and look even. Some are slow:
in IE1, from the tower to Mark's house, a step every 8 frames for two seconds, and each one is seen, as if the game
ran slowly. With this option (on by default, no entry in the menu; `smooth_fades = false` under `[video]` gives the
DS's fades) the picture is drawn without the fade and the window draws a black veil over it. Between two steps the
veil goes part of the way, at the pace of the last two steps (`slow_fade.h`), when that pace is 3 to 30 frames a step.
The game keeps its own fade: same length, same levels, nothing written.

Only a fade to or from black of a whole screen, by `MASTER_BRIGHT` or by `BLDY` on every layer shown. Left as on the DS:
white, windows, mixed layers, a picture the game captures, F10's DS picture, one of our own pages, and everything without a window (tests,
comparisons with the DS). In a screenshot of one screen or a savestate's picture taken during a fade, the picture is lit.

## Smooth 3D (`video.interpolate_3d`)

Both games send a new 3D picture every second DS frame: 30 a second, while they run (buttons, movement, sound) at 60.
In town and on the field nearly everything on the screen is 3D, the characters included (textured quads), so a camera
that follows the player moves 30 times a second, whatever the display. The option (Pause › Display › "Smooth 3D", off
by default) draws the pictures between two of them:

- **from their polygons, never by mixing pictures**: every polygon is kept in clip space as the game sent it
  (`frame_between.h`), and each picture in between is culled, clipped, sorted and drawn like a real one, by the same
  code, at the size chosen. The game itself sees none of it: its state, savestates and rewind do not change;
- **each object on its own way**: an object is what the game draws between `BEGIN_VTXS` and `END_VTXS`. It is found
  again by what it is (polygons, texture, palette, place in the texture), not by its rank in the list, which changes
  when two characters pass each other. A character that takes a step has another picture: that new picture, moved, never
  half of each. Alike objects (shadows, fence posts) are paired by the way that agrees with the scenery's;
- **the camera of the game, not a guess**: in the special techniques and the towns the games put their camera in the
  projection matrix, kept with each frame. From two of them comes exactly where what stands still was, and whether the
  camera went on or was cut: more than 25 degrees or three quarters of the way to what it looks at in one picture is
  another shot (10 degrees at most inside one, 40 at least at a cut). Without it (matches), it is found from the
  objects themselves, and what goes through another projection does not follow it;
- **what turns, turns**: a wheel, a ring of flames or a whirlwind goes round its own centre instead of straight from one
  place to the other, and a texture that slides over a shape does not make it another shape. A flat panel (speed lines)
  is not part of the place. In a scene (not on a flat panel) this needs the camera in the projection;
- **an effect keeps its parts**: flames and glows whose texture slides are followed in the order the game draws them, as
  long as none is missing or went far, and what is see-through and new stays where it is. The pieces of one model move all together or
  not at all;
- **when in doubt, nothing**: an object that is new, or that was elsewhere (or a mark that goes from one character to another,
  like the bubble over the one that can be talked to), is drawn where it is; when less than half of
  the polygons are recognized, when the whole picture jumps (a camera cut) or when too many objects do, that 3D picture
  gets none in between and is shown as the game made it;
- **textures as they were**: the games upload a character's next picture at the VBlank after the swap, so textures,
  palettes and 3D registers are copied with each 3D frame, and a picture in between uses those of the frame it goes to.

**How many**: from 70 Hz up with vsync, one picture for each refresh of the display (`smooth_clock.h`): at 120 Hz a
quarter, a half and three quarters of the way, then the game's picture; at 144 Hz, wherever each refresh falls. At
60 Hz, or with `vsync = off`, a second window, `fps_cap = 30`, fast forward, rewind or a goal replay: one, halfway.
The 2D (dialogues, menus, minimap) keeps the game's pace: only the 3D under it moves.

**Without a limit** (`fps_cap = unlimited`; Pause › Display › "Pictures per second" › Unlimited): pictures in between one
after the other, on any display and without vsync, so the picture may tear. Each is drawn for the moment it will be on the
screen, from how long the ones before took, and is made only if it is ready before the next DS frame starts: that one
starts on time, so the game, its sound and its buttons keep their pace whatever the PC does. The larger the 3D
resolution, the fewer pictures fit. Where nothing between two 3D pictures can move (a 2D scene, a camera cut) there is
one per DS frame. The pause menu stays at 60. With a second
window, or while the window is minimized, hidden or covered, as at 60 Hz. `resolution_3d = auto` keeps 40 % of the frame
for these pictures from x3 up; between x1 and x2 it judges the whole frame, since at x1 there is no picture in between. Measured in real time in a match of each game, at x2, on a computer
made five times faster by slowing its clock down (the test machine draws with its processor alone and has no time left for
more pictures at its own speed): 190 to 650 pictures a second, 60 DS frames a second, no gap in the sound
in 40 s; on an ideal PC that makes eight per DS frame (`NTR_PRESENT_DUMP`), 97 in 100 differ from the one before
during a special technique.

**When the PC does not follow**, the pictures in between go first: if all the work takes more than 85 % of a frame, or
more than one refresh in ten is late for two seconds, the display goes back to one picture per frame and it is tried
again after 10 s, then 20 s, up to 5 minutes (`[3d] more pictures than the game's: paused`), or at once when a setting
or the display changes.

**The price is delay.** A picture between two others can only be drawn once the second is known. The motion starts at the
same refresh as without the option, and reaches the game's own picture 25 ms later at 120 Hz (17 ms at 60 Hz): on average
12.5 ms later at 120 Hz, 8 ms at 60 Hz. At 75, 144 or 165 Hz the refreshes fall anywhere in a DS frame; even steps then
need one refresh more: 17 ms on average (computed and tested in `frame_between_test.cpp`, not measured in the game yet). Only the 3D picture is late: buttons, sounds and the 2D are not.

**Measured** with `tools/smooth_check.py` (the pictures presented to an ideal 120 Hz display; walking in IE1's town, 3.7 DS
pixels per 3D picture):

| | the picture moves on | at each move | mean delay measured |
|---|---|---|---|
| without | one refresh in four | 3.68 px | |
| as at 60 Hz | one in two | 1.84 px | 7 ms |
| one per refresh | every refresh | 0.92 px (0.90 to 0.94) | 12 ms |

Known limits: scenes where the whole picture is 2D stay at the game's pace, as does the 2D over the 3D; a few new pieces
of scenery can appear at the edge of the picture one 3D frame early when the camera turns fast in a cutscene.

## Open decisions

- [ ] SDL_GPU and the SDKs: FSR 2/3 and DLSS ask for the native device (`VkDevice`, `ID3D12Device`). Phase 0
  already has the `SDL_GPUDevice` (`SDL_GetGPURendererDevice`), but not the native objects underneath. See what
  SDL_GPU exposes by then; if not enough, an own Vulkan backend for Phase 4
- [ ] DLSS license: redistributing NVIDIA's DLL next to the executable, with the release that compiles the game on
  the player's PC
- [ ] Optional SDKs at build time (`NTR_WITH_FSR`, `NTR_WITH_DLSS`); the launcher only shows what was built;
  licenses in the kit's `licenses/`
- [ ] Two renderers to maintain: a single description of the post passes (edge marking, fog, AA), with the same
  test on both
- [ ] Tests without a window: the automatic ones stay on software; the GPU comparison runs with
  `SDL_VIDEO_DRIVER=offscreen` or on a PC with a GPU
- [ ] WSL2: the GPU depends on the dzn/D3D12 driver; the fallback to software must be reliable
